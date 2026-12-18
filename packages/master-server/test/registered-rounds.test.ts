import { expect, test } from "bun:test";
import type { BattleKitMask, BattleSeat } from "../src/registered-room.ts";
import { RegisteredRounds } from "../../tools/registered-battle.ts";

function frame(tick: number, round: number, flags: number, mask: number) {
  const result = Buffer.alloc(28);
  for (const [index, word] of [tick, round, flags, mask].entries()) result.writeUInt32LE(word, 12 + index * 4);
  return result;
}

const grant = (seat: BattleSeat, round: number, tick: number) =>
  `World kit: seat=${seat} round=${round} tick=${tick} weapon=26 clip=7 reserve=70`;
const total = (seat: BattleSeat, issued: number) => `World kit: seat=${seat} equipped=${issued} pickups=${issued}`;

function world(mask: BattleKitMask = 0) {
  const evidence = new RegisteredRounds(mask);
  evidence.worldRecord("Pair: entered slot=1 pending=1");
  evidence.worldRecord("Pair: entered slot=2 pending=0");
  return evidence;
}

test("registered results bind every scored round and the retained seats", () => {
  const evidence = world();
  evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 1, 7)]);
  evidence.observe([2], [frame(2, 1, 2, 6)]);
  for (let round = 2; round <= 13; round++) {
    evidence.observe([2], [frame(round * 2 - 1, round, 0, 6)]);
    evidence.observe([2], [frame(round * 2, round, round <= 3 ? 6 : 2, 6)]);
  }
  evidence.observe([2], [frame(27, 13, 10, 6)]);
  expect(() => evidence.verify({ ended: true, ct: 2, t: 11, remaining: 1 })).not.toThrow();
  expect(() => evidence.verify({ ended: true, ct: 3, t: 10, remaining: 1 })).toThrow("final score");
});

test("registered evidence rejects forged rosters, inconsistent scores and skipped resets", () => {
  const evidence = world();
  evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)]);
  for (const [first, second] of [
    [frame(2, 1, 0, 7), frame(2, 1, 0, 6)],
    [frame(2, 1, 0, 7), frame(3, 1, 0, 7)],
    [frame(2, 1, 6, 7), frame(2, 1, 2, 7)],
    [frame(2, 2, 0, 7), frame(2, 2, 0, 7)],
    [frame(2, 1, 8, 7), frame(2, 1, 9, 7)],
  ])
    expect(() => evidence.observe([1, 2], [first!, second!])).toThrow("Account battle");
  evidence.observe([2], [frame(2, 1, 6, 6)]);
  expect(() => evidence.observe([2], [frame(3, 1, 2, 6)])).toThrow("round score");
  expect(() => evidence.observe([2], [frame(3, 2, 2, 6)])).toThrow("round reset");
  expect(() => evidence.observe([1, 2], [frame(3, 2, 0, 7), frame(3, 2, 0, 7)])).toThrow("world roster");
});

test("native identity records must match both backend seats before world states", () => {
  const evidence = new RegisteredRounds(1);
  expect(() => evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)])).toThrow("native players");
  expect(() => evidence.worldRecord("Pair: entered slot=2 pending=1")).toThrow("original seat");
  expect(() => evidence.worldRecord(grant(1, 1, 1))).toThrow("unexpected world equipment");
  expect(() => world().worldRecord(grant(1, 1, 1))).toThrow("unexpected world equipment");
});

test("a departed equipped original seat keeps its tally while the other continues all thirteen rounds", () => {
  const evidence = world(3);
  evidence.worldRecord(grant(1, 1, 1));
  evidence.worldRecord(grant(2, 1, 1));
  evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)]);
  evidence.observe([1, 2], [frame(2, 1, 2, 7), frame(2, 1, 2, 7)]);
  evidence.observe([1, 2], [frame(3, 2, 0, 7), frame(3, 2, 0, 7)]);
  for (let round = 2; round <= 13; round++) {
    evidence.worldRecord(grant(2, round, round * 2));
    if (round > 2) evidence.observe([2], [frame(round * 2, round, 0, 6)]);
    evidence.observe([2], [frame(round * 2 + 1, round, 2, 6)]);
  }
  const outcome = { ended: true, ct: 0, t: 13, remaining: 1 };
  expect(() => evidence.verify(outcome)).toThrow("final score");
  evidence.observe([2], [frame(40, 13, 10, 6)]);
  expect(() => evidence.verify(outcome)).toThrow("equipment totals");
  evidence.worldRecord(total(1, 1));
  expect(() => evidence.worldRecord(total(2, 12))).toThrow("equipment totals");
  evidence.worldRecord(total(2, 13));
  expect(() => evidence.verify(outcome)).not.toThrow();
});

test("world equipment validation rejects incorrect callbacks, misplaced grants and missing scored-round grants", () => {
  const fresh = () => {
    const evidence = world(2);
    evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)]);
    return evidence;
  };
  for (const invalid of [grant(1, 1, 2), grant(2, 1, 1), grant(2, 1, 2).replace("weapon=26", "weapon=16"),
    grant(2, 1, 2).replace("clip=7", "clip=6"), "World kit: seat=2 equipped=0 pickups=2"]) {
    expect(() => fresh().worldRecord(invalid)).toThrow("world equipment");
  }
  for (const misplaced of [grant(2, 2, 2), grant(2, 1, 3)]) {
    const evidence = fresh();
    evidence.worldRecord(misplaced);
    expect(() => evidence.observe([1, 2], [frame(2, 1, 0, 7), frame(2, 1, 0, 7)])).toThrow("disagrees");
  }
  const mixed = fresh();
  mixed.worldRecord(grant(2, 1, 2));
  expect(() => mixed.worldRecord(grant(2, 1, 2))).toThrow("equipment grant");
  expect(() => mixed.observe([1], [frame(2, 1, 0, 5)])).toThrow("disagrees");
  expect(() => fresh().observe([1, 2], [frame(2, 1, 2, 7), frame(2, 1, 2, 7)])).toThrow("lacks authorized");
});

test("both early exits before the active round issuance can drain without an award", () => {
  const evidence = world(3);
  evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)]);
  evidence.worldRecord("World kit: seat=1 equipped=0 pickups=1");
  evidence.worldRecord(total(2, 0));
  expect(() => evidence.verify({ ended: false, ct: 0, t: 0, remaining: 0 })).not.toThrow();
});

test("a mixed room requires a zero-issuance report from the original starter seat", () => {
  const evidence = world(1);
  evidence.worldRecord(grant(1, 1, 1));
  evidence.observe([1, 2], [frame(1, 1, 0, 7), frame(1, 1, 0, 7)]);
  evidence.worldRecord(total(1, 1));
  expect(() => evidence.worldRecord("World kit: seat=2 equipped=0 pickups=1")).toThrow("equipment totals");
  const outcome = { ended: false, ct: 0, t: 0, remaining: 0 };
  expect(() => evidence.verify(outcome)).toThrow("equipment totals");
  evidence.worldRecord(total(2, 0));
  expect(() => evidence.verify(outcome)).not.toThrow();
});
