import { expect, test } from "bun:test";
import { prepareArgument, preparationResult } from "../src/native-preparation.ts";
import type { HostLoad } from "../src/rooms.ts";

const request: HostLoad = {
  type: "load", sequence: 1, matchId: "fixture", instanceId: "native", modeId: 24, mapId: 115,
  mapName: "bzm_bigtree", botCount: 9, difficulty: 7, capacity: 12, members: [3101],
};

test("the native supervisor gets a checked room description with no character or match identifiers", () => {
  expect(prepareArgument(request)).toBe("game-room-24-115-12-1-9-7");
  expect(prepareArgument({ ...request, members: [1, 2], botCount: 0, difficulty: 0 })).toBe("game-room-24-115-12-2-0-0");
  const limits = { winLimit: 3, killLimit: 10, timeLimit: 5, roundTime: 2 };
  expect(prepareArgument({ ...request, limits })).toBe("game-room-24-115-12-1-9-7-3-10-5-2");
  for (const roundTime of [0, -1, 61, 1.2]) {
    expect(() => prepareArgument({ ...request, limits: { ...limits, roundTime } })).toThrow("invalid_limits");
  }
  for (const change of [{ members: [] }, { botCount: 0 }, { botCount: -1 }, { capacity: 9 },
    { capacity: 17 }, { capacity: 10.5 }, { difficulty: 8 }, { difficulty: NaN },
    { mapId: 5 }, { modeId: 3 }, { mapName: "bzm_bigtree +map" }]) {
    expect(() => prepareArgument({ ...request, ...change } as HostLoad)).toThrow("invalid_native_settings");
  }
});

test("the timed 9 BOT run must score, reset and start a new round before disconnecting", () => {
  const settings = { ...request, limits: { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 } };
  const event = "Round: ticks=14500 selected=9 CT=1 T=0 scoreAt=12901 resetAt=13401 nextAt=14001";
  const text = sample.join("\n").replace("seconds=300","seconds=120").replace("released=165","released=187")
    .replace("Player: native disconnect", event + "\nPlayer: native disconnect")
    .replace("GameRoom:", "World limits: rounds=13 kills=0 time=30 roundTime=2\nGameRoom:");
  expect(preparationResult(settings, text).timedRound).toMatchObject({
    humanWins: 1, zombieWins: 0, restarted: true, zombieSlot: 9, totalTicks: 14500,
  });
  for (const invalid of ["", event + "\n" + event, event.replace("CT=1","CT=0"), event.replace("T=0","T=1"),
    event.replace("nextAt=14001","nextAt=12901"), event.replace("selected=9","selected=1")])
    expect(() => preparationResult(settings, text.replace(event, invalid))).toThrow("incomplete");
});

const players = [
  "Player: class=49 team=2 requests=11 bots=9",
  ...Array.from({ length: 10 }, (_, i) => {
    const zombie = i >= 2 && i < 8;
    return `Spawn: slot=${i + 1} bot=${i ? 1 : 0} team=${zombie ? 1 : 2} zombie=${+zombie} knife=1 usp=${+!zombie} hp=1000 armor=100`;
  }),
  "Fire: slot=1 weapon=16 shots=1 clip=12/11/12 reserve=24/23 hp=1000 armor=100 seconds=300 botShots=12",
  "Physics: slot=1 commands=0 directed=0 steps=1800 horizontal=478.469",
  ...Array.from({ length: 9 }, (_, i) =>
    `Physics: slot=${i + 2} commands=449 directed=214 steps=449 horizontal=1805.355`),
  "Play: ticks=1800 humans=1 spawned=9 moving=9",
  "Player: native disconnect complete",
];

const sample = [
  "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
  "Game DLL: verified 2012 x86 image",
  "Game DLL: description=Counter-Strike registrations=130 lookups=6 missing=0 invalid=0",
  "Game DLL: classes=17 constructed=124 keys=783 native point spawns=9",
  "Game DLL: inline models=37 walls=3 illusionary=28 safety zones=2 bounds verified",
  "Game DLL: camera=1 manager=1 multiple=1 hurt=1 trigger keys=12",
  "World: 3 encoders and 118 message types registered",
  "World: decals=42/42",
  "World: native worldspawn returned",
  "Game DLL: non-world spawns=123 trains=2 world_spawn=1",
  "World: ServerActivate extent=137 maxClients=12",
  "World: weapons=185 ammo=43 activationWaves=130 registered=46",
  "World: native ServerActivate returned and navigation released",
  "World: StartFrame=16 teamplay=1 stage=6 reads=6",
  "World precache: models=755 sprites=81 shared=673 original=35 geometry=163 modelMiss=0",
  "World precache: sounds=710 requests=909 generic=6 events=168 bytes=3388 eventMiss=0 unavailable=11",
  ...players,
  "World: ServerDeactivate returned",
  "World: released=165 BSP=124",
  "Game DLL: verified 124 entities and nine point spawns",
  "PM: native movement verified steps=372 traces=1815 positions=372 contents=746",
  "Game DLL: world keys verified, sky=tdm range=25000 mode=24 map=115",
  "BOT: chatter=1 profiles=1 wave=676/676 weapons=42 unmatched=0 table requests=1 rows=0",
  "GameRoom: mode=24 map=115 capacity=12 humans=1 bot_request=9 difficulty=7 spawned=9 joinable=0",
  "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no",
];

test("a preparation report checks actual BOTs without advertising a joinable server", () => {
  const text = sample.join("\r\n") + "\r\n";
  expect(preparationResult(request, text)).toMatchObject({
    modeId: 24, requestedBots: 9, spawned: 9, moving: 9, ticks: 1800, initialZombieBots: 6, released: 165, joinable: false, profileRows: 0, worldSpawned: true, serverActivated: true, ruleCallbacks: 16,
    movementSteps: 372, nonWorldSpawns: 123,
  });
  const withLimits = { ...request, limits: { winLimit: 3, killLimit: 10, timeLimit: 5, roundTime: 2 } };
  const limited = text.replace("seconds=300", "seconds=120").replace("GameRoom:", "World limits: rounds=3 kills=10 time=5 roundTime=2\r\nGameRoom:");
  expect(preparationResult(withLimits, limited).limits).toEqual(withLimits.limits);
  expect(() => preparationResult(withLimits, text)).toThrow("incomplete");
  expect(() => preparationResult(withLimits, limited.replace("kills=10", "kills=11"))).toThrow("incomplete");
  const reordered = text.replace("World: ServerDeactivate returned", "SWAP")
    .replace("World: released=165 BSP=124", "World: ServerDeactivate returned")
    .replace("SWAP", "World: released=165 BSP=124");
  for (const invalid of [reordered, limited, text.replace("world_spawn=1", "world_spawn=0"),
    text.replace("StartFrame=16", "StartFrame=0"), text.replace("extent=137", "extent=141"),
    text.replace("steps=372", "steps=0"), text.replace("spawned=9", "spawned=0"),
    text.replace("joinable=0", "joinable=1"), text.replace("difficulty=7", "difficulty=6"),
    text.replace("676/676", "1/676"), text + sample.find(row => row.startsWith("GameRoom:")), text.replace("capacity=12", "capacity=16")]) {
    expect(() => preparationResult(request, invalid)).toThrow("incomplete");
  }
  for (const line of sample) expect(() => preparationResult(request, text.replace(line, ""))).toThrow("incomplete");
});

test("isolated actors require a loadout and measured motion in each distinct slot", () => {
  const text = sample.join("\n");
  for (const row of players) {
    expect(() => preparationResult(request, text.replace(row, row + "\n" + row))).toThrow("incomplete");
  }
  for (const [a, b] of [
    ["requests=11","requests=8"], ["bots=9","bots=8"], ["team=1 zombie=1","team=1 zombie=0"],
    ["usp=1","usp=0"], ["hp=1000","hp=1"], ["slot=10","slot=9"], ["bot=1","bot=0"],
    ["Physics: slot=2","Physics: slot=1"], ["commands=449","commands=200"], ["directed=214","directed=0"],
    ["steps=449","steps=448"], ["1805.355","0.000"], ["478.469","NaN"], ["steps=1800","steps=100"],
    ["weapon=16","weapon=29"], ["shots=1","shots=0"], ["clip=12/11/12","clip=12/12/12"],
    ["reserve=24/23","reserve=24/24"], ["seconds=300","seconds=90"], ["botShots=12","botShots=5000"],
    ["ticks=1800","ticks=200"], ["moving=9","moving=8"], ["released=165","released=125"],
    ["released=165","released=3000"], ["difficulty=7 spawned=9","difficulty=7 spawned=0"],
  ] as const) {
    expect(() => preparationResult(request, text.replace(a, b))).toThrow("incomplete");
  }
});

test("multiple lobby members still use the strict empty-world lifecycle", () => {
  const shared = { ...request, members: [3101, 3102] };
  const text = sample.filter(line => !players.includes(line)).join("\n").replace("humans=1", "humans=2")
    .replace("released=165", "released=125").replace("spawned=9", "spawned=0");
  expect(preparationResult(shared, text)).toMatchObject({ spawned: 0, moving: 0, ticks: 0, released: 125, joinable: false });
  expect(() => preparationResult(shared, text.replace("released=125", "released=126"))).toThrow("incomplete");
  expect(() => preparationResult(shared, players.join("\n") + "\n" + text)).toThrow("incomplete");
  expect(() => preparationResult(request, text.replace("humans=2", "humans=1"))).toThrow("incomplete");
});
