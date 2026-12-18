import assert from "node:assert/strict";
import type { SQL } from "bun";
import type { Economy, SoloCompletion } from "../master-server/src/economy.ts";
import type { Lobby } from "../master-server/src/lobby.ts";
import { encodeMembership, encodeSettings } from "../master-server/src/members2012.ts";
import { encodeDirectory } from "../master-server/src/protocol2012.ts";
import type { Rooms } from "../master-server/src/rooms.ts";
import { encodeChat } from "../master-server/src/rooms2012.ts";
import type { SoloResult } from "../master-server/src/solo-round.ts";
import type { OwnerBalance } from "./original-window.ts";
import { prizes, rules } from "../master-server/src/rules.ts";
import { openOriginalShop, type CommerceMode, type ShopPeer } from "./original-commerce.ts";
import { returnToOwnerRoom } from "./return-room.ts";

export const soloLimits = { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 } as const;

type RoomConnection = {
  send(...requests: (Buffer | string)[]): void;
  read(prefix: string, wait?: number): Promise<Buffer>;
  exact(hex: string): Promise<Buffer>;
  notice(text: string): Promise<void>;
};

export type SoloSession = {
  db: SQL; economy: Economy; lobby: Lobby; rooms: Rooms; peer: RoomConnection;
  character: number; username: string; column: 1 | 2; roomId: number;
  checking: boolean; replyTimeoutMs: number;
  reports: { matchId: string; result: SoloResult }[];
  equipmentCheck?: "purchase" | "play" | "expired";
  registered?: { shop: ShopPeer; finish(event: SoloCompletion): Promise<{ points: number; experience: number }> };
};

// Both the creator and a promoted owner keep the same authenticated peer
// until they leave. Roster columns are independent of the in-game slot.
export async function playOwnerRounds(session: SoloSession) {
  const { db, economy, lobby, rooms, peer, character, username, column, roomId, checking,
    replyTimeoutMs, reports, equipmentCheck } = session;
  const limits = soloLimits;
  const room = rooms.view(roomId);
  assert.equal(room.phase, "waiting");
  assert.equal(room.ownerId, character);
  assert.deepEqual(room.members, [{ characterId: character, ready: false, column }]);
  assert.equal(room.capacity, 12);
  assert.equal(room.difficulty, 0);
  assert.equal(lobby.name(character), username);
  peer.send(Buffer.concat([Buffer.of(0x43, 2), Buffer.from("/bot 9 7"), Buffer.of(0)]));
  await peer.notice("BOT 数量 9，难度 7");
  assert((await peer.read("4104")).equals(encodeSettings(rooms.view(roomId))));
  const before = rooms.view(roomId);
  assert.equal(before.capacity, 12);
  assert.equal(before.botCount, 9);
  assert.equal(before.difficulty, 7);
  assert.deepEqual(before.limits, limits);
  assert.equal(before.phase, "waiting");
  assert.equal(before.ownerId, character);
  assert.deepEqual(before.members, [{ characterId: character, ready: false, column }]);
  let profile = await economy.profile(character);
  let last: Pick<OwnerBalance,"last" | "ct" | "t"> = { last: "login", ct: 0, t: 0 };
  const count = (item: number) => profile.items.find(i => i.itemId === item)?.quantity ?? 0;
  let previousMatch: string | undefined;
  let bots = before.botCount;
  peer.send("0a");
  let snapshot: Buffer = await peer.read("05");
  const commerceChecks: readonly { tab: "shop" | "stock"; test: CommerceMode }[] = equipmentCheck === "purchase" ? [
    { tab: "shop", test: "test-deagle" }, { tab: "stock", test: "equip-deagle" },
  ] : equipmentCheck === "play" ? [{ tab: "stock", test: "equip-usp" }]
    : equipmentCheck === "expired" ? [{ tab: "stock", test: "missing-deagle" }]
    : checking && session.registered ? [
    { tab: "shop", test: "cancel" }, { tab: "stock", test: "cancel-box" }, { tab: "stock", test: "test-box" },
  ] : [];
  const closingGame = equipmentCheck ? 2 : 3;
  let commerceIndex = 0;
  for (let game = 1; ; ) {
    assert(snapshot.equals(encodeDirectory(lobby.directory())));
    const waiting = rooms.view(before.roomId);
    assert.deepEqual(waiting, { ...before, botCount: bots, round: before.round + game - 1 });
    const membership = encodeMembership({
      roomId: waiting.roomId, ownerId: waiting.ownerId, settings: waiting,
      members: waiting.members.map(member => ({ ...member, username: session.registered ? "P" + character : username })),
    });
    const mode = !checking ? "live" : game === 1 ? "first" : commerceChecks[commerceIndex]?.tab ??
      (game === closingGame ? "close" : "start");
    const commands: number[] = [];
    const action = await returnToOwnerRoom(snapshot, membership, character, mode, bots, async count => {
      const current = rooms.view(waiting.roomId);
      assert.deepEqual(current, { ...waiting, botCount: bots });
      assert(Number.isInteger(count) && count >= 0 && count <= 11);
      peer.send(Buffer.concat([Buffer.of(0x43, 2), Buffer.from("/bot " + count), Buffer.of(0)]));
      const updated = await peer.read("4302");
      assert(updated.equals(encodeChat({ scope: "room", username: "系统", characterId: 0,
        text: "BOT 数量 " + count + "，难度 7" })));
      assert.deepEqual(rooms.view(waiting.roomId), { ...waiting, botCount: count });
      commands.push(count);
      bots = count;
    }, column, session.registered && {
      character, points: profile.points, experience: BigInt(profile.experience), ...last,
      boxes: count(rules.box), chips: count(rules.decoder),
    });
    if (action === "shop" || action === "stock") {
      assert(session.registered);
      const commerceCheck = commerceChecks[commerceIndex++];
      if (checking) {
        assert.equal(commerceCheck?.tab,action);
        assert.equal(game,2);
        assert.deepEqual(commands,[]);
      }
      const sameRoom = rooms.view(roomId);
      await openOriginalShop(character,session.registered.shop,action,commerceCheck?.test ?? "live");
      assert.deepEqual(rooms.view(roomId),sameRoom);
      const updated = await economy.profile(character);
      if (commerceCheck?.test === "test-box") {
        assert.equal(last.last,"paid");
        assert.equal(count(rules.box),1);
        assert.equal(count(rules.decoder),1);
        const added = updated.items.filter(row => !profile.items.some(previous => previous.itemId === row.itemId));
        assert.equal(added.length,1);
        const prize = added[0]!;
        assert(prizes.includes(prize.itemId));
        assert.equal(prize.quantity,1);
        assert.equal(prize.expiresAt,null);
        const remaining = profile.items.filter(i => i.itemId !== rules.box && i.itemId !== rules.decoder);
        assert.deepEqual(updated,{ ...profile, items: [...remaining,prize].sort((a,b) => a.itemId - b.itemId) });
        console.log("Game login: reopened the warehouse and confirmed one draw on the same connection after settlement.");
      } else if (checking && (!equipmentCheck || commerceCheck?.test === "missing-deagle")) {
        assert.deepEqual(updated,profile);
      }
      profile = updated;
      continue;
    }
    if (checking) assert.deepEqual(commands, !equipmentCheck && game === 2 ? [0, 4] : []);
    if (checking) assert.equal(action, game === closingGame ? "leave" : "start");
    if (action === "leave") break;
    assert.equal(action, "start");
    assert(bots > 0);
    assert.deepEqual(rooms.view(waiting.roomId), { ...waiting, botCount: bots });
    console.log("Solo room owner", character, "starting local match", game, "with", bots, "BOTs.");
    if (checking) assert.equal(bots, game === 1 ? 9 : 4);
    // Request the current directory on this same ordered stream. The
    // peer processes the refresh only after the host releases the seat.
    peer.send("4104", "0a");
    let notice: Buffer | undefined, directory: Buffer | undefined;
    const readiness: number[] = [];
    for (let i = 0; i < 4; ++i) {
      const packet = await peer.read("", replyTimeoutMs);
      if (packet[0] === 5) {
        assert(notice && packet.equals(encodeDirectory(lobby.directory())));
        directory = packet;
        break;
      }
      if (packet[0] === 0x41 && packet[1] === 3) {
        assert.equal(packet.length, 7);
        assert.equal(packet.readUInt32LE(2), character);
        readiness.push(packet[6]!);
        continue;
      }
      assert.equal(packet.readUInt16BE(), 0x4302, "Unexpected join or settlement message");
      assert(!notice);
      notice = packet;
    }
    assert(directory && notice, "Missing directory or notice after local match");
    // A short early exit may finish before the first periodic refresh.
    if (readiness.length) assert.deepEqual(readiness, [2, 0]);
    assert.equal(reports.length, 1, new TextDecoder("gbk").decode(notice.subarray(2, -1)));
    const { matchId, result } = reports.pop()!;
    assert.notEqual(matchId, previousMatch);
    previousMatch = matchId;
    assert.equal(result.character, character);
    assert(notice.equals(encodeChat({ scope: "room", characterId: 0, username: "系统",
      text: result.completed ? "本机回合结束，已返回等待" : "已退出本机回合，已返回等待" })));
    if (checking) {
      assert(result.completed && result.restarted);
      assert.equal(result.rounds, 13);
      assert.equal(result.restarts, 12);
      assert.equal(result.ct + result.t, 13);
    }
    if (equipmentCheck) {
      assert.equal(!!result.deagle,equipmentCheck === "play");
      console.log("Registered solo equipment", equipmentCheck, JSON.stringify(result));
    }
    const after = rooms.view(before.roomId);
    assert.deepEqual(after, { ...before, botCount: bots, round: before.round + game });
    assert.equal(rooms.result(after.roomId, character, matchId, after.round - 1), undefined);
    if (session.registered && result.completed) {
      assert(result.restarted && result.rounds === 13 && result.restarts === 12);
      assert.equal(result.ct + result.t, 13);
      const boxes = count(rules.box), chips = count(rules.decoder);
      const receipt = await session.registered.finish({
        matchId, characterId: character, instanceId: "solo-2012", modeId: 24, mapId: 115, bots,
        rounds: result.rounds, restarts: result.restarts, ct: result.ct, t: result.t,
      });
      const next = await economy.profile(character);
      assert.equal(next.points, profile.points + receipt.points);
      assert.equal(BigInt(next.experience), BigInt(profile.experience) + BigInt(receipt.experience));
      profile = next;
      assert.equal(count(rules.box), boxes + 1);
      assert.equal(count(rules.decoder), chips + 1);
      last = { last: "paid", ct: result.ct, t: result.t };
      console.log("Completed local match", game, "confirmed 13 rounds and one completion receipt.");
    } else {
      assert.equal((await db`SELECT 1 FROM matches WHERE id = ${matchId}`).length, 0);
      assert.equal((await db`SELECT 1 FROM participants WHERE match_id = ${matchId}`).length, 0);
      assert.equal((await db`SELECT 1 FROM operations WHERE matched_game = ${matchId}`).length, 0);
      if (session.registered) {
        const next = await economy.profile(character);
        assert.equal(next.points, profile.points);
        assert.equal(next.experience, profile.experience);
        profile = next;
        last = { last: "left", ct: 0, t: 0 };
      } else assert.deepEqual(await economy.profile(character), profile);
      console.log("Original solo match", game, JSON.stringify(result), "returned to waiting, no rewards.");
    }
    snapshot = directory;
    ++game;
  }
  if (checking) {
    assert.equal(commerceIndex,commerceChecks.length);
    assert.equal(rooms.view(before.roomId).round, before.round + closingGame - 1);
  }
  peer.send("410200");
  await peer.exact("410a");
  await peer.exact("99000000");
  await peer.exact("97000000");
  assert.equal(rooms.list().length, 0);
}
