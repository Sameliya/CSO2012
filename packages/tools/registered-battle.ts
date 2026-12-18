import type { SQL } from "bun";
import { Accounts, isRegistration, RegistrationLimit, type Registration } from "../master-server/src/accounts.ts";
import { Economy } from "../master-server/src/economy.ts";
import { Lobby } from "../master-server/src/lobby.ts";
import { readPreparation } from "../master-server/src/registered-commerce.ts";
import { createRegisteredRoom, type BattleKitMask } from "../master-server/src/registered-room.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { listenBattle, type ConnectedBattleLink } from "./battle-link.ts";
import type { BattleConfig } from "./battle-server.ts";
import { bounded, RemoteSeat, type SessionMode } from "./battle-session.ts";
import { relay, supervised, type Result, type Seat } from "./duo-play.ts";

type Room = ReturnType<typeof createRegisteredRoom>;
type Profile = Awaited<ReturnType<Room["profile"]>>;
type Receipt = NonNullable<Awaited<ReturnType<Room["run"]>>["receipts"][number]>;
type Check = {
  mode: Exclude<SessionMode, "network">;
  entryTimeoutMs?: number;
  clients(invites: readonly [string, string], signal: AbortSignal): Promise<void>;
};
const seats = [1, 2] as const;
const authAttempts = 12;

function requireBattle(ok: unknown, message: string): asserts ok {
  if (!ok) throw new Error("Account battle " + message);
}

export function accountStart(seat: Seat, mode: SessionMode) {
  return Buffer.from("CSO2012-A1/" + seat + "/" + mode, "ascii");
}

function accountInput(packet: Buffer): { action: 1 | 2 | 3; input: Registration } | undefined {
  const action = packet[0], nameSize = packet[1]!, passwordSize = packet[2]!;
  requireBattle(packet.length === 51, "invalid account frame size");
  if (action === 0) {
    requireBattle(packet.subarray(1).every(byte => byte === 0), "invalid cancellation frame");
    return undefined;
  }
  requireBattle((action === 1 || action === 2 || action === 3) && nameSize >= 4 && nameSize <= 16 &&
    passwordSize >= 8 && passwordSize <= 32 &&
    packet.subarray(3 + nameSize, 19).every(byte => byte === 0) &&
    packet.subarray(19 + passwordSize).every(byte => byte === 0), "invalid account frame");
  const input = { username: packet.toString("latin1", 3, 3 + nameSize),
    password: packet.toString("latin1", 19, 19 + passwordSize) };
  requireBattle(isRegistration(input), "invalid account fields");
  return { action, input };
}

function profileFields({ balance, xp, boxes, chips }: Profile) {
  requireBattle([balance, boxes, chips].every(value => Number.isSafeInteger(value) && value >= 0) &&
    /^(?:0|[1-9]\d{0,18})$/.test(xp), "invalid stored balance");
  return balance + "/" + xp + "/" + boxes + "/" + chips;
}

async function playerProfile(room: Room, seat: Seat) {
  return Buffer.from("CSO2012-P1/" + seat + "/" + profileFields(await room.profile(seat)), "ascii");
}

function settled(seat: Seat, receipt: Receipt) {
  requireBattle(Number.isSafeInteger(receipt.points) && receipt.points > 0 &&
    Number.isSafeInteger(receipt.experience) && receipt.experience > 0, "invalid stored receipt");
  return Buffer.from("CSO2012-R1/" + seat + "/" + receipt.points + "/" + receipt.experience +
    "/" + profileFields(receipt), "ascii");
}

class SignInStopped extends Error {}

async function prepare(seat: Seat, link: ConnectedBattleLink, room: Room, signal: AbortSignal) {
  const commerce = room.openPreparation(seat);
  for (let seq = 1; ; seq++) {
    signal.throwIfAborted();
    const frame = await link.read();
    const release = link.holdInput();
    const request = readPreparation(frame, seq);
    if (request.op === 0) throw new SignInStopped("preparation canceled");
    const body = await commerce.respond(request, signal) ?? await playerProfile(room, seat);
    signal.throwIfAborted();
    if (request.op !== 1) release();
    await link.send(Buffer.concat([frame.subarray(0, 4), body]));
    if (request.op === 1) return release;
  }
}

async function signIn(seat: Seat, link: ConnectedBattleLink, mode: SessionMode, room: Room,
                      accounts: Accounts, registrations: RegistrationLimit, signal: AbortSignal) {
  await link.send(accountStart(seat, mode));
  for (let attempt = 0; attempt <= authAttempts; attempt++) {
    signal.throwIfAborted();
    const packet = await link.read();
    let request: ReturnType<typeof accountInput>;
    try { request = accountInput(packet); }
    finally { packet.fill(0); }
    if (!request) throw new SignInStopped("sign-in canceled");
    const { action, input } = request;
    let status: 0 | 1 | 2 | 3 | 4 | 5;
    try {
      signal.throwIfAborted();
      if (attempt === authAttempts) status = 3;
      else if (action !== 2) status = await room.login(seat, input);
      else if (!registrations.enter()) status = 3;
      else {
        try { status = await accounts.register(input) ? 0 : 1; }
        catch { status = 4; }
        finally { registrations.leave(); }
      }
    } finally {
      input.password = "";
    }
    signal.throwIfAborted();
    let profile: Buffer | undefined;
    if (action !== 2 && status === 0) {
      try {
        profile = await playerProfile(room, seat);
      } catch {
        await link.send(Buffer.of(action, 4));
        throw new Error("Account battle could not read the signed-in profile");
      }
    }
    signal.throwIfAborted();
    const release = action === 3 && profile ? link.holdInput() : undefined;
    await link.send(Buffer.of(action, status));
    if (profile) {
      release?.();
      await link.send(profile);
      if (action === 3) return prepare(seat, link, room, signal);
      return;
    }
  }
  throw new SignInStopped("sign-in attempt limit");
}

// The two views must describe a single world tick and scoreboard. The
// infection bit is per seat. Result bits and the roster come from the world.
export class RegisteredRounds {
  private entered = 0;
  private round = 1;
  private winner = 0;
  private tick = 0;
  private ct = 0;
  private t = 0;
  private finished = false;
  private roster = 7;
  private readonly grants: { seat: number; round: number; tick: number }[] = [];
  private readonly equipped = [0, 0];
  private readonly departed = [0, 0];
  private summarized = 0;

  constructor(private readonly kitMask: BattleKitMask = 0) {}

  worldRecord(line: string) {
    if (line.startsWith("Pair: entered")) {
      requireBattle(this.entered < 2 && this.tick === 0 &&
        line === `Pair: entered slot=${this.entered + 1} pending=${1 - this.entered}`,
      "native player identity did not match its original seat");
      this.entered++;
      return;
    }
    requireBattle(this.entered === 2 && this.kitMask, "unexpected world equipment record");
    const grant = /^World kit: seat=([12]) round=([1-9]|1[0-3]) tick=([1-9]\d{0,5}) weapon=26 clip=7 reserve=70$/.exec(line);
    if (grant) {
      const seat = Number(grant[1]) - 1, round = Number(grant[2]), tick = Number(grant[3]);
      requireBattle(!this.finished && !this.summarized && (this.kitMask & 1 << seat) &&
        tick > this.tick && !this.grants.some(entry => entry.seat === seat), "invalid world equipment grant");
      this.grants.push({ seat, round, tick });
      return;
    }
    const total = /^World kit: seat=([12]) equipped=(0|[1-9]|1[0-3]) pickups=(0|[1-9]|1[0-3])$/.exec(line);
    requireBattle(total && this.tick && !this.grants.length, "invalid world equipment record");
    const seat = Number(total[1]) - 1, bit = 1 << seat;
    const equipped = Number(total[2]), pickups = Number(total[3]);
    const authorized = !!(this.kitMask & bit);
    const leftRound = this.departed[seat] || (this.finished ? 0 : this.round);
    requireBattle(!(this.summarized & bit) && equipped === this.equipped[seat] &&
      (authorized ? equipped >= (leftRound ? leftRound - 1 : 13) &&
        pickups >= equipped && pickups <= equipped + Number(leftRound > equipped) : pickups === 0),
    "inconsistent world equipment totals");
    this.summarized |= bit;
  }

  observe(seats: readonly Seat[], frames: readonly Buffer[]) {
    const roster = seats.reduce((mask, seat) => mask | 1 << (seat - 1), 4);
    const initial = frames[0];
    requireBattle(this.entered === 2 && initial && initial.length >= 28 && frames.length === seats.length &&
      !this.finished && !this.summarized, "missing world frame or native players");
    const tick = initial.readUInt32LE(12), round = initial.readUInt32LE(16);
    const result = initial.readUInt32LE(20) & 14;
    requireBattle((seats.length === 2 ? seats[0] === 1 && seats[1] === 2 :
      seats.length === 1 && (seats[0] === 1 || seats[0] === 2)) &&
      (this.tick ? (roster & this.roster) === roster : roster === 7) && tick > this.tick &&
      frames.every(frame => frame.length >= 28 &&
      frame.readUInt32LE(12) === tick && frame.readUInt32LE(16) === round &&
      (frame.readUInt32LE(20) & 14) === result && frame.readUInt32LE(24) === roster),
    "world roster or round disagrees across seats");
    const winner = result & 6;
    for (const seat of [0, 1]) {
      const bit = 1 << seat;
      if ((this.roster & bit) && !(roster & bit)) this.departed[seat] = this.round;
    }
    if (round !== this.round) {
      requireBattle(round === this.round + 1 && round <= 13 && this.winner && !winner,
        "missing world round reset");
      this.round = round;
      this.winner = 0;
    }
    requireBattle(winner !== 4 && (!this.winner || winner === this.winner), "invalid world round score");
    for (const { seat, round: grantedRound, tick: grantedTick } of this.grants) {
      requireBattle((roster & 1 << seat) && grantedRound === round && grantedTick <= tick &&
        this.equipped[seat]! + 1 === round, "world equipment grant disagrees with seat or round");
      this.equipped[seat] = round;
    }
    this.grants.length = 0;
    if (result & 8) {
      requireBattle(round === 13 && this.winner && this.ct + this.t === 13, "missing world finish evidence");
      this.finished = true;
    }
    if (winner && !this.winner) {
      requireBattle(seats.every(seat => !(this.kitMask & 1 << (seat - 1)) || this.equipped[seat - 1] === round),
        "scored round lacks authorized world equipment");
      this.winner = winner;
      if (winner === 6) this.ct++;
      else this.t++;
    }
    this.tick = tick;
    this.roster = roster;
  }

  verify(outcome: Result) {
    requireBattle(this.entered === 2 && this.tick && outcome.ended === this.finished &&
      outcome.ct === this.ct && outcome.t === this.t && outcome.remaining ===
      (this.finished ? Number(!!(this.roster & 1)) + Number(!!(this.roster & 2)) : 0),
      "world final score disagrees with round evidence");
    requireBattle(this.summarized === (this.kitMask ? 3 : 0) && !this.grants.length, "missing world equipment totals");
  }
}

export async function requireBattlePreflight(db: SQL, port?: number) {
  const [instance] = await db`SELECT current_user AS role, inet_server_port() AS port,
    inet_server_addr()::text AS host, current_setting('data_directory') AS folder`;
  requireBattle(instance?.role === "preflight" && instance.host === "127.0.0.1/32" &&
    (port === undefined || instance.port === port) &&
    /[\\/]cso2012-check-[0-9a-f]{32}[\\/]data$/i.test(instance.folder), "requires a temporary PostgreSQL check");
}

export async function serveRegisteredBattle(db: SQL, config: BattleConfig, signal?: AbortSignal, check?: Check) {
  signal?.throwIfAborted();
  const entryTimeout = check ? check.entryTimeoutMs ?? 125_000 : 180_000;
  if (check) {
    requireBattle(config.host === "127.0.0.1" && config.port === 0 &&
      ["both", "check", "probe"].includes(check.mode), "requires loopback and an automatic check mode");
    requireBattle(Number.isInteger(entryTimeout) && entryTimeout > 0 && entryTimeout <= 180_000, "invalid check entry timeout");
    await requireBattlePreflight(db);
  } else requireBattle(process.stdout.isTTY, "requires an interactive local console");
  const accounts = new Accounts(db);
  requireBattle(await accounts.ready(), "database is not available");
  const economy = new Economy(db);
  const lobby = new Lobby({ accounts, economy, rooms: new Rooms({ economy }) });
  const room = createRegisteredRoom(db, lobby);
  const registrations = new RegistrationLimit();
  const mode = check?.mode ?? "network";
  const stop = new AbortController();
  const abort = () => stop.abort(signal?.reason);
  signal?.addEventListener("abort", abort, { once: true });
  const listener = await listenBattle(config.host, config.port, check ? 25_000 : 180_000, "account")
    .catch(async error => {
      signal?.removeEventListener("abort", abort);
      await room.close();
      throw error;
    });
  stop.signal.addEventListener("abort", () => {
    listener.close();
    void room.close().catch(() => {});
  }, { once: true });
  let clients: Promise<void> | undefined;
  let signingIn: ReturnType<typeof signIn>[] = [];
  const remote: RemoteSeat[] = [];
  let started = false;
  try {
    signal?.throwIfAborted();
    if (check) {
      clients = check.clients(listener.invites, stop.signal);
      void clients.catch(error => stop.abort(error));
    } else {
      console.log("生命之树 · 账号双人房。请用 Join-CSO2012.exe 加入，仅使用本服专用账号。");
      console.log("邀请三分钟有效，每人只能用一次。请私下交给对应的玩家。");
      for (const seat of seats) console.log("玩家 " + seat + "  " + listener.invites[seat - 1]);
    }
    const links = await listener.connected;
    stop.signal.throwIfAborted();
    const departures = links.map(link => link.closed.then(() => { throw new SignInStopped("peer left sign-in"); }));
    const entry = new AbortController();
    const entering = AbortSignal.any([entry.signal, stop.signal]);
    signingIn = seats.map(seat => signIn(seat, links[seat - 1]!, mode, room, accounts, registrations, entering));
    const prepared = await bounded(Promise.race([Promise.all(signingIn), ...departures]), entryTimeout, "account sign-in")
      .finally(() => entry.abort());
    stop.signal.throwIfAborted();
    const result = await room.run(async (owner, guest, leave, roomSignal, kitMask) => {
      const activeSignal = AbortSignal.any([stop.signal, roomSignal]);
      activeSignal.throwIfAborted();
      try { for (const release of prepared) release?.(); }
      catch { throw new SignInStopped("peer left preparation"); }
      started = true;
      const one = new RemoteSeat(1, links[0], mode, true, kitMask), two = new RemoteSeat(2, links[1], mode, true, kitMask);
      remote.push(one, two);
      const expected = mode === "both" ? 2 : mode === "check" ? 1 : undefined;
      const evidence = new RegisteredRounds(kitMask);
      const outcome = await supervised(mode, (launch, active) =>
        relay(launch("world"), { 1: one, 2: two }, expected, owner, guest, leave, active,
          (online, frames) => evidence.observe(online, frames)), activeSignal, { kitMask, worldRecord(line) {
        evidence.worldRecord(line);
        if (check && line.startsWith("World kit:")) console.log(line);
      } });
      evidence.verify(outcome);
      return outcome;
    });
    const receipts = result.receipts.map((receipt, index) => receipt &&
      bounded(links[index]!.send(settled(seats[index]!, receipt)), 6000, "settlement delivery"));
    const sent = await Promise.allSettled(receipts);
    if (sent.some(write => write.status === "rejected"))
      console.warn("到账回执发送未完成，可重新登录查看余额。");
    listener.close();
    if (clients) await bounded(clients, 10_000, "account clients");
    return result;
  } catch (error) {
    if (signal?.aborted) signal.throwIfAborted();
    if (stop.signal.aborted) stop.signal.throwIfAborted();
    if (!started && (error instanceof SignInStopped || (error instanceof Error &&
      ["Battle invitation expired", "Battle seat disconnected before pairing",
        "Battle timeout at account sign-in"].includes(error.message)))) {
      listener.close();
      if (clients) await bounded(clients, 10_000, "account clients");
      return undefined;
    }
    throw error;
  } finally {
    signal?.removeEventListener("abort", abort);
    listener.close();
    stop.abort();
    await Promise.allSettled([...remote.map(seat => seat.end()), ...signingIn, clients]);
    await room.close();
  }
}
