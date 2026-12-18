import { decodeShopList, shopRequest } from "../../tools/shop-offers.ts";
import type { BoxResult, ShopResult, ShopSnapshot } from "./commerce-packet.ts";
import { Favorites2012, boxItem, itemFailure } from "./items2012.ts";
import type { LobbySession } from "./lobby.ts";
import { fullProfileFrames } from "./profile2012.ts";
import { encodeChat } from "./rooms2012.ts";
import { rules } from "./rules.ts";

export { inventorySecondary, type BoxResult, type EquipResult, type ShopResult, type ShopSnapshot } from "./commerce-packet.ts";
type Profile = Awaited<ReturnType<LobbySession["profile"]>>;
type Stock = Map<number, Buffer>;

function check(ok: unknown): asserts ok {
  if (!ok) throw new Error("Unexpected local shop data");
}

function stock(packet: Buffer, code: number, previous?: Stock): Stock {
  check(packet[0] === code && packet.length >= 3);
  const count = packet.readUInt16LE(1);
  check(!previous || count > 0);
  const rows = new Map(previous);
  const seen = new Set<number>();
  let offset = 3;
  for (let i = 0; i < count; i++) {
    check(offset + 3 <= packet.length);
    const key = packet.readInt16LE(offset), active = packet[offset + 2];
    check(key > 0 && !seen.has(key));
    seen.add(key);
    if (active === 0) {
      check(previous && rows.delete(key));
      offset += 3;
    } else {
      check(active === 1 && offset + 21 <= packet.length);
      const row = packet.subarray(offset, offset + 21);
      check(!rows.get(key)?.equals(row));
      rows.set(key, row);
      offset += 21;
    }
  }
  check(offset === packet.length);
  return rows;
}

function decoderSlot(rows: Stock) {
  return [...rows.values()].find(row => row.readUInt16LE(3) === rules.decoder)?.readInt16LE();
}

function matches(rows: Stock, full: Buffer) {
  const expected = stock(full, full[0]!);
  return rows.size === expected.size && [...rows].every(([slot, row]) => expected.get(slot)?.equals(row));
}

function failure(op: 0x48 | 0x4e, receipt: Buffer, extra: Buffer[]) {
  const reasons = op === 0x48 ? ["insufficient_points", "already_permanent", "not_for_sale", "system_error"]
    : ["stale_item", "invalid_receipt"];
  check(reasons.some(code => itemFailure(op, code).equals(receipt)));
  // BinaryLobbyPeer appends a room notice for game_busy or no_channel.
  if (extra.length) {
    check(receipt.equals(itemFailure(op, "game_busy")) && extra.length === 1 &&
      ["请在对局结束后再试", "请先选择频道"].some(text =>
        extra[0]!.equals(encodeChat({ scope: "room", characterId: 0, username: "系统", text }))));
  }
  return receipt.toString("ascii", 3, receipt.length - 1);
}

export class LocalCommerce {
  private defaults: Stock;
  private bag: Stock;

  constructor(defaults: Buffer, bag: Buffer, private offers: Buffer) {
    this.defaults = stock(defaults, 0x98);
    this.bag = stock(bag, 0x9a);
    decodeShopList(offers);
  }

  request(item: number, offer: number) {
    return shopRequest(decodeShopList(this.offers), item, offer);
  }

  private snapshot(session: LobbySession, profile: Profile, defaults = this.defaults, bag = this.bag,
    offers = this.offers): ShopSnapshot {
    const full = fullProfileFrames(session.player.characterId, session.level(profile.experience), profile, decoderSlot(bag));
    check(profile.points <= 0x7fffffff && matches(defaults, full.defaults) && matches(bag, full.bag));
    return { ...full, loadout: new Favorites2012().initialize(profile.loadout), offers: Buffer.from(offers) };
  }

  private profileUpdate(session: LobbySession, profile: Profile, packets: Buffer[], offers = this.offers) {
    const [progress, ...updates] = packets;
    const defaults = updates[0]?.[0] === 0x98 ? stock(updates.shift()!, 0x98, this.defaults) : this.defaults;
    const bag = updates[0]?.[0] === 0x9a ? stock(updates.shift()!, 0x9a, this.bag) : this.bag;
    check(updates.length === 0);
    const snapshot = this.snapshot(session, profile, defaults, bag, offers);
    check(progress?.equals(snapshot.progress));
    return { defaults, bag, snapshot };
  }

  private publish({ defaults, bag, snapshot }: { defaults: Stock; bag: Stock; snapshot: ShopSnapshot }) {
    this.defaults = defaults;
    this.bag = bag;
    return snapshot;
  }

  refresh(session: LobbySession, profile: Profile, packets: Buffer[]) {
    return this.publish(this.profileUpdate(session, profile, packets));
  }

  settle(session: LobbySession, item: number, before: Profile, after: Profile, packets: Buffer[]): ShopResult {
    const receipt = packets.shift();
    check(receipt);
    if (receipt[2] === 0) {
      const hint = failure(0x48, receipt, packets);
      check(after.points === before.points);
      return { ok: false, hint, snapshot: this.snapshot(session, after) };
    }
    check(receipt.equals(Buffer.from("480101000000", "hex")));
    const offers = packets.pop();
    check(offers);
    const prior = decodeShopList(this.offers), next = decodeShopList(offers);
    const selected = prior.find(row => row.item === item);
    const issued = Math.max(...prior.map(row => row.offer)) + 1;
    check(selected && next.every((row, index) => row.item === item
      ? row.offer === issued
      : row.offer === prior[index]!.offer));
    const purchased = after.items.find(row => row.itemId === item);
    check(after.points === before.points - selected.price && after.experience === before.experience &&
      purchased && (purchased.expiresAt === null) === (selected.days === null));
    const update = this.profileUpdate(session, after, packets, offers);
    check(update.bag.has(item) && update.bag.get(item) !== this.bag.get(item));
    const priorSlot = decoderSlot(this.bag);
    if (priorSlot !== undefined) check(decoderSlot(update.bag) === priorSlot);
    this.offers = offers;
    return { ok: true, snapshot: this.publish(update) };
  }

  settleBox(session: LobbySession, slot: number, before: Profile, after: Profile, packets: Buffer[]): BoxResult {
    const receipt = packets.shift();
    check(receipt);
    const debit = receipt[2] === 1 ? 1 : 0;
    const quantity = (profile: Profile, itemId: number) => profile.items.find(row => row.itemId === itemId)?.quantity ?? 0;
    check(after.points === before.points && after.experience === before.experience &&
      [rules.box, rules.decoder].every(id => quantity(after, id) === quantity(before, id) - debit));
    if (receipt[2] === 0) {
      failure(0x4e, receipt, packets);
      return { ok: false, receipt, snapshot: this.snapshot(session, after) };
    }
    const itemId = boxItem(receipt);
    check(decoderSlot(this.bag) === slot && after.items.some(item => item.itemId === itemId && item.expiresAt === null));
    const update = this.profileUpdate(session, after, packets);
    check(!update.bag.has(slot));
    return { ok: true, itemId, receipt, snapshot: this.publish(update) };
  }
}
