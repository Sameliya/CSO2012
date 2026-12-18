import { expect, test } from "bun:test";
import { Favorites2012, itemFailure, Shop2012 } from "../../master-server/src/items2012.ts";
import { progression } from "../../master-server/src/profile2012.ts";
import { commercePacket, readEquipTarget, ShopActions, type BoxLayout, verifyEquipPaint } from "../original-commerce.ts";

// Arbitrary rectangles for the gesture guard. No original UI is rendered here.
const layout: BoxLayout = {
  open: [100,100,120,120],
  confirm: [240,200,260,220], cancel: [280,200,300,220],
  resultOk: [330,200,350,220], failureOk: [370,200,390,220],
};
const chip = 0x4c20;
const offers = new Shop2012().list();
const defaults = Buffer.alloc(108), loadout = Buffer.alloc(31);
defaults.set([0x98,5]);
loadout.set([0x4d,2]);

function snapshot(boxes: number, entries: [slot: number, item: number][]) {
  const bag = Buffer.alloc(3 + 21 * entries.length);
  bag[0] = 0x9a;
  bag.writeUInt16LE(entries.length,1);
  for (const [index,[slot,item]] of entries.entries()) {
    const at = 3 + 21 * index;
    bag.writeInt16LE(slot,at);
    bag[at + 2] = 1;
    bag.writeUInt16LE(item,at + 3);
    bag.writeUInt16LE(1,at + 5);
    bag[at + 7] = Number(item !== 165);
  }
  return { progress: progression(7,1,60n,100,boxes), bag, offers, defaults, loadout };
}

function click(x: number,y: number,kind = 0) {
  const gesture = Buffer.of(14,kind,0,0,0,0);
  gesture.writeUInt16LE(x,2);
  gesture.writeUInt16LE(y,4);
  return gesture;
}
const open = click(110,110), confirm = click(250,210), cancel = click(290,210), close = click(0,0,2);
const stocked = snapshot(1,[[chip,165]]);

test("a warehouse draw binds two gestures to the live chip slot", () => {
  const watch = new ShopActions(14,layout);
  expect(() => watch.draw(stocked,chip)).toThrow();
  expect(() => watch.gesture(4,confirm,stocked)).toThrow();
  for (const other of [click(120,110),click(110,110,1)]) {
    watch.gesture(0,other,stocked);
    expect(() => watch.gesture(4,confirm,stocked)).toThrow();
  }
  watch.gesture(0,open,stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  watch.gesture(4,click(250,210,1),stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  watch.gesture(4,confirm,stocked);
  expect(() => watch.draw(stocked,chip + 1)).toThrow();
  expect(() => watch.draw(stocked,165)).toThrow();
  expect(() => watch.draw(snapshot(1,[[chip + 1,165]]),chip)).toThrow();
  watch.draw(stocked,chip);
  expect(() => watch.draw(stocked,chip)).toThrow();
  expect(() => watch.gesture(0,open,stocked)).toThrow();
  watch.boxReceipt(true);
  watch.gesture(5,close,snapshot(0,[[309,309]]));
  expect(watch.done()).toBe(true);
});

test("the result acknowledgment does not spend, and the next confirmation uses the refreshed slot", () => {
  const watch = new ShopActions(14,layout);
  const updated = snapshot(1,[[309,309],[chip + 1,165]]);
  const earned = snapshot(0,[[309,309]]);
  watch.gesture(0,open,stocked);
  watch.gesture(4,confirm,stocked);
  watch.draw(stocked,chip);
  watch.boxReceipt(true);
  watch.gesture(5,click(340,210),updated);
  expect(() => watch.draw(updated,chip + 1)).toThrow();
  watch.gesture(4,confirm,updated);
  expect(() => watch.draw(updated,chip)).toThrow();
  watch.draw(updated,chip + 1);
  watch.boxReceipt(true);
  watch.gesture(5,click(340,210),earned);
  watch.gesture(4,confirm,earned);
  expect(() => watch.draw(earned,chip + 1)).toThrow();
  watch.gesture(4,cancel,earned);
  watch.gesture(0,close,earned);
  expect(watch.done()).toBe(true);
});

test("a redraw without the native draw callback expires the previous confirmation", () => {
  const watch = new ShopActions(14,layout);
  watch.gesture(0,open,stocked);
  watch.gesture(4,confirm,stocked);
  watch.gesture(4,click(170,210),stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  watch.gesture(4,confirm,stocked);
  watch.gesture(4,cancel,stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  watch.gesture(0,close,stocked);
  expect(watch.done()).toBe(true);
});

test("cancel, close and missing materials cannot authorize a draw", () => {
  const watch = new ShopActions(14,layout);
  watch.gesture(0,open,stocked);
  watch.gesture(4,cancel,stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  expect(() => watch.gesture(4,confirm,stocked)).toThrow();
  watch.gesture(0,open,stocked);
  watch.gesture(4,close,stocked);
  expect(() => watch.draw(stocked,chip)).toThrow();
  expect(watch.done()).toBe(true);

  for (const empty of [snapshot(1,[]),snapshot(0,[[chip,165]])]) {
    const view = new ShopActions(14,layout);
    view.gesture(0,open,empty);
    expect(() => view.gesture(4,confirm,empty)).toThrow();
  }
  const view = new ShopActions(14,layout);
  expect(() => view.gesture(0,open,snapshot(1,[[165,165]]))).toThrow();
  expect(() => view.gesture(0,open,snapshot(1,[[chip,165],[chip + 1,165]]))).toThrow();
  expect(() => new ShopActions(14).gesture(4,confirm,stocked)).toThrow();
  expect(() => new ShopActions(14,layout).gesture(5,close,stocked)).toThrow();
});

test("box packets carry the exact 4e04 receipt and its corresponding inventory item", () => {
  const earned = snapshot(0,[[309,309]]);
  const receipt = Buffer.from("4e040149750000ffff000004","hex");
  const success = commercePacket(7,earned,{ ok: true, itemId: 309, receipt, snapshot: earned });
  expect(success.readUInt16LE()).toBe(success.length - 2);
  expect(success[2]).toBe(6);
  expect(success.subarray(3,-14)).toEqual(commercePacket(7,earned).subarray(3));
  expect(success.subarray(-14,-2)).toEqual(receipt);
  expect(success.readUInt16LE(success.length - 2)).toBe(309);
  expect(() => commercePacket(7,earned,{ ok: true, itemId: 304, receipt, snapshot: earned })).toThrow();
  expect(() => commercePacket(7,stocked,{ ok: true, itemId: 309, receipt, snapshot: stocked })).toThrow();
  expect(() => commercePacket(7,earned,{ ok: true, itemId: 309, receipt, snapshot: stocked })).toThrow();
  const failure = itemFailure(0x4e,"materials_missing");
  const denied = commercePacket(7,stocked,{ ok: false, receipt: failure, snapshot: stocked });
  expect(denied[2]).toBe(7);
  expect(denied.subarray(-failure.length)).toEqual(failure);
  expect(() => commercePacket(7,stocked,{ ok: false, receipt, snapshot: stocked })).toThrow();
  expect(() => commercePacket(7,stocked,{ ok: false, itemId: 309, receipt: failure, snapshot: stocked })).toThrow();
});

test("only one matching native equipment request may use a single warehouse click", () => {
  const unequipped = snapshot(0,[[4,4]]);
  unequipped.bag.writeUInt32LE(0x70123456,16);
  unequipped.loadout = new Favorites2012().initialize({ character:49, active:1, groups: [[36,6,161,31],[36,6,161,31],[36,6,161,31]] });
  const equipped = { ...unequipped, loadout: Buffer.from(unequipped.loadout) };
  equipped.loadout.writeUInt16LE(4,17);
  const target = readEquipTarget("Commerce: equip-target 4 686 221 745 244");
  for (const line of ["Commerce: equip-target 15 686 221 745 244", "Commerce: equip-target 4 745 221 745 244",
    "Commerce: equip-target 4 686 221 1025 244", "Commerce: equip-target 4 -1 221 745 244"])
    expect(() => readEquipTarget(line)).toThrow();
  const actions = new ShopActions(14,layout), hit = click(715,232);
  expect(() => actions.equip(unequipped,4)).toThrow();
  actions.gesture(0,click(745,232),unequipped,target);
  expect(() => actions.equip(unequipped,4)).toThrow();
  actions.gesture(0,click(715,232,1),unequipped,target);
  expect(() => actions.equip(unequipped,4)).toThrow();
  expect(() => actions.gesture(0,hit,{ ...unequipped, bag: snapshot(0,[[4,4]]).bag },target)).toThrow();
  expect(() => actions.gesture(0,hit,equipped,target)).toThrow();
  actions.gesture(0,hit,unequipped,target);
  actions.gesture(0,hit,unequipped);
  expect(() => actions.equip(unequipped,4)).toThrow();
  actions.gesture(0,hit,unequipped,target);
  expect(() => actions.equip(unequipped,6)).toThrow();
  expect(() => actions.equip({ ...unequipped },4)).toThrow();
  actions.equip(unequipped,4);
  expect(() => actions.equip(unequipped,4)).toThrow();
  actions.gesture(0,close,equipped);
  expect(actions.done()).toBe(true);

  const saved = commercePacket(7,equipped,{ ok:true, secondary:4, snapshot:equipped });
  const denied = commercePacket(7,unequipped,{ ok:false, secondary:4, snapshot:unequipped });
  expect(saved[2]).toBe(8);
  expect(denied[2]).toBe(9);
  expect(saved.subarray(3)).toEqual(commercePacket(7,equipped).subarray(3));
  expect(denied.subarray(3)).toEqual(commercePacket(7,unequipped).subarray(3));
  expect(() => commercePacket(7,equipped,{ ok:true, secondary:6, snapshot:equipped })).toThrow();

  const expired = "GameUI: stock equip group=1 slot=1 before=6 target=4 after=6 code=8";
  const result = { ok:true, secondary:4 as const, snapshot:equipped };
  expect(() => verifyEquipPaint(expired,unequipped,result,0x70123455)).toThrow();
  expect(verifyEquipPaint(expired,unequipped,result,0x70123456)).toBe(true);
  expect(verifyEquipPaint(expired.replace("after=6","after=4"),unequipped,result,0x70123455)).toBe(false);
  for (const [from,to] of [["group=1","group=0"],["target=4","target=6"],["code=8","code=9"],["before=6","before=4"]] as const)
    expect(() => verifyEquipPaint(expired.replace(from,to),unequipped,result,0x70123456)).toThrow();
  const changed = { ...unequipped, bag: Buffer.from(unequipped.bag) };
  changed.bag.writeUInt32LE(0x70123455,16);
  expect(() => verifyEquipPaint(expired,changed,result,0x70123456)).toThrow();
  changed.bag.writeUInt32LE(0x70123456,16);
  changed.bag.writeUInt16LE(2,8);
  expect(() => verifyEquipPaint(expired,changed,result,0x70123456)).toThrow();
});
