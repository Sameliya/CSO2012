import { expect, test } from "bun:test";
import { levelCurve, ProfileFeed2012, progression, type LevelRow } from "../src/profile2012.ts";

const file = Bun.file(new URL("../../../.local/host/catalog/client-2012.json", import.meta.url));
test("a missing table safely starts at level one, an incomplete table is refused", () => {
  expect(levelCurve(undefined)(0n)).toBe(1);
  expect(() => levelCurve([{ level: 1, value: 1539 }])).toThrow("level table");
});

test.skipIf(!await file.exists())("all 72 cumulative windows from the verified local 2012 catalog", async () => {
  const { levels }: { levels: LevelRow[] } = await file.json();
  const at = levelCurve(levels);
  let lower = 0n;
  for (const row of levels) {
    expect(at(lower)).toBe(row.level);
    lower = BigInt(row.value);
    expect(at(lower - 1n)).toBe(row.level);
  }
  expect(at(lower)).toBe(72);
  expect(at(0x7fffffffffffffffn)).toBe(72);
  levels[14]!.value++;
  expect(() => levelCurve(levels)).toThrow("level table");
});

test("9D progression and wallet use the documented field order, without rounding 64-bit XP", () => {
  expect(progression(42, 1, 0n).toString("hex")).toBe("9d2a00000028000000010000000000000000");
  expect(progression(42, 1, 60n, 140).toString("hex")).toBe("9d2a000000a8000000013c000000000000008c00000000000000");
  const high = progression(1, 72, 9007199254740993n, 2147483647);
  expect(high.readBigUInt64LE(10)).toBe(9007199254740993n);
  expect(high.readBigUInt64LE(18)).toBe(2147483647n);
  expect(() => progression(1, 0, 0n)).toThrow();
  expect(() => progression(1, 73, 0n)).toThrow();
  expect(() => progression(1, 1, -1n)).toThrow();
  expect(() => progression(1, 1, 0n, -1)).toThrow();
});

const item = (itemId: number, quantity = 1, expiresAt: string | null = null, slot: string | null = null) =>
  ({ itemId, quantity, expiresAt, slot });
function snapshot(items: ReturnType<typeof item>[]) {
  return { points: 0, experience: "0", items };
}
test("98 and 9A deliver activation, rental expiry, renewals and removals", () => {
  const feed = new ProfileFeed2012();
  const start = feed.frames(42, 1, snapshot([item(49), item(15, 1, "2030-01-01T00:00:00Z"),
    item(12, 1, "2200-01-01"), item(14, 1, "invalid")]));
  expect(start[1]!.toString("hex")).toBe("980100010001310001000100000000000000000000000000");
  expect(start[2]!.toString("hex")).toBe("9a01000f00010f00010001000000000080d8db7000000000");
  const change = feed.frames(42, 1, snapshot([item(15, 1, "2030-01-01T00:00:01Z")]));
  expect(change[1]!.toString("hex")).toBe("980100010000");
  expect(change[2]!.readUInt32LE(16)).toBe(1893456001);
  expect(feed.frames(42, 1, snapshot([]))[1]!.toString("hex")).toBe("9a01000f0000");
});

test("box count is separate from decoder stacks and a spent key cannot be reused", () => {
  const feed = new ProfileFeed2012();
  const inventory = snapshot([item(165, 2), item(166, 2)]);
  const frames = feed.frames(42, 1, inventory);
  expect(frames[0]!.readUInt16LE(26)).toBe(2);
  expect(frames[2]!.readUInt16LE(1)).toBe(1);
  const key = frames[2]!.readInt16LE(3);
  expect(key).toBeGreaterThanOrEqual(0x4000);
  expect(frames[2]!.subarray(5).toString("hex")).toBe("01a5000200" + "00".repeat(14));
  expect(feed.frames(42, 1, inventory)).toHaveLength(1);
  const operation = feed.drawOperation(key);
  expect(operation).toBeDefined();
  expect(feed.drawOperation(165)).toBeUndefined();
  expect(feed.drawOperation(key)).toBe(operation);
  feed.consumed();
  expect(feed.drawOperation(key)).toBeUndefined();
  const fewer = feed.frames(42, 1, snapshot([item(165), item(166)]));
  expect(fewer[1]!.readInt16LE(3)).toBe(key);
  expect(fewer[1]![5]).toBe(0);
  const next = fewer[1]!.readInt16LE(6);
  expect(next).not.toBe(key);
  expect(feed.drawOperation(next)).not.toBe(operation);
  expect(feed.drawOperation(key)).toBeUndefined();
  const empty = feed.frames(42, 1, snapshot([]));
  expect(empty[0]!.readUInt16LE(26)).toBe(0);
  expect(empty[1]!.readInt16LE(3)).toBe(next);
  expect(feed.drawOperation(next)).toBeUndefined();
  expect(progression(42, 1, 60n, 140, 1).toString("hex")).toBe("9d2a000000a8000100013c000000000000008c000000000000000100");
});

test("initial equipment is never fabricated or duplicated, even if the loadout changes", () => {
  const feed = new ProfileFeed2012();
  const data = snapshot([item(12, 1, null, "primary"), item(36)]);
  const frames = feed.frames(1, 1, data);
  expect(frames[1]!.subarray(0, 8).toString("hex")).toBe("9801000200012400");
  expect(frames[2]!.subarray(0, 8).toString("hex")).toBe("9a01000c00010c00");
  for (const invalid of [[item(12, 0)], [item(1), item(1)], [item(32768)]]) {
    expect(() => feed.frames(1, 1, snapshot(invalid))).toThrow("inventory");
  }
  expect(feed.frames(1, 1, data)).toHaveLength(1);
});

test("a decoder stack refresh only emits a delta if its visible quantity changes", () => {
  const feed = new ProfileFeed2012();
  const start = feed.frames(42, 1, snapshot([item(165, 65536)]));
  const slot = start[2]!.readInt16LE(3);
  expect(start[2]!.readUInt16LE(8)).toBe(65535);
  expect(feed.frames(42, 1, snapshot([item(165, 65535)]))).toHaveLength(1);
  const [, bag] = feed.frames(42, 1, snapshot([item(165, 65534)]));
  expect(bag!.readInt16LE(3)).toBe(slot);
  expect(bag!.readUInt16LE(8)).toBe(65534);
});
