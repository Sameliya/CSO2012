import assert from "node:assert/strict";
import type { SQL } from "bun";
import { randomBytes } from "node:crypto";
import { Accounts } from "../master-server/src/accounts.ts";
import { Economy } from "../master-server/src/economy.ts";
import { listen2012 } from "../master-server/src/listener2012.ts";
import { Lobby } from "../master-server/src/lobby.ts";
import { encodeMembership, encodeOwner, encodeSettings } from "../master-server/src/members2012.ts";
import { preparationHost, type NativePreparation } from "../master-server/src/native-preparation.ts";
import { soloHost, type SoloResult } from "../master-server/src/solo-round.ts";
import { encodeDirectory } from "../master-server/src/protocol2012.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { encodeRooms } from "../master-server/src/rooms2012.ts";
import { BinaryClient } from "./binary-integration.ts";
import { checkNativeDirectory, type JoinRoom } from "./native-directory.ts";
import type { WindowMode } from "./original-window.ts";
import { playOwnerRounds, soloLimits } from "./solo-room.ts";

export async function testNativeRoom(db: SQL, display?: WindowMode, createOwn = false) {
  const solo = display === "solo" || display === "check-solo";
  if (createOwn && !solo) throw new Error("Creating a solo room requires the owner window");
  const column = createOwn ? 1 : 2;
  const [role] = await db`SELECT current_user AS name, inet_server_addr()::text AS host`;
  assert.equal(role.name, "preflight");
  assert.equal(role.host, "127.0.0.1/32");
  const account = { username: "H" + randomBytes(3).toString("hex"), password: randomBytes(16).toString("hex") };
  const accounts = new Accounts(db);
  const economy = new Economy(db);
  assert(await accounts.register(account));
  // The supervisor owns the full match, including cleanup. Allow time for
  // profile lookup, startup and draining the report before notifying the seat.
  const supervisorMs = display === "check-solo" ? 90_000 : 1_845_000;
  const loadTimeoutMs = solo ? supervisorMs + 15_000 : 45_000;
  const replyTimeoutMs = loadTimeoutMs + 10_000;
  // On disconnect release() can be waiting for the still-running supervisor.
  const rooms = new Rooms({ economy, loadTimeoutMs, releaseTimeoutMs: solo ? loadTimeoutMs : 40_000 });
  const lobby = new Lobby({ accounts, economy, rooms });
  const results: NativePreparation[] = [];
  const reports: { matchId: string; result: SoloResult }[] = [];
  let soloOwner = 0, soloRoom = 0;
  const events = rooms.attach(solo
    ? soloHost(() => soloOwner, display === "check-solo", result => {
      // The reservation still exists here. Rooms clears it before sending
      // the final waiting notice, so retain the match ID with its report.
      const room = rooms.view(soloRoom);
      assert.deepEqual(room.members.map(m => [m.characterId, m.column]), [[soloOwner, column]]);
      assert(room.phase === "loading" && room.matchId && room.ownerId === result.character);
      reports.push({ matchId: room.matchId, result });
    }, column)
    : preparationHost(result => results.push(result)));
  const server = await listen2012(0, lobby, display === "solo" ? replyTimeoutMs : undefined);
  const client = new BinaryClient(server.port);
  const runSolo = async (peer: BinaryClient, character: number, username: string, roomId: number) => {
    assert(solo && !soloRoom && !soloOwner);
    soloRoom = roomId;
    soloOwner = character;
    await playOwnerRounds({ db, economy, lobby, rooms, peer, character, username, column, roomId,
      checking: display === "check-solo", replyTimeoutMs, reports });
  };
  const select = async (peer: BinaryClient, packet: Buffer, joinRoom?: JoinRoom) => {
    const occupied = joinRoom ? 1 : 0;
    const current = lobby.directory();
    assert(packet.equals(encodeDirectory(current)), "Directory differs from the local lobby");
    assert.deepEqual(current.channels.map(c => c.online), [0, occupied]);
    return checkNativeDirectory(packet, async choice => {
      assert.equal(choice.server, current.id);
      assert.equal(choice.channel, current.channels[1]!.id);
      peer.send(Buffer.of(7, choice.server, choice.channel));
      const roster = await peer.exact("99000000");
      const roomList = await peer.read("9700");
      const listed = rooms.list().filter(r => r.channelId === choice.channel);
      assert.equal(listed.length, occupied);
      assert(roomList.equals(encodeRooms(listed)), "Room list differs from the selected channel");
      assert.deepEqual(lobby.directory().channels.map(c => c.online), [0, occupied + 1]);
      return Buffer.concat([roster, roomList]);
    }, joinRoom, joinRoom && display);
  };
  try {
    await client.begin();
    // With a visible guest window the owner simply enters channel 2.
    // Only the visitor's original 2012 panels should be waiting for input.
    const id = await client.enter(account, display ? 2 : async packet => {
      assert.equal(await select(client, packet), undefined);
    });
    if (display) {
      await client.exact("99000000");
      await client.exact("97000000");
    }
    assert.deepEqual(lobby.directory().channels.map(c => c.online), [0, 1]);
    if (!display) console.log("Original GameUI selection reached the local lobby via 07. Roster and room list received.");
    if (createOwn) {
      // Create on this authenticated connection. The authoritative room id
      // and creator's column come from the matching membership response.
      const create = async () => {
        client.send("4100bedecaf700000c18730d00001e020000000000000600000000");
        const packet = await client.read("4100");
        const roomId = packet.readUInt16LE(6);
        const room = rooms.view(roomId);
        assert.equal(room.channelId, lobby.directory().channels[1]!.id);
        assert.equal(room.capacity, 12);
        assert.equal(room.ownerId, id);
        assert.deepEqual(room.limits, soloLimits);
        assert.deepEqual(room.members, [{ characterId: id, ready: false, column: 1 }]);
        assert(packet.equals(encodeMembership({
          roomId, ownerId: id, settings: room,
          members: [{ characterId: id, username: account.username, ready: false, column: 1 }],
        })));
        return roomId;
      };
      let roomId = await create();
      if (display === "check-solo") {
        // Exercise a non-default room number with just one account and TCP connection.
        client.send("410200");
        await client.exact("410a");
        await client.exact("99000000");
        await client.exact("97000000");
        assert.equal(rooms.list().length, 0);
        const previous = roomId;
        roomId = await create();
        assert.notEqual(roomId, previous);
      }
      assert.equal(server.online(), 1);
      assert.equal(server.connections(), 1);
      console.log("Single creator", id, "opened room", roomId, "in column 1 on one TCP connection.");
      await runSolo(client, id, account.username, roomId);
      assert.equal(server.online(), 1);
      assert.equal((await db`SELECT id FROM accounts`).length, 1);
      return;
    }
    // Original mode 24 halves the lower of the two table limits in the
    // options dropdown. Keep it consistent with the roster during UI checks.
    // LimitList.csv groups 1/0/12/6. Use non-default round and minute
    // selections so the test cannot pass just by displaying a default.
    client.send("4100bedecaf700000818730d00001e020000000000000600000000");
    await client.read("4100");
    assert.equal(rooms.view(1).channelId, lobby.directory().channels[1]!.id);
    const limits = soloLimits;
    assert.deepEqual(rooms.view(1).limits, limits);
    // The host is now inside the room and absent from the guest's channel
    // roster. The original guest UI must select the room from its real 97.
    const visitor = { username: "G" + randomBytes(3).toString("hex"), password: randomBytes(16).toString("hex") };
    assert(await accounts.register(visitor));
    const guest = new BinaryClient(server.port);
    let guestId: number;
    try {
      await guest.begin();
      guestId = await guest.enter(visitor, async (packet, playerId) => {
        const selected = await select(guest, packet, async roomId => {
          const room = rooms.view(1);
          assert.equal(roomId, room.roomId);
          assert.equal(room.ownerId, id);
          assert.notEqual(playerId, id);
          assert.deepEqual(room.members, [{ characterId: id, ready: false, column: 1 }]);
          const join = Buffer.of(0x41, 1, 0, 0, 0);
          join.writeUInt16LE(roomId, 2);
          guest.send(join);
          const membership = await guest.read("4100");
          const expected = encodeMembership({
            roomId, ownerId: id, settings: room,
            members: [
              { characterId: id, username: account.username, ready: false, column: 1 },
              { characterId: playerId, username: visitor.username, ready: false, column: 2 },
            ],
          });
          assert(membership.equals(expected), "GameUI membership differs from the two test players and room settings");
          const joined = await client.read("4101");
          assert.equal(joined.readUInt32LE(2), playerId);
          assert.equal(joined[6], 2, "Owner and visitor must see the same roster column");
          return { playerId, packet: membership, async changeReady(state) {
            guest.send(Buffer.of(0x41, 3, state));
            const [response, notice] = await Promise.all([guest.read("4103"), client.read("4103")]);
            assert(response.equals(notice), "Readiness did not reach both peers");
            const after = rooms.view(roomId);
            assert.equal(after.members.find(m => m.characterId === playerId)?.ready, state === 2);
            assert.equal(after.members.find(m => m.characterId === id)?.ready, false);
            return response;
          }};
        });
        assert.equal(selected, rooms.view(1).roomId);
      });
      assert.deepEqual(rooms.view(1).members.map(m => m.characterId), [id, guestId]);
      if (solo) {
        // No public target exists. Keep the visitor's real lobby connection
        // and switch ownership by the normal departure path before starting.
        assert(rooms.view(1).members[1]?.ready);
        client.close();
        const removed = await guest.read("4102");
        assert.equal(removed.readUInt32LE(2), id);
        const unready = await guest.read("4103");
        assert.equal(unready.readUInt32LE(2), guestId);
        assert.equal(unready[6], 0);
        assert((await guest.read("9703")).equals(encodeOwner(1, guestId, 1)));
        const sole = rooms.view(1);
        assert.equal(sole.ownerId, guestId);
        assert.deepEqual(sole.members, [{ characterId: guestId, column: 2, ready: false }]);
        guest.send("410500010000000000000c");
        assert((await guest.read("4104")).equals(encodeSettings(rooms.view(1))));
        await runSolo(guest, guestId, visitor.username, sole.roomId);
        return;
      }
    } finally {
      guest.close();
    }
    assert.equal((await client.read("4102")).readUInt32LE(2), guestId);
    assert.deepEqual(rooms.view(1).members, [{ characterId: id, ready: false, column: 1 }]);
    assert.deepEqual(lobby.directory().channels.map(c => c.online), [0, 1]);
    console.log("Original GameUI guest received both room members before exit. Owner notification and departure passed.");
    if (display) {
      client.send("410200");
      await client.exact("410a");
      await client.exact("99000000");
      await client.exact("97000000");
      assert.equal(rooms.list().length, 0);
      assert.equal(results.length, 0);
      return;
    }
    // Separately retain the 12-seat host preparation and 9-BOT capacity test.
    client.send("410500010000000000000c");
    await client.exact("4104c11f000004000000bedecaf70018730c0d00001e0200010100");
    assert.equal(rooms.view(1).capacity, 12);
    assert.deepEqual(rooms.view(1).limits, limits);
    let directory: Buffer | undefined;
    for (const [bots, difficulty] of [[1, 2], [9, 7]] as const) {
      const before = rooms.view(1);
      client.send(Buffer.concat([Buffer.of(0x43, 2), Buffer.from("/bot " + bots + " " + difficulty), Buffer.of(0)]));
      await client.notice("BOT 数量 " + bots + "，难度 " + difficulty);
      await client.read("4104");
      client.send("4104", "0a");
      let notice = false;
      directory = undefined;
      for (let count = 0; count < 4; count++) {
        const packet = await client.read("", 50000);
        if (packet[0] === 5) {
          assert(notice);
          assert(packet.equals(encodeDirectory(lobby.directory())), "Directory differs from the local lobby");
          directory = packet;
          break;
        }
        if (packet[0] === 0x41 && packet[1] === 3) {
          assert.equal(packet.readUInt32LE(2), id);
          continue;
        }
        assert.equal(packet.readUInt16BE(), 0x4302, "No match target or report while preparing the module");
        const message = new TextDecoder("gbk", { fatal: true }).decode(packet.subarray(2, -1));
        assert(message.includes("原版战斗模块已初始化"), message);
        notice = true;
      }
      assert(notice);
      assert(directory, "Missing directory refresh after native preparation");
      const result = results.at(-1);
      assert(result);
      assert.equal(result.requestedBots, bots);
      assert.equal(result.difficulty, difficulty);
      assert.equal(result.capacity, 12);
      assert.equal(result.players, 1);
      assert.deepEqual(result.limits, limits);
      assert.equal(result.worldSpawned, true);
      assert.equal(result.serverActivated, true);
      assert.equal(result.ruleCallbacks, 16);
      assert.equal(result.spawned, bots);
      assert.equal(result.moving, bots);
      assert.equal(result.initialZombieBots, bots === 9 ? 6 : 0);
      assert.equal(result.ticks, 1800);
      assert.equal(result.shots, 1);
      if (bots === 9) {
        assert(result.botShots > 0);
        assert.deepEqual(result.timedRound, {
          totalTicks: 14500, zombieSlot: 9, humanWins: 1, zombieWins: 0, restarted: true,
        });
      } else assert.equal(result.timedRound, undefined);
      assert.equal(result.joinable, false);
      const returned = rooms.view(1);
      assert.equal(returned.phase, "waiting");
      assert.equal(returned.round, before.round + 1);
      assert.equal(returned.matchId, undefined);
      assert.deepEqual(returned.members, [{ characterId: id, ready: false, column: 1 }]);
      console.log("Native 2012 room preparation", JSON.stringify(result));
    }
    assert.equal(results.length, 2);
    assert(directory);
    assert.deepEqual(lobby.directory().channels.map(channel => channel.online), [0, 1]);
    assert.equal((await db`SELECT 1 FROM participants WHERE character_id = ${id}`).length, 0);
    assert.equal((await db`SELECT 1 FROM operations WHERE character_id = ${id}`).length, 0);
    client.send("410200");
    await client.exact("410a");
    await client.exact("99000000");
    await client.exact("97000000");
    assert.equal(rooms.list().length, 0);
  } finally {
    client.close();
    await server.close();
    await events.disconnected();
  }
  assert.equal(lobby.directory().online, 0);
  console.log("Native player and BOT checks passed. No join target, game registration or reward.");
}
