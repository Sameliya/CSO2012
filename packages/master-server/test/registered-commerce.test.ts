import { expect, test } from "bun:test";
import { decodeShopList } from "../../tools/shop-offers.ts";
import { EconomyError } from "../src/economy.ts";
import { resolveLoadout } from "../src/loadouts.ts";
import { readPreparation, RegisteredCommerce } from "../src/registered-commerce.ts";
import { deagle, starter } from "../src/rules.ts";

function frame(op: number, seq = 1, x = 0, y = 0) {
  const packet = Buffer.alloc(12);
  packet.set([0x43, op]);
  packet.writeUInt16LE(seq, 2);
  packet.writeUInt32LE(x, 4);
  packet.writeUInt32LE(y, 8);
  return packet;
}

test("preparation frames enforce exact shape, fields and a bounded seat sequence", () => {
  for (const op of [0, 1, 13, 14, 15] as const) {
    expect(readPreparation(frame(op), 1)).toEqual({ op });
    expect(() => readPreparation(frame(op, 1, 1), 1)).toThrow("invalid preparation parameters");
    expect(() => readPreparation(frame(op, 1, 0, 1), 1)).toThrow("invalid preparation parameters");
  }
  expect(readPreparation(frame(16, 1, 4, 0x12345678), 1)).toEqual({ op: 16, item: 4, offer: 0x12345678 });
  expect(readPreparation(frame(17, 2, 0x4000), 2)).toEqual({ op: 17, slot: 0x4000 });
  expect(readPreparation(frame(18, 128, 6), 128)).toEqual({ op: 18, secondary: 6 });
  expect(() => readPreparation(frame(17, 1, 0x4000, 1), 1)).toThrow("invalid preparation parameters");
  expect(() => readPreparation(frame(18, 1, 31), 1)).toThrow("invalid preparation parameters");
  for (const [seq, expected] of [[0, 0], [1, 2], [2, 1], [129, 129], [65535, 65535]] as const)
    expect(() => readPreparation(frame(1, seq), expected)).toThrow("invalid preparation sequence");
  expect(() => readPreparation(frame(12), 1)).toThrow("invalid preparation operation");
  expect(() => readPreparation(Buffer.alloc(12), 1)).toThrow("invalid preparation frame");
  for (const length of [0, 11, 13, 32, 51])
    expect(() => readPreparation(Buffer.alloc(length, 0x43), 1)).toThrow("invalid preparation frame");
});

const signal = new AbortController().signal;
const items = Object.values(starter).map(itemId => ({ itemId, quantity: 1, expiresAt: null, slot: null }));

function actor(characterId: number) {
  const submitted: number[] = [];
  const forbidden = () => { throw new Error("Unexpected economy mutation"); };
  const commerce = new RegisteredCommerce({
    player: { characterId, username: "fixture" },
    level: () => 1,
    async profile() { return { points: 0, experience: "0", items, loadout: resolveLoadout(items, 0, []) }; },
    async buy(_operation, item) { submitted.push(item); throw new EconomyError("insufficient_points"); },
    draw: forbidden, equip: forbidden, selectGroup: forbidden,
  });
  return { commerce, submitted };
}

function native(packet: Buffer | undefined, owner: number, code: number) {
  if (!packet) throw new Error("Missing commerce response");
  expect(packet.readUInt16LE(0)).toBe(packet.length - 2);
  expect(packet.length - 2).toBeLessThanOrEqual(2048);
  expect(packet[2]).toBe(code);
  expect(packet[3]).toBe(0x9d);
  expect(packet.readUInt32LE(4)).toBe(owner);
  expect(packet.readBigUInt64LE(21)).toBe(0n);
  return decodeShopList(packet.subarray(62, 205));
}

test("preparation only uses the signed-in stock or shop and requires a page to close before readiness", async () => {
  const one = actor(37), two = actor(42);
  await expect(one.commerce.respond({ op: 15 }, signal)).rejects.toThrow("invalid preparation stage");
  await expect(one.commerce.respond({ op: 16, item: deagle, offer: 1 }, signal)).rejects.toThrow("invalid preparation stage");
  native(await two.commerce.respond({ op: 14 }, signal), 42, 0);
  native(await one.commerce.respond({ op: 13 }, signal), 37, 0);
  await expect(one.commerce.respond({ op: 14 }, signal)).rejects.toThrow("invalid preparation stage");
  await expect(one.commerce.respond({ op: 1 }, signal)).rejects.toThrow("invalid preparation stage");
  await expect(one.commerce.respond({ op: 17, slot: 0x4000 }, signal)).rejects.toThrow("invalid preparation stage");
  await expect(two.commerce.respond({ op: 16, item: deagle, offer: 1 }, signal)).rejects.toThrow("invalid preparation stage");
  native(await two.commerce.respond({ op: 17, slot: 0x4000 }, signal), 42, 7);
  native(await two.commerce.respond({ op: 18, secondary: deagle }, signal), 42, 9);
  expect(await one.commerce.respond({ op: 15 }, signal)).toBeUndefined();
  expect(await one.commerce.respond({ op: 1 }, signal)).toBeUndefined();
  expect([...one.submitted, ...two.submitted]).toEqual([]);
});

test("a matched quote is submitted once even on denial and a new page retires all prior quotes", async () => {
  const { commerce, submitted } = actor(51);
  const [quote, other] = native(await commerce.respond({ op: 13 }, signal), 51, 0);
  const attempt = (offer: number) => commerce.respond({ op: 16, item: deagle, offer }, signal);
  native(await attempt(other!.offer), 51, 4);
  const [refreshed] = native(await attempt(quote!.offer), 51, 2);
  expect(refreshed?.offer).not.toBe(quote!.offer);
  native(await attempt(quote!.offer), 51, 4);
  expect(submitted).toEqual([deagle]);
  await commerce.respond({ op: 15 }, signal);
  const [newPage] = native(await commerce.respond({ op: 13 }, signal), 51, 0);
  expect(newPage?.offer).not.toBe(refreshed!.offer);
  native(await attempt(refreshed!.offer), 51, 4);
  expect(submitted).toEqual([deagle]);
});
