import { randomUUID } from "node:crypto";
import { isIPv4 } from "node:net";
import type { Economy, Match, PlayerScore } from "./economy.ts";
import { equipment } from "./rules.ts";
import { weaponSlots } from "./loadouts.ts";

// Only combinations verified in the supplied 2012 map and game-mode tables.
const maps = [
  { modeId: 24, mapId: 115, mapName: "bzm_bigtree", capacity: 16 },
  { modeId: 3, mapId: 5, mapName: "de_dust2", capacity: 32 },
] as const;
type MapSpec = typeof maps[number];
type ModeId = MapSpec["modeId"];
type Identity = { readonly matchId: string; readonly instanceId: string };
export type BotTeams = { readonly friendly: number; readonly enemy: number; readonly autoBalance: boolean };
type Bots = { readonly botCount: number; readonly difficulty: number; readonly teams?: BotTeams };
type Phase = "waiting" | "loading" | "joinable" | "releasing";

type MatchEquipment = { characterId: number; character: number; weapons: readonly number[] };
export type RoomLimits = {
  readonly winLimit: number;
  readonly killLimit: number;
  readonly timeLimit: number;
  readonly roundTime: number;
};
export type HostLoad = Identity & Omit<MapSpec, "capacity"> & Bots & {
  readonly type: "load";
  readonly capacity: number;
  readonly limits?: RoomLimits;
  readonly sequence: 1;
  readonly members: readonly number[];
  readonly loadouts?: readonly MatchEquipment[];
};
export type HostReady = Identity & Bots & {
  readonly type: "ready";
  readonly sequence: 1;
  readonly modeId: number;
  readonly mapId: number;
};
export type HostFinish = Identity & {
  readonly type: "finished";
  readonly sequence: 2;
  readonly scores: readonly PlayerScore[];
};
export type HostRelease = Identity & {
  readonly type: "release";
  readonly sequence: 3;
  readonly reason: "finished" | "empty" | "load_failed" | "disconnected";
};
export type HostReleased = Identity & { readonly type: "released"; readonly sequence: 3 };
export type RetireReason = "release_timeout" | "invalid_host_reply" | "release_failed";

// One object per trusted process connection. A release ack fences all earlier work for that match.
export interface DedicatedHost {
  readonly instanceId: string;
  // Only a verified game listener may opt into native client connections.
  readonly native2012?: boolean;
  readonly address: string;
  readonly port: number;
  readonly modes: readonly ModeId[];
  load(command: HostLoad, signal: AbortSignal): Promise<HostReady>;
  // The original roster remains eligible for settlement after a disconnect.
  depart?(matchId: string, characterId: number): void;
  rejoin?(matchId: string, characterId: number): void;
  release(command: HostRelease, signal: AbortSignal): Promise<HostReleased>;
  // Schedule transport closure and process reaping. Never return this connection to the pool.
  retire(reason: RetireReason): void;
}

export interface HostEvents {
  finished(report: HostFinish): Promise<void>;
  disconnected(): Promise<void>;
}

export type RoomSettings = { name?: string; capacity?: number; limits?: RoomLimits };
export type RoomEdit = Omit<RoomSettings, "limits"> & { limits?: Partial<RoomLimits> };
// The two ordinary GameUI roster columns are independent of combat teams.
type RosterSeat = { readonly column: 1 | 2; ready: boolean };
export type RoomView = Bots & Omit<MapSpec, "capacity"> & {
  name: string;
  capacity: number;
  limits?: RoomLimits;
  roomId: number;
  channelId: number;
  ownerId: number;
  round: number;
  phase: Phase;
  members: (RosterSeat & { characterId: number })[];
  matchId?: string;
  instanceId?: string;
};
export type ChatResult =
  | { type: "chat"; text: string }
  | { type: "bots"; room: RoomView }
  | { type: "started"; matchId: string };

export type ResultRow = Readonly<PlayerScore & { points: number; experience: number }>;
export type MatchResult = { modeId: ModeId; rows: readonly ResultRow[] };

interface Room {
  name: string;
  capacity: number;
  limits?: RoomLimits;
  roomId: number;
  channelId: number;
  ownerId: number;
  round: number;
  members: Map<number, RosterSeat>;
  map: MapSpec;
  bots: Bots;
  run?: Run;
  result?: { matchId: string; modeId: ModeId; rows: Map<number, ResultRow> };
}

interface Slot {
  transport: DedicatedHost;
  native2012: boolean;
  instanceId: string;
  address: string;
  port: number;
  modes: Set<ModeId>;
  run?: Run;
}

interface Run {
  slot: Slot;
  room: Room;
  match: Match;
  phase: Exclude<Phase, "waiting">;
  loading: AbortController;
  releasing: AbortController;
  opening: Promise<string>;
  closing?: Promise<void>;
  report?: string;
  sent: boolean;
}

export class RoomError extends Error {}

function check(ok: unknown, code: string): asserts ok {
  if (!ok) throw new RoomError(code);
}

function select(modeId: number, mapId: number): MapSpec {
  const map = maps.find(m => m.modeId === modeId && m.mapId === mapId);
  check(map, "unsupported_map");
  return map;
}

function validatePlayer(id: number) {
  check(Number.isSafeInteger(id) && id > 0 && id <= 2147483647, "invalid_character");
}

function roomDetails(name: string, capacity: number, map: MapSpec) {
  check(typeof name === "string" && name.trim() && name.length <= 31 && !/[\x00-\x1f\x7f]/.test(name), "invalid_name");
  check(Number.isInteger(capacity) && capacity >= 2 && capacity <= map.capacity, "invalid_capacity");
}

// Wire widths from the public room request. The 2012 game rule clamps the
// round timer to 60..3600 seconds. Refuse an implicit change to that value.
export function checkRoomLimits(value: RoomLimits) {
  const integer = (x: number, min: number, max: number) => Number.isInteger(x) && x >= min && x <= max;
  check(value && integer(value.winLimit, 0, 255) && integer(value.killLimit, 0, 65535)
    && integer(value.timeLimit, 0, 255) && integer(value.roundTime, 1, 60), "invalid_limits");
}

function copyLimits(limits: RoomLimits) {
  checkRoomLimits(limits);
  const { winLimit, killLimit, timeLimit, roundTime } = limits;
  return Object.freeze({ winLimit, killLimit, timeLimit, roundTime });
}

function resetReady(room: Room) {
  for (const seat of room.members.values()) seat.ready = false;
}

// Choose once on entry, so late observers see the same columns as existing
// peers even after a disconnect, a change of owner or a readiness reset.
function nextColumn(room: Room): 1 | 2 {
  let balance = 0;
  for (const seat of room.members.values()) balance += seat.column === 1 ? 1 : -1;
  return balance > 0 ? 2 : 1;
}

function matches(run: Run, reply: Identity) {
  return reply && reply.matchId === run.match.matchId && reply.instanceId === run.slot.instanceId;
}

// An adapter can outlive its deadline. Late replies cannot mutate the current room or lease.
async function bounded<T>(controller: AbortController, ms: number, code: string, work: () => Promise<T>) {
  const { signal } = controller;
  signal.throwIfAborted();
  const cancelled = Promise.withResolvers<never>();
  const abort = () => cancelled.reject(signal.reason);
  signal.addEventListener("abort", abort, { once: true });
  const timer = setTimeout(() => controller.abort(new RoomError(code)), ms);
  try {
    return await Promise.race([cancelled.promise, Promise.resolve().then(() => {
      signal.throwIfAborted();
      return work();
    })]);
  } finally {
    clearTimeout(timer);
    signal.removeEventListener("abort", abort);
  }
}

export interface RoomOptions {
  loadTimeoutMs?: number;
  releaseTimeoutMs?: number;
  settlementTimeoutMs?: number;
  economy?: Pick<Economy, "registerMatch" | "settle"> & Partial<Pick<Economy, "profile">>;
}

export class Rooms {
  private readonly rooms = new Map<number, Room>();
  private readonly membership = new Map<number, number>();
  private readonly hosts = new Map<string, Slot>();
  private nextId = 1;
  private readonly loadTimeout: number;
  private readonly releaseTimeout: number;
  private readonly settlementTimeout: number;
  private readonly economy?: RoomOptions["economy"];

  constructor(options: RoomOptions = {}) {
    this.loadTimeout = options.loadTimeoutMs ?? 30_000;
    this.releaseTimeout = options.releaseTimeoutMs ?? 5_000;
    this.settlementTimeout = options.settlementTimeoutMs ?? 15_000;
    this.economy = options.economy;
    for (const ms of [this.loadTimeout, this.releaseTimeout, this.settlementTimeout]) {
      check(Number.isSafeInteger(ms) && ms > 0 && ms <= 2147483647, "invalid_timeout");
    }
  }

  private get(roomId: number) {
    const room = this.rooms.get(roomId);
    check(room, "room_missing");
    return room;
  }

  private member(roomId: number, actor: number) {
    const room = this.get(roomId);
    check(room.members.has(actor), "not_in_room");
    return room;
  }

  private owned(roomId: number, actor: number) {
    const room = this.member(roomId, actor);
    check(room.ownerId === actor, "not_owner");
    return room;
  }

  view(roomId: number): RoomView {
    const { map, bots, members, ownerId, run, round, channelId, name, capacity, limits } = this.get(roomId);
    return {
      ...map, ...bots, ...(bots.teams && { teams: { ...bots.teams } }),
      ...(limits && { limits }),
      roomId, channelId, name, capacity, ownerId, round, phase: run?.phase ?? "waiting",
      members: Array.from(members, ([characterId, seat]) => ({ characterId, ...seat })),
      matchId: run?.match.matchId, instanceId: run?.slot.instanceId,
    };
  }

  list() { return Array.from(this.rooms.keys(), id => this.view(id)); }

  create(ownerId: number, modeId = 24, mapId = 115, channelId = 1, settings: RoomSettings = {}): RoomView {
    validatePlayer(ownerId);
    check(Number.isInteger(channelId) && channelId > 0 && channelId <= 255, "invalid_channel");
    check(!this.membership.has(ownerId), "already_in_room");
    const map = select(modeId, mapId);
    const capacity = settings.capacity ?? map.capacity;
    check(this.rooms.size < 0xffff, "rooms_full");
    // Join requests carry a 16-bit room number, with zero reserved.
    while (this.rooms.has(this.nextId)) this.nextId = this.nextId % 0xffff + 1;
    const roomId = this.nextId;
    const name = settings.name ?? "房间 " + roomId;
    roomDetails(name, capacity, map);
    const limits = settings.limits === undefined ? undefined : copyLimits(settings.limits);
    this.nextId = roomId % 0xffff + 1;
    this.rooms.set(roomId, {
      roomId, channelId, name, capacity, limits, ownerId, map, round: 1,
      members: new Map([[ownerId, { ready: false, column: 1 }]]),
      bots: { botCount: 0, difficulty: 0 },
    });
    this.membership.set(ownerId, roomId);
    return this.view(roomId);
  }

  join(roomId: number, actor: number): RoomView {
    validatePlayer(actor);
    const room = this.get(roomId);
    if (room.members.has(actor)) return this.view(roomId);
    check(!this.membership.has(actor), "already_in_room");
    if (room.run) {
      check(room.run.phase !== "releasing" && room.run.match.members.includes(actor), "room_locked");
      if (room.run.phase === "joinable") {
        try { room.run.slot.transport.rejoin?.(room.run.match.matchId, actor); }
        catch { throw new RoomError("host_unavailable"); }
      }
    } else {
      check(room.members.size + room.bots.botCount < room.capacity, "room_full");
      resetReady(room);
    }
    room.members.set(actor, { ready: !!room.run, column: nextColumn(room) });
    this.membership.set(actor, roomId);
    return this.view(roomId);
  }

  async leave(roomId: number, actor: number): Promise<RoomView | null> {
    const room = this.member(roomId, actor);
    room.members.delete(actor);
    room.result?.rows.delete(actor);
    this.membership.delete(actor);
    if (!room.members.size) {
      this.rooms.delete(roomId);
      if (room.run) await this.close(room.run, "empty");
      return null;
    }
    if (actor === room.ownerId) room.ownerId = room.members.keys().next().value!;
    if (!room.run) resetReady(room);
    else if (room.run.phase === "joinable") this.depart(room.run, actor);
    return this.view(roomId);
  }

  private depart(run: Run, actor: number) {
    const host = run.slot.transport;
    try { host.depart?.(run.match.matchId, actor); }
    catch {
      // A transport failure must not prevent the actor's session from closing.
      try { host.retire("invalid_host_reply"); } catch { /* already offline */ }
    }
  }

  transfer(roomId: number, actor: number, successor: number): RoomView {
    const room = this.owned(roomId, actor);
    check(room.members.has(successor), "not_in_room");
    if (successor !== actor) {
      room.ownerId = successor;
      if (!room.run) resetReady(room);
    }
    return this.view(roomId);
  }

  configure(roomId: number, actor: number, modeId: number, mapId: number): RoomView {
    const room = this.owned(roomId, actor);
    check(!room.run, "room_locked");
    const map = select(modeId, mapId);
    check(room.members.size + room.bots.botCount <= map.capacity, "room_full");
    if (room.map !== map) {
      if (room.bots.teams) room.bots = { botCount: room.bots.botCount, difficulty: room.bots.difficulty };
      room.capacity = room.capacity === room.map.capacity ? map.capacity : Math.min(room.capacity, map.capacity);
      room.map = map;
      // A different game mode has its own limit sets in GameModeList.csv.
      room.limits = undefined;
      resetReady(room);
    }
    return this.view(roomId);
  }

  ready(roomId: number, actor: number, value: boolean): RoomView {
    const room = this.member(roomId, actor);
    check(!room.run, "room_locked");
    check(typeof value === "boolean", "invalid_ready");
    room.members.get(actor)!.ready = value;
    return this.view(roomId);
  }

  edit(roomId: number, actor: number, round: number, changes: RoomEdit) {
    const room = this.owned(roomId, actor);
    check(round === room.round, "stale_round");
    check(!room.run, "room_locked");
    const { name = room.name, capacity = room.capacity } = changes;
    roomDetails(name, capacity, room.map);
    check(room.members.size + room.bots.botCount <= capacity, "room_full");
    const prior = room.limits;
    let next = prior;
    if (changes.limits !== undefined) {
      // A one-field edit needs the other three values from a real creation packet.
      check(prior, "invalid_limits");
      next = copyLimits({ ...prior, ...changes.limits });
      if (next.winLimit !== prior.winLimit || next.killLimit !== prior.killLimit ||
          next.timeLimit !== prior.timeLimit || next.roundTime !== prior.roundTime) resetReady(room);
    }
    if (room.capacity !== capacity) resetReady(room);
    room.limits = next;
    room.name = name;
    room.capacity = capacity;
    return this.view(roomId);
  }

  botOptions(roomId: number, actor: number, round: number, difficulty: number, teams: BotTeams) {
    const room = this.owned(roomId, actor);
    check(round === room.round, "stale_round");
    check(!room.run, "room_locked");
    const { friendly, enemy, autoBalance } = teams;
    check([friendly, enemy].every(n => Number.isInteger(n) && n >= 0 && n <= 32)
      && Number.isInteger(difficulty) && difficulty >= 0 && difficulty <= 7
      && typeof autoBalance === "boolean", "invalid_command");
    if (room.map.modeId === 24) {
      // ZBBotOptionDlg always sends 1, 1, 0. It selects difficulty, not a roster.
      check(friendly === 1 && enemy === 1 && !autoBalance, "unsupported_bot_teams");
      if (room.bots.difficulty !== difficulty) {
        room.bots = { botCount: room.bots.botCount, difficulty };
        resetReady(room);
      }
      return this.view(roomId);
    }
    const botCount = friendly + enemy;
    check(room.members.size + botCount <= room.capacity, "room_full");
    const old = room.bots.teams;
    if (old?.friendly !== friendly || old.enemy !== enemy || old.autoBalance !== autoBalance
      || room.bots.difficulty !== difficulty) {
      room.bots = { botCount, difficulty, teams: Object.freeze({ friendly, enemy, autoBalance }) };
      resetReady(room);
    }
    return this.view(roomId);
  }

  async chat(roomId: number, actor: number, text: string, round: number): Promise<ChatResult> {
    this.member(roomId, actor);
    check(typeof text === "string" && text.length <= 1024 && !/[\x00-\x1f\x7f]/.test(text), "invalid_chat");
    const command = text.trim();
    check(command, "invalid_chat");
    if (!command.startsWith("/")) return { type: "chat", text };
    if (command === "/start") return { type: "started", matchId: await this.start(roomId, actor, round) };
    const args = /^\/bot +(0|[1-9][0-9]?)(?: +([0-7]))?$/.exec(command);
    check(args, "invalid_command");
    const room = this.owned(roomId, actor);
    check(round === room.round, "stale_round");
    check(!room.run, "room_locked");
    const botCount = Number(args[1]);
    const difficulty = Number(args[2] ?? room.bots.difficulty);
    check(room.members.size + botCount <= room.capacity, "room_full");
    if (room.bots.teams || room.bots.botCount !== botCount || room.bots.difficulty !== difficulty) {
      room.bots = { botCount, difficulty };
      resetReady(room);
    }
    return { type: "bots", room: this.view(roomId) };
  }

  attach(transport: DedicatedHost): HostEvents {
    const { instanceId, address, port, modes } = transport;
    check(typeof instanceId === "string" && /^[a-zA-Z0-9_.:-]{1,64}$/.test(instanceId), "invalid_instance");
    check(isIPv4(address) && !address.startsWith("0.") && Number(address.split(".")[0]) < 224
      && Number.isInteger(port) && port > 0 && port <= 65535, "invalid_endpoint");
    check(Array.isArray(modes) && modes.length > 0 && modes.length <= maps.length
      && new Set(modes).size === modes.length && Array.from(modes).every(id => maps.some(m => m.modeId === id))
      && typeof transport.load === "function" && typeof transport.release === "function"
      && typeof transport.retire === "function", "invalid_host");
    check(!this.hosts.has(instanceId), "duplicate_instance");
    for (const slot of this.hosts.values()) check(slot.address !== address || slot.port !== port, "duplicate_endpoint");
    const slot: Slot = { instanceId, address, port, modes: new Set(modes), transport,
      native2012: transport.native2012 === true };
    this.hosts.set(instanceId, slot);
    return {
      finished: event => this.finish(slot, event),
      disconnected: async () => {
        if (this.hosts.get(instanceId) !== slot) return;
        this.hosts.delete(instanceId);
        if (slot.run) {
          slot.run.releasing.abort(new RoomError("disconnected"));
          await this.close(slot.run, "disconnected");
        }
      },
    };
  }

  async start(roomId: number, actor: number, round: number): Promise<string> {
    const room = this.owned(roomId, actor);
    check(round === room.round, "stale_round");
    if (room.run) {
      check(room.run.phase !== "releasing", "room_locked");
      return room.run.opening;
    }
    check(room.members.size + room.bots.botCount >= 2, "need_opponent");
    for (const [id, seat] of room.members) check(id === actor || seat.ready, "not_ready");
    const slot = Array.from(this.hosts.values()).find(s => !s.run && s.modes.has(room.map.modeId));
    check(slot, "host_unavailable");
    const match: Match = {
      matchId: randomUUID(), instanceId: slot.instanceId, members: Array.from(room.members.keys()),
      modeId: room.map.modeId, mapId: room.map.mapId,
    };
    // Reserve synchronously, before any adapter callback or await can interleave another request.
    room.result = undefined;
    const run: Run = {
      room, slot, match, phase: "loading", sent: false,
      loading: new AbortController(), releasing: new AbortController(),
      opening: Promise.resolve().then(() => this.open(run)),
    };
    room.run = slot.run = run;
    room.members.get(actor)!.ready = true;
    return run.opening;
  }

  target(roomId: number, actor: number, matchId: string) {
    const { run } = this.member(roomId, actor);
    check(run?.phase === "joinable" && run.match.matchId === matchId, "not_joinable");
    return { matchId, instanceId: run.slot.instanceId, address: run.slot.address, port: run.slot.port };
  }

  nativeTarget(roomId: number, actor: number, matchId: string) {
    const target = this.target(roomId, actor, matchId);
    const slot = this.hosts.get(target.instanceId);
    if (!slot?.native2012 || slot.address !== "127.0.0.1" || slot.run?.match.matchId !== matchId) return;
    return target;
  }

  // A private per-participant result. The room directory contains no scores,
  // rewards or previous participation, even for observers in the same channel.
  result(roomId: number, actor: number, matchId: string, playedRound: number): MatchResult | undefined {
    const room = this.rooms.get(roomId);
    const result = room?.result;
    if (!room || room.run || room.round !== playedRound + 1 || !room.members.has(actor)
      || result?.matchId !== matchId || !result.rows.has(actor)) return;
    return { modeId: result.modeId, rows: [...result.rows.values()] };
  }

  private async open(run: Run) {
    const { slot, match, room } = run;
    try {
      await bounded(run.loading, this.loadTimeout, "load_timeout", async () => {
        const economy = this.economy;
        let loadouts: MatchEquipment[] | undefined;
        if (economy?.profile) {
          const profile = economy.profile.bind(economy);
          loadouts = await Promise.all(match.members.map(async characterId => {
            const { loadout } = await profile(characterId);
            const weapons = loadout.groups[loadout.active];
            check(equipment.get(loadout.character) === "class" && weapons?.length === weaponSlots.length
              && weapons.every((item, i) => equipment.get(item) === weaponSlots[i]), "invalid_loadout");
            return { characterId, character: loadout.character, weapons: [...weapons] };
          }));
          run.loading.signal.throwIfAborted();
        }
        run.sent = true;
        const ack = await slot.transport.load({
          type: "load", sequence: 1, ...match, members: [...match.members], ...room.map, ...room.bots,
          capacity: room.capacity,
          ...(room.limits && { limits: room.limits }),
          ...(loadouts && { loadouts }),
        }, run.loading.signal);
        run.loading.signal.throwIfAborted();
        check(matches(run, ack) && ack.type === "ready" && ack.sequence === 1
          && ack.modeId === room.map.modeId && ack.mapId === room.map.mapId
          && ack.botCount === room.bots.botCount && ack.difficulty === room.bots.difficulty, "invalid_host_reply");
        if (this.economy) {
          try { await this.economy.registerMatch({ ...match, members: [...match.members] }); }
          catch { throw new RoomError("registration_failed"); }
        }
      });
      run.loading.signal.throwIfAborted();
      run.phase = "joinable";
      for (const player of match.members) if (!room.members.has(player)) this.depart(run, player);
      return match.matchId;
    } catch (err) {
      await this.close(run, "load_failed");
      throw err instanceof RoomError ? err : new RoomError("load_failed");
    }
  }

  private async finish(slot: Slot, event: HostFinish) {
    const run = slot.run;
    check(this.hosts.get(slot.instanceId) === slot && run && matches(run, event)
      && event.type === "finished" && event.sequence === 2, "stale_report");
    check(run.phase === "joinable" || run.report, "not_joinable");
    const participants = new Set(run.match.members);
    check(Array.isArray(event.scores) && event.scores.length === participants.size, "invalid_report");
    const scores = event.scores.map(score => {
      check(score && participants.delete(score.characterId)
        && [score.kills, score.deaths].every(n => Number.isInteger(n) && n >= 0 && n <= 65535)
        && typeof score.won === "boolean", "invalid_report");
      const { characterId, kills, deaths, won } = score;
      return { characterId, kills, deaths, won };
    }).sort((a, b) => a.characterId - b.characterId);
    check(!participants.size, "invalid_report");
    const key = JSON.stringify(scores);
    check(!run.report || run.report === key, "report_conflict");
    run.report = key;
    return this.close(run, "finished", scores);
  }

  private close(run: Run, reason: HostRelease["reason"], scores?: PlayerScore[]): Promise<void> {
    if (run.closing) return run.closing;
    run.phase = "releasing";
    run.closing = Promise.resolve().then(async () => {
      const { match, room, slot } = run;
      try {
        const economy = this.economy;
        if (scores && economy) {
          // A database timeout means unknown outcome, never an instruction to pay a second time.
          const paid = await bounded(new AbortController(), this.settlementTimeout, "settlement_timeout", async () => {
            try { return await economy.settle(match.matchId, match.instanceId, scores); }
            catch { throw new RoomError("settlement_failed"); }
          });
          // Only publish a complete set returned by a committed transaction.
          // In particular a late settlement cannot overwrite a newer round.
          const rewards = new Map(paid.map(row => [row.character_id, row.receipt]));
          if (paid.length === scores.length && scores.every(s => rewards.has(s.characterId))) {
            const rows = new Map<number, ResultRow>();
            for (const score of scores) {
              if (!room.members.has(score.characterId)) continue;
              const { points, experience } = rewards.get(score.characterId)!;
              rows.set(score.characterId, Object.freeze({ ...score, points, experience }));
            }
            room.result = { matchId: match.matchId, modeId: room.map.modeId, rows };
          }
        }
      } finally {
        if (run.sent && this.hosts.get(slot.instanceId) === slot) {
          try {
            const ack = await bounded(run.releasing, this.releaseTimeout, "release_timeout", () =>
              slot.transport.release({
                type: "release", sequence: 3, instanceId: slot.instanceId, matchId: match.matchId, reason,
              }, run.releasing.signal));
            check(matches(run, ack) && ack.type === "released" && ack.sequence === 3, "invalid_host_reply");
          } catch (error) {
            // No reliable fence: require a new connection before allocating this process again.
            if (this.hosts.get(slot.instanceId) === slot) {
              this.hosts.delete(slot.instanceId);
              const code = error instanceof RoomError ? error.message : "";
              const why = code === "release_timeout" || code === "invalid_host_reply" ? code : "release_failed";
              try { slot.transport.retire(why); }
              catch { /* A failed supervisor must not pin the room or re-enable this connection. */ }
            }
          }
        }
        slot.run = undefined;
        room.run = undefined;
        room.round++;
        resetReady(room);
      }
    });
    if (!run.report) run.loading.abort(new RoomError(reason));
    return run.closing;
  }
}
