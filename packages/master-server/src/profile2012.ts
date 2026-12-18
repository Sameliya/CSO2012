import { createHash, randomInt, randomUUID } from "node:crypto";
import type { Economy } from "./economy.ts";
import { playerId } from "./player-id2012.ts";
import { rules, starter } from "./rules.ts";

type Profile = Pick<Awaited<ReturnType<Economy["profile"]>>, "points" | "experience" | "items">;
type Item = Profile["items"][number];
export type LevelRow = { level: number; value: number };

// Reconstruct the exact two-column CRLF file from the local 2012 export.
// Older development checkouts without the table still support a new player.
export function levelCurve(rows?: readonly LevelRow[]) {
  if (!rows) return () => 1;
  if (rows.length !== 72 || rows.some((r, i) => r.level !== i + 1 || !Number.isSafeInteger(r.value)) ||
      createHash("sha256").update(rows.map(r => r.level + "," + r.value + "\r\n").join("")).digest("hex") !==
        "5983f140e72542311e5cffcf4ef3cb2b4f1f88b70289a45bdf5b46d1d05a596e") {
    throw new Error("Unexpected 2012 level table");
  }
  const limits = rows.map(row => BigInt(row.value));
  return (experience: bigint) => {
    const i = limits.findIndex(limit => experience < limit);
    return i < 0 ? limits.length : i + 1;
  };
}

export function progression(characterId: number, level: number, experience: bigint, points?: number, boxes?: number) {
  if (!Number.isInteger(level) || level < 1 || level > 72 || experience < 0n || experience > 0x7fffffffffffffffn) {
    throw new RangeError("Invalid local level or experience");
  }
  const value = Buffer.alloc(9 + (points === undefined ? 0 : 8) + (boxes === undefined ? 0 : 2));
  value[0] = level;
  value.writeBigUInt64LE(experience, 1);
  if (points !== undefined) {
    if (!Number.isSafeInteger(points) || points < 0) throw new RangeError("Invalid points");
    value.writeBigUInt64LE(BigInt(points), 9);
  }
  if (boxes !== undefined) {
    if (!Number.isSafeInteger(boxes) || boxes < 0) throw new RangeError("Invalid box count");
    value.writeUInt16LE(Math.min(65535, boxes), value.length - 2);
  }
  const mask = Buffer.alloc(4);
  mask.writeUInt32LE(0x28 | (points === undefined ? 0 : 0x80) | (boxes === undefined ? 0 : 0x10000));
  return Buffer.concat([Buffer.of(0x9d), playerId(characterId), mask, value]);
}

const defaults: readonly number[] = Object.values(starter);
type Entries = Map<number, Item>;
const decoderSlots = 0x4000;

export function isDecoderSlot(key: number) {
  return Number.isInteger(key) && key >= decoderSlots && key < 2 * decoderSlots;
}

function records(code: 0x98 | 0x9a, previous: Entries | undefined, next: Entries) {
  const rows: Buffer[] = [];
  for (const key of previous?.keys() ?? []) {
    if (next.has(key)) continue;
    const data = Buffer.alloc(3);
    data.writeInt16LE(key);
    rows.push(data);
  }
  for (const [key, item] of next) {
    const old = previous?.get(key);
    const quantity = Math.min(65535, item.quantity);
    if (old?.itemId === item.itemId && Math.min(65535, old.quantity) === quantity && old.expiresAt === item.expiresAt) continue;
    const data = Buffer.alloc(21);
    data.writeInt16LE(key);
    data[2] = 1;
    data.writeUInt16LE(item.itemId, 3);
    data.writeUInt16LE(quantity, 5);
    data[7] = item.itemId === rules.decoder ? 0 : 1;
    if (item.expiresAt !== null) data.writeUInt32LE(Math.floor(Date.parse(item.expiresAt) / 1000), 13);
    rows.push(data);
  }
  if (!rows.length && previous) return;
  const header = Buffer.of(code, 0, 0);
  header.writeUInt16LE(rows.length, 1);
  return Buffer.concat([header, ...rows]);
}

function inventoryItems(profile: Profile) {
  const bag: Entries = new Map();
  for (const item of profile.items) {
    if (!Number.isInteger(item.itemId) || item.itemId < 1 || item.itemId > 9999 ||
        !Number.isSafeInteger(item.quantity) || item.quantity < 1 || bag.has(item.itemId)) {
      throw new RangeError("Invalid local inventory entry");
    }
    if (item.expiresAt !== null) {
      const end = Math.floor(Date.parse(item.expiresAt) / 1000);
      if (!Number.isFinite(end) || end < 1 || end > 0x7fffffff) continue;
    }
    bag.set(item.itemId, { ...item });
  }
  const initial: Entries = new Map();
  for (const [i, key] of defaults.entries()) {
    const item = bag.get(key);
    if (item) initial.set(i + 1, item);
    bag.delete(key);
  }
  const boxes = bag.get(rules.box)?.quantity ?? 0;
  bag.delete(rules.box);
  return { initial, bag, boxes };
}

function placeDecoder(bag: Entries, key: number | undefined) {
  const chips = bag.get(rules.decoder);
  if (!chips) return;
  if (key === undefined || !isDecoderSlot(key)) throw new Error("Missing published decoder slot");
  bag.delete(rules.decoder);
  bag.set(key, chips);
}

export function fullProfileFrames(id: number, level: number, profile: Profile, decoderKey: number | undefined) {
  const { initial, bag, boxes } = inventoryItems(profile);
  placeDecoder(bag, decoderKey);
  return {
    progress: progression(id, level, BigInt(profile.experience), profile.points, boxes),
    defaults: records(0x98, undefined, initial)!,
    bag: records(0x9a, undefined, bag)!,
  };
}

// DefaultItems and Inventory are merged by key by the supplied reader.
// The supplied catalog ends at 9999. Reserve a disjoint positive i16 range for
// decoder records. Replace that slot after a confirmed draw, even for stacks.
export class ProfileFeed2012 {
  private defaults?: Entries;
  private inventory?: Entries;
  private decoder?: { key: number; operation: string };
  private readonly start = randomInt(decoderSlots);
  private issued = 0;

  drawOperation(key: number) {
    return this.decoder?.key === key && this.inventory?.get(key)?.itemId === rules.decoder
      ? this.decoder.operation : undefined;
  }

  consumed() { this.decoder = undefined; }

  frames(id: number, level: number, profile: Profile, full: true): [Buffer, Buffer, Buffer];
  frames(id: number, level: number, profile: Profile): Buffer[];
  frames(id: number, level: number, profile: Profile, full = false): Buffer[] {
    const { initial, bag, boxes } = inventoryItems(profile);
    const updates = [progression(id, level, BigInt(profile.experience), profile.points, boxes)];
    if (bag.has(rules.decoder)) {
      if (!this.decoder) {
        if (this.issued >= decoderSlots) throw new Error("Inventory refresh requires a new connection");
        this.decoder = { key: decoderSlots + (this.start + this.issued++) % decoderSlots, operation: randomUUID() };
      }
    } else this.decoder = undefined;
    placeDecoder(bag, this.decoder?.key);
    const basic = records(0x98, full ? undefined : this.defaults, initial);
    const inventory = records(0x9a, full ? undefined : this.inventory, bag);
    if (basic) updates.push(basic);
    if (inventory) updates.push(inventory);
    this.defaults = initial;
    this.inventory = bag;
    return updates;
  }
}
