import { expect, test } from "bun:test";
import { boxItem, boxReceipt, encodeOffers, Favorites2012, Shop2012 } from "../src/items2012.ts";
import { prizes } from "../src/rules.ts";

const bytes = (hex: string) => Buffer.from(hex, "hex");
const shopRows = [
  [4, 3, 50], [15, 10, 100], [21, 10, 100], [14, 30, 250], [12, -1, 500],
];

function readOffers(packet: Buffer) {
  expect(packet.length).toBe(143);
  expect(packet.subarray(0, 3)).toEqual(bytes("480005"));
  const ids = new Map<number, number>();
  for (let index = 0; index < 5; index++) {
    const pos = 3 + index * 28;
    const item = packet.readUInt32LE(pos);
    expect(packet.readUInt16LE(pos + 4)).toBe(0x0101);
    const id = packet.readUInt32LE(pos + 6);
    const days = packet.readInt16LE(pos + 10);
    expect(packet.subarray(pos + 12, pos + 15)).toEqual(Buffer.alloc(3));
    const points = packet.readUInt32LE(pos + 15);
    expect(shopRows).toContainEqual([item, days, points]);
    expect(packet.subarray(pos + 19, pos + 28)).toEqual(Buffer.alloc(9));
    ids.set(item, id);
  }
  expect(ids.size).toBe(5);
  expect(new Set(ids.values()).size).toBe(5);
  return ids;
}

test("48 00 uses the 2012 duration, currency and price offsets for rental and permanent offers", () => {
  const rental = { product: { item: 15, cost: 100, days: 10 }, id: 100015 } as const;
  const permanent = { product: { item: 12, cost: 500, days: null }, id: 100012 } as const;
  expect(encodeOffers([rental]).toString("hex")).toBe("4800010f0000000101af8601000a0000000064000000000000000000000000");
  expect(encodeOffers([permanent]).toString("hex")).toBe("4800010c0000000101ac860100ffff000000f4010000000000000000000000");
  expect(encodeOffers([])).toEqual(bytes("480000"));
  expect(() => encodeOffers(Array(256).fill(rental))).toThrow("invalid");
});

function order(quote: number) {
  const data = bytes("ffff480100000000ff");
  data.writeUInt32LE(quote, 4);
  return data.subarray(2, 8);
}

test("48 01 accepts only a quote visible to this connection and never a bare item id", async () => {
  const shop = new Shop2012();
  const own = readOffers(shop.list());
  const foreign = readOffers(new Shop2012().list());
  const invalid = [bytes("4801"), bytes("48000f000000"), bytes("48010f00000000"), order(15)];
  // Only use a foreign number that is absent locally. Numbers are session scoped.
  const other = Array.from(foreign.values()).find(id => !Array.from(own.values()).includes(id));
  if (other !== undefined) invalid.push(order(other));
  let called = 0;
  const session = { async buy() { called++; throw new Error("unexpected debit"); } };
  for (const packet of invalid) await expect(shop.purchase(session, packet)).rejects.toThrow(/invalid|not_for_sale/);
  expect(called).toBe(0);
});

test("an unconfirmed purchase reuses its operation id and only a committed purchase replaces the quote", async () => {
  const shop = new Shop2012();
  const before = shop.list();
  const quote = readOffers(before).get(15)!;
  const ledger = new Map<string, number>();
  let calls = 0;
  const session = {
    async buy(operation: string, itemId: number) {
      calls++;
      ledger.set(operation, itemId);
      if (calls === 1) throw new Error("lost response");
      return { itemId, points: -100, experience: 0, rules: "local-1" };
    },
  };
  await expect(shop.purchase(session, order(quote))).rejects.toThrow("lost response");
  expect(shop.list()).toEqual(before);
  expect(await shop.purchase(session, order(quote))).toEqual(bytes("480101000000"));
  expect(Array.from(ledger.values())).toEqual([15]);
  await expect(shop.purchase(session, order(quote))).rejects.toThrow("not_for_sale");
  expect(calls).toBe(2);
  const next = readOffers(shop.list()).get(15)!;
  expect(next).not.toBe(quote);
  await shop.purchase(session, order(next));
  expect(ledger.size).toBe(2);
});

test("4E 04 receipts carry relation product ids and effect grades, not inventory quantities", () => {
  const distinct = new Map([[309, 30025], [304, 30024], [148, 30008], [213, 30011]]);
  expect(new Set(prizes).size).toBe(49);
  for (const item of prizes) {
    const data = boxReceipt(item);
    expect(boxItem(data)).toBe(item);
    expect(data.length).toBe(12);
    expect(data.subarray(0, 3)).toEqual(bytes("4e0401"));
    expect(data.readUInt32LE(3)).toBe(distinct.get(item) ?? item);
    expect(data.readInt16LE(7)).toBe(-1);
    expect(data.readUInt16LE(9)).toBe(0);
    expect(data[11]).toBe(item === 374 ? 3 : 4);
  }
  expect(boxReceipt(309)).toEqual(bytes("4e040149750000ffff000004"));
  expect(boxReceipt(374)).toEqual(bytes("4e040176010000ffff000003"));
  for (const id of [undefined, 0, 15, 10013, 30025]) expect(() => boxReceipt(id)).toThrow("invalid_receipt");
  for (const frame of ["4e0400", "4e040249750000ffff000004", "4e040135010000ffff000004",
    "4e0401497500000000000004", "4e040149750000ffff010004", "4e040149750000ffff000003"]) {
    expect(() => boxItem(bytes(frame))).toThrow("invalid_receipt");
  }
});

const file = Bun.file(new URL("../../../.local/host/catalog/client-2012.json", import.meta.url));
test.skipIf(!await file.exists())("the verified local DecoderA export agrees with all 49 mapped prizes", async () => {
  type Row = { itemId: number | null; productId: number; period: number; quantity: number; grade: number };
  const { boxes }: { boxes: Row[] } = await file.json();
  const results = boxes.filter(row => row.itemId !== null);
  expect(results.map(row => row.itemId!).sort((a, b) => a - b)).toEqual([...prizes].sort((a, b) => a - b));
  for (const row of results) {
    const data = boxReceipt(row.itemId!);
    expect([data.readUInt32LE(3), data.readInt16LE(7), data.readUInt16LE(9), data[11]])
      .toEqual([row.productId, row.period, row.quantity, row.grade]);
  }
});

const presets = { character: 49, active: 0, groups: [[36, 6, 161, 31], [36, 6, 161, 31], [36, 6, 161, 31]] };
function player() {
  const writes: number[][] = [];
  return {
    writes,
    async equip(id: number, group = -1) { writes.push([id, group]); },
    async selectGroup(group: number) { writes.push([group]); },
  };
}

test("4D 02 initializes three sets and ignores all fourteen initialization echoes", async () => {
  const favorites = new Favorites2012(), session = player();
  expect(favorites.initialize(presets)).toEqual(bytes("4d023100000004" + "24000600a1001f00".repeat(3)));
  for (const echo of ["4d02003100", "4d02010000"]) await favorites.update(session, bytes(echo));
  for (const first of [10, 20, 30]) {
    for (const [slot, item] of [36, 6, 161, 31].entries()) {
      await favorites.update(session, Buffer.of(0x4d, 2, first + slot, item, 0));
    }
  }
  expect(session.writes).toEqual([]);
  for (const hex of ["4d02140f00", "4d02140f00", "4d02010100", "4d02010100", "4d02201901", "4d0200fe00"]) {
    await favorites.update(session, bytes(hex));
  }
  expect(session.writes).toEqual([[15, 1], [1], [281, 2], [254, 0]]);
});

test("wrong item class, invalid group and unowned equipment never replace a valid displayed choice", async () => {
  const favorites = new Favorites2012(), session = player();
  await expect(favorites.update(session, bytes("4d02140f00"))).rejects.toThrow("unsupported_slot");
  favorites.initialize(presets);
  for (const hex of ["4d0200", "4d0201000000", "4d01010000", "4d02010300", "4d02010001", "4d02002400",
    "4d020a0600", "4d020b0f00", "4d020c1f00", "4d020da100", "4d020e2400", "4d02282400", "4d020affff"]) {
    await expect(favorites.update(session, bytes(hex))).rejects.toThrow(/invalid|unsupported_slot/);
  }
  const denied = { ...session, async equip() { throw new Error("cannot_equip"); } };
  await expect(favorites.update(denied, bytes("4d02140f00"))).rejects.toThrow("cannot_equip");
  await favorites.update(session, bytes("4d02142400"));
  expect(session.writes).toEqual([]);
  await favorites.update(session, bytes("4d02140f00"));
  expect(session.writes).toEqual([[15, 1]]);
});

test("the local 4D 02 path may save only the current preset's second weapon", async () => {
  const favorites = new Favorites2012(), writes: unknown[][] = [];
  const session = {
    async equip(...args: unknown[]) { writes.push(args); },
    async selectGroup(group: number) { writes.push([group]); },
  };
  favorites.initialize({ ...presets, active: 1 });
  for (const hex of ["4d020b0400", "4d02140400", "4d02150f00", "4d021f0400", "4d02010200", "4d02003100"])
    await expect(favorites.update(session,bytes(hex),true)).rejects.toThrow("unsupported_slot");
  expect(writes).toEqual([]);
  for (const hex of ["4d02150600","4d02150400","4d02150600"]) await favorites.update(session,bytes(hex),true);
  expect(writes).toEqual([[6,1,true],[4,1,true],[6,1,true]]);
});
