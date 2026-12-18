import { expect, test } from "bun:test";
import { encodeMembership, encodeOwner, encodeSettings, memberChanges, MemberFeed2012 } from "../src/members2012.ts";
import { Rooms } from "../src/rooms.ts";
import { parseRoomRequest } from "../src/rooms2012.ts";

const a = { characterId: 42, username: "测试", ready: false };
const b = { characterId: 1, username: "Guest", ready: false };
const one = { roomId: 7, ownerId: 42, members: [a] };
const two = { roomId: 7, ownerId: 42, members: [a, b] };
const data = (items: Buffer[]) => items.map(x => x.toString("hex"));
const entry = "2a000000000000" + "00".repeat(16) + "02000000b2e2cad400";

test("creation limits survive membership, one-field edits and BOT updates in the original byte order", () => {
  const rooms = new Rooms();
  const input = parseRoomRequest(Buffer.from("4100bedecaf70000081873092c010f030000000000000600000000", "hex"));
  if (input.type !== "create") throw new Error("Missing create request");
  const limits = { winLimit: 9, killLimit: 300, timeLimit: 15, roundTime: 3 };
  const room = rooms.create(a.characterId, input.modeId, input.mapId, 1, input);
  expect(room.limits).toEqual(limits);
  expect(room.limits).not.toBe(input.limits);
  const feed = new MemberFeed2012();
  const initial = feed.frames(room, [a])[0]!;
  expect(initial.subarray(0, 35).toString("hex")).toBe("41002a000000010000c11f000004000000bedecaf700187308092c010f030001010001");
  expect(initial.readUInt32LE(35)).toBe(a.characterId);
  const edits = rooms.edit(1, a.characterId, 1, { limits: { roundTime: 4 } });
  expect(feed.update(edits, [a])).toEqual(["4104c11f000004000000bedecaf700187308092c010f0400010100"]);
  expect(feed.update(rooms.view(1), [a])).toEqual([]);
  const bots = rooms.botOptions(1, a.characterId, 1, 7, { friendly: 1, enemy: 1, autoBalance: false });
  expect(feed.update(bots, [a])).toEqual(["4104c11f000004000000bedecaf700187308092c010f0407010100"]);
  expect(room.limits).toEqual(limits);
  for (const change of [{ winLimit: -1 }, { killLimit: 65536 }, { timeLimit: 256 }, { roundTime: 1.5 }]) {
    expect(() => rooms.edit(1, a.characterId, 1, { name: "changed", limits: change })).toThrow("invalid_limits");
    expect(() => encodeSettings({ ...room, limits: { ...limits, ...change } })).toThrow("invalid_limits");
    expect(rooms.view(1)).toEqual(bots);
  }
  expect(rooms.configure(1, a.characterId, 3, 5).limits).toBeUndefined();
  expect(() => rooms.edit(1, a.characterId, 1, { limits: { roundTime: 3 } })).toThrow("invalid_limits");
});

test("the zombie difficulty preset has four bytes and preserves the separate server BOT quota", async () => {
  const rooms = new Rooms();
  const room = rooms.create(42, 24, 115, 1, { name: "巨树" });
  const feed = new MemberFeed2012();
  const initial = feed.update(room, [a])[0]!;
  expect(initial).toBe("41002a000000010000c101000004000000bedecaf7001873100001010001" +
    "2a000000010000" + "00".repeat(16) + "02000000b2e2cad400");
  await rooms.chat(1, 42, "/bot 9", 1);
  expect(feed.update(rooms.view(1), [a])).toEqual([]);
  const updated = rooms.botOptions(1, 42, 1, 3, { friendly: 1, enemy: 1, autoBalance: false });
  const preset = "4104c101000004000000bedecaf70018731003010100";
  expect(updated.botCount).toBe(9);
  expect(encodeSettings(updated).toString("hex")).toBe(preset);
  expect(feed.update(updated, [a])).toEqual([preset]);
  rooms.configure(1, 42, 3, 5);
  const teams = rooms.botOptions(1, 42, 1, 3, { friendly: 4, enemy: 5, autoBalance: true });
  expect(encodeSettings(teams).toString("hex")).toBe("4104c101000004000000bedecaf70003052003040501");
});

test("member layout, ready states and owner mask match static room samples", () => {
  expect(encodeMembership(one).toString("hex")).toBe("41002a000000070000" + "00".repeat(8) + "01" + entry);
  expect(encodeMembership(one).length).toBe(50);
  expect(data(memberChanges({ ...two, ownerId: 1, members: [b] }, { ...two, ownerId: 1 })))
    .toEqual(["4101" + entry]);
  const prepared = { ...two, members: [{ ...a, ready: true }, b] };
  expect(data(memberChanges(two, prepared))).toEqual(["41032a00000002"]);
  expect(data(memberChanges(prepared, two))).toEqual(["41032a00000000"]);
  expect(data(memberChanges(two, { ...two, ownerId: 1, members: [b] })))
    .toEqual(["41022a000000", "9703070040020000010100000000"]);
  expect(encodeOwner(7, 42).toString("hex")).toBe("97030700000200002a00000000");
  expect(encodeOwner(7, 42, 1).toString("hex")).toBe("9703070040020000012a00000000");
  expect(() => memberChanges(two, { ...one, ownerId: 1 })).toThrow("owner");
});

test("room member feed resets after leaving and never replays a prior member update", async () => {
  const feed = new MemberFeed2012();
  const rooms = new Rooms();
  const room = rooms.create(42);
  expect(feed.update(room, [a])[0]?.startsWith("4100")).toBe(true);
  expect(feed.update(room, [a])).toEqual([]);
  const joined = rooms.join(room.roomId, 1);
  expect(feed.update(joined, [a, b])[0]?.startsWith("410101000000")).toBe(true);
  expect(feed.update(rooms.ready(room.roomId, 1, true), [a, b])).toEqual(["41030100000002"]);
  await rooms.leave(room.roomId, 42);
  expect(feed.update(rooms.view(room.roomId), [b]))
    .toEqual(["41022a000000", "41030100000000", "9703010040020000010100000000"]);
  expect(feed.update(undefined, [b])).toEqual([]);
  expect(feed.update(rooms.view(room.roomId), [b])[0]?.startsWith("4100")).toBe(true);
});

test("native roster columns survive departures and agree across full and incremental feeds", async () => {
  const rooms = new Rooms();
  const c = { characterId: 3, username: "Third" };
  const d = { characterId: 4, username: "Fourth" };
  const first = new MemberFeed2012();
  const start = rooms.create(a.characterId, 24, 115, 1, { name: "巨树" });
  const { roomId } = start;
  first.frames(start, [a]);
  const twoPlayers = rooms.join(roomId, b.characterId);
  const addition = first.frames(twoPlayers, [a, b])[0]!;
  expect(addition.readUInt16BE(0)).toBe(0x4101);
  expect(addition.readUInt32LE(2)).toBe(b.characterId);
  expect(addition[6]).toBe(2);
  const snapshot = new MemberFeed2012().frames(twoPlayers, [b, a])[0]!;
  expect(snapshot.readUInt16BE(0)).toBe(0x4100);
  expect(snapshot[34]).toBe(1);
  expect(snapshot.subarray(62)).toEqual(addition.subarray(2));
  expect(rooms.join(roomId, c.characterId).members.map(m => m.column)).toEqual([1, 2, 1]);
  await rooms.leave(roomId, a.characterId);
  expect(rooms.view(roomId).members.map(m => m.column)).toEqual([2, 1]);
  const late = new MemberFeed2012().frames(rooms.view(roomId), [c, b])[0]!;
  expect(late.subarray(30, 30 + addition.length - 2)).toEqual(addition.subarray(2));
  expect(rooms.join(roomId, d.characterId).members.map(m => m.column)).toEqual([2, 1, 1]);
  expect(rooms.join(roomId, a.characterId).members.map(m => m.column)).toEqual([2, 1, 1, 2]);
  expect(rooms.ready(roomId, a.characterId, true).members.at(-1)).toEqual({
    characterId: a.characterId, ready: true, column: 2,
  });
});
