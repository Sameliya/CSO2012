import { expect, test } from "bun:test";
import { pairCheckpoint, pairReport } from "../../tools/pair-report.ts";

const owner = 154, guest = 71;
const prefix = [
  "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
  "Game DLL: verified 2012 x86 image",
  "Game DLL: native initialization verified",
  "World: native worldspawn returned",
  "World: ServerActivate extent=137 maxClients=12",
  "World: native ServerActivate returned and navigation released",
  "Pair: identities",
  "Pair: entered slot=1 id=154 pending=1",
  "Pair: entered slot=2 id=71 pending=0",
  "Pair: step=0 slot=1 state=3 team=0 class=0",
  "Pair: step=0 slot=2 state=3 team=0 class=0",
  "Pair: step=1 slot=1 state=4 team=2 class=0",
  "Pair: step=1 slot=2 state=4 team=2 class=0",
  "Pair: step=2 slot=1 state=0 team=2 class=49",
  "Pair: step=2 slot=2 state=0 team=2 class=49",
  "Spawn: slot=1 bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100",
  "Spawn: slot=2 bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100",
  "Spawn: slot=3 bot=1 team=1 zombie=1 knife=1 usp=0 hp=1000 armor=100",
  "Pair: slot=1 steps=1200 horizontal=150.250",
  "Pair: slot=2 steps=1200 horizontal=375.000",
  "Pair: shots slot1=1 slot2=1",
  "Pair: first mother=3 selected=2901 CT=1 T=0 score=3900 reset=4400 restart=5000 summaries=0",
  "Pair: departure requested",
];

// Alternate the winners to exercise the two score counters independently.
const rounds = Array.from({ length: 12 }, (_, i) => {
  const n = i + 2, pick = 7000 + 4000 * i;
  return "Pair: round=" + n + " mother=" + (n % 2 ? 2 : 3) + " selected=" + pick +
    " CT=" + Math.ceil(n / 2) + " T=" + Math.floor(n / 2) + " score=" + (pick + 900) +
    (n === 13 ? " reset=0 restart=0 end=1" : " reset=" + (pick + 1400) + " restart=" + (pick + 2000) + " end=0");
});
const all = [
  ...prefix,
  "Pair: owner removed",
  "Pair: stayed slot=2 id=71 steps=5600 extra=612.500",
  ...rounds,
  "Pair: after exit remaining=47400 ai=11850 contacts=4400 bodyHits=20 points=13",
  "Pair: finished id=71 rounds=13 restarts=12 CT=7 T=6 end=1",
  "Pair: native disconnect complete",
  "World: ServerDeactivate returned",
  "World: released=200 BSP=124",
  "Game DLL: verified 124 entities and nine point spawns",
  "World limits: rounds=13 kills=0 time=30 roundTime=2",
  "GameRoom: mode=24 map=115 capacity=12 humans=2 bot_request=1 difficulty=7 spawned=1 joinable=0",
  "Host: clean exit",
  "Sandbox: exit=0x00000000, timeout=no",
];
const checkpoint = prefix.join("\n");
const report = all.join("\n");
const check = (log: string) => pairCheckpoint(log, owner, guest);
const result = (log: string) => pairReport(log, owner, guest);

test("two distinct pair identities stay in native slot order across the first restart", () => {
  for (const ending of ["\n", "\r\n"]) {
    expect(check(prefix.join(ending) + ending)).toBeUndefined();
    expect(result(all.join(ending) + ending)).toEqual({ ct: 7, t: 6 });
  }
  const diagnostic = "Player: game position 300.00 100.00 240.00\nWorld log: level=2\n";
  expect(result(report.replace("Pair: entered", diagnostic + "Pair: entered"))).toEqual({ ct: 7, t: 6 });
  for (const id of [-1, 0, NaN, 0x80000000, 1.5, Infinity]) {
    expect(() => pairCheckpoint(checkpoint, id, guest)).toThrow();
    expect(() => pairReport(report, owner, id)).toThrow();
  }
  expect(() => pairCheckpoint(checkpoint, guest, owner)).toThrow();
  expect(() => pairReport(report.replaceAll("id=154", "id=71"), guest, guest)).toThrow();
  expect(() => result(checkpoint)).toThrow();
  expect(() => check(report)).toThrow();
  expect(() => check(checkpoint + "\nPair: owner removed")).toThrow();
  expect(() => check(checkpoint.replace("Pair: identities", "World: unsupported callback\nPair: identities"))).toThrow();
  expect(() => check(checkpoint.replace("Pair: identities", "x".repeat(4097) + "\nPair: identities"))).toThrow();
  expect(() => check(checkpoint.replace("Pair: identities", "World log: level=2\n".repeat(15000) + "Pair: identities"))).toThrow();
});

test("every milestone is mandatory, unique and ordered, including the blocking departure", () => {
  for (const [index, row] of all.entries()) {
    const changed = [...all];
    changed.splice(index, 1);
    expect(() => result(changed.join("\n"))).toThrow();
    if (index < prefix.length) expect(() => check(changed.slice(0, prefix.length - 1).join("\n"))).toThrow();
    changed.splice(index, 0, row, row);
    expect(() => result(changed.join("\n"))).toThrow();
    if (index < prefix.length) expect(() => check(changed.slice(0, prefix.length + 1).join("\n"))).toThrow();
    if (index + 1 < all.length) {
      changed.splice(index, 3, all[index + 1]!, row);
      expect(() => result(changed.join("\n"))).toThrow();
    }
  }
});

test("missing movement, wrong weapons or an inconsistent first score cannot authorize an exit", () => {
  for (const [from, to] of [
    ["Pair: identities", "Pair: identities 154 71"], ["slot=2 id=71", "slot=1 id=71"],
    ["pending=1", "pending=0"], ["class=49", "class=48"], ["slot=3 bot=1", "slot=3 bot=0"],
    ["knife=1 usp=1", "knife=1 usp=0"], ["steps=1200", "steps=1199"], ["150.250", "0.999"],
    ["375.000", "Infinity"], ["slot2=1", "slot2=0"], ["mother=3", "mother=2"],
    ["CT=1 T=0", "CT=0 T=0"], ["selected=2901", "selected=1200"], ["score=3900", "score=2901"],
    ["reset=4400", "reset=3900"], ["restart=5000", "restart=4400"], ["summaries=0", "summaries=1"],
    ["Pair: departure requested", "Pair: departure requested id=154"],
  ] as const) {
    expect(() => check(checkpoint.replace(from, to))).toThrow();
    expect(() => result(report.replace(from, to))).toThrow();
  }
});

test("the remaining player and BOT continue through exactly 12 restarts and the native shutdown", () => {
  for (const [from, to] of [
    ["stayed slot=2", "stayed slot=1"], ["id=71 steps=", "id=154 steps="], ["steps=5600", "steps=5599"],
    ["extra=612.500", "extra=1.000"], ["round=2 ", "round=3 "], ["round=2 mother=3", "round=2 mother=1"],
    ["selected=7000", "selected=5600"], ["selected=11000", "selected=9000"], ["score=7900", "score=7000"],
    ["CT=1 T=1", "CT=0 T=2"], ["CT=2 T=1", "CT=3 T=0"], ["CT=2 T=1", "CT=2 T=2"],
    ["reset=8400", "reset=0"], ["restart=9000", "restart=8400"], ["end=0", "end=1"],
    ["reset=0 restart=0", "reset=52500 restart=53000"], ["end=1", "end=0"],
    ["remaining=47400", "remaining=46900"], ["ai=11850", "ai=0"], ["contacts=4400", "contacts=4294967296"],
    ["finished id=71", "finished id=154"], ["restarts=12", "restarts=13"], ["CT=7 T=6 end=1", "CT=6 T=7 end=1"],
    ["BSP=124", "BSP=10"], ["roundTime=2", "roundTime=3"], ["joinable=0", "joinable=1"],
    ["timeout=no", "timeout=yes"], ["0x00000000", "0x00000001"], ["Host: clean exit", "Host error: abort"],
  ] as const) expect(() => result(report.replace(from, to))).toThrow();
  expect(() => result(report + "\nextra")).toThrow();
  expect(() => result(report.replace("Pair: owner removed", "Pair: input failure\nPair: owner removed"))).toThrow();
});
