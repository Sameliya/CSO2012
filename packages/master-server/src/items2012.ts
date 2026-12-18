import { randomInt, randomUUID } from "node:crypto";
import { type Loadout, weaponSlots } from "./loadouts.ts";
import type { LobbySession } from "./lobby.ts";
import { RoomError } from "./rooms.ts";
import { equipment, isSoloSecondary, prizes, rules } from "./rules.ts";

function check(ok: unknown, reason = "invalid"): asserts ok {
  if (!ok) throw new RoomError(reason);
}

export function activeSecondaryFromFavorites(data: Buffer) {
  check(data.length === 31 && data.readUInt16LE() === 0x024d && data[4]! <= 2 && data[6] === 4);
  return data.readUInt16LE(9 + 8 * data[4]!);
}

// The initialization and item selection formats are asymmetric. Remember
// displayed values so initialization echoes don't replace expired preferences.
export class Favorites2012 {
  private displayed = new Map<number, number>();

  initialize(loadout: Loadout) {
    const { character, active, groups } = loadout;
    check(groups.length === 3 && groups.every(g => g.length === 4));
    check(Number.isInteger(active) && active >= 0 && active <= 2);
    this.displayed.clear();
    const data = Buffer.alloc(31);
    data.set([0x4d, 2], 0);
    data.writeUInt16LE(character, 2);
    data[4] = active;
    data[6] = 4;
    this.displayed.set(0, character);
    this.displayed.set(1, active);
    for (const [group, values] of groups.entries()) {
      for (const [i, itemId] of values.entries()) {
        data.writeUInt16LE(itemId, 7 + group * 8 + i * 2);
        this.displayed.set((group + 1) * 10 + i, itemId);
      }
    }
    return data;
  }

  async update(session: Pick<LobbySession, "equip" | "selectGroup">, payload: Uint8Array, activeSecondary = false) {
    check(payload.length === 5 && payload[0] === 0x4d && payload[1] === 2);
    const key = payload[2]!, value = payload[3]! | (payload[4]! << 8);
    check(this.displayed.has(key), "unsupported_slot");
    if (activeSecondary) {
      const active = this.displayed.get(1);
      check(active !== undefined && key === 11 + active * 10 && isSoloSecondary(value), "unsupported_slot");
      await session.equip(value, active, true);
    } else if (this.displayed.get(key) === value) return;
    else if (key === 1) {
      check(value <= 2, "unsupported_slot");
      await session.selectGroup(value);
    } else {
      const slot = key === 0 ? "class" : weaponSlots[key % 10];
      check(slot && equipment.get(value) === slot, "unsupported_slot");
      await session.equip(value, key === 0 ? 0 : Math.floor(key / 10) - 1);
    }
    this.displayed.set(key, value);
  }
}

// All five local products have equal item and relation ids in this build.
type Sale = typeof rules.shop[number];
type Offer = { product: Sale; id: number; operation: string };
export function encodeOffers(offers: readonly { product: Sale; id: number }[]) {
  check(offers.length <= 255);
  const data = Buffer.alloc(3 + 28 * offers.length);
  data.set([0x48, 0, offers.length]);
  for (const [i, { product, id }] of offers.entries()) {
    const pos = 3 + i * 28;
    data.writeUInt32LE(product.item, pos);
    data[pos + 4] = 1; // personal points
    data[pos + 5] = 1; // one duration
    data.writeUInt32LE(id, pos + 6);
    data.writeInt16LE(product.days ?? -1, pos + 10);
    data.writeUInt32LE(product.cost, pos + 15);
  }
  return data;
}

export class Shop2012 {
  private next = randomInt(100000, 0x40000000);
  private issue(product: Sale): Offer {
    return { product, id: this.next++, operation: randomUUID() };
  }
  private readonly offers = rules.shop.map(product => this.issue(product));

  list() { return encodeOffers(this.offers); }

  refreshOffers() {
    for (const [index, { product }] of this.offers.entries()) this.offers[index] = this.issue(product);
  }

  async purchase(session: Pick<LobbySession, "buy">, payload: Uint8Array, singleUse = false) {
    check(payload.length === 6 && payload[0] === 0x48 && payload[1] === 1);
    const selected = new DataView(payload.buffer, payload.byteOffset, payload.byteLength).getUint32(2, true);
    const index = this.offers.findIndex(o => o.id === selected);
    const offer = this.offers[index];
    check(offer, "not_for_sale");
    if (singleUse) this.offers[index] = this.issue(offer.product);
    await session.buy(offer.operation, offer.product.item);
    if (!singleUse) this.offers[index] = this.issue(offer.product);
    return Buffer.of(0x48, 1, 1, 0, 0, 0);
  }
}

// Four DecoderA relation products differ from the underlying inventory ids.
const relations = new Map([[309, 30025], [304, 30024], [148, 30008], [213, 30011]]);
export function boxReceipt(item: number | undefined) {
  check(item && prizes.includes(item), "invalid_receipt");
  const data = Buffer.of(0x4e, 4, 1, 0, 0, 0, 0, 0xff, 0xff, 0, 0, item === 374 ? 3 : 4);
  data.writeUInt32LE(relations.get(item) ?? item, 3);
  return data;
}

export function boxItem(receipt: Buffer) {
  check(receipt.length === 12, "invalid_receipt");
  const product = receipt.readUInt32LE(3);
  const item = prizes.find(id => (relations.get(id) ?? id) === product);
  check(item && receipt.equals(boxReceipt(item)), "invalid_receipt");
  return item;
}

// The UI adds the localized prefix. Only send a known literal suffix.
export function itemFailure(op: 0x48 | 0x4e, reason: string) {
  const hint = op === 0x4e ? (reason === "invalid_receipt" ? "LOTTERY_FAIL_NOITEM" : "LOTTERY_FAIL_USEITEM")
    : reason === "insufficient_points" ? "BUY_FAIL_NO_POINT"
    : reason === "already_permanent" ? "BUY_FAIL_DUPLICATE_INFINITE_ITEM"
    : reason === "not_for_sale" ? "BUY_FAIL_NOITEM" : "BUY_FAIL_SYSTEM_ERROR";
  return Buffer.concat([Buffer.of(op, op === 0x48 ? 1 : 4, 0), Buffer.from(hint, "ascii"), Buffer.of(0)]);
}
