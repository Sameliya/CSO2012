import { decodeShopList } from "../../tools/shop-offers.ts";
import type { Economy } from "./economy.ts";
import { activeSecondaryFromFavorites, boxItem, itemFailure } from "./items2012.ts";
import { isDecoderSlot } from "./profile2012.ts";
import { deagle, isSoloSecondary, rules, starter, type SoloSecondary } from "./rules.ts";

export type ShopSnapshot = {
  progress: Buffer; defaults: Buffer; bag: Buffer; loadout: Buffer; offers: Buffer;
};
export type ShopResult = { ok: boolean; hint?: string; snapshot: ShopSnapshot };
export type BoxResult = { ok: boolean; itemId?: number; receipt: Buffer; snapshot: ShopSnapshot };
export type EquipResult = { ok: boolean; secondary: SoloSecondary; snapshot: ShopSnapshot };
type Items = Awaited<ReturnType<Economy["profile"]>>["items"];

const hints = ["BUY_FAIL_NO_POINT", "BUY_FAIL_DUPLICATE_INFINITE_ITEM", "BUY_FAIL_NOITEM", "BUY_FAIL_SYSTEM_ERROR"];
const drawFailures = [itemFailure(0x4e,"materials_missing"), itemFailure(0x4e,"invalid_receipt")];

function check(ok: unknown): asserts ok {
  if (!ok) throw new Error("Invalid original commerce event");
}

export function commerceEnvelope(body: Buffer) {
  check(body.length > 0 && body.length <= 2048);
  const size = Buffer.alloc(2);
  size.writeUInt16LE(body.length);
  return Buffer.concat([size,body]);
}

export function inventoryItem(bag: Buffer, item: number) {
  let entry: { slot: number; quantity: number } | undefined;
  for (let at = 3; at < bag.length; at += 21) {
    if (bag.readUInt16LE(at + 3) !== item) continue;
    const key = bag.readInt16LE(at), quantity = bag.readUInt16LE(at + 5);
    check(!entry && bag[at + 2] === 1 && quantity > 0 && !bag.readUInt32LE(at + 13));
    check(item === rules.decoder ? isDecoderSlot(key) && bag[at + 7] === 0 : key === item && bag[at + 7] === 1);
    entry = { slot: key, quantity };
  }
  return entry;
}

export function inventorySecondary(snapshot: ShopSnapshot, item: SoloSecondary) {
  const packet = item === deagle ? snapshot.bag : snapshot.defaults;
  const key = item === deagle ? deagle : 3;
  let entry: { row: Buffer; expiry: number } | undefined;
  for (let at = 3; at < packet.length; at += 21) {
    if (packet.readUInt16LE(at + 3) !== item) continue;
    const row = packet.subarray(at,at + 21), expiry = row.readUInt32LE(13);
    if (entry || row.readInt16LE() !== key || row[2] !== 1 || row[7] !== 1 || row[8] ||
        row.readUInt32LE(9) || row.readUInt32LE(17) || (item === deagle
          ? !row.readUInt16LE(5) || !expiry || expiry > 0x7fffffff : row.readUInt16LE(5) !== 1 || expiry)) return;
    entry = { row, expiry };
  }
  return entry;
}

export function matchesDisplayedLoadout(shown: ShopSnapshot, current: ShopSnapshot, items: Items, target: SoloSecondary) {
  if (shown.loadout.equals(current.loadout)) return true;
  const rental = inventorySecondary(shown,deagle);
  if (target !== starter.secondary || activeSecondaryFromFavorites(shown.loadout) !== deagle ||
      !rental || rental.expiry * 1000 > Date.now() || items.some(item => item.itemId === deagle)) return false;
  // Allow a displayed rental to expire before the request to switch back to USP is saved.
  const expired = Buffer.from(shown.loadout);
  for (let at = 9; at < expired.length; at += 8) {
    if (expired.readUInt16LE(at) === deagle) expired.writeUInt16LE(starter.secondary,at);
  }
  return expired.equals(current.loadout);
}

export function commercePacket(owner: number, snapshot: ShopSnapshot, result?: ShopResult | BoxResult | EquipResult) {
  const { progress, loadout, offers, defaults, bag } = snapshot;
  check(Number.isInteger(owner) && owner > 0 && owner <= 0x7fffffff &&
    progress.length === 28 && progress[0] === 0x9d && progress.readUInt32LE(1) === owner &&
    progress.readUInt32LE(5) === 0x100a8 && progress.readBigUInt64LE(18) <= 0x7fffffffn &&
    loadout.length === 31 && loadout.readUInt16LE() === 0x024d &&
    defaults.length === 108 && defaults[0] === 0x98 && defaults.readUInt16LE(1) === 5 &&
    bag[0] === 0x9a && bag.length === 3 + 21 * bag.readUInt16LE(1));
  decodeShopList(offers);
  let code = 0;
  const extra: Buffer[] = [];
  if (result) {
    check(result.snapshot === snapshot);
    if ("receipt" in result) {
      extra.push(result.receipt);
      if (result.ok) {
        const item = result.itemId;
        check(item && boxItem(result.receipt) === item && inventoryItem(bag,item)?.slot === item);
        const id = Buffer.alloc(2);
        id.writeUInt16LE(item);
        extra.push(id);
        code = 6;
      } else {
        check(result.itemId === undefined && drawFailures.some(receipt => receipt.equals(result.receipt)));
        code = 7;
      }
    } else if ("secondary" in result) {
      check(isSoloSecondary(result.secondary));
      if (result.ok) check(activeSecondaryFromFavorites(loadout) === result.secondary &&
        inventorySecondary(snapshot,result.secondary));
      code = result.ok ? 8 : 9;
    } else {
      code = result.ok ? 1 : 2 + hints.indexOf(result.hint ?? "");
      check(result.ok ? !result.hint : code >= 2);
    }
  }
  return commerceEnvelope(Buffer.concat([Buffer.of(code), progress, loadout, offers, defaults, bag, ...extra]));
}
