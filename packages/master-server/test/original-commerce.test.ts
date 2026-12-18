import { expect, test } from "bun:test";
import { commercePacket, ShopActions } from "../../tools/original-commerce.ts";
import { decodeShopList } from "../../tools/shop-offers.ts";
import { Shop2012 } from "../src/items2012.ts";
import { progression } from "../src/profile2012.ts";

const offers = new Shop2012().list(), row = decodeShopList(offers)[1]!;
function at(x: number,y: number,kind = 0,page = 13) {
  const gesture = Buffer.of(page,kind,0,0,0,0);
  gesture.writeUInt16LE(x,2);
  gesture.writeUInt16LE(y,4);
  return gesture;
}
const buy = at(627,531), ok = at(635,466), cancel = at(735,466), leave = at(0,0,2);
test("a commerce order needs two genuine single clicks and a current quote", () => {
  const state = new ShopActions(13);
  const order = () => state.purchase(offers,row.item,row.offer);
  expect(order).toThrow();
  expect(() => state.gesture(2,ok)).toThrow();
  for (const click of [at(577,531), at(676,531), at(627,514), at(627,547), at(627,531,1)]) {
    state.gesture(1,click);
    expect(() => state.gesture(2,ok)).toThrow();
  }
  state.gesture(1,buy);
  expect(order).toThrow();
  state.gesture(2,cancel);
  expect(order).toThrow();
  state.gesture(1,buy);
  for (const click of [at(585,466), at(684,466), at(635,450), at(635,483), at(635,466,1)]) {
    state.gesture(2,click);
    expect(order).toThrow();
  }
  state.gesture(2,ok);
  expect(() => state.purchase(offers,row.item,row.offer+1)).toThrow();
  expect(() => state.purchase(offers,21,row.offer)).toThrow();
  order();
  expect(order).toThrow();
  expect(() => state.gesture(0,buy)).toThrow();
  state.gesture(3,leave);
  expect(state.done()).toBe(true);
  expect(order).toThrow();
  expect(() => state.gesture(0,buy)).toThrow();
});

test("view-only stock rejects order states and gestures are bounded", () => {
  const state = new ShopActions(14);
  for (const gesture of [buy,at(1024,1,0,14),at(0,768,1,14),at(1,0,2,14),at(1,2,3,14)])
    expect(() => state.gesture(0,gesture)).toThrow();
  for (const step of [1,2,3]) expect(() => state.gesture(step,at(1,2,0,14))).toThrow();
  expect(() => state.purchase(offers,row.item,row.offer)).toThrow();
  const bounded = new ShopActions(13);
  for (let i=0;i<24;i++) bounded.gesture(0,at(250,222));
  expect(bounded.gesture(0,buy).subarray(2)).toEqual(leave);
  expect(bounded.done()).toBe(true);
});

test("only a matching profile and a verified result may cross the private pipe", () => {
  const snapshot = { progress: progression(11,1,0n,100,1), offers, bag: Buffer.of(0x9a,0,0),
    defaults: Buffer.alloc(108), loadout: Buffer.alloc(31) };
  snapshot.defaults.set([0x98,5]);
  snapshot.loadout.set([0x4d,2]);
  const start = commercePacket(11,snapshot);
  expect(start.readUInt16LE()).toBe(start.length-2);
  expect(start[2]).toBe(0);
  expect(commercePacket(11,snapshot,{ok:true,snapshot})[2]).toBe(1);
  expect(commercePacket(11,snapshot,{ok:false,snapshot,hint:"BUY_FAIL_NO_POINT"})[2]).toBe(2);
  expect(() => commercePacket(11,snapshot,{ok:false,snapshot,hint:"unknown"})).toThrow();
  expect(() => commercePacket(12,snapshot)).toThrow();
  expect(() => commercePacket(11,{...snapshot,bag:Buffer.of(0x9a,1,0)})).toThrow();
  expect(() => commercePacket(11,{...snapshot,offers:offers.subarray(0,-1)})).toThrow();
});
