import { join } from "node:path";
import { commerceEnvelope, commercePacket, inventoryItem, inventorySecondary,
  type BoxResult, type EquipResult, type ShopSnapshot, type ShopResult } from "../master-server/src/commerce-packet.ts";
import { activeSecondaryFromFavorites } from "../master-server/src/items2012.ts";
import { isDecoderSlot } from "../master-server/src/profile2012.ts";
import { deagle, isSoloSecondary, rules, starter, type SoloSecondary } from "../master-server/src/rules.ts";
import { imageRows, saveRows } from "./native-directory.ts";
import { pixelWindow } from "./original-window.ts";
import { decodeShopList, shopRequest } from "./shop-offers.ts";

export { commercePacket } from "../master-server/src/commerce-packet.ts";

export type ShopPeer = {
  shopSnapshot(): Promise<ShopSnapshot>;
  buyOffer(item: number, offer: number): Promise<ShopResult>;
  openBox(slot: number): Promise<BoxResult>;
  equipSecondary(item: SoloSecondary, shown: ShopSnapshot): Promise<EquipResult>;
};
type Page = "shop" | "stock";
export type CommerceMode = "live" | "close" | "cancel" | "test-order" | "test-deagle" | "cancel-box" | "test-box" |
  "equip-deagle" | "equip-usp" | "missing-deagle" | "expire-deagle" | "expire-usp";
type Child = Bun.Subprocess<"pipe","pipe","pipe">;
type Bounds = readonly [left: number, top: number, right: number, bottom: number];
type EquipTarget = { item: SoloSecondary; bounds: Bounds };
type EquipmentPaint = { before: ShopSnapshot; result: EquipResult; verified?: boolean };
export type BoxLayout = Readonly<{
  open: Bounds;
  confirm: Bounds;
  cancel: Bounds;
  resultOk: Bounds;
  failureOk: Bounds;
}>;

const root = join(import.meta.dir,"../..");

// Clipped native controls at 1024 x 768, verified with the original GameUI.
const warehouseBox: BoxLayout = {
  open: [895,737,1019,767],
  confirm: [405,500,606,621], cancel: [724,587,822,619],
  resultOk: [693,500,781,532], failureOk: [498,397,562,421],
};

function check(ok: unknown): asserts ok {
  if (!ok) throw new Error("Invalid original commerce event");
}
export function readEquipTarget(line: string) {
  const target = /^Commerce: equip-target (4|6) (\d{1,4}) (\d{1,4}) (\d{1,4}) (\d{1,4})$/.exec(line);
  check(target);
  const item = Number(target[1]);
  const bounds = target.slice(2).map(Number) as [number, number, number, number];
  const [left, top, right, bottom] = bounds;
  check(isSoloSecondary(item) && left < right && top < bottom && right <= 1024 && bottom <= 768);
  return { item, bounds };
}

export function verifyEquipPaint(line: string, before: ShopSnapshot, result: EquipResult, now = Math.floor(Date.now() / 1000)) {
  const { ok, secondary, snapshot } = result;
  const prior = activeSecondaryFromFavorites(before.loadout);
  const shown = activeSecondaryFromFavorites(snapshot.loadout);
  const receipt = `GameUI: stock equip group=${snapshot.loadout[4]} slot=1 before=${prior} target=${secondary} after=`;
  if (line === receipt + shown + ` code=${ok ? 8 : 9}`) return false;
  const rental = inventorySecondary(snapshot,deagle);
  // The warehouse can receive an already saved selection after the rental ends.
  check(ok && prior === starter.secondary && secondary === deagle && shown === deagle && rental && rental.expiry <= now &&
    before.loadout[4] === snapshot.loadout[4] && inventorySecondary(before,deagle)?.row.equals(rental.row) &&
    line === receipt + starter.secondary + " code=8");
  return true;
}

function inside(bounds: Bounds, x: number, y: number) {
  return x >= bounds[0] && y >= bounds[1] && x < bounds[2] && y < bounds[3];
}

async function waitRentalExpiry(expiry: number) {
  // The displayed timestamp is rounded down to seconds. PostgreSQL retains subsecond precision.
  const wait = (expiry + 1) * 1000 - Date.now();
  if (wait > 0) {
    check(wait <= 16_000);
    await Bun.sleep(wait + 20);
  }
}

// Check both deliberate clicks against the original 1024x768 dialog bounds.
// The guest also checks the active controls and requires an ItemShop callback.
// An untrusted product ID, an old quote or a click alone cannot spend coins.
export class ShopActions {
  private buy = false;
  private confirm = false;
  private paid = false;
  private closing = false;
  // An acknowledged result can return to an open decoder with no materials.
  private selectedChip?: number | null;
  private confirmedChip?: number;
  private confirmedEquip?: { item: SoloSecondary; snapshot: ShopSnapshot };
  private drawAcknowledgment?: Bounds;
  private lastState?: number;
  private frames = 0;
  constructor(private readonly page: 13 | 14, private readonly box?: BoxLayout) {}
  gesture(state: number, gesture: Buffer, snapshot?: ShopSnapshot, target?: EquipTarget) {
    check(!this.closing && gesture.length === 6 && gesture[0] === this.page);
    const kind = gesture[1]!, x = gesture.readUInt16LE(2), y = gesture.readUInt16LE(4);
    check(++this.frames <= 25 && kind <= 2 && x < 1024 && y < 768 && (kind !== 2 || (!x && !y)));
    this.closing = kind === 2 || this.frames === 25;
    this.confirmedEquip = undefined;
    if (target) {
      check(this.page === 14 && state === 0 && snapshot && inventorySecondary(snapshot,target.item) &&
        isSoloSecondary(activeSecondaryFromFavorites(snapshot.loadout)) &&
        activeSecondaryFromFavorites(snapshot.loadout) !== target.item);
      if (!this.closing && !kind && inside(target.bounds,x,y)) this.confirmedEquip = { item: target.item, snapshot };
    }
    if (this.page === 13) {
      check((state === 0 || state === 1 || state === 2 || state === 3) &&
        (state !== 2 || this.buy) && this.paid === (state === 3));
      this.confirm = state === 2 && !kind && x >= 586 && x < 684 && y >= 451 && y < 483;
      this.buy = state === 2 || (state === 1 && !kind && x >= 578 && x < 676 && y >= 515 && y < 547);
    } else {
      check(state === 0 || (this.box && (state === 4 || state === 5)));
      if (this.box) this.stockGesture(state,kind,x,y,snapshot);
      check(!this.confirmedEquip || this.selectedChip === undefined);
    }
    this.paid = false;
    this.lastState = state;
    return commerceEnvelope(this.closing ? Buffer.of(this.page,2,0,0,0,0) : gesture);
  }
  private stockGesture(state: number, kind: number, x: number, y: number, snapshot?: ShopSnapshot) {
    check(this.box && snapshot &&
      (!this.paid || state === 5) && (state !== 5 || this.paid || this.lastState === 5));
    // An ordinary redraw ended the prior gesture without a native request.
    this.confirmedChip = undefined;
    const chip = inventoryItem(snapshot.bag,rules.decoder)?.slot;
    const slot = snapshot.progress.readUInt16LE(26) ? chip : undefined;
    if (state === 0) {
      this.selectedChip = !this.closing && !kind &&
        inside(this.box.open,x,y) ? slot : undefined;
    } else if (state === 5) {
      check(this.drawAcknowledgment);
      this.selectedChip = !this.closing && !kind && inside(this.drawAcknowledgment,x,y) ? slot ?? null : undefined;
    } else {
      check(this.selectedChip !== undefined && (this.selectedChip ?? undefined) === slot);
      if (this.closing || (!kind && inside(this.box.cancel,x,y))) this.selectedChip = undefined;
      else if (!kind && slot !== undefined && inside(this.box.confirm,x,y)) {
        this.confirmedChip = slot;
      }
    }
  }
  purchase(offers: Buffer, item: number, offer: number) {
    check(this.page === 13 && this.confirm && this.buy && !this.closing && !this.paid);
    shopRequest(decodeShopList(offers), item, offer);
    this.buy = this.confirm = false;
    this.paid = true;
  }
  draw(snapshot: ShopSnapshot, slot: number) {
    check(this.page === 14 && this.box && !this.closing && !this.paid && this.confirmedChip === slot &&
      inventoryItem(snapshot.bag,rules.decoder)?.slot === slot);
    this.confirmedChip = undefined;
    this.selectedChip = undefined;
    this.drawAcknowledgment = undefined;
    this.paid = true;
  }
  boxReceipt(ok: boolean) {
    check(this.box && this.paid && !this.drawAcknowledgment);
    this.drawAcknowledgment = ok ? this.box.resultOk : this.box.failureOk;
  }
  equip(snapshot: ShopSnapshot, item: SoloSecondary) {
    check(this.page === 14 && this.lastState === 0 && !this.closing && !this.paid &&
      this.confirmedEquip?.item === item && this.confirmedEquip.snapshot === snapshot);
    this.confirmedEquip = undefined;
  }
  done() { return this.closing && !this.paid && this.confirmedChip === undefined && this.confirmedEquip === undefined; }
}

async function exchange(child: Child, gui: ReturnType<typeof pixelWindow>, owner: number, peer: ShopPeer,
                        page: 13 | 14, mode: CommerceMode, box?: BoxLayout) {
  const start = ["Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
    "GameUI: activated state=1 visible=1", "Commerce: profile"];
  const end = ["Commerce: closed", "GameUI: native base panel initialized and released",
    "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no"];
  const actions = new ShopActions(page,box);
  const pixels = Buffer.alloc(1024 * 768 * 4);
  const checkedBox = mode === "cancel-box" || mode === "test-box";
  const expiryCheck = mode === "expire-deagle";
  const returnAfterExpiry = mode === "expire-usp";
  const checkedStock = mode === "equip-deagle" || mode === "equip-usp" || mode === "missing-deagle" || expiryCheck || returnAfterExpiry;
  const checkedOrder = mode === "test-order" || mode === "test-deagle";
  const previousPixels = checkedBox || (checkedStock && !expiryCheck) ? Buffer.alloc(pixels.length) : undefined;
  let step = 0, size = 0, pending = "", orders = 0, draws = 0, equips = 0;
  let snapshot: ShopSnapshot | undefined;
  let nextTarget: EquipTarget | undefined;
  let expectedEquipReceipt: EquipmentPaint | undefined;
  const rows: string[] = [];
  async function write(data: Buffer) {
    check(child.exitCode === null && await child.stdin.write(data) === data.length);
    await child.stdin.flush();
  }
  const states: number[] = [];
  for await (const chunk of child.stdout) {
    size += chunk.length;
    check(size <= 108 * 1024 * 1024);
    const lines = (pending + Buffer.from(chunk).toString("latin1")).split("\n");
    pending = lines.pop()!;
    check(pending.length <= 8192);
    for (const raw of lines) {
      const line = raw.endsWith("\r") ? raw.slice(0,-1) : raw;
      if (start.includes(line)) {
        check(start[step++] === line);
        if (step === start.length) {
          snapshot = await peer.shopSnapshot();
          await write(commercePacket(owner,snapshot));
        }
      } else if (line.startsWith("Menu row ")) {
        check(step === start.length && !actions.done() && (!expectedEquipReceipt || expectedEquipReceipt.verified) && rows.length < 768);
        rows.push(line);
      } else if (line.startsWith("Commerce: equip-target ")) {
        check(step === start.length && page === 14 && !actions.done() && !nextTarget && rows.length === 768);
        nextTarget = readEquipTarget(line);
      } else if (line.startsWith("Commerce: page=")) {
        const frame = /^Commerce: page=(13|14) state=([0-5])$/.exec(line);
        check(snapshot && frame && +frame[1]! === page && step === start.length && rows.length === 768);
        expectedEquipReceipt = undefined;
        const state = Number(frame[2]);
        check(page === 13 ? state <= 3 : state === 0 || (box && state >= 4));
        imageRows(rows,"Menu",pixels);
        if (previousPixels) {
          check(!pixels.equals(previousPixels));
          pixels.copy(previousPixels);
        }
        // Only disposable-account preflight captures are persisted.
        if (mode === "cancel" && !states.length) saveRows(rows,"shop");
        if (mode === "test-order" && state) saveRows(rows,
          state === 1 ? "shop-detail" : state === 2 ? "shop-confirm" : "shop-result");
        if (mode === "test-deagle") saveRows(rows,
          state === 0 ? "kit-shop" : state === 1 ? "kit-shop-detail" : state === 2 ? "kit-shop-confirm" : "kit-shop-result");
        if (mode === "close" && page === 14)
          saveRows(rows,snapshot.progress.readBigUInt64LE(18) ? "stock" : "stock-rentals");
        if (mode === "cancel-box" && state === 0)
          saveRows(rows,states.length ? "stock-box-cancel" : "stock");
        if (mode === "test-box" && state === 4)
          saveRows(rows,states.length === 1 ? "stock-box-confirm" : "stock-box-after");
        if (mode === "test-box" && state === 5) saveRows(rows,"stock-box-result");
        if (mode === "missing-deagle") {
          check(!nextTarget && activeSecondaryFromFavorites(snapshot.loadout) === starter.secondary);
          saveRows(rows,"kit-stock-expired");
        }
        if (equips && checkedStock && !returnAfterExpiry) saveRows(rows,expiryCheck ? "kit-stock-expiry-reply" :
          mode === "equip-deagle" ? "kit-stock-deagle" : "kit-stock-usp");
        rows.length = 0;
        const header = Buffer.of(page,state,0,0,0,0);
        header.writeUInt32LE(snapshot.progress.readUInt32LE(18),2);
        const target = nextTarget;
        nextTarget = undefined;
        const frameHeader = checkedStock ? Buffer.concat([header,Buffer.alloc(6)]) : header;
        if (checkedStock) frameHeader[11] = activeSecondaryFromFavorites(snapshot.loadout);
        if (checkedStock && target) {
          const [x,y] = center(target.bounds);
          frameHeader[6] = target.item;
          frameHeader.writeUInt16LE(x,7);
          frameHeader.writeUInt16LE(y,9);
        }
        states.push(state);
        const response = await gui.send(frameHeader,pixels,6);
        await write(actions.gesture(state,response,snapshot,target));
      } else if (line.startsWith("Commerce: buy ")) {
        const order = /^Commerce: buy ([1-9][0-9]?) ([1-9][0-9]{5,9})$/.exec(line);
        check(snapshot && !rows.length && order && step === start.length &&
          (mode === "live" || checkedOrder));
        const item = Number(order[1]), offer = Number(order[2]);
        actions.purchase(snapshot.offers,item,offer);
        if (checkedOrder) check(!orders && item === (mode === "test-deagle" ? deagle : 21) &&
          snapshot.progress.readBigUInt64LE(18) === 100n);
        const result = await peer.buyOffer(item,offer);
        ++orders;
        snapshot = result.snapshot;
        if (checkedOrder) check(result.ok && snapshot.progress.readBigUInt64LE(18) === (mode === "test-deagle" ? 50n : 0n));
        await write(commercePacket(owner,snapshot,result));
      } else if (line.startsWith("Commerce: draw ")) {
        const request = /^Commerce: draw ([1-3][0-9]{4})$/.exec(line);
        check(snapshot && !rows.length && request && step === start.length &&
          (mode === "live" || (mode === "test-box" && !draws)));
        const slot = Number(request[1]);
        actions.draw(snapshot,slot);
        const result = await peer.openBox(slot);
        ++draws;
        snapshot = result.snapshot;
        if (mode === "test-box") check(result.ok);
        const packet = commercePacket(owner,snapshot,result);
        actions.boxReceipt(result.ok);
        await write(packet);
      } else if (line.startsWith("Commerce: equip ")) {
        const request = /^Commerce: equip (4|6)$/.exec(line);
        const item = Number(request?.[1]);
        check(snapshot && !rows.length && !nextTarget && !expectedEquipReceipt && isSoloSecondary(item) && step === start.length);
        actions.equip(snapshot,item);
        if (checkedStock) check(!equips && item === (mode === "equip-usp" || returnAfterExpiry ? starter.secondary : deagle) &&
          mode !== "missing-deagle");
        const before = snapshot;
        const rental = inventorySecondary(before,deagle);
        if (returnAfterExpiry) {
          check(rental && rental.expiry * 1000 > Date.now());
          await waitRentalExpiry(rental.expiry);
        }
        const result = await peer.equipSecondary(item,snapshot);
        check(result.secondary === item);
        ++equips;
        snapshot = result.snapshot;
        if (checkedStock) check(result.ok);
        expectedEquipReceipt = { before, result };
        if (expiryCheck) {
          check(rental && rental.expiry * 1000 > Date.now() && inventorySecondary(snapshot,deagle)?.row.equals(rental.row));
          await waitRentalExpiry(rental.expiry);
        }
        await write(commercePacket(owner,snapshot,result));
      } else if (line.startsWith("GameUI: stock equip ")) {
        check(expectedEquipReceipt && !expectedEquipReceipt.verified && snapshot && step === start.length && !rows.length && !nextTarget);
        const expired = verifyEquipPaint(line,expectedEquipReceipt.before,expectedEquipReceipt.result);
        if (checkedStock) check(expired === expiryCheck);
        if (expired) {
          await waitRentalExpiry(inventorySecondary(snapshot,deagle)!.expiry);
          snapshot = await peer.shopSnapshot();
          check(snapshot.loadout[4] === expectedEquipReceipt.result.snapshot.loadout[4] &&
            activeSecondaryFromFavorites(snapshot.loadout) === starter.secondary && !inventorySecondary(snapshot,deagle));
        }
        if (checkedStock) console.log(line);
        expectedEquipReceipt.verified = true;
      } else if (end.includes(line)) {
        check(actions.done() && !rows.length && !nextTarget && !expectedEquipReceipt && end[step++ - start.length] === line);
        if (line === end[0]) await child.stdin.end();
      } else if (/^(Commerce:|UI: unsupported|Host error|(?:Channel|Room|Member) row )/.test(line)) {
        throw new Error("Unexpected original commerce callback " + line.slice(0,80));
      }
    }
  }
  check(!pending && step === start.length + end.length && !rows.length && actions.done());
  if (checkedOrder) check(orders === 1 && states.join() === "0,1,2,3");
  if (mode === "cancel") check(!orders && states.slice(0,3).join() === "0,1,2" && states.length === 4);
  if (mode === "close") check(!orders && states.join() === "0");
  if (mode === "cancel-box") check(!draws && states.join() === "0,4,0");
  if (mode === "test-box") check(draws === 1 && states.join() === "0,4,5,4,0");
  if (checkedStock) check(equips === Number(mode !== "missing-deagle") && states.every(state => state === 0));
  return { orders, draws, equips };
}

function center([left,top,right,bottom]: Bounds): [number, number] {
  return [Math.floor((left + right) / 2), Math.floor((top + bottom) / 2)];
}

export async function openOriginalShop(owner: number, peer: ShopPeer, view: Page,
                                        mode: CommerceMode = "live") {
  const boxCheck = mode === "cancel-box" || mode === "test-box";
  const stockCheck = mode === "equip-deagle" || mode === "equip-usp" || mode === "missing-deagle" ||
    mode === "expire-deagle" || mode === "expire-usp";
  check((view === "shop" && !boxCheck && !stockCheck) ||
    (view === "stock" && (mode === "live" || mode === "close" || boxCheck || stockCheck)));
  const box = view === "stock" && (boxCheck || mode === "live") ? warehouseBox : undefined;
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));
  const child = Bun.spawn([join(root,".local/host/build/host-check.exe"),"game-" + view], {
    cwd: root, env, windowsHide: true, stdin: "pipe", stdout: "pipe", stderr: "pipe",
  });
  let gui: ReturnType<typeof pixelWindow> | undefined, finished = false;
  const timer = setTimeout(() => gui?.stop(),40_000);
  try {
    let flag = mode === "live" ? "--" + view : mode === "close" ? "--check-" + view : "--check-shop-" + mode;
    if (stockCheck) flag = "--check-stock-" + mode;
    if (box && boxCheck) {
      const action = mode === "cancel-box" ? box.cancel : box.confirm;
      const clicks = [mode, ...center(box.open), ...center(action)];
      if (mode === "test-box") clicks.push(...center(box.resultOk), ...center(box.cancel));
      flag = "--check-stock-box=" + clicks.join(",");
    }
    gui = pixelWindow(root,flag,mode !== "live",env);
    const exit = child.exited.then(code => { if (code) gui?.stop(); return code; });
    const [code, { orders, draws, equips }, errors] = await Promise.all([
      exit,
      exchange(child,gui,owner,peer,view === "shop" ? 13 : 14,mode,box),
      new Response(child.stderr).text(),
    ]);
    check(!code && !errors.trim());
    await gui.finish(true);
    finished = true;
    console.log("Original GameUI",view,"closed with",orders,"purchase replies,",draws,"draw replies and",equips,"equipment replies.");
  } catch (error) {
    if (mode === "live" && child.exitCode === 124) {
      console.log("Original GameUI",view,"timed out. Returning to the room.");
      return;
    }
    throw error;
  } finally {
    clearTimeout(timer);
    if (!finished) gui?.stop();
    if (child.exitCode === null) {
      try { await child.stdin.end(); } catch {}
      await child.exited;
    }
  }
}
