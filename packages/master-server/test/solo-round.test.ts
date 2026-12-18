import { expect, test } from "bun:test";
import type { HostLoad } from "../src/rooms.ts";
import { soloArgument, soloHost, soloResult } from "../src/solo-round.ts";

const kit = { characterId: 2, character: 49, weapons: [36, 6, 161, 31] };
const room: HostLoad = {
  type: "load", sequence: 1, matchId: "local", instanceId: "solo-2012",
  modeId: 24, mapId: 115, mapName: "bzm_bigtree", capacity: 12, members: [2], botCount: 9, difficulty: 7,
  limits: { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 }, loadouts: [kit],
};

test("only the lobby owner and the reviewed local round can occupy slot 1", () => {
  const suffix = "2-game-room-24-115-12-1-9-7-13-0-30-2";
  expect(soloArgument(room, 2, true)).toBe("game-seat-check-" + suffix);
  expect(soloArgument(room, 2, false)).toBe("game-seat-live-" + suffix);
  for (const id of [0, -1, 2.5, 1, 3101, NaN, 0x80000000])
    expect(() => soloArgument(room, id, true)).toThrow();
  for (const override of [{ members: [2, 1] }, { members: [1] }, { capacity: 14 }, { capacity: 11 },
      { limits: { ...room.limits, roundTime: 3 } }, { difficulty: 6 }, { loadouts: [] },
      { loadouts: [{ ...kit, characterId: 1 }] }, { loadouts: [{ ...kit, weapons: [36, 6, 31, 161] }] }])
    expect(() => soloArgument({ ...room, ...override } as HostLoad, 2, false)).toThrow();
});

const points = Array.from({length: 13}, (_, i) => {
  const pick = 2901 + i * 6000, score = 4956 + i * 6000;
  return "View: point round=" + (i+1) + " CT=0 T=" + (i+1) + " selected=" + pick +
    " scored=" + score + " reset=" + (i === 12 ? 0 : score + 501) + " restarted=" + (i === 12 ? 0 : score + 1101);
});
const match = "View: match rounds=13 CT=0 T=13 restarts=12 ended=77458";
const clean = [
  "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
  "Seat: character=2 slot=1 column=2 class=49 bots=9",
  "View: frames=200 seconds=0.689 packets=203 maxBots=9 unsupported=0 steps=398 moved=254.86 jump=44.99 turn=1 shots=1 buttons=200b",
  "View: ammo stages=3 weapon=16 clip=12 reserve=23",
  "View: combat mother=10 selected=2901 damage=59 hp=1900/1135 spread=9 first=2980 local=4956 damageMessages=0",
  "View: round CT=0 T=1 scored=4956 reset=5457 restarted=6057",
  "View: damage, infection, score and restart verified",
  ...points, match,
  "View: stopped",
  "UI: original in-game view shut down",
  "Player: native disconnect complete",
  "World: ServerDeactivate returned",
  "GameRoom: mode=24 map=115 capacity=12 humans=1 bot_request=9 difficulty=7 spawned=9 joinable=0",
  "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no",
];
const report = clean.join("\r\n");

const strictProof = "View: damage, infection, score and restart verified";
const scoreProof = "View: score and restart verified";
function withBots(bots: number) {
  return report.replace("bots=9", "bots=" + bots).replace("maxBots=9", "maxBots=" + bots)
    .replace("bot_request=9", "bot_request=" + bots).replace("spawned=9", "spawned=" + bots)
    .replace("mother=10", "mother=" + (bots + 1)).replace("spread=9", "spread=" + bots)
    .replace(strictProof, bots === 9 ? strictProof : scoreProof);
}

test("a room creator keeps column one while both owner paths use game slot one", () => {
  const created = { ...room, members: [1], loadouts: [{ ...kit, characterId: 1 }] };
  const creator = report.replace("character=2 slot=1 column=2", "character=1 slot=1 column=1");
  const sameCharacter = report.replace("column=2", "column=1");
  for (const check of [true, false]) {
    const prefix = check ? "game-seat-check-" : "game-seat-live-";
    expect(soloArgument(created, 1, check, 1)).toBe(prefix + "owner-1-game-room-24-115-12-1-9-7-13-0-30-2");
    expect(soloArgument(room, 2, check, 1)).toBe(prefix + "owner-2-game-room-24-115-12-1-9-7-13-0-30-2");
    expect(soloArgument(room, 2, check, 2)).toBe(soloArgument(room, 2, check));
    const result = soloResult(report, 2, check);
    expect(soloResult(creator, 1, check, 9, 1)).toEqual({ ...result, character: 1 });
    expect(soloResult(sameCharacter, 2, check, 9, 1)).toEqual(result);
    expect(() => soloResult(sameCharacter, 2, check)).toThrow();
    expect(() => soloResult(report, 2, check, 9, 1)).toThrow();
    expect(() => soloResult(creator.replace("slot=1", "slot=2"), 1, check, 9, 1)).toThrow();
  }
});

test("invalid lobby columns fail even when a report repeats the same value", () => {
  for (const value of [0, -1, 1.5, 3, NaN, "1", "2", null]) {
    const column = value as 1 | 2;
    expect(() => soloArgument(room, 2, true, column)).toThrow();
    expect(() => soloResult(report.replace("column=2", "column=" + value), 2, true, 9, column)).toThrow();
    expect(() => soloHost(() => 2, true, () => {}, column)).toThrow();
  }
});

test("a single owner can fill up to all eleven other seats at difficulty seven", () => {
  for (let bots = 1; bots <= 11; ++bots) {
    const args = { ...room, botCount: bots };
    const suffix = `2-game-room-24-115-12-1-${bots}-7-13-0-30-2`;
    expect(soloArgument(args, 2, true)).toBe("game-seat-check-" + suffix);
    expect(soloArgument(args, 2, false)).toBe("game-seat-live-" + suffix);
    expect(soloResult(withBots(bots), 2, true, bots)).toEqual({
      character: 2, completed: true, restarted: true, rounds: 13, restarts: 12,
      firstRound: { spread: bots, damage: 59 }, ct: 0, t: 13,
    });
  }
  for (const botCount of [-1, 0, 1.5, 12, 32, NaN, Infinity, "9" as unknown as number]) {
    expect(() => soloArgument({ ...room, botCount }, 2, true)).toThrow();
    expect(() => soloResult(withBots(botCount), 2, true, botCount)).toThrow();
  }
  for (const character of [0, -1, 1.5, 0x80000000, NaN])
    expect(() => soloResult(report.replace("character=2", "character=" + character), character, false)).toThrow();
});

test("seat, visible roster, mother, spread and spawn count must agree with the requested BOT count", () => {
  const eleven = withBots(11);
  expect(() => soloResult(eleven, 2, true)).toThrow();
  expect(() => soloResult(report, 2, false, 11)).toThrow();
  for (const [from, to] of [
    ["bots=11", "bots=9"], ["maxBots=11", "maxBots=1"], ["bot_request=11", "bot_request=10"],
    ["spawned=11", "spawned=9"], ["difficulty=7", "difficulty=6"], ["mother=12", "mother=13"],
    ["spread=11", "spread=12"], ["maxBots=11", "maxBots=9 maxBots=11"], ["CT=0 T=1 ", "CT=1 T=1 "],
  ] as const) {
    const changed = eleven.replace(from, to);
    expect(() => soloResult(changed, 2, true, 11)).toThrow();
    expect(() => soloResult(changed, 2, false, 11)).toThrow();
  }
  for (const proof of ["", strictProof, scoreProof + "\n" + strictProof, scoreProof + "\n" + scoreProof])
    expect(() => soloResult(eleven.replace(scoreProof, proof), 2, true, 11)).toThrow();
  expect(() => soloResult(report.replace(strictProof, scoreProof), 2, true)).toThrow();
});

test("one human can survive every timeout with no damage or infection", () => {
  const scores = points.map((_, i) => {
    const selected = 2901 + i * 13900, scored = selected + 10000;
    return `View: point round=${i + 1} CT=${i + 1} T=0 selected=${selected} scored=${scored}` +
      ` reset=${i === 12 ? 0 : scored + 500} restarted=${i === 12 ? 0 : scored + 1100}`;
  });
  const timeouts = withBots(1)
    .replace(/damage=59 .* damageMessages=0/, "damage=0 hp=0/0 spread=0 first=0 local=0 damageMessages=0")
    .replace(/View: round .*/, "View: round CT=1 T=0 scored=12901 reset=13401 restarted=14001")
    .replace(points.join("\r\n"), scores.join("\r\n"))
    .replace(match, "View: match rounds=13 CT=13 T=0 restarts=12 ended=180203");
  expect(soloResult(timeouts, 2, true, 1)).toEqual({
    character: 2, completed: true, restarted: true, rounds: 13, restarts: 12,
    firstRound: { spread: 0, damage: 0 }, ct: 13, t: 0,
  });
  for (const [from, to] of [
    ["mother=2", "mother=0"], ["mother=2", "mother=3"], ["first=0", "first=2980"],
    ["spread=0", "spread=1"], ["restarted=14001", "restarted=0"], ["ended=180203", "ended=0"],
  ] as const) expect(() => soloResult(timeouts.replace(from, to), 2, true, 1)).toThrow();
  expect(() => soloResult(report.replace("damage=59 hp=1900/1135", "damage=0 hp=0/0"), 2, true)).toThrow();
  expect(() => soloResult(report.replace("spread=9 first=2980 local=4956", "spread=0 first=0 local=0"), 2, true)).toThrow();
});

test("require the same seat and a complete, consistent match and shutdown", () => {
  expect(soloResult(report, 2, true)).toEqual({
    character: 2, completed: true, restarted: true, rounds: 13, restarts: 12,
    firstRound: { spread: 9, damage: 59 }, ct: 0, t: 13,
  });
  expect(() => soloResult(report, 1, true)).toThrow();
  for (const row of clean) {
    expect(() => soloResult(report.replace(row, ""), 2, true)).toThrow();
    expect(() => soloResult(report.replace(row, row + "\n" + row), 2, true)).toThrow();
  }
  for (const [from,to] of [["CT=0","CT=1"],["spread=9","spread=10"],["reserve=23","reserve=24"],
                           ["reset=5457","reset=100"],["restarted=6057","restarted=0"],
                           ["first=2980","first=2000"],["hp=1900/1135","hp=1900/2000"]] as const)
    expect(() => soloResult(report.replace(from, to), 2, true)).toThrow();
});

test("closing a live window can release the room without a result", () => {
  const early = clean.filter(s => !s.startsWith("View: damage,") && !s.startsWith("View: point ")).join("\n")
    .replace(match, "View: match rounds=0 CT=0 T=0 restarts=0 ended=0")
    .replace(/View: round .*/, "View: round CT=-1 T=-1 scored=0 reset=0 restarted=0");
  expect(soloResult(early, 2, false)).toEqual({
    character: 2, completed: false, restarted: false, rounds: 0, restarts: 0,
    firstRound: { spread: 9, damage: 59 }, ct: 0, t: 0,
  });
  expect(() => soloResult(early, 2, true)).toThrow();
  expect(() => soloResult(early.replace("T=-1", "T=1"), 2, false)).toThrow();
  const beforeSelection = early.replace("bots=9", "bots=1").replace("maxBots=9", "maxBots=1")
    .replace("bot_request=9", "bot_request=1").replace("spawned=9", "spawned=1")
    .replace(/View: combat .*/, "View: combat mother=0 selected=0 damage=0 hp=0/0 spread=0 first=0 local=0 damageMessages=0");
  expect(soloResult(beforeSelection, 2, false, 1)).toEqual({
    character: 2, completed: false, restarted: false, rounds: 0, restarts: 0,
    firstRound: { spread: 0, damage: 0 }, ct: 0, t: 0,
  });
  expect(() => soloResult(beforeSelection, 2, true, 1)).toThrow();
  expect(() => soloResult(beforeSelection, 2, false)).toThrow();
});

test("a partial match never completes, even on the last scoreboard", () => {
  const part = clean.filter(s => !points.slice(2).includes(s)).join("\n")
    .replace(match, "View: match rounds=2 CT=0 T=2 restarts=2 ended=0");
  expect(soloResult(part, 2, false)).toMatchObject({ rounds: 2, restarts: 2, completed: false });
  expect(() => soloResult(part, 2, true)).toThrow();
  expect(() => soloResult(part.replace("ended=0", "ended=14000"), 2, false)).toThrow();
  const last = report.replace("ended=77458", "ended=0");
  expect(soloResult(last, 2, false)).toMatchObject({ rounds: 13, completed: false });
  expect(() => soloResult(last, 2, true)).toThrow();
});

test("each point must follow the previous restart and agree with the final totals", () => {
  for (const [from,to] of [["round=6 ", "round=5 "], ["selected=8901", "selected=5000"],
    ["CT=0 T=5 ", "CT=1 T=4 "], ["restarted=12057", "restarted=0"],
    ["ended=77458", "ended=76956"], ["restarts=12", "restarts=13"],
    ["T=13 restarts", "T=14 restarts"], ["round=2 CT=0", "round=2 CT=1"],
    ["scored=76956 reset=0", "scored=76956 reset=76957"]] as const)
    expect(() => soloResult(report.replace(from, to), 2, false)).toThrow();
  const mixed = report.replaceAll("CT=0 T=13", "CT=1 T=12");
  expect(soloResult(mixed, 2, true)).toMatchObject({ completed: true, ct: 1, t: 12 });
});

test("a Deagle owner must show original ammunition and a fresh grant in all 13 rounds", () => {
  const load = { ...room, loadouts: [{ ...kit, weapons: [36,4,161,31] }] };
  expect(soloArgument(load,2,true,1,true)).toBe("game-seat-check-owner-4kit-2-game-room-24-115-12-1-9-7-13-0-30-2");
  expect(soloArgument(load,2,false,1,true)).toBe("game-seat-live-owner-4kit-2-game-room-24-115-12-1-9-7-13-0-30-2");
  expect(() => soloArgument(load,2,true,1)).toThrow();
  expect(() => soloArgument(load,2,true,2,true)).toThrow();
  expect(() => soloArgument({ ...load, instanceId:"other" },2,true,1,true)).toThrow();
  const armed = points.map((_,i) => `Kit: armed round=${i+1} tick=${i * 6000 + 100} weapon=26 clip=7 reserve=70`);
  const proof = [
    "Kit: deagle item=4 battle=26 ammo=9 signon=09-FF-1A-00 buySeconds=10",
    armed[0]!,
    "Kit: fire weapon=26 shots=1 clip=7/6/7 reserve=70/70/69",
    ...armed.slice(1),
    "Kit: match equipped=13 pickups=13 restarts=12",
  ];
  const withDeagle = report.replace("column=2 class=49 bots=9", "column=1 class=49 bots=9 secondary=4")
    .replace("View: combat", proof.join("\r\n") + "\r\nView: combat")
    .replace("weapon=16 clip=12 reserve=23", "weapon=26 clip=7 reserve=69");
  expect(soloResult(withDeagle,2,true,9,1,4)).toMatchObject({ completed:true, rounds:13, deagle:{ equipped:13, pickups:13 } });
  expect(() => soloResult(withDeagle,2,true,9,1)).toThrow();
  for (const row of proof) {
    expect(() => soloResult(withDeagle.replace(row,""),2,true,9,1,4)).toThrow();
    expect(() => soloResult(withDeagle.replace(row,row + "\n" + row),2,true,9,1,4)).toThrow();
  }
  for (const [from,to] of [["tick=6100","tick=6056"], ["reserve=69","reserve=70"], ["battle=26","battle=16"],
    ["equipped=13","equipped=12"], ["pickups=13","pickups=12"], ["round=2 tick=6100","round=3 tick=6100"]] as const)
    expect(() => soloResult(withDeagle.replace(from,to),2,true,9,1,4)).toThrow();
  const early = withDeagle.replace(proof.slice(1).join("\r\n"),"Kit: match equipped=0 pickups=1 restarts=0")
    .replace(/View: round .*/, "View: round CT=-1 T=-1 scored=0 reset=0 restarted=0")
    .replace(/View: combat .*/, "View: combat mother=0 selected=0 damage=0 hp=0/0 spread=0 first=0 local=0 damageMessages=0")
    .replace(strictProof + "\r\n" + points.join("\r\n"),"")
    .replace(match,"View: match rounds=0 CT=0 T=0 restarts=0 ended=0");
  expect(soloResult(early,2,false,9,1,4)).toMatchObject({ completed:false, deagle:{ equipped:0, pickups:1 } });
  expect(() => soloResult(early.replace("pickups=1","pickups=2"),2,false,9,1,4)).toThrow();
});
