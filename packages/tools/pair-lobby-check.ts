import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import type { SQL } from "bun";
import { Accounts } from "../master-server/src/accounts.ts";
import { Economy } from "../master-server/src/economy.ts";
import { listen2012 } from "../master-server/src/listener2012.ts";
import { Lobby } from "../master-server/src/lobby.ts";
import { encodeMembership, encodeOwner, encodeSettings } from "../master-server/src/members2012.ts";
import { encodeDirectory, playerId } from "../master-server/src/protocol2012.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { encodeChat, encodeRooms } from "../master-server/src/rooms2012.ts";
import { BinaryClient } from "./binary-integration.ts";

type PairAdapter = (rooms: Rooms, roomId: number, owner: number, guest: number,
  leave: () => Promise<void>) => Promise<void>;

const botCommand = (args: string) => Buffer.concat([Buffer.of(0x43, 2), Buffer.from("/bot " + args), Buffer.of(0)]);
const botNotice = (count: number) => encodeChat({ scope: "room", username: "系统", characterId: 0,
  text: "BOT 数量 " + count + "，难度 7" });

// Only the disposable preflight database can supply these identities.
export async function preparePair(db: SQL) {
  const [instance] = await db`SELECT current_user AS role, inet_server_addr()::text AS host, inet_server_port() AS port,
    current_setting('data_directory') AS folder`;
  assert.equal(instance.role, "preflight");
  assert.equal(instance.host, "127.0.0.1/32");
  assert.equal(instance.port, Number(Bun.env.CSO_CHECK_PORT));
  assert.match(instance.folder, /[\\/]cso2012-check-[0-9a-f]{32}[\\/]data$/i);
  const accounts = new Accounts(db), economy = new Economy(db);
  async function register() {
    const account = { username: "pair_" + randomBytes(4).toString("hex"), password: randomBytes(16).toString("hex") };
    assert(await accounts.register(account));
    return account;
  }
  // Allocate the guest first so both role IDs differ from their battle
  // slots even on an empty database, where the first ID is 1.
  const second = await register(), first = await register();
  return async (timeout = 120_000) => {
    const rooms = new Rooms({ economy, loadTimeoutMs: timeout, releaseTimeoutMs: timeout });
    const allowed = new Set([first.username, second.username]);
    const lobby = new Lobby({ economy, rooms, accounts: {
      async authenticate(input) {
        if (!allowed.has(input.username)) return null;
        const player = await accounts.authenticate(input);
        return player && allowed.delete(player.username) ? player : null;
      },
    } });
    const server = await listen2012(0, lobby);
    const owner = new BinaryClient(server.port), guest = new BinaryClient(server.port);
    async function close() {
      owner.close();
      guest.close();
      await server.close();
      assert.equal(lobby.directory().online, 0);
      assert.equal(server.connections(), 0);
      assert.deepEqual(rooms.list(), []);
    }
    try {
      await Promise.all([owner.begin(), guest.begin()]);
      const a = await owner.enter(first, 2);
      await owner.exact("99000000");
      await owner.exact("97000000");
      owner.send("4100bedecaf700000c18730d00001e020000000000000600000000");
      const creation = await owner.read("4100");
      const roomId = creation.readUInt16LE(6);
      const created = rooms.view(roomId);
      const creator = { characterId: a, column: 1 as const, ready: false };
      assert.equal(created.channelId, 2);
      assert.equal(created.ownerId, a);
      assert.equal(created.name, "巨树");
      assert.equal(created.capacity, 12);
      assert.equal(created.modeId, 24);
      assert.equal(created.mapId, 115);
      assert.deepEqual(created.limits, { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 });
      assert.deepEqual(created.members, [creator]);
      assert(creation.equals(encodeMembership({ roomId, ownerId: a, settings: created,
        members: [{ ...creator, username: first.username }] })));
      owner.send(botCommand("1 7"));
      assert((await owner.read("4302")).equals(botNotice(1)));
      const configured = rooms.view(roomId);
      assert.deepEqual(configured, { ...created, botCount: 1, difficulty: 7 });
      assert((await owner.read("4104")).equals(encodeSettings(configured)));

      const b = await guest.enter(second, 2);
      await guest.exact("99000000");
      assert((await guest.read("9700")).equals(encodeRooms([configured])));
      assert.notEqual(a, b);
      assert.notEqual(a, 1);
      assert.notEqual(b, 2);
      assert.equal(lobby.name(a), first.username);
      assert.equal(lobby.name(b), second.username);
      assert.equal(server.connections(), 2);
      assert.equal(server.online(), 2);
      assert.deepEqual(lobby.directory().channels.map(channel => channel.online), [0, 2]);
      const visitor = { characterId: b, column: 2 as const, ready: false };
      const join = Buffer.of(0x41, 1, 0, 0, 0);
      join.writeUInt16LE(roomId, 2);
      guest.send(join);
      assert((await guest.read("4100")).equals(encodeMembership({ roomId, ownerId: a, settings: configured,
        members: [{ ...creator, username: first.username }, { ...visitor, username: second.username }] })));
      const joined = await owner.read("4101");
      assert.equal(joined.readUInt32LE(2), b);
      assert.equal(joined[6], 2);
      assert.equal(joined[7], 0);
      guest.send("410302");
      const aHex = playerId(a).toString("hex"), bHex = playerId(b).toString("hex");
      for (const peer of [guest, owner]) await peer.exact("4103" + bHex + "02");
      const ready = { ...visitor, ready: true };
      const waiting = rooms.view(roomId);
      assert.deepEqual(waiting, { ...configured, phase: "waiting", members: [creator, ready] });
      const before = await Promise.all([economy.profile(a), economy.profile(b)]);
      const online = [
        { peer: owner, member: creator, hex: aHex, name: first.username },
        { peer: guest, member: visitor, hex: bHex, name: second.username },
      ];
      let matchId: string | undefined;
      async function started() {
        const active = rooms.view(roomId);
        assert(!matchId && active.matchId && active.phase === "loading");
        matchId = active.matchId;
        assert.equal(active.ownerId, a);
        assert.deepEqual(active.members, [{ ...creator, ready: true }, ready]);
        // Rooms.start is invoked by the adapter. Wait for both actual TCP
        // feeds to observe its ready transition before removing the owner.
        for (const peer of [owner, guest]) await peer.exact("4103" + aHex + "02");
      }
      async function leave(seat: 1 | 2, disconnect = true) {
        const active = rooms.view(roomId);
        assert(matchId && active.matchId === matchId && active.phase === "loading");
        const index = online.findIndex(player => player.member.column === seat);
        assert(index >= 0);
        const removed = online.splice(index, 1)[0]!;
        const id = removed.member.characterId;
        if (disconnect) removed.peer.close();
        else {
          assert(seat === 1 && online.length === 1);
          owner.send("410200");
          await owner.exact("410a");
          await owner.exact("99000000");
          assert((await owner.read("9700")).equals(encodeRooms([{ ...active, members: [ready] }])));
        }
        const remaining = online[0];
        if (!remaining) {
          // The final disconnect synchronously removes the room, then waits
          // for host release. Never wait for release inside its load callback.
          const until = performance.now() + 6000;
          while (rooms.list().length || lobby.name(id)) {
            assert(performance.now() < until, "Final TCP disconnect timed out");
            await Bun.sleep(5);
          }
          assert.equal(server.online(), 0);
          assert.equal(server.connections(), 0);
          return;
        }
        await remaining.peer.exact("4102" + removed.hex);
        const ownerId = remaining.member.characterId;
        if (active.ownerId === id) assert((await remaining.peer.read("9703")).equals(encodeOwner(roomId, ownerId, 1)));
        assert.deepEqual(rooms.view(roomId), { ...active, ownerId, members: [{ ...remaining.member, ready: true }] });
        assert.equal(lobby.name(id), disconnect ? undefined : removed.name);
        assert.equal(lobby.name(ownerId), remaining.name);
        assert.equal(server.online(), disconnect ? 1 : 2);
        assert.equal(server.connections(), disconnect ? 1 : 2);
      }
      async function refresh() {
        for (const { peer } of online) {
          peer.send("0a");
          assert((await peer.read("05")).equals(encodeDirectory(lobby.directory())));
        }
      }
      async function finish() {
        assert(matchId);
        const current = online[0];
        if (current) {
          const returned = rooms.view(roomId);
          assert.deepEqual(returned, { ...waiting, ownerId: current.member.characterId,
            members: online.map(row => row.member), round: waiting.round + 1 });
          for (const { peer, member } of online) {
            assert.equal(rooms.result(roomId, member.characterId, matchId, waiting.round), undefined);
            for (const player of online) await peer.exact("4103" + player.hex + "00");
          }
          current.peer.send(botCommand("0"));
          assert((await current.peer.read("4302")).equals(botNotice(0)));
          await refresh();
          assert.deepEqual(rooms.list(), [{ ...returned, botCount: 0 }]);
        } else assert.deepEqual(rooms.list(), []);
        assert.equal((await db`SELECT 1 FROM matches WHERE id = ${matchId}`).length, 0);
        for (const [index, id] of [a, b].entries()) {
          assert.equal((await db`SELECT 1 FROM participants WHERE character_id = ${id}`).length, 0);
          assert.equal((await db`SELECT 1 FROM operations WHERE character_id = ${id}`).length, 0);
          assert.deepEqual(await economy.profile(id), before[index]);
        }
        if (online.length === 2) {
          // Both seats returned to waiting. Verify the guest leaves over
          // its own TCP connection and that the creator still owns the room.
          guest.close();
          await owner.exact("4102" + bHex);
          assert.equal(lobby.name(b), undefined);
          assert.equal(server.online(), 1);
          assert.deepEqual(rooms.view(roomId), { ...waiting, botCount: 0,
            members: [creator], round: waiting.round + 1 });
        }
        if (current) {
          current.peer.send("410200");
          await current.peer.exact("410a");
          assert.deepEqual(rooms.list(), []);
        }
      }
      return { rooms, roomId, owner: a, guest: b, started, leave, refresh, finish, close,
        remaining: () => online.length };
    } catch (error) {
      await close();
      throw error;
    }
  };
}

// The scripted pair check tests both a normal leave and a broken connection.
export async function testPairLobby(db: SQL, adapter: PairAdapter) {
  const connect = await preparePair(db);
  let identities: number[] | undefined;
  for (const disconnect of [false, true]) {
    const pair = await connect();
    const { owner, guest } = pair;
    try {
      if (identities) assert.deepEqual([owner, guest], identities);
      else identities = [owner, guest];
      await adapter(pair.rooms, pair.roomId, owner, guest, async () => {
        await pair.started();
        await pair.leave(1, disconnect);
      });
      assert.equal(pair.remaining(), 1);
      await pair.finish();
      console.log("Pair TCP:", disconnect ? "disconnect" : "leave", owner, "to", guest,
        "during loading, column 2 retained owner controls, no settlement.");
    } finally { await pair.close(); }
  }
}
