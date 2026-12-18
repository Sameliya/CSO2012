import { expect, test } from "bun:test";
import { encodeAccountPlayerInput, type AccountPlayerStep } from "../battle-player-check.ts";
import { verifyStoreActions } from "../registered-battle-check.ts";

function invite(address: number, prefix = "CSA1-") {
  const encoded = Buffer.alloc(71);
  encoded.writeUInt32BE(address);
  return prefix + encoded.toString("base64url");
}

const local = invite(0x7f000001);
const login: AccountPlayerStep[] = [{
  action: 1, status: 0, input: { username: "game_00000000", password: "fixture0000" },
}];

test("store input appends a bounded action plan after the unchanged login input", () => {
  const legacy = encodeAccountPlayerInput("both", local, login);
  const ready = encodeAccountPlayerInput("both", local, login, []);
  const store = encodeAccountPlayerInput("both", local, login, [1, 2, 3, 5, 6, 7]);
  expect(legacy.length).toBe(154);
  expect([...legacy.subarray(100, 104)]).toEqual([10, 1, 0, 1]);
  expect(ready.subarray(0, legacy.length)).toEqual(legacy);
  expect([...ready.subarray(legacy.length)]).toEqual([0]);
  expect(store.subarray(0, legacy.length)).toEqual(legacy);
  expect([...store.subarray(legacy.length)]).toEqual([6, 1, 2, 3, 5, 6, 7]);
});

test("store input rejects non-account or non-loopback invitations and invalid action plans", () => {
  expect(() => encodeAccountPlayerInput("probe", invite(0x0a000001), login, [])).toThrow("requires loopback");
  expect(() => encodeAccountPlayerInput("probe", invite(0x7f000001, "CSO1-"), login, [])).toThrow("account invitation");
  expect(() => encodeAccountPlayerInput("probe", local, login, [1, 2, 3, 4, 5, 6, 7])).toThrow("action plan");
  expect(() => encodeAccountPlayerInput("probe", local, login, [7, 8])).toThrow("action plan");
  expect(() => encodeAccountPlayerInput("probe", local, [{ action: 0, status: 0 }], [8])).toThrow("successful login");
});

test("store evidence requires every expected balance, seat and action in order", () => {
  const lines = [
    "Store action: seat=1 op=1 coins=100 xp=60 boxes=1 chips=1",
    "Store action: seat=1 op=2 coins=50 xp=60 boxes=1 chips=1",
  ];
  const expected = [[1, "100/60/1/1"], [2, "50/60/1/1"]] as const;
  expect(verifyStoreActions(lines, 1, expected)).toEqual(lines);
  expect(() => verifyStoreActions(lines, 2, expected)).toThrow("Unexpected Store action:");
  expect(() => verifyStoreActions(lines.toReversed(), 1, expected)).toThrow("Unexpected Store action:");
  expect(() => verifyStoreActions(lines.slice(0, 1), 1, expected)).toThrow("Unexpected Store action:");
  expect(() => verifyStoreActions([...lines, lines[0]!], 1, expected)).toThrow("Unexpected Store action:");
});
