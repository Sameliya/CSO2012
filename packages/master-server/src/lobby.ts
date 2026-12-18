import { RegistrationLimit, type Accounts, type Registration } from "./accounts.ts";
import type { Economy } from "./economy.ts";
import { RoomError, Rooms, type BotTeams, type RoomEdit, type RoomSettings, type RoomView } from "./rooms.ts";

export type Identity = Readonly<{ characterId: number; username: string }>;
export type Chat = Identity & { scope: "channel" | "room"; text: string };
export type Seat = { roomId: number; round: number };
type Channel = { id: number; name: string; capacity: number };
const defaults: readonly Channel[] = [
  { id: 1, name: "自由频道 1", capacity: 32 },
  { id: 2, name: "自由频道 2", capacity: 32 },
];

function check(value: unknown, reason: string): asserts value {
  if (!value) throw new RoomError(reason);
}

function chatText(text: string) {
  check(typeof text === "string" && text.length <= 128 && text.trim()
    && !/[\x00-\x1f\x7f]/.test(text), "invalid_chat");
}

type Services = {
  accounts: Pick<Accounts, "authenticate">;
  economy: Pick<Economy, "profile" | "purchase" | "openBox" | "equip" | "selectGroup">;
  rooms: Rooms;
  levelAt?: (experience: bigint) => number;
};

// One instance per master. Only this registry issues live player sessions.
export class Lobby {
  private readonly limit = new RegistrationLimit();
  private readonly online = new Map<number, LobbySession>();
  private readonly channels: readonly Channel[];

  constructor(private readonly services: Services, channels = defaults) {
    check(channels.length > 0 && new Set(channels.map(c => c.id)).size === channels.length,
      "invalid_channel");
    this.channels = channels.map(c => {
      check(Number.isInteger(c.id) && c.id > 0 && c.id <= 255 && Number.isInteger(c.capacity)
        && c.capacity > 0 && c.capacity <= 65535, "invalid_channel");
      return { ...c };
    });
  }

  directory() {
    const counts = new Map<number, number>();
    for (const { channelId } of this.online.values()) {
      if (channelId) counts.set(channelId, (counts.get(channelId) ?? 0) + 1);
    }
    return {
      id: 1, name: "怀旧服", online: this.online.size,
      channels: this.channels.map(c => ({ ...c, online: counts.get(c.id) ?? 0 })),
    };
  }

  name(characterId: number) { return this.online.get(characterId)?.player.username; }

  players(viewer: LobbySession) {
    check(this.online.get(viewer.player.characterId) === viewer, "signed_out");
    check(viewer.channelId, "no_channel");
    return Array.from(this.online.values())
      .filter(p => p.sharesAudience(viewer))
      .map(p => p.player);
  }

  login(input: Registration, deliver: (line: Chat) => void) {
    return this.open(input, this.services, deliver);
  }

  // Only the master supplies a private room pool. The same login limit,
  // identity registry and economy apply to both local and public players.
  async loginLocal(input: Registration, rooms: Rooms): Promise<LobbySession> {
    check(rooms !== this.services.rooms, "invalid_room_pool");
    return this.open(input, { ...this.services, rooms }, () => {});
  }

  private async open(input: Registration, services: Services, deliver: (line: Chat) => void) {
    check(this.limit.enter(), "login_busy");
    let player;
    try { player = await this.services.accounts.authenticate(input); }
    finally { this.limit.leave(); }
    check(player, "login_failed");
    const id = player.characterId;
    // No await between the uniqueness check and insertion, including racing logins.
    check(!this.online.has(id), "online");
    const session = new LobbySession(Object.freeze(player), services, this, deliver);
    this.online.set(id, session);
    return session;
  }

  remove(session: LobbySession) {
    const id = session.player.characterId;
    if (this.online.get(id) === session) this.online.delete(id);
  }

  broadcast(from: LobbySession, text: string) {
    if (this.online.get(from.player.characterId) !== from) return;
    const scope = from.roomId === undefined ? "channel" : "room";
    for (const peer of this.online.values()) {
      if (peer.sharesAudience(from)) {
        peer.deliver({ ...from.player, scope, text });
      }
    }
  }
}

export type { LobbySession };
class LobbySession {
  private channel?: number;
  private room?: number;
  private closed = false;
  constructor(readonly player: Identity, private readonly services: Services,
    private readonly lobby: Lobby, readonly deliver: (line: Chat) => void) {}

  get channelId() { return this.channel; }
  get roomId() { return this.room; }

  // Room numbers can coincide across pools, including the roomless
  // channel view where both room IDs are undefined.
  sharesAudience(other: LobbySession) {
    return this.services.rooms === other.services.rooms &&
      this.channel === other.channel && this.room === other.room;
  }

  private get actor() {
    check(!this.closed, "signed_out");
    return this.player.characterId;
  }

  enter(channelId: number) {
    check(!this.closed, "signed_out");
    check(!this.room, "already_in_room");
    const channel = this.lobby.directory().channels.find(c => c.id === channelId);
    check(channel, "invalid_channel");
    check(this.channel === channelId || channel.online < channel.capacity, "channel_full");
    this.channel = channelId;
  }

  list() {
    check(!this.closed, "signed_out");
    check(this.channel, "no_channel");
    return this.services.rooms.list().filter(r => r.channelId === this.channel);
  }

  players() { return this.lobby.players(this); }

  create(modeId = 24, mapId = 115, settings?: RoomSettings) {
    const id = this.actor;
    check(this.channel, "no_channel");
    const room = this.services.rooms.create(id, modeId, mapId, this.channel, settings);
    this.room = room.roomId;
    return room;
  }

  join(roomId: number) {
    const id = this.actor;
    check(this.channel, "no_channel");
    check(this.services.rooms.view(roomId).channelId === this.channel, "room_missing");
    const room = this.services.rooms.join(roomId, id);
    this.room = room.roomId;
    return room;
  }

  leave() {
    const id = this.actor;
    if (!this.room) return Promise.resolve(null);
    const previous = this.room;
    this.room = undefined;
    return this.services.rooms.leave(previous, id);
  }

  async disconnect() {
    if (this.closed) return;
    const leaving = this.leave();
    this.closed = true;
    this.channel = undefined;
    this.lobby.remove(this);
    await leaving;
  }

  private current(seat: Seat): RoomView {
    check(!this.closed, "signed_out");
    check(this.room, "not_in_room");
    const room = this.services.rooms.view(this.room);
    check(room.roomId === seat.roomId && room.round === seat.round, "stale_round");
    return room;
  }

  seat(): Seat {
    check(!this.closed, "signed_out");
    check(this.room, "not_in_room");
    return { roomId: this.room, round: this.services.rooms.view(this.room).round };
  }

  nativeTarget(matchId: string) {
    return this.services.rooms.nativeTarget(this.seat().roomId, this.actor, matchId);
  }

  result({ roomId, round, matchId }: Seat & { matchId: string }) {
    if (this.closed || this.room !== roomId) return;
    return this.services.rooms.result(roomId, this.actor, matchId, round);
  }

  ready(seat: Seat, value: boolean) {
    return this.services.rooms.ready(this.current(seat).roomId, this.actor, value);
  }

  botOptions(seat: Seat, difficulty: number, teams: BotTeams) {
    return this.services.rooms.botOptions(this.current(seat).roomId, this.actor, seat.round, difficulty, teams);
  }

  transfer(seat: Seat, successor: number) {
    return this.services.rooms.transfer(this.current(seat).roomId, this.actor, successor);
  }

  configure(seat: Seat, modeId: number, mapId: number) {
    return this.services.rooms.configure(this.current(seat).roomId, this.actor, modeId, mapId);
  }

  edit(seat: Seat, changes: RoomEdit) {
    return this.services.rooms.edit(this.current(seat).roomId, this.actor, seat.round, changes);
  }

  start(seat: Seat) {
    const room = this.current(seat);
    return this.services.rooms.start(room.roomId, this.actor, room.round);
  }

  channelChat(text: string) {
    check(!this.closed, "signed_out");
    check(this.channel, "no_channel");
    check(!this.room, "already_in_room");
    chatText(text);
    check(!text.trim().startsWith("/"), "not_in_room");
    this.lobby.broadcast(this, text);
  }

  async chat(seat: Seat, text: string) {
    const room = this.current(seat);
    chatText(text);
    const result = await this.services.rooms.chat(room.roomId, this.actor, text, room.round);
    if (result.type === "chat" && this.room === room.roomId) this.lobby.broadcast(this, result.text);
    return result;
  }

  profile() { return this.services.economy.profile(this.actor); }
  level(experience: string) { return this.services.levelAt?.(BigInt(experience)) ?? 1; }

  private get buyer() {
    const id = this.actor;
    check(!this.room || this.services.rooms.view(this.room).phase === "waiting", "game_busy");
    return id;
  }

  equip(itemId: number, group?: number, activeSecondary?: boolean) {
    return this.services.economy.equip(this.buyer, itemId, group, activeSecondary);
  }
  selectGroup(group: number) { return this.services.economy.selectGroup(this.buyer, group); }
  buy(operation: string, itemId: number) { return this.services.economy.purchase(this.buyer, operation, itemId); }
  draw(operation: string) { return this.services.economy.openBox(this.buyer, operation); }
}
