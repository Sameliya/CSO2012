import type { SQL } from "bun";
import { isRegistration, type Registration } from "./accounts.ts";
import { BattleEconomy, battleInstance, battleProfile, battleRounds, type BattleReceipts } from "./battle-economy.ts";
import type { Lobby, LobbySession } from "./lobby.ts";
import { prepareArgument } from "./native-preparation.ts";
import { RegisteredCommerce } from "./registered-commerce.ts";
import { RoomError, Rooms, type DedicatedHost } from "./rooms.ts";
import { deagle } from "./rules.ts";
import { supportedSoloEquipment } from "./solo-round.ts";

const seats = [1, 2] as const;
const channel = 2;
const limits = { winLimit: battleRounds, killLimit: 0, timeLimit: 30, roundTime: 2 };
const deadline = 1_900_000;

export type BattleSeat = typeof seats[number];
export type BattleKitMask = 0 | 1 | 2 | 3;
export type BattleLoginStatus = 0 | 1 | 2 | 3 | 4 | 5;
export type BattleOutcome = { ended: boolean; ct: number; t: number; remaining: number };
export type RegisteredBattleResult = { matchId: string; outcome: BattleOutcome; receipts: BattleReceipts };
export type VerifiedBattle = (owner: number, guest: number, leave: (seat: BattleSeat) => Promise<void>,
  signal: AbortSignal, kitMask: BattleKitMask) => Promise<BattleOutcome>;

function check(ok: unknown, code: string): asserts ok {
  if (!ok) throw new RoomError(code);
}

function checkedOutcome(outcome: BattleOutcome, remaining: number): BattleOutcome {
  check(outcome && typeof outcome === "object" && Reflect.ownKeys(outcome).length === 4 &&
    ["ended", "ct", "t", "remaining"].every(key => Object.hasOwn(outcome, key)), "invalid_battle_result");
  const { ended, ct, t } = outcome;
  check(outcome.remaining === remaining && ended === (remaining > 0) &&
    Number.isInteger(ct) && Number.isInteger(t) && ct >= 0 && t >= 0 &&
    (ended ? ct + t === battleRounds : ct + t <= battleRounds), "invalid_battle_result");
  return { ended, ct, t, remaining };
}

class RegisteredRoom {
  private readonly rooms = new Rooms({ loadTimeoutMs: deadline, releaseTimeoutMs: deadline });
  private readonly economy: BattleEconomy;
  private readonly sessions = new Map<BattleSeat, LobbySession>();
  private readonly auth = new Map<BattleSeat, Promise<BattleLoginStatus>>();
  private readonly preparationSeats = new Set<BattleSeat>();
  private readonly lifetime = new AbortController();
  private running?: Promise<RegisteredBattleResult>;
  private closing?: Promise<void>;

  constructor(db: SQL, private readonly lobby: Lobby) {
    this.economy = new BattleEconomy(db);
  }

  async login(seat: BattleSeat, input: Registration): Promise<BattleLoginStatus> {
    if (!seats.includes(seat) || this.closing || this.running) return 4;
    if (this.sessions.has(seat)) return 2;
    if (this.auth.has(seat)) return 3;
    if (!isRegistration(input)) return 1;
    const attempt = this.authenticate(seat, input);
    this.auth.set(seat, attempt);
    try { return await attempt; }
    finally { this.auth.delete(seat); }
  }

  private async authenticate(seat: BattleSeat, input: Registration): Promise<BattleLoginStatus> {
    let session: LobbySession;
    try {
      session = await this.lobby.loginLocal(input, this.rooms);
    } catch (error) {
      if (error instanceof RoomError) {
        if (error.message === "login_failed") return 1;
        if (error.message === "online") return 2;
        if (error.message === "login_busy") return 3;
      }
      return 4;
    }
    let accepted = false;
    try {
      this.lifetime.signal.throwIfAborted();
      const profile = await session.profile();
      this.lifetime.signal.throwIfAborted();
      if (!supportedSoloEquipment(profile, true)) return 5;
      this.sessions.set(seat, session);
      accepted = true;
      return 0;
    } catch {
      return 4;
    } finally {
      if (!accepted) await session.disconnect();
    }
  }

  async profile(seat: BattleSeat) {
    this.lifetime.signal.throwIfAborted();
    const session = this.sessions.get(seat);
    check(session, "battle_seat_unavailable");
    const profile = await session.profile();
    this.lifetime.signal.throwIfAborted();
    check(this.sessions.get(seat) === session, "battle_seat_unavailable");
    return battleProfile(profile, profile.items);
  }

  openPreparation(seat: BattleSeat) {
    this.lifetime.signal.throwIfAborted();
    const session = this.sessions.get(seat);
    check(session && !this.running && !this.auth.has(seat) && !this.preparationSeats.has(seat), "battle_seat_unavailable");
    this.preparationSeats.add(seat);
    return new RegisteredCommerce(session);
  }

  async run(play: VerifiedBattle): Promise<RegisteredBattleResult> {
    const owner = this.sessions.get(1), guest = this.sessions.get(2);
    check(!this.running && !this.closing && !this.auth.size && owner && guest, "battle_room_unavailable");
    this.running = this.play(play, owner, guest).finally(() => this.disconnect());
    return this.running;
  }

  close(): Promise<void> {
    if (this.closing) return this.closing;
    this.closing = Promise.resolve().then(async () => {
      await Promise.allSettled(this.auth.values());
      await this.running?.catch(() => {});
      await this.disconnect();
    });
    this.lifetime.abort(new RoomError("battle_room_closed"));
    return this.closing;
  }

  private async disconnect() {
    const pending = [...this.sessions.values()];
    this.sessions.clear();
    await Promise.all(pending.map(session => session.disconnect()));
  }

  private verifyRoster(roomId: number, matchId: string, phase: "loading" | "waiting") {
    const memberAt = (seat: BattleSeat) => this.sessions.get(seat)?.player.characterId ?? null;
    const retained = [memberAt(1), memberAt(2)] as const;
    const expected = seats.flatMap(column => {
      const session = this.sessions.get(column);
      return session ? [{ column, session, characterId: session.player.characterId }] : [];
    });
    const rooms = this.rooms.list();
    if (!expected.length) {
      check(!rooms.length, "battle_roster_conflict");
      return retained;
    }
    const [room] = rooms;
    const loading = phase === "loading";
    check(rooms.length === 1 && room?.roomId === roomId && room.phase === phase &&
      room.round === (loading ? 1 : 2) && room.matchId === (loading ? matchId : undefined) &&
      room.instanceId === (loading ? battleInstance : undefined) &&
      room.ownerId === expected[0]?.characterId && room.members.length === expected.length, "battle_roster_conflict");
    for (const [i, { session, characterId, column }] of expected.entries()) {
      const actual = room.members[i];
      check(actual?.characterId === characterId && actual.column === column && actual.ready === loading &&
        session.channelId === channel && session.roomId === roomId, "battle_roster_conflict");
      const audience = session.players();
      check(audience.length === expected.length && expected.every(peer => audience.includes(peer.session.player)),
        "battle_roster_conflict");
    }
    return retained;
  }

  private async play(play: VerifiedBattle, owner: LobbySession, guest: LobbySession): Promise<RegisteredBattleResult> {
    const members = [owner.player.characterId, guest.player.characterId] as const;
    owner.enter(channel);
    guest.enter(channel);
    const { roomId } = owner.create(24, 115, { name: "巨树", capacity: 12, limits });
    const bots = await owner.chat(owner.seat(), "/bot 1 7");
    check(bots.type === "bots", "invalid_native_settings");
    guest.join(roomId);
    guest.ready(guest.seat(), true);

    const stop = new AbortController();
    const stopRoom = () => stop.abort(this.lifetime.signal.reason);
    this.lifetime.signal.throwIfAborted();
    const done = new RoomError("battle_account_done");
    const departures: Promise<void>[] = [];
    let matchId: string | undefined;
    let active: Promise<{ outcome: BattleOutcome; retained: ReturnType<RegisteredRoom["verifyRoster"]> }> | undefined;
    let released = false, retired = false;
    const loadMatch: DedicatedHost["load"] = async (load, signal) => {
      check(!matchId && !retired && load.instanceId === battleInstance && !load.teams &&
        load.members.length === members.length && members.every((id, i) => load.members[i] === id) &&
        prepareArgument(load) === "game-room-24-115-12-2-1-7-13-0-30-2", "invalid_native_settings");
      const id = matchId = load.matchId;
      const abort = () => {
        const reason = signal.reason;
        // The final departure still has a pending command and must drain the world.
        if (this.sessions.size || !(reason instanceof RoomError) || reason.message !== "empty") stop.abort(reason);
      };
      signal.addEventListener("abort", abort, { once: true });
      let playing = false;
      const verify = () => this.verifyRoster(roomId, id, "loading");
      const leave = async (seat: BattleSeat) => {
        check(playing, "battle_room_unavailable");
        try {
          stop.signal.throwIfAborted();
          verify();
          const session = this.sessions.get(seat);
          check(session, "battle_seat_unavailable");
          this.sessions.delete(seat);
          const departure = session.disconnect();
          departures.push(departure);
          void departure.catch(error => stop.abort(error));
          // The last disconnect waits for release, which itself waits for play.
          if (this.sessions.size) await departure;
          verify();
        } catch (error) {
          stop.abort(error);
          throw error;
        }
      };
      active = (async () => {
        verify();
        const profiles = await Promise.all([owner.profile(), guest.profile()]);
        stop.signal.throwIfAborted();
        check(profiles.every(profile => supportedSoloEquipment(profile, true)), "invalid_native_settings");
        const kitMask = profiles.reduce<number>((mask, { loadout }, index) =>
          loadout.groups[loadout.active]![1] === deagle ? mask | (1 << index) : mask, 0) as BattleKitMask;
        verify();
        playing = true;
        let result: BattleOutcome;
        try { result = await play(...members, leave, stop.signal, kitMask); }
        finally { playing = false; }
        stop.signal.throwIfAborted();
        const retained = verify();
        return { outcome: checkedOutcome(result, this.sessions.size), retained };
      })();
      try {
        await active;
        // Keep the lease private throughout the match. No game listener is advertised.
        throw done;
      } finally {
        signal.removeEventListener("abort", abort);
      }
    };

    const events = this.rooms.attach({
      instanceId: battleInstance, address: "127.0.0.1", port: 27015, modes: [24], load: loadMatch,
      async release(command) {
        check(!released && !retired && command.matchId === matchId && command.instanceId === battleInstance,
          "battle_release_conflict");
        await active?.catch(() => {});
        released = true;
        return { type: "released", sequence: 3, matchId: command.matchId, instanceId: command.instanceId };
      },
      retire() { retired = true; },
    });
    this.lifetime.signal.addEventListener("abort", stopRoom, { once: true });
    try {
      const reason = await owner.start(owner.seat()).catch(error => error);
      if (!active) throw reason;
      const { outcome, retained } = await active;
      await Promise.all(departures);
      stop.signal.throwIfAborted();
      check(matchId && released && !retired && (outcome.remaining ? reason === done :
        reason instanceof RoomError && reason.message === "empty"), "battle_release_conflict");
      const current = this.verifyRoster(roomId, matchId, "waiting");
      check(current.every((id, i) => id === retained[i]), "battle_roster_conflict");
      const receipts: BattleReceipts = outcome.ended ? await this.economy.complete({
        matchId, instanceId: battleInstance, members, retained, ct: outcome.ct, t: outcome.t,
      }) : [null, null];
      return { matchId, outcome, receipts };
    } finally {
      this.lifetime.signal.removeEventListener("abort", stopRoom);
      await events.disconnected();
      await Promise.allSettled(departures);
    }
  }
}

export function createRegisteredRoom(db: SQL, lobby: Lobby) {
  return new RegisteredRoom(db, lobby);
}
