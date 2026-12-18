import { expect, test } from "bun:test";
import { decodeShopList, shopRequest } from "../../tools/shop-offers.ts";
import { encodeOffers, Shop2012 } from "../src/items2012.ts";
import { rules } from "../src/rules.ts";

const fixture = () => encodeOffers(rules.shop.map(product => ({ product, id: 100000 + product.item })));

test("48 00 decodes a bounded five-item list from a byte view and issues only the selected quote", () => {
  const packet = fixture();
  const framed = new Uint8Array(packet.length + 9).fill(0xff);
  framed.set(packet, 5);
  const offers = decodeShopList(framed.subarray(5, -4));
  framed.fill(0);
  expect(offers).toEqual([
    { item: 4, offer: 100004, days: 3, price: 50 },
    { item: 15, offer: 100015, days: 10, price: 100 },
    { item: 21, offer: 100021, days: 10, price: 100 },
    { item: 14, offer: 100014, days: 30, price: 250 },
    { item: 12, offer: 100012, days: null, price: 500 },
  ]);
  expect(Object.isFrozen(offers) && offers.every(Object.isFrozen)).toBe(true);
  expect(shopRequest(offers, 15, 100015).toString("hex")).toBe("4801af860100");
  expect(shopRequest(offers, 12, 100012).toString("hex")).toBe("4801ac860100");
});

test("48 00 rejects all truncated lengths, surplus data and changes to every fixed field", () => {
  const packet = fixture();
  expect(packet.length).toBe(143);
  for (let n = 0; n < packet.length; n++) {
    expect(() => decodeShopList(packet.subarray(0, n))).toThrow();
    const offset = (n - 3) % 28;
    if (offset >= 6 && offset <= 9) continue; // server-issued quote ID
    const altered = Buffer.from(packet);
    altered[n] = altered[n]! ^ 1;
    expect(() => decodeShopList(altered)).toThrow();
  }
  expect(() => decodeShopList(Buffer.concat([packet, Buffer.of(0)]))).toThrow();
  const swapped = Buffer.from(packet);
  packet.copy(swapped, 31, 59, 87);
  packet.copy(swapped, 59, 31, 59);
  expect(() => decodeShopList(swapped)).toThrow(); // equal price and duration, different products
  for (const id of [0, 15, 99999, 100015]) {
    const data = fixture();
    data.writeUInt32LE(id, 9);
    expect(() => decodeShopList(data)).toThrow();
  }
});

test("48 01 rejects mismatched products, invalid numbers and inconsistent lists", () => {
  const offers = decodeShopList(fixture());
  for (const row of offers) {
    for (const other of offers) {
      if (other === row) continue;
      expect(() => shopRequest(offers, row.item, other.offer)).toThrow();
    }
  }
  for (const n of [0, -1, 15, 99999, 100015.1, NaN, Infinity, 0x100000000 + 100015]) {
    expect(() => shopRequest(offers, 15, n)).toThrow();
    const changed = offers.map(row => row.item === 15 ? { ...row, offer: n } : row);
    expect(() => shopRequest(changed, 15, n)).toThrow();
  }
  for (const n of [0, -1, 15.5, NaN, Infinity, 0x100000000 + 15])
    expect(() => shopRequest(offers, n, 100015)).toThrow();
  expect(() => shopRequest(offers.slice(1), 15, 100015)).toThrow();
  for (const bad of [{ item: 15 }, { days: null }, { price: 0 }, { offer: 100015 }]) {
    const changed = offers.map(row => row.item === 4 ? { ...row, ...bad } : row);
    expect(() => shopRequest(changed, 15, 100015)).toThrow();
  }
});

test("the local shop replaces a consumed quote without reordering its catalogue", async () => {
  const shop = new Shop2012();
  const before = decodeShopList(shop.list());
  const first = before[0]!;
  const request = shopRequest(before, first.item, first.offer);
  const purchased: number[] = [];
  const session = {
    async buy(_operation: string, item: number) {
      purchased.push(item);
      return { itemId: item, points: -50, experience: 0, rules: rules.version };
    },
  };
  expect(await shop.purchase(session, request)).toEqual(Buffer.from("480101000000", "hex"));
  const after = decodeShopList(shop.list());
  expect(after.slice(1)).toEqual(before.slice(1));
  expect(after[0]!.offer).not.toBe(first.offer);
  expect(() => shopRequest(after, first.item, first.offer)).toThrow();
  await expect(shop.purchase(session, request)).rejects.toThrow("not_for_sale");
  expect(purchased).toEqual([first.item]);
});
