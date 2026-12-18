import { join } from "node:path";
import { checkRoomLimits, RoomError, type DedicatedHost, type HostLoad } from "./rooms.ts";

// Nothing received from the client is used as an executable, a file name,
// an engine console string or a player identifier by the native process.
export function prepareArgument(load: HostLoad) {
  const { modeId, mapId, capacity, members, botCount, difficulty } = load;
  if (modeId !== 24 || mapId !== 115 || load.mapName !== "bzm_bigtree" ||
    ![capacity, botCount, difficulty].every(Number.isInteger) || capacity < 2 || capacity > 16 ||
    !members.length || botCount < 0 || members.length + botCount < 2 ||
    members.length + botCount > capacity || difficulty < 0 || difficulty > 7) {
    throw new RoomError("invalid_native_settings");
  }
  const args = ["game-room", modeId, mapId, capacity, members.length, botCount, difficulty];
  if (load.limits !== undefined) {
    checkRoomLimits(load.limits);
    const { winLimit, killLimit, timeLimit, roundTime } = load.limits;
    args.push(winLimit, killLimit, timeLimit, roundTime);
  }
  return args.join("-");
}

function verifyPlayers(load: HostLoad, rows: string[]) {
  const expected = load.members.length === 1 && load.botCount > 0 && load.botCount <= 11 ? load.botCount : 0;
  const timed = expected === 9 && load.capacity === 12 && load.difficulty === 7 && load.limits?.winLimit === 13 &&
    load.limits.killLimit === 0 && load.limits.timeLimit === 30 && load.limits.roundTime === 2;
  const lines = rows.filter(row => /^(?:Player: (?:class=|native disconnect)|Spawn:|Fire:|Physics:|Play:|Round:|World: released=)/.test(row));
  const fail = () => { throw new Error("Native player preparation report was incomplete"); };
  let cursor = 0, spawned = 0, moving = 0, zombies = 0, shots = 0, botShots = 0;
  const ticks = expected ? 1800 : 0;
  if (expected) {
    const entry = /^Player: class=49 team=2 requests=([1-9]\d?) bots=([1-9]\d?)$/.exec(lines[cursor++] ?? "");
    if (!entry || Number(entry[1]) < expected || Number(entry[2]) !== expected) fail();
    for (let i = 1; i <= expected + 1; ++i) {
      const spawn = /^Spawn: slot=(\d+) bot=([01]) team=([12]) zombie=([01]) knife=1 usp=([01]) hp=1000 armor=100$/
        .exec(lines[cursor++] ?? "");
      if (!spawn || spawn[1] !== String(i) || spawn[2] !== (i === 1 ? "0" : "1") ||
          (i === 1 && spawn[3] !== "2") || (spawn[3] === "1") !== (spawn[4] === "1") ||
          spawn[5] === spawn[4]) return fail();
      if (spawn[2] === "1") ++spawned;
      if (spawn[4] === "1") ++zombies;
    }
    const weapon = /^Fire: slot=1 weapon=16 shots=1 clip=12\/11\/12 reserve=24\/23 hp=1000 armor=100 seconds=([1-9]\d{1,3}) botShots=(\d{1,4})$/
      .exec(lines[cursor++] ?? "");
    if (!weapon || Number(weapon[1]) !== 60 * (load.limits?.roundTime ?? 5) || Number(weapon[2]) >= 4096)
      return fail();
    shots = 1;
    botShots = Number(weapon[2]);
    for (let i = 1; i <= spawned + 1; ++i) {
      const motion = /^Physics: slot=(\d+) commands=(\d{1,4}) directed=(\d{1,4}) steps=([1-9]\d{0,4}) horizontal=(\d{1,7}\.\d{3})$/
        .exec(lines[cursor++] ?? "");
      if (!motion || motion[1] !== String(i) || Number(motion[5]) < 1) return fail();
      const commands = Number(motion[2]), directed = Number(motion[3]), steps = Number(motion[4]);
      if (i === 1) {
        if (commands || directed || steps !== ticks) fail();
      } else {
        if (!directed || directed > commands || commands > ticks || steps < commands || steps > 8 * commands) fail();
        ++moving;
      }
    }
    if (lines[cursor++] !== `Play: ticks=${ticks} humans=1 spawned=${spawned} moving=${moving}`) fail();
    if (timed && lines[cursor++] !== "Round: ticks=14500 selected=9 CT=1 T=0 scoreAt=12901 resetAt=13401 nextAt=14001")
      fail();
    if (lines[cursor++] !== "Player: native disconnect complete") fail();
  }
  const release = /^World: released=([1-9]\d{0,3}) BSP=124$/.exec(lines[cursor++] ?? "");
  const released = Number(release?.[1]);
  // The map and sound entity are fixed. Each live player also owns a knife,
  // and each human a pistol. A round change can spawn additional entities.
  if (!release || cursor !== lines.length || released > 2048 - load.capacity ||
      (expected ? released < 125 + 2 * (spawned + 1) - zombies : released !== 125)) fail();
  return { lines, spawned, moving, ticks, zombies, shots, botShots, released, timed };
}

export function preparationResult(load: HostLoad, output: string) {
  const rows = output.trim().split(/\r?\n/);
  const { lines, spawned, moving, ticks, zombies, shots, botShots, released, timed } = verifyPlayers(load, rows);
  const stages = [
    "World: 3 encoders and 118 message types registered",
    "World: decals=42/42",
    "World: native worldspawn returned",
    "Game DLL: non-world spawns=123 trains=2 world_spawn=1",
    "World: ServerActivate extent=" + (load.capacity + 125) + " maxClients=" + load.capacity,
    "World: weapons=185 ammo=43 activationWaves=130 registered=46",
    "World: native ServerActivate returned and navigation released",
    "World: StartFrame=16 teamplay=1 stage=6 reads=6",
    "World precache: models=755 sprites=81 shared=673 original=35 geometry=163 modelMiss=0",
    "World precache: sounds=710 requests=909 generic=6 events=168 bytes=3388 eventMiss=0 unavailable=11",
    ...lines.slice(0, -1),
    "World: ServerDeactivate returned",
    lines.at(-1)!,
  ];
  const expected = [
    "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
    "Game DLL: verified 2012 x86 image",
    "Game DLL: description=Counter-Strike registrations=130 lookups=6 missing=0 invalid=0",
    "Game DLL: verified 124 entities and nine point spawns",
    "Game DLL: camera=1 manager=1 multiple=1 hurt=1 trigger keys=12",
    "Game DLL: classes=17 constructed=124 keys=783 native point spawns=9",
    ...stages,
    "Game DLL: inline models=37 walls=3 illusionary=28 safety zones=2 bounds verified",
    "Game DLL: world keys verified, sky=tdm range=25000 mode=24 map=115",
  ];
  if (load.limits) {
    const { winLimit, killLimit, timeLimit, roundTime } = load.limits;
    expected.push("World limits: rounds=" + winLimit + " kills=" + killLimit + " time=" + timeLimit +
      " roundTime=" + roundTime);
  }
  const tail = [
    "GameRoom: mode=" + load.modeId + " map=" + load.mapId + " capacity=" + load.capacity +
      " humans=" + load.members.length + " bot_request=" + load.botCount +
      " difficulty=" + load.difficulty + " spawned=" + spawned + " joinable=0",
    "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no",
  ];
  expected.push(...tail);
  const summary = rows.filter(s => s.startsWith("BOT: chatter="));
  const metrics = /^BOT: chatter=1 profiles=1 wave=(\d+)\/(\d+) weapons=(\d+) unmatched=0 table requests=1 rows=(\d+)$/
    .exec(summary[0] ?? "");
  const movement = rows.find(s => s.startsWith("PM: native movement verified "));
  if (rows.filter(s => s.startsWith("PM: native movement verified")).length !== 1 ||
      tail.some((line, i) => rows.at(i - tail.length) !== line) ||
      !movement || !/^PM: native movement verified steps=372 traces=\d+ positions=372 contents=\d+$/.test(movement) ||
      summary.length !== 1 || !metrics || metrics[1] !== metrics[2] ||
      Number(metrics[1]) !== 676 || Number(metrics[3]) !== 42 ||
      stages.some((line, i) => i > 0 && rows.indexOf(line) <= rows.indexOf(stages[i - 1]!)) ||
      rows.filter(s => s.startsWith("World limits:")).length !== (load.limits ? 1 : 0) ||
      rows.filter(s => s.startsWith("GameRoom:")).length !== 1 ||
      expected.some(line => rows.filter(row => row === line).length !== 1)) {
    throw new Error("Native preparation report was incomplete");
  }
  return { modeId: load.modeId, mapId: load.mapId, capacity: load.capacity, players: load.members.length,
    requestedBots: load.botCount, difficulty: load.difficulty, spawned, moving, ticks, initialZombieBots: zombies, shots, botShots, released, joinable: false,
    ...(timed && { timedRound: { totalTicks: 14500, zombieSlot: 9, humanWins: 1, zombieWins: 0, restarted: true } }),
    movementSteps: 372, nonWorldSpawns: 123, worldSpawned: true, serverActivated: true, ruleCallbacks: 16,
    weaponRecords: 185, missingSounds: 11, ...(load.limits && { limits: load.limits }),
    voices: Number(metrics[1]), preferences: Number(metrics[3]), profileRows: Number(metrics[4]) };
}
export type NativePreparation = ReturnType<typeof preparationResult>;

// Private integration mode. A successful load of the game DLL is still not a
// joinable server. Never emit a ready event, provide a destination or settle.
export function preparationHost(report: (result: NativePreparation) => void): DedicatedHost {
  const root = join(import.meta.dir, "../../..");
  const executable = join(root, ".local/host/build/host-check.exe");
  let pending: Promise<void> | undefined;
  let leased: string | undefined;
  let retired = false;
  async function run(load: HostLoad, signal: AbortSignal) {
    signal.throwIfAborted();
    const argument = prepareArgument(load);
    const child = Bun.spawn([executable, argument], {
      cwd: root, windowsHide: true, stdin: "ignore", stdout: "pipe", stderr: "pipe",
      // AppContainer setup requires the user's Windows profile paths.
      env: Object.fromEntries(Object.entries(process.env).filter(([name]) =>
        /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(name))),
    });
    // Allow the supervisor to close its own job and restore the temporary ACL
    // before returning the slot. It enforces a 35 second child deadline.
    const [code, output, errors] = await Promise.all([child.exited, new Response(child.stdout).text(),
      new Response(child.stderr).text()]);
    signal.throwIfAborted();
    if (code !== 0) {
      const failure = /^Sandbox error at [a-z0-9 -]+: 0x[a-f0-9]{8}$/im.exec(errors);
      console.error(failure?.[0] ?? "Native preparation process failed", code);
      throw new RoomError("load_failed");
    }
    report(preparationResult(load, output));
  }
  return {
    instanceId: "game-module-check", address: "127.0.0.1", port: 27015, modes: [24], native2012: false,
    async load(load, signal) {
      if (retired || leased) throw new RoomError("host_unavailable");
      leased = load.matchId;
      pending = run(load, signal);
      await pending;
      throw new RoomError("native_prepared");
    },
    async release(command) {
      if (leased !== command.matchId) throw new RoomError("stale_round");
      await pending?.catch(() => {});
      pending = leased = undefined;
      return { type: "released", sequence: 3, matchId: command.matchId, instanceId: command.instanceId };
    },
    retire() { retired = true; },
  };
}
