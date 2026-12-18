import { join } from "node:path";
import type { Economy } from "./economy.ts";
import { type DedicatedHost, type HostLoad, RoomError } from "./rooms.ts";
import { prepareArgument } from "./native-preparation.ts";
import { deagle, starter, type SoloSecondary } from "./rules.ts";

function validColumn(column: number) {
  return column === 1 || column === 2;
}

function validSeat(character: number, bots: number, column: number) {
  return validColumn(column) && Number.isInteger(character) && character >= 1 && character <= 0x7fffffff &&
    Number.isInteger(bots) && bots >= 1 && bots <= 11;
}

function supportedWeapons(weapons: readonly number[] | undefined, allowDeagle: boolean) {
  return weapons?.length === 4 && weapons[0] === starter.primary && weapons[2] === starter.knife &&
    weapons[3] === starter.throwable &&
    (weapons[1] === starter.secondary || (allowDeagle && weapons[1] === deagle));
}

export function supportedSoloEquipment(profile: Awaited<ReturnType<Economy["profile"]>>, allowDeagle: boolean) {
  const { items, loadout: { character, groups, active } } = profile;
  const weapons = groups[active];
  return character === starter.class && supportedWeapons(weapons, allowDeagle) &&
    weapons!.every(id => items.some(item => item.itemId === id && item.quantity > 0 &&
      (id === deagle ? item.expiresAt !== null : item.expiresAt === null))) &&
    items.some(item => item.itemId === character && item.quantity > 0 && item.expiresAt === null);
}

// This adapter is installed only for the loopback, single-occupant demo.
// Only the server's numeric seat and the reviewed room settings are public
// to the AppContainer. It never receives account names, passwords or chat.
export function soloArgument(load: HostLoad, character: number, check: boolean, column: 1 | 2 = 2, allowDeagle = false) {
  const settings = prepareArgument(load);
  const kit = load.loadouts?.[0];
  if (load.type !== "load" || load.sequence !== 1 || load.teams ||
      !validSeat(character, load.botCount, column) ||
      load.members.length !== 1 || load.members[0] !== character ||
      load.loadouts?.length !== 1 || kit?.characterId !== character || kit.character !== starter.class ||
      !supportedWeapons(kit.weapons, allowDeagle && column === 1 && load.instanceId === "solo-2012") ||
      settings !== `game-room-24-115-12-1-${load.botCount}-7-13-0-30-2`)
    throw new RoomError("invalid_native_settings");
  // A room creator occupies column 1. A visitor who took ownership keeps column 2.
  return "game-seat-" + (check ? "check-" : "live-") + (column === 1 ? "owner-" : "") +
    (kit.weapons[1] === deagle ? "4kit-" : "") + character + "-" + settings;
}

type RoundTiming = { selected: number; reset: number; restarted: number };

function verifiedDeagle(lines: string[], seat: string, combat: string, check: boolean, rounds: RoundTiming[],
                        restarts: number, completed: boolean) {
  const rows = lines.filter(line => line.startsWith("Kit:"));
  const identity = rows.shift();
  const totals = rows.pop();
  const counts = /^Kit: match equipped=(\d{1,2}) pickups=(\d{1,2}) restarts=(\d{1,2})$/.exec(totals ?? "");
  if (identity !== "Kit: deagle item=4 battle=26 ammo=9 signon=09-FF-1A-00 buySeconds=10" || !counts ||
      lines.indexOf(identity) <= lines.indexOf(seat) || lines.indexOf(totals!) >= lines.indexOf(combat))
    throw new Error("Missing native Deagle inventory and ammunition report");
  const shot = "Kit: fire weapon=26 shots=1 clip=7/6/7 reserve=70/70/69";
  const shots = rows.filter(row => row.startsWith("Kit: fire"));
  if (check ? shots.length !== 1 || rows[1] !== shot : shots.length !== 0)
    throw new Error("Invalid native Deagle firing report");
  const armed = rows.filter(row => row !== shot);
  const [equipped, pickups, kitRestarts] = counts.slice(1).map(Number) as [number, number, number];
  const finalRound = rounds.at(-1);
  if (equipped !== armed.length || pickups > 13 || pickups < equipped || pickups > equipped + Number(!completed) ||
      equipped < rounds.length || equipped > rounds.length + 1 ||
      (completed ? equipped !== 13 || kitRestarts !== 12 :
        kitRestarts !== restarts && !(finalRound?.reset && !finalRound.restarted && kitRestarts === restarts + 1)))
    throw new Error("Inconsistent native Deagle issuance totals");
  const ticks = armed.map((row, i) => {
    const found = /^Kit: armed round=(\d{1,2}) tick=(\d{1,6}) weapon=26 clip=7 reserve=70$/.exec(row);
    const tick = Number(found?.[2]);
    const prior = rounds[i - 1]?.restarted;
    if (!found || Number(found[1]) !== i + 1 || tick > 183000 ||
        (i > 0 && (!prior || tick < prior)) || (rounds[i] && tick > rounds[i]!.selected))
      throw new Error("Missing native Deagle purchase for round " + (i + 1));
    return tick;
  });
  return { secondary: deagle, weapon: 26, ammo: 9, clip: 7, reserve: 70,
    equipped, pickups, restarts: kitRestarts, ticks, ...(check && { fire: shot }) };
}

// Validate state from mp.dll and the shutdown sequence independently. A
// voluntary early exit is allowed and produces no score for this lobby.
export function soloResult(output: string, character: number, check: boolean, bots = 9, column: 1 | 2 = 2,
                           secondary: SoloSecondary = starter.secondary) {
  if (!validSeat(character, bots, column) || (secondary !== starter.secondary && (secondary !== deagle || column !== 1)))
    throw new Error("Invalid solo seat");
  const lines = output.split(/\r?\n/).filter(Boolean);
  const one = (prefix: string) => {
    const rows = lines.filter(line => line.startsWith(prefix));
    if (rows.length !== 1) throw new Error("Expected one " + prefix + " record");
    return rows[0]!;
  };
  const seat = one("Seat:");
  const summary = one("View: round ");
  const points = lines.filter(line => line.startsWith("View: point "));
  const match = one("View: match ");
  const combat = one("View: combat ");
  const frames = one("View: frames=");
  const room = one("GameRoom:");
  const result = /^View: round CT=(-?\d+) T=(-?\d+) scored=(\d+) reset=(\d+) restarted=(\d+)$/.exec(summary);
  const detail = /^View: combat mother=(\d+) selected=(\d+) damage=(\d+) hp=(\d+)\/(\d+) spread=(\d+) first=(\d+) local=(\d+) damageMessages=(\d+)$/.exec(combat);
  const visible = frames.split(" ").filter(field => field.startsWith("maxBots="));
  if (seat !== `Seat: character=${character} slot=1 column=${column} class=49 bots=${bots}` +
      (secondary === deagle ? " secondary=4" : "") ||
      !result || !detail || !/^View: frames=[1-9]\d* /.test(frames) ||
      visible.length !== 1 || visible[0] !== "maxBots=" + bots ||
      room !== `GameRoom: mode=24 map=115 capacity=12 humans=1 bot_request=${bots} difficulty=7 spawned=${bots} joinable=0`)
    throw new Error("Original room identity or round summary missing");
  const proof = check ? lines.filter(line => /^View: (damage,|score and restart)/.test(line)) : [];
  let index = -1;
  for (const marker of ["Sandbox: AppContainer, zero capabilities, read-only Bin, x86", seat, frames, combat, summary, ...proof, ...points, match,
      "View: stopped", "UI: original in-game view shut down", "Player: native disconnect complete",
      "World: ServerDeactivate returned", room,
      "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no"]) {
    const at = lines.indexOf(marker);
    if (at <= index || at !== lines.lastIndexOf(marker)) throw new Error("Incomplete local lifecycle at " + marker);
    index = at;
  }
  if (index !== lines.length - 1) throw new Error("Unexpected local report trailer");
  const ct = Number(result[1]), t = Number(result[2]), scored = Number(result[3]);
  const reset = Number(result[4]), restarted = Number(result[5]);
  const mother = Number(detail[1]), selected = Number(detail[2]), spread = Number(detail[6]), first = Number(detail[7]);
  if (mother > bots + 1 || !!mother !== !!selected || spread > bots ||
      (spread ? !mother || first <= selected : !!first) ||
      (!scored && (ct !== -1 || t !== -1 || reset || restarted)))
    throw new Error("Inconsistent local transition");
  if (scored && (!(selected > 0 && selected < scored) || ct + t !== 1 || ct < 0 || t < 0 || first > scored ||
      (reset && reset <= scored) || (restarted && (!reset || restarted <= reset))))
    throw new Error("Inconsistent local outcome");
  // Only the fixed nine-BOT check guarantees a damaging hit and infection.
  // Other rosters can reach the time limit without either event.
  const expectedProof = bots === 9 ? "View: damage, infection, score and restart verified"
    : "View: score and restart verified";
  const expectedAmmo = secondary === deagle ? "View: ammo stages=3 weapon=26 clip=7 reserve=69"
    : "View: ammo stages=3 weapon=16 clip=12 reserve=23";
  if (check && (!restarted || !scored || proof.length !== 1 || proof[0] !== expectedProof ||
      (bots === 9 && (!spread || !Number(detail[3]) || Number(detail[4]) <= Number(detail[5]))) ||
      !frames.startsWith("View: frames=200 ") || !frames.includes(" turn=1 shots=1 ") ||
      one("View: ammo ") !== expectedAmmo))
    throw new Error("Incomplete solo check");
  // A real score is possible before a player closes the window. Completion
  // requires all 13 paired scores, 12 restarts and the game's end callback.
  const totals = /^View: match rounds=(\d+) CT=(\d+) T=(\d+) restarts=(\d+) ended=(\d+)$/.exec(match);
  if (!totals || points.length > 13 || !!scored !== !!points.length || Number(totals[1]) !== points.length)
    throw new Error("Inconsistent match length");
  let human = 0, zombie = 0, restarts = 0, lastScore = 0, lastRestart = 0;
  const rounds: RoundTiming[] = [];
  for (const [i, row] of points.entries()) {
    const record = /^View: point round=(\d+) CT=(\d+) T=(\d+) selected=(\d+) scored=(\d+) reset=(\d+) restarted=(\d+)$/.exec(row);
    if (!record) throw new Error("Invalid match score");
    const [n, h, z, pick, score, clear, next] = record.slice(1).map(Number) as [number, number, number, number, number, number, number];
    if (n !== i + 1 || h + z !== n || h < human || z < zombie ||
        (i && !lastRestart) || pick <= lastRestart || score <= pick || score > 183000 ||
        (clear && (clear <= score || clear > 183000 || n === 13)) ||
        (next && (!clear || next <= clear || next > 183000)))
      throw new Error("Invalid match transition");
    if (i === 0 && (ct !== h || t !== z || selected !== pick || scored !== score || reset !== clear || restarted !== next))
      throw new Error("First score differs from combat record");
    human = h;
    zombie = z;
    lastScore = score;
    lastRestart = next;
    rounds.push({ selected: pick, reset: clear, restarted: next });
    if (next) ++restarts;
  }
  const ended = Number(totals[5]);
  if (human !== Number(totals[2]) || zombie !== Number(totals[3]) || restarts !== Number(totals[4]) ||
      (ended && (points.length !== 13 || restarts !== 12 || ended <= lastScore || ended > 183000)) || (check && !ended))
    throw new Error("Missing or inconsistent match end");
  if (secondary !== deagle && lines.some(line => line.startsWith("Kit:"))) throw new Error("Unexpected native equipment report");
  const equipment = secondary === deagle ? verifiedDeagle(lines, seat, combat, check, rounds, restarts, !!ended) : undefined;
  return { character, completed: !!ended, restarted: !!restarted, rounds: points.length, restarts,
    firstRound: { spread, damage: Number(detail[3]) }, ct: human, t: zombie, ...(equipment && { deagle: equipment }) };
}
export type SoloResult = ReturnType<typeof soloResult>;

export function soloHost(owner: () => number, check: boolean, report: (result: SoloResult) => void,
                         column: 1 | 2 = 2, allowDeagle = false): DedicatedHost {
  if (!validColumn(column)) throw new RoomError("invalid_native_settings");
  const root = join(import.meta.dir, "../../..");
  const path = join(root, ".local/host/build/host-check.exe");
  let active: string | undefined, pending: Promise<SoloResult> | undefined, retired = false;
  async function run(load: HostLoad, signal: AbortSignal) {
    signal.throwIfAborted();
    const character = owner(), bots = load.botCount;
    const argument = soloArgument(load, character, check, column, allowDeagle);
    const secondary = load.loadouts![0]!.weapons[1] as SoloSecondary;
    const child = Bun.spawn([path, argument], {
      cwd: root, windowsHide: true, stdin: "ignore", stdout: "pipe", stderr: "pipe",
      env: Object.fromEntries(Object.entries(process.env).filter(([key]) =>
        /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key))),
    });
    // The supervisor must finish restoring its temporary grants on all exits.
    const [code, out, err] = await Promise.all([child.exited, new Response(child.stdout).text(),
      new Response(child.stderr).text()]);
    signal.throwIfAborted();
    if (code !== 0 || err.trim()) {
      console.error("Local round exit", code, out.split(/\r?\n/).filter(line =>
        /^(Host error:|Sandbox: exit=|World: unsupported|UI: unsupported)/.test(line)).slice(-3));
      throw new RoomError("load_failed");
    }
    return soloResult(out, character, check, bots, column, secondary);
  }
  return {
    instanceId: "solo-2012", address: "127.0.0.1", port: 27015, modes: [24], native2012: false,
    async load(load, signal) {
      if (active || retired) throw new RoomError("host_unavailable");
      active = load.matchId;
      pending = run(load, signal);
      const result = await pending;
      report(result);
      // Like the non-joinable preparation host, release the reservation
      // without issuing a network ready reply or committing a match.
      throw new RoomError(result.completed ? "solo_round_done" : "solo_round_closed");
    },
    async release(command) {
      if (command.matchId !== active) throw new RoomError("stale_round");
      await pending?.catch(() => {});
      pending = undefined;
      active = undefined;
      return { type: "released", sequence: 3, matchId: command.matchId, instanceId: command.instanceId };
    },
    retire() { retired = true; },
  };
}
