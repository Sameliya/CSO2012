import { decodeShopList, shopRequest } from "../../tools/shop-offers.ts";
import { battleProfile } from "./battle-economy.ts";
import { commercePacket, inventoryItem, inventorySecondary, matchesDisplayedLoadout,
  type BoxResult, type EquipResult, type ShopResult, type ShopSnapshot } from "./commerce-packet.ts";
import { EconomyError } from "./economy.ts";
import { activeSecondaryFromFavorites, boxReceipt, Favorites2012, itemFailure, Shop2012 } from "./items2012.ts";
import type { LobbySession } from "./lobby.ts";
import { ProfileFeed2012 } from "./profile2012.ts";
import { deagle, isSoloSecondary, rules, type SoloSecondary } from "./rules.ts";
import { supportedSoloEquipment } from "./solo-round.ts";

type Request = { op: 0 } | { op: 1 | 13 | 14 | 15 } | { op: 16; item: number; offer: number } |
  { op: 17; slot: number } | { op: 18; secondary: SoloSecondary };
type Actor = Pick<LobbySession, "player" | "profile" | "level" | "buy" | "draw" | "equip" | "selectGroup">;
type Page = { kind: 13 | 14; snapshot: ShopSnapshot };
type Profile = Awaited<ReturnType<Actor["profile"]>>;

function requirePreparation(ok: unknown, stage: string): asserts ok {
  if (!ok) throw new Error("Account battle " + stage);
}

export function readPreparation(frame: Buffer, seq: number): Request {
  requirePreparation(frame.length === 12 && frame[0] === 0x43, "invalid preparation frame");
  requirePreparation(Number.isInteger(seq) && seq >= 1 && seq <= 128 && frame.readUInt16LE(2) === seq,
    "invalid preparation sequence");
  const op = frame[1], x = frame.readUInt32LE(4), y = frame.readUInt32LE(8);
  if (op === 16) return { op, item: x, offer: y };
  requirePreparation(!y, "invalid preparation parameters");
  if (op === 17) return { op, slot: x };
  if (op === 18) {
    requirePreparation(isSoloSecondary(x), "invalid preparation parameters");
    return { op, secondary: x };
  }
  requirePreparation(!x, "invalid preparation parameters");
  requirePreparation(op === 0 || op === 1 || op === 13 || op === 14 || op === 15,
    "invalid preparation operation");
  return { op };
}

// The signed-in master creates one instance per seat. The page and its tickets
// are established by replies on that seat's link and retired on page close.
export class RegisteredCommerce {
  private readonly shop = new Shop2012();
  private readonly feed = new ProfileFeed2012();
  private readonly favorites = new Favorites2012();
  private page?: Page;
  private submittedSlot?: number;

  constructor(private readonly actor: Actor) {}

  private get owner() { return this.actor.player.characterId; }

  private async profile(signal: AbortSignal) {
    signal.throwIfAborted();
    const profile = await this.actor.profile();
    signal.throwIfAborted();
    return profile;
  }

  private snapshot(profile: Profile): ShopSnapshot {
    const [progress, defaults, bag] = this.feed.frames(this.owner, this.actor.level(profile.experience), profile, true);
    return { progress, defaults, bag, loadout: this.favorites.initialize(profile.loadout), offers: this.shop.list() };
  }

  async respond(request: Exclude<Request, { op: 0 }>, signal: AbortSignal): Promise<Buffer | undefined> {
    signal.throwIfAborted();
    const { op } = request, page = this.page;
    if (op === 1) {
      requirePreparation(!page, "invalid preparation stage");
      return;
    }
    if (op === 13 || op === 14) {
      requirePreparation(!page, "invalid preparation stage");
      if (op === 13) this.shop.refreshOffers();
      const snapshot = this.snapshot(await this.profile(signal));
      const packet = commercePacket(this.owner, snapshot);
      this.page = { kind: op, snapshot };
      return packet;
    }
    requirePreparation(page, "invalid preparation stage");
    if (op === 15) {
      this.page = undefined;
      this.feed.consumed();
      return;
    }
    requirePreparation(op === 16 ? page.kind === 13 : page.kind === 14, "invalid preparation stage");
    let result: ShopResult | BoxResult | EquipResult;
    if (op === 16) result = await this.buy(page, request.item, request.offer, signal);
    else if (op === 17) result = await this.draw(page, request.slot, signal);
    else {
      requirePreparation(op === 18, "invalid preparation operation");
      result = await this.equip(page, request.secondary, signal);
    }
    const packet = commercePacket(this.owner, result.snapshot, result);
    page.snapshot = result.snapshot;
    return packet;
  }

  private async buy(page: Page, item: number, offer: number, signal: AbortSignal): Promise<ShopResult> {
    const offers = decodeShopList(page.snapshot.offers);
    const quote = offers.find(row => row.item === item && row.offer === offer);
    const before = await this.profile(signal);
    requirePreparation(page.snapshot.progress.readBigUInt64LE(18) === BigInt(before.points), "purchase balance changed");
    let denied: string | undefined = "not_for_sale";
    let charged = 0;
    if (quote) {
      signal.throwIfAborted();
      try {
        await this.shop.purchase(this.actor, shopRequest(offers, item, offer), true);
        denied = undefined;
        charged = quote.price;
      } catch (error) {
        if (!(error instanceof EconomyError) ||
            !["insufficient_points", "already_permanent", "not_for_sale"].includes(error.message)) throw error;
        denied = error.message;
      }
    }
    const after = quote ? await this.profile(signal) : before;
    requirePreparation(after.points === before.points - charged && after.experience === before.experience,
      "purchase balance changed");
    const snapshot = this.snapshot(after);
    if (!denied) return { ok: true, snapshot };
    const receipt = itemFailure(0x48, denied);
    return { ok: false, hint: receipt.toString("ascii", 3, receipt.length - 1), snapshot };
  }

  private async draw(page: Page, slot: number, signal: AbortSignal): Promise<BoxResult> {
    const before = await this.profile(signal);
    const material = battleProfile(before, before.items);
    const published = inventoryItem(page.snapshot.bag, rules.decoder);
    requirePreparation(page.snapshot.progress.readBigUInt64LE(18) === BigInt(material.balance) &&
      page.snapshot.progress.readUInt16LE(26) === Math.min(material.boxes, 65535) &&
      (published?.quantity ?? 0) === Math.min(material.chips, 65535), "draw profile changed");
    const ticket = slot === published?.slot && slot !== this.submittedSlot && this.feed.drawOperation(slot);
    let itemId: number | undefined;
    if (ticket && material.boxes > 0 && material.boxes <= 65535 && material.chips > 0 && material.chips <= 65535) {
      signal.throwIfAborted();
      this.submittedSlot = slot;
      try {
        itemId = (await this.actor.draw(ticket)).itemId;
        requirePreparation(itemId, "draw receipt missing");
        this.feed.consumed();
      } catch (error) {
        if (!(error instanceof EconomyError) || error.message !== "materials_missing") throw error;
      }
    }
    const after = await this.profile(signal);
    const updated = battleProfile(after, after.items);
    const snapshot = this.snapshot(after);
    const debit = Number(itemId !== undefined);
    requirePreparation(updated.balance === material.balance && updated.xp === material.xp &&
      updated.boxes === material.boxes - debit && updated.chips === material.chips - debit &&
      (debit > 0 || published?.slot === inventoryItem(snapshot.bag, rules.decoder)?.slot), "draw profile changed");
    const receipt = itemId === undefined ? itemFailure(0x4e, "materials_missing") : boxReceipt(itemId);
    return { ok: !!itemId, itemId, receipt, snapshot };
  }

  private async equip(page: Page, secondary: SoloSecondary, signal: AbortSignal): Promise<EquipResult> {
    const profile = await this.profile(signal);
    const snapshot = this.snapshot(profile);
    requirePreparation(snapshot.progress.equals(page.snapshot.progress) && snapshot.defaults.equals(page.snapshot.defaults),
      "equip profile changed");
    const group = profile.loadout.active;
    const target = inventorySecondary(page.snapshot, secondary);
    if (!target || activeSecondaryFromFavorites(page.snapshot.loadout) === secondary ||
        !supportedSoloEquipment(profile, true) || !matchesDisplayedLoadout(page.snapshot, snapshot, profile.items, secondary) ||
        !inventorySecondary(snapshot, secondary) || (secondary === deagle && target.expiry * 1000 <= Date.now()))
      return { ok: false, secondary, snapshot };

    let saved = false;
    signal.throwIfAborted();
    try {
      await this.favorites.update(this.actor, Buffer.of(0x4d, 2, 11 + group * 10, secondary, 0), true);
      saved = true;
    } catch (error) {
      if (!(error instanceof EconomyError) || error.message !== "cannot_equip") throw error;
    }
    const after = await this.profile(signal);
    const current = this.snapshot(after);
    requirePreparation(current.progress.equals(snapshot.progress) && current.defaults.equals(snapshot.defaults),
      "equip profile changed");
    const ok = saved && after.loadout.active === group && activeSecondaryFromFavorites(current.loadout) === secondary;
    return { ok, secondary, snapshot: current };
  }
}
