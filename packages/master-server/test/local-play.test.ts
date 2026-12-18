import { expect, test } from "bun:test";
import { localInput, loginPixels } from "../../tools/game-signin.ts";
import { ownerBalancePacket, type OwnerBalance } from "../../tools/original-window.ts";

test("local sign-in accepts only fixed-size frames for freshly entered local account data", () => {
  const make = (name: string, secret: string) => {
    const frame = Buffer.alloc(51);
    frame.set([1,name.length,secret.length]);
    frame.write(name,3,"latin1");
    frame.write(secret,19,"latin1");
    return frame;
  };
  for (const username of ["a_09", "A".repeat(16)]) {
    for (const password of ["a#^!2345", "~".repeat(32)]) {
      expect(localInput(make(username,password))).toEqual({ username, password });
    }
  }
  const good = make("A_01","!test123");
  for (const bad of [
    good.subarray(0,50), Buffer.concat([good,Buffer.of(0)]), make("abc","!test123"),
    make("G00d","1234567"), make("Bad\n","12345678"), make("D000","tab\t12345"),
    make("D000","tailing\n"), make("D000","X\x80123456"), make("D000","hi there"),
  ]) expect(() => localInput(bad)).toThrow();
  for (const [offset, byte] of [[0,0],[0,2],[1,0],[1,17],[2,33],[3,0],[7,65],[18,1],[19,0],[27,45],[50,1]] as const) {
    const bad = Buffer.from(good);
    bad[offset] = byte;
    expect(() => localInput(bad)).toThrow();
  }
  expect(() => loginPixels("Host: clean exit")).toThrow();
});

test("room title protocol binds exact 64-bit XP and a complete numeric receipt to the owner", () => {
  const data: OwnerBalance = { character: 2147483647, points: 123, experience: 0x7fffffffffffffffn,
    boxes: 4, chips: 3, last: "paid", ct: 10, t: 3 };
  const bytes = ownerBalancePacket(data);
  expect(bytes.length).toBe(29);
  expect(bytes[0]).toBe(0x54);
  expect(bytes.readInt32LE(1)).toBe(data.character);
  expect(bytes.readInt32LE(5)).toBe(data.points);
  expect(bytes.readBigInt64LE(9)).toBe(data.experience);
  expect(bytes.readInt32LE(17)).toBe(data.boxes);
  expect(bytes.readInt32LE(21)).toBe(data.chips);
  expect(bytes.subarray(25)).toEqual(Buffer.of(2,10,3,0));
  for (const last of ["login","left"] as const)
    expect(ownerBalancePacket({ ...data, last, ct: 0, t: 0 }).subarray(25))
      .toEqual(Buffer.of(+(last === "left"),0,0,0));
  for (const patch of [
    { character: 0 }, { points: -1 }, { points: 2 ** 31 }, { experience: 2n ** 63n }, { experience: -1n },
    { last: "login" }, { last: "left" }, { last: "created" }, { last: "paid", ct: 0, t: 0 },
    { ct: 0.5, t: 12.5 }, { ct: -1, t: 14 }, { boxes: NaN }, { chips: -2 },
  ]) expect(() => ownerBalancePacket({ ...data, ...patch } as OwnerBalance)).toThrow();
});
