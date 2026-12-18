import assert from "node:assert/strict";
import type { SQL } from "bun";
import { RoomError, type DedicatedHost } from "../master-server/src/rooms.ts";
import { playDuo, type Seat } from "./duo-play.ts";
import { playBattle, type BattleConfig } from "./battle-server.ts";
import { preparePair } from "./pair-lobby-check.ts";
import { assertPairLoad } from "./pair-room-check.ts";

type NetworkGame = { address: BattleConfig; options: Parameters<typeof playBattle>[1] };
type ConnectPair = Awaited<ReturnType<typeof preparePair>>;
type Pair = Awaited<ReturnType<ConnectPair>>;

async function runWindows(pair: Pair, check: boolean, both: boolean, signal: AbortSignal, game?: NetworkGame) {
  signal.throwIfAborted();
  await pair.started();
  signal.throwIfAborted();
  const stop = game && new AbortController();
  const abort = () => {
    const { reason } = signal;
    // A last-seat departure still needs its final command forwarded to the world.
    if (pair.remaining() || !(reason instanceof RoomError && reason.message === "empty")) stop?.abort(reason);
  };
  if (stop) signal.addEventListener("abort", abort, { once: true });
  // The ordinary TCP listener expires after three idle minutes. Directory
  // reads share the departure queue, so a refresh can never eat a roster reply.
  let pending = Promise.resolve();
  const keepAlive = setInterval(() => {
    pending = pending.then(() => pair.refresh());
    void pending.catch(error => stop?.abort(error));
  }, 60_000);
  try {
    const leave = (seat: Seat) => {
      pending = pending.then(async () => {
        signal.throwIfAborted();
        await pair.leave(seat);
        // Removing the last member aborts the load with "empty". The world
        // must still receive that last command and drain its supervisors.
        if (pair.remaining()) signal.throwIfAborted();
      });
      return pending;
    };
    if (game) return await playBattle(game.address, game.options, pair.owner, pair.guest, leave, stop?.signal);
    return await playDuo(check, pair.owner, pair.guest, leave, both);
  } finally {
    signal.removeEventListener("abort", abort);
    clearInterval(keepAlive);
    await pending;
  }
}

// Only a private, temporary lobby can install this host. It never replies
// "ready" and therefore cannot advertise a target or create a scored match.
async function runRoom(pair: Pair, check: boolean, both: boolean, game?: NetworkGame) {
  const { rooms, roomId, owner, guest } = pair;
  const instanceId = "duo-2012";
  let match: string | undefined, active: ReturnType<typeof runWindows> | undefined;
  let released = false, retired = false;
  const host: DedicatedHost = {
    instanceId, address: "127.0.0.1", port: 27015, native2012: false, modes: [24],
    async load(load, signal) {
      assert(!active && !match && !retired && load.instanceId === instanceId);
      assertPairLoad(load, owner, guest);
      match = load.matchId;
      const room = rooms.view(roomId);
      assert(room.phase === "loading" && room.matchId === match && room.instanceId === instanceId);
      active = runWindows(pair, check, both, signal, game);
      const result = await active;
      assert.equal(result.remaining, pair.remaining());
      if (result.remaining) {
        signal.throwIfAborted();
        const current = rooms.view(roomId);
        assert(current.phase === "loading" && current.matchId === match && current.instanceId === instanceId);
        assert.throws(() => rooms.target(roomId, current.ownerId, load.matchId), /not_joinable/);
      }
      throw new RoomError("duo_done");
    },
    async release(command) {
      assert(!released && !retired && match && command.matchId === match && command.instanceId === instanceId);
      await active?.catch(() => {});
      released = true;
      return { type: "released", sequence: 3, instanceId, matchId: match };
    },
    retire() { retired = true; },
  };
  const events = rooms.attach(host);
  try {
    const round = rooms.view(roomId).round;
    const reason = await rooms.start(roomId, owner, round).catch(error => error);
    if (!active) throw reason;
    const outcome = await active;
    assert(match && released && !retired && reason instanceof RoomError &&
      reason.message === (outcome.remaining ? "duo_done" : "empty"));
    assert.equal(outcome.remaining, pair.remaining());
    if (check) assert(outcome.ended && outcome.remaining === (both ? 2 : 1) &&
      rooms.view(roomId).ownerId === (both ? owner : guest));
    await pair.finish();
    console.log("Duo TCP: temporary room closed, no rewards.", outcome);
    return match;
  } finally {
    await events.disconnected();
    await active?.catch(() => {});
  }
}

export async function startDuoRoom(db: SQL, check: boolean) {
  assert.equal(typeof check, "boolean");
  const connect = await preparePair(db);
  let first: { owner: number; guest: number; match: string } | undefined;
  // Reuse only the two temporary accounts. Close every room, TCP connection
  // and supervisor before the second independent preflight match starts.
  for (const both of check ? [false, true] : [false]) {
    const pair = await connect(check ? 170_000 : 1_900_000);
    try {
      const { owner, guest } = pair;
      if (both) assert(first && owner === first.owner && guest === first.guest);
      const match = await runRoom(pair, check, both);
      if (first) assert.notEqual(match, first.match);
      else first = { owner, guest, match };
    } finally { await pair.close(); }
  }
}

export async function startBattleRoom(db: SQL, check: boolean, address: BattleConfig) {
  const connect = await preparePair(db);
  const rounds: NetworkGame["options"][] = check ? [
    { automatic: true, mode: "probe", drop: 1 }, { automatic: true, mode: "probe", drop: 2 },
    { automatic: true, mode: "check" }, { automatic: true, mode: "both" },
  ] : [{ automatic: false, mode: "network" }];
  const used = new Set<string>();
  for (const options of rounds) {
    // The live window can wait three minutes for a second person before
    // the world even starts. Do not charge that time to the match budget.
    const pair = await connect(check ? 200_000 : 2_100_000);
    try {
      const id = await runRoom(pair, options.mode === "check" || options.mode === "both",
        options.mode === "both", { address, options });
      assert(!used.has(id));
      used.add(id);
    } finally { await pair.close(); }
  }
}
