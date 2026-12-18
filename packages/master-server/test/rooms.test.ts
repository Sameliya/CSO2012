import { expect, test } from "bun:test";
import {
  Rooms, type DedicatedHost, type HostFinish, type HostLoad, type HostReady,
  type HostRelease, type HostReleased, type RoomOptions, type RetireReason,
} from "../src/rooms.ts";
import type { Match, PlayerScore } from "../src/economy.ts";

function ready(command: HostLoad): HostReady {
  const { matchId, instanceId, modeId, mapId, botCount, difficulty } = command;
  return { type: "ready", sequence: 1, matchId, instanceId, modeId, mapId, botCount, difficulty };
}

function report(command: HostLoad): HostFinish {
  return {
    type: "finished", sequence: 2, matchId: command.matchId, instanceId: command.instanceId,
    scores: command.members.map(characterId => ({ characterId, won: true, kills: 3, deaths: 1 })),
  };
}

function released(command: HostRelease): HostReleased {
  return { type: "released", sequence: 3, matchId: command.matchId, instanceId: command.instanceId };
}

// Exercise the control contract only. No sockets, engine, players or PG writes.
class TestHost implements DedicatedHost {
  readonly loads: HostLoad[] = [];
  readonly releases: HostRelease[] = [];
  readonly retired: RetireReason[] = [];
  readonly requested = Promise.withResolvers<HostLoad>();
  readonly releasing = Promise.withResolvers<HostRelease>();
  readonly address = "127.0.0.1";
  loadAction: DedicatedHost["load"] = async command => ready(command);
  releaseAction: DedicatedHost["release"] = async command => released(command);
  constructor(readonly instanceId = "ds-1", readonly port = 27015, readonly modes: (3 | 24)[] = [24, 3]) {}
  load(command: HostLoad, signal: AbortSignal) {
    this.loads.push(command);
    this.requested.resolve(command);
    return this.loadAction(command, signal);
  }
  release(command: HostRelease, signal: AbortSignal) {
    this.releases.push(command);
    this.releasing.resolve(command);
    return this.releaseAction(command, signal);
  }
  retire(reason: RetireReason) { this.retired.push(reason); }
}

class Records {
  registered: Match[] = [];
  reports: { matchId: string; instanceId: string; scores: PlayerScore[] }[] = [];
  async registerMatch(match: Match) { this.registered.push(match); }
  async settle(matchId: string, instanceId: string, scores: PlayerScore[]) {
    this.reports.push({ matchId, instanceId, scores });
    return [];
  }
}

async function solo(options: RoomOptions = {}) {
  const records = new Records();
  const rooms = new Rooms({ economy: records, ...options });
  const host = new TestHost();
  const events = rooms.attach(host);
  const { roomId, round } = rooms.create(1);
  await rooms.chat(roomId, 1, "/bot 9 7", round);
  return { rooms, host, events, records, roomId, round };
}

test("the verified roster, map and numeric BOT settings are the only host input", async () => {
  const { rooms, host, events, roomId, records, round } = await solo();
  expect(rooms.view(roomId)).toMatchObject({ modeId: 24, mapId: 115, capacity: 16, difficulty: 7, botCount: 9 });
  const changes = await rooms.chat(roomId, 1, "/bot 0", round);
  expect(changes).toMatchObject({ type: "bots", room: { botCount: 0, difficulty: 7 } });
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("need_opponent");
  expect(host.loads).toHaveLength(0);
  await rooms.chat(roomId, 1, "/bot 1", round);
  const chat = await rooms.chat(roomId, 1, "/start", round);
  const request = host.loads[0]!;
  expect(request.matchId).toMatch(/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/);
  expect(request).toEqual({
    type: "load", sequence: 1, members: [1], matchId: request.matchId, instanceId: "ds-1",
    modeId: 24, mapId: 115, capacity: 16, mapName: "bzm_bigtree", botCount: 1, difficulty: 7,
  });
  expect(chat).toEqual({ type: "started", matchId: request.matchId });
  expect(rooms.target(roomId, 1, request.matchId)).toEqual({
    matchId: request.matchId, instanceId: "ds-1", address: "127.0.0.1", port: 27015,
  });
  await events.finished(report(request));
  expect(records.registered).toHaveLength(1);
  expect(records.reports).toHaveLength(1);
  expect(rooms.view(roomId)).toMatchObject({ phase: "waiting", round: 2, members: [{ characterId: 1, ready: false }] });
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("stale_round");
  await expect(rooms.chat(roomId, 1, "/bot 0", round)).rejects.toThrow("stale_round");
  const next = await rooms.start(roomId, 1, 2);
  expect(next).not.toBe(request.matchId);
  expect(host.loads[1]!.botCount).toBe(1);
  await expect(events.finished(report(request))).rejects.toThrow("stale_report");
  await rooms.leave(roomId, 1);
  expect(host.releases.map(r => r.reason)).toEqual(["finished", "empty"]);
  expect(rooms.list()).toEqual([]);
});

test("permissions, readiness, membership, command parsing and snapshots", async () => {
  const rooms = new Rooms();
  for (const bad of [0, -1, 1.5, NaN, 2147483648]) expect(() => rooms.create(bad)).toThrow("invalid_character");
  expect(() => rooms.create(1, 24, 5)).toThrow("unsupported_map");
  const { roomId, round } = rooms.create(1);
  const snapshot = rooms.join(roomId, 2);
  snapshot.members.length = 0;
  expect(rooms.view(roomId).members).toHaveLength(2);
  expect(() => rooms.create(2)).toThrow("already_in_room");
  expect(() => rooms.ready(roomId, 3, true)).toThrow("not_in_room");
  expect(() => rooms.configure(roomId, 2, 3, 5)).toThrow("not_owner");
  await expect(rooms.chat(roomId, 3, "/bot 2", round)).rejects.toThrow("not_in_room");
  await expect(rooms.chat(roomId, 2, "/bot 3", round)).rejects.toThrow("not_owner");
  await expect(rooms.chat(roomId, 2, "/start", round)).rejects.toThrow("not_owner");
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("not_ready");
  expect(await rooms.chat(roomId, 2, "开局吧！", round)).toEqual({ type: "chat", text: "开局吧！" });
  for (const bad of ["/bot", "/bot -1", "/bot +1", "/bot 1.0", "/bot 01", "/bot 3 8",
    "/bot 1 2 3", "/bot 9;quit", "/quit", "/start now", "/bot 999999"]) {
    await expect(rooms.chat(roomId, 1, bad, round)).rejects.toThrow("invalid_command");
  }
  for (const bad of ["/bot 1\nquit", "/bot 1\0", "  ", "X".repeat(1025)]) {
    await expect(rooms.chat(roomId, 1, bad, round)).rejects.toThrow("invalid_chat");
  }
  expect(rooms.view(roomId).botCount).toBe(0);
  rooms.ready(roomId, 2, true);
  await rooms.chat(roomId, 1, "/bot 3 0", round);
  expect(rooms.view(roomId).members[1]?.ready).toBe(false);
  rooms.ready(roomId, 2, true);
  await rooms.chat(roomId, 1, "/bot 3 0", round);
  expect(rooms.join(roomId, 2).members[1]?.ready).toBe(true);
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("host_unavailable");
  expect(rooms.view(roomId).phase).toBe("waiting");
  expect(rooms.configure(roomId, 1, 3, 5).members[1]?.ready).toBe(false);
  expect((await rooms.leave(roomId, 1))?.ownerId).toBe(2);
  expect((await rooms.chat(roomId, 2, "/bot 5", round)).type).toBe("bots");
});

test("only compatible instances are eligible, both map limits include reserved bots", async () => {
  const rooms = new Rooms();
  const host = new TestHost("classic", 27015, [3]);
  rooms.attach(host);
  const { roomId, round } = rooms.create(1);
  await rooms.chat(roomId, 1, "/bot 15", round);
  expect(() => rooms.join(roomId, 2)).toThrow("room_full");
  await expect(rooms.chat(roomId, 1, "/bot 16", round)).rejects.toThrow("room_full");
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("host_unavailable");
  rooms.configure(roomId, 1, 3, 5);
  await rooms.chat(roomId, 1, "/bot 31 3", round);
  await expect(rooms.chat(roomId, 1, "/bot 32", round)).rejects.toThrow("room_full");
  expect(() => rooms.configure(roomId, 1, 24, 115)).toThrow("room_full");
  expect(() => rooms.configure(roomId, 1, 3, 115)).toThrow("unsupported_map");
  await rooms.start(roomId, 1, round);
  expect(host.loads[0]).toMatchObject({ botCount: 31, modeId: 3, mapId: 5, mapName: "de_dust2", capacity: 32 });
  await rooms.leave(roomId, 1);
});

test("concurrent starts lease one instance and one match until release; no early target", async () => {
  const { rooms, host, events, records, roomId, round } = await solo();
  const pending = Promise.withResolvers<HostReady>();
  host.loadAction = () => pending.promise;
  const second = rooms.create(2);
  await rooms.chat(second.roomId, 2, "/bot 1", second.round);
  const starts = Array.from({ length: 8 }, () => rooms.start(roomId, 1, round));
  const request = await host.requested.promise;
  expect(rooms.view(roomId).phase).toBe("loading");
  await expect(rooms.start(second.roomId, 2, second.round)).rejects.toThrow("host_unavailable");
  expect(() => rooms.target(roomId, 1, request.matchId)).toThrow("not_joinable");
  expect(() => rooms.ready(roomId, 1, false)).toThrow("room_locked");
  await expect(rooms.chat(roomId, 1, "/bot 0", round)).rejects.toThrow("room_locked");
  await expect(events.finished(report(request))).rejects.toThrow("not_joinable");
  pending.resolve(ready(request));
  expect(new Set(await Promise.all(starts))).toEqual(new Set([request.matchId]));
  expect(await rooms.start(roomId, 1, round)).toBe(request.matchId);
  expect(host.loads).toHaveLength(1);
  expect(records.registered).toHaveLength(1);
  const unloading = Promise.withResolvers<HostReleased>();
  host.releaseAction = () => unloading.promise;
  const first = events.finished(report(request));
  const repeat = events.finished(report(request));
  const release = await host.releasing.promise;
  expect(rooms.view(roomId).phase).toBe("releasing");
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("room_locked");
  await expect(rooms.start(second.roomId, 2, second.round)).rejects.toThrow("host_unavailable");
  const conflict = report(request);
  conflict.scores[0]!.kills++;
  await expect(events.finished(conflict)).rejects.toThrow("report_conflict");
  unloading.resolve(released(release));
  await Promise.all([first, repeat]);
  expect(host.releases).toHaveLength(1);
  expect(records.reports).toHaveLength(1);
  host.loadAction = async command => ready(command);
  host.releaseAction = async command => released(command);
  await rooms.start(second.roomId, 2, second.round);
  expect(host.loads).toHaveLength(2);
  await events.disconnected();
});

test("departures in loading and play transfer permission without replacing the instance or roster", async () => {
  const { rooms, host, events, roomId, round, records } = await solo();
  rooms.join(roomId, 4);
  rooms.join(roomId, 2);
  rooms.ready(roomId, 4, true);
  rooms.ready(roomId, 2, true);
  const pending = Promise.withResolvers<HostReady>();
  host.loadAction = () => pending.promise;
  const boot = rooms.start(roomId, 1, round);
  const command = await host.requested.promise;
  expect((await rooms.leave(roomId, 1))?.ownerId).toBe(4);
  pending.resolve(ready(command));
  const id = await boot;
  const destination = rooms.target(roomId, 2, id);
  expect(() => rooms.target(roomId, 1, id)).toThrow("not_in_room");
  expect(() => rooms.join(roomId, 8)).toThrow("room_locked");
  expect((await rooms.leave(roomId, 4))?.ownerId).toBe(2);
  expect(rooms.target(roomId, 2, id)).toEqual(destination);
  expect(rooms.join(roomId, 1).ownerId).toBe(2);
  expect(rooms.target(roomId, 1, id)).toEqual(destination);
  await expect(rooms.start(roomId, 1, round)).rejects.toThrow("not_owner");
  expect(() => rooms.transfer(roomId, 1, 1)).toThrow("not_owner");
  expect(() => rooms.transfer(roomId, 2, 4)).toThrow("not_in_room");
  expect(rooms.transfer(roomId, 2, 1).ownerId).toBe(1);
  expect(rooms.target(roomId, 2, id)).toEqual(destination);
  expect(rooms.transfer(roomId, 1, 2).ownerId).toBe(2);
  expect(host.releases).toHaveLength(0);
  expect(records.registered[0]?.members).toEqual([1, 4, 2]);
  expect(host.loads).toHaveLength(1);
  const event = report(command);
  await expect(events.finished({ ...event, scores: event.scores.slice(1) })).rejects.toThrow("invalid_report");
  await expect(events.finished({ ...event, scores: [event.scores[0]!, ...event.scores.slice(0,2)] })).rejects.toThrow("invalid_report");
  await expect(events.finished({ ...event, instanceId: "other" })).rejects.toThrow("stale_report");
  expect(rooms.view(roomId).phase).toBe("joinable");
  await events.finished(event);
  expect(records.reports[0]?.scores.map(row => row.characterId)).toEqual([1,2,4]);
  expect(rooms.view(roomId).ownerId).toBe(2);
});

test("instance identity, address, capabilities and connection binding are checked", async () => {
  const { rooms, host, events, roomId, round } = await solo();
  expect(() => rooms.attach(new TestHost("ds-1", 27016))).toThrow("duplicate_instance");
  expect(() => rooms.attach(new TestHost("ds-2"))).toThrow("duplicate_endpoint");
  expect(() => rooms.attach(new TestHost("ds-2", -1))).toThrow("invalid_endpoint");
  expect(() => rooms.attach(new TestHost("ds-2", 27016, []))).toThrow("invalid_host");
  expect(() => rooms.attach(new TestHost("ds-2", 27016, [24,24]))).toThrow("invalid_host");
  expect(() => rooms.attach(new TestHost("bad\nidentifier"))).toThrow("invalid_instance");
  const other = rooms.attach(new TestHost("ds-2", 27016, [3]));
  await rooms.start(roomId, 1, round);
  await expect(other.finished(report(host.loads[0]!))).rejects.toThrow("stale_report");
  await events.disconnected();
  expect(rooms.view(roomId)).toMatchObject({ phase: "waiting", round: 2 });
  const replacement = new TestHost();
  const replacementEvents = rooms.attach(replacement);
  const id = await rooms.start(roomId, 1, 2);
  await events.disconnected();
  await expect(events.finished(report(replacement.loads[0]!))).rejects.toThrow("stale_report");
  expect(rooms.target(roomId, 1, id).instanceId).toBe("ds-1");
  await replacementEvents.finished(report(replacement.loads[0]!));
});

test("load failure and wrong acknowledgement cannot register a match", async () => {
  const { rooms, host, records, roomId } = await solo();
  host.loadAction = async () => { throw new Error("offline"); };
  await expect(rooms.start(roomId, 1, 1)).rejects.toThrow("load_failed");
  expect(host.releases[0]?.reason).toBe("load_failed");
  host.loadAction = async command => ({ ...ready(command), matchId: crypto.randomUUID() });
  await expect(rooms.start(roomId, 1, 2)).rejects.toThrow("invalid_host_reply");
  host.loadAction = async command => ({ ...ready(command), botCount: 0 });
  await expect(rooms.start(roomId, 1, 3)).rejects.toThrow("invalid_host_reply");
  expect(records.registered).toHaveLength(0);
  expect(rooms.view(roomId).phase).toBe("waiting");
  expect(host.releases).toHaveLength(3);
});

test("late load completion after timeout cannot affect the next lease", async () => {
  const { rooms, host, records, roomId, events } = await solo({ loadTimeoutMs: 30 });
  const pending = Promise.withResolvers<HostReady>();
  const signal = Promise.withResolvers<AbortSignal>();
  host.loadAction = (_, cancellation) => { signal.resolve(cancellation); return pending.promise; };
  await expect(rooms.start(roomId, 1, 1)).rejects.toThrow("load_timeout");
  expect((await signal.promise).aborted).toBe(true);
  expect(host.releases).toHaveLength(1);
  host.loadAction = async command => ready(command);
  const next = await rooms.start(roomId, 1, 2);
  pending.resolve(ready(host.loads[0]!));
  await Promise.resolve();
  expect(records.registered.map(row => row.matchId)).toEqual([next]);
  expect(rooms.target(roomId, 1, next).instanceId).toBe("ds-1");
  await events.disconnected();
});

test("last player leaving or a disconnected host interrupts an unresponsive load", async () => {
  for (const reason of ["empty", "disconnected"]) {
    const { rooms, host, events, records, roomId } = await solo();
    host.loadAction = () => new Promise(() => {});
    const result = rooms.start(roomId, 1, 1).catch((err: Error) => err.message);
    await host.requested.promise;
    if (reason === "empty") await rooms.leave(roomId, 1);
    else await events.disconnected();
    expect(await result).toBe(reason);
    expect(rooms.list()).toHaveLength(reason === "empty" ? 0 : 1);
    expect(host.releases).toHaveLength(reason === "empty" ? 1 : 0);
    expect(records.reports).toHaveLength(0);
  }
});

test("missing or mismatched release ack quarantines the instance", async () => {
  for (const hang of [true, false]) {
    const { rooms, host, events, roomId } = await solo({ releaseTimeoutMs: 30 });
    host.releaseAction = async command => hang ? new Promise(() => {}) : { ...released(command), instanceId: "wrong" };
    await rooms.start(roomId, 1, 1);
    await events.finished(report(host.loads[0]!));
    expect(rooms.view(roomId).phase).toBe("waiting");
    expect(host.retired).toEqual([hang ? "release_timeout" : "invalid_host_reply"]);
    await expect(rooms.start(roomId, 1, 2)).rejects.toThrow("host_unavailable");
  }
});

test("registration and settlement failures leave no pinned room or reusable report", async () => {
  const { rooms, host, events, records, roomId } = await solo({ settlementTimeoutMs: 30 });
  records.registerMatch = async () => { throw new Error("db unavailable"); };
  await expect(rooms.start(roomId, 1, 1)).rejects.toThrow("registration_failed");
  records.registerMatch = async value => { records.registered.push(value); };
  records.settle = async () => { throw new Error("db error"); };
  await rooms.start(roomId, 1, 2);
  const event = report(host.loads[1]!);
  await expect(events.finished(event)).rejects.toThrow("settlement_failed");
  await expect(events.finished(event)).rejects.toThrow("stale_report");
  records.settle = () => new Promise(() => {});
  await rooms.start(roomId, 1, 3);
  await expect(events.finished(report(host.loads[2]!))).rejects.toThrow("settlement_timeout");
  expect(host.releases).toHaveLength(3);
  expect(rooms.view(roomId)).toMatchObject({ phase: "waiting", round: 4 });
});

test("last player leaves before the load is sent, the unused lease is recovered", async () => {
  const { rooms, host, roomId } = await solo();
  const opening = rooms.start(roomId, 1, 1).catch((e: Error) => e.message);
  await rooms.leave(roomId, 1);
  expect(await opening).toBe("empty");
  expect(host.loads).toHaveLength(0);
  expect(host.releases).toHaveLength(0);
  const replacement = rooms.create(1);
  await rooms.chat(replacement.roomId, 1, "/bot 9", replacement.round);
  const id = await rooms.start(replacement.roomId, 1, replacement.round);
  expect(host.loads[0]?.matchId).toBe(id);
  await rooms.leave(replacement.roomId, 1);
});

test("a rejected cleanup and a throwing process supervisor cannot pin the room", async () => {
  const { rooms, host, events, roomId } = await solo();
  host.releaseAction = async () => { throw new Error("offline"); };
  host.retire = code => { host.retired.push(code); throw new Error("reaper unavailable"); };
  await rooms.start(roomId, 1, 1);
  await events.finished(report(host.loads[0]!));
  expect(host.retired).toEqual(["release_failed"]);
  expect(rooms.view(roomId).phase).toBe("waiting");
  await expect(rooms.start(roomId, 1, 2)).rejects.toThrow("host_unavailable");
});

test("malformed scores and old sequence numbers are not accepted as a trusted outcome", async () => {
  const { rooms, host, events, records, roomId } = await solo();
  const id = await rooms.start(roomId, 1, 1);
  const event = report(host.loads[0]!);
  const score = event.scores[0]!;
  for (const invalid of [{ ...score, characterId: 99 }, { ...score, kills: -1 },
    { ...score, kills: 0.2 }, { ...score, deaths: 65536 }, { ...score, won: "yes" as unknown as boolean }]) {
    await expect(events.finished({ ...event, scores: [invalid] })).rejects.toThrow("invalid_report");
  }
  await expect(events.finished({ ...event, sequence: 1 } as unknown as HostFinish)).rejects.toThrow("stale_report");
  expect(rooms.target(roomId, 1, id).matchId).toBe(id);
  await events.disconnected();
  expect(records.reports).toHaveLength(0);
});
