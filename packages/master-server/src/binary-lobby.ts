import { isRegistration } from "./accounts.ts";
import { EconomyError } from "./economy.ts";
import { Favorites2012, Shop2012, boxReceipt, itemFailure } from "./items2012.ts";
import type { Identity, Lobby, LobbySession, Seat } from "./lobby.ts";
import { MemberFeed2012 } from "./members2012.ts";
import { ProfileFeed2012 } from "./profile2012.ts";
import { Connection2012, encodeArrival, encodeDeparture, encodeDirectory, encodeName,
  encodePlayers, playerId } from "./protocol2012.ts";
import { RoomError, type MatchResult, type RoomView } from "./rooms.ts";
import { encodeResult } from "./results2012.ts";
import { dispatch2012, encodeChat, encodeRoomAdded, encodeRoomCount, encodeRoomRemoved, encodeRooms } from "./rooms2012.ts";

export type Lobby2012 = Pick<Lobby, "directory"> & Partial<Pick<Lobby, "login">>;
type Output = (payload: Uint8Array) => void;
type Played = Seat & { matchId: string; native: boolean };
type Profile = Awaited<ReturnType<LobbySession["profile"]>>;
type LocalItem = { beforeSpend: (session: LobbySession) => void; onProfile: (data: Profile) => void };

// A local registration is the only supported identity. Never log the packet,
// retain device data, or forward the request to another service.
function localAccount(bytes: Uint8Array) {
  const invalid = () => { throw new RoomError("login_failed"); };
  if (bytes[0] !== 3 || bytes.length < 41 || bytes.length > 77) return invalid();
  const end = bytes.indexOf(0, 1);
  if (end < 5 || end > 17) return invalid();
  const length = bytes[end + 1]! | bytes[end + 2]! << 8;
  const start = end + 3;
  if (length < 9 || length > 33 || start + length + 24 !== bytes.length ||
      bytes[start + length - 1] !== 0) return invalid();
  const account = {
    username: Buffer.from(bytes.buffer, bytes.byteOffset + 1, end - 1).toString("latin1"),
    password: Buffer.from(bytes.buffer, bytes.byteOffset + start, length - 1).toString("latin1"),
  };
  if (!isRegistration(account)) return invalid();
  return account;
}

export function userStart(player: Identity) {
  const label = encodeName("P" + player.characterId);
  return Buffer.concat([Buffer.of(0x95), playerId(player.characterId), label,
    encodeName(player.username), Buffer.of(0, 0, 0)]);
}

export function userUpdate(player: Identity) {
  return Buffer.concat([Buffer.of(0x9d), playerId(player.characterId),
    Buffer.of(2, 0, 0, 0), encodeName(player.username)]);
}

export function joinTarget(target: { address: string; port: number }) {
  if (target.address !== "127.0.0.1" || !Number.isInteger(target.port) || target.port < 1 || target.port > 65535) {
    throw new Error("Invalid local game endpoint");
  }
  return Buffer.of(0x44, 5, 127, 0, 0, 1, target.port & 255, target.port >>> 8);
}

// A separate feed for each viewer. No room roster is published to spectators.
class ChannelFeed {
  private channel?: number;
  private room?: number;
  private playing?: Played;
  private returning?: Played;
  private awaitingConfirmation?: Played;
  private readonly members = new MemberFeed2012();
  private people = new Map<number, Identity>();
  private rooms = new Map<number, RoomView>();

  refresh(session: LobbySession, send: Output, reset: boolean) {
    if (!session.channelId) return;
    const list = session.list();
    const players = session.players();
    const room = list.find(r => r.roomId === session.roomId);
    const inChannel = !room;
    if (this.room !== session.roomId || this.channel !== session.channelId) {
      if (this.room && inChannel) send(Buffer.of(0x41, 0x0a));
      this.room = session.roomId;
      this.channel = session.channelId;
      this.playing = this.returning = this.awaitingConfirmation = undefined;
      this.people.clear();
      this.rooms.clear();
      reset = true;
    }
    let ended: Played | undefined;
    if (room && room.phase !== "waiting") this.returning = this.awaitingConfirmation = undefined;
    if (room && this.playing && this.playing.round !== room.round) {
      const previous = this.playing;
      this.playing = undefined;
      if (previous.native) send(Buffer.of(0x44, 3));
      if (room.phase === "waiting" && room.round === previous.round + 1) {
        this.returning = ended = previous;
      }
    }
    for (const packet of this.members.frames(room, players)) send(packet);
    if (room) {
      if (room.phase === "joinable" && room.matchId && this.playing?.matchId !== room.matchId) {
        const target = session.nativeTarget(room.matchId);
        this.playing = { roomId: room.roomId, round: room.round, matchId: room.matchId, native: !!target };
        if (target) send(joinTarget(target));
      }
      return ended;
    }
    // GameUI handles the local player separately from entries for other people.
    const others = players.filter(p => p.characterId !== session.player.characterId);
    const people = new Map(others.map(p => [p.characterId, p]));
    const rooms = new Map(list.map(r => [r.roomId, r]));
    if (reset) {
      send(encodePlayers(others));
      send(encodeRooms(list));
    } else {
      for (const id of this.people.keys()) if (!people.has(id)) send(encodeDeparture(id));
      for (const [id, player] of people) if (!this.people.has(id)) send(encodeArrival(player));
      for (const id of this.rooms.keys()) if (!rooms.has(id)) send(encodeRoomRemoved(id));
      for (const [id, current] of rooms) {
        const previous = this.rooms.get(id);
        if (!previous) send(encodeRoomAdded(current));
        else if (previous.name !== current.name || previous.capacity !== current.capacity ||
          previous.mapId !== current.mapId || previous.difficulty !== current.difficulty) {
          send(encodeRooms(list));
          break;
        } else if (previous.members.length !== current.members.length) {
          send(encodeRoomCount(id, current.members.length));
        }
      }
    }
    this.people = people;
    this.rooms = rooms;
  }

  isReturning(played: Played) { return this.returning === played; }

  showResult(played: Played, result: MatchResult, send: Output) {
    if (!this.isReturning(played)) return;
    send(encodeResult(result));
    this.returning = undefined;
    this.awaitingConfirmation = played;
  }

  confirm(session: LobbySession, send: Output) {
    const played = this.awaitingConfirmation;
    this.awaitingConfirmation = undefined;
    if (played?.native && session.result(played)) send(Buffer.of(0x44, 4));
  }
}

const notices: Record<string, string> = {
  not_owner: "只有房主可以操作", not_ready: "请等其他玩家准备", room_full: "房间人数已满",
  unsupported_map: "暂不支持该地图或模式", host_unavailable: "原版对局服务尚未就绪",
  solo_round_done: "本机回合结束，已返回等待", solo_round_closed: "已退出本机回合，已返回等待",
  native_prepared: "原版战斗模块已初始化，尚未开放进图",
  load_failed: "对局载入失败，已返回等待", load_timeout: "等待对局启动超时，请重试",
  need_opponent: "请先添加 BOT 或等待队友", room_locked: "当前对局正在进行",
  invalid_capacity: "人数超出地图上限", invalid_command: "请输入 /bot 数量 或 /start",
  materials_missing: "需要密码箱和解码芯片各一件", stale_item: "请选择当前仓库中的解码芯片",
  game_busy: "请在对局结束后再试", no_channel: "请先选择频道",
  insufficient_points: "金币不足", already_permanent: "已拥有该永久物品", not_for_sale: "报价已失效",
  cannot_equip: "未拥有该物品或已过期", unsupported_slot: "配装栏与物品不匹配",
};

export class BinaryLobbyPeer {
  private readonly handshake: Connection2012;
  private readonly feed = new ChannelFeed();
  private readonly profile = new ProfileFeed2012();
  private readonly favorites = new Favorites2012();
  private readonly shop = new Shop2012();
  private updating = Promise.resolve();
  private signingIn?: LobbySession;
  private session?: LobbySession;
  private closed = false;

  constructor(private readonly lobby: Lobby2012, private readonly send: Output) {
    this.handshake = new Connection2012(lobby);
  }

  get online() { return !!this.session; }
  get selected() { return !!this.session?.channelId; }

  private profileFrames(session: LobbySession, data: Profile) {
    return this.profile.frames(session.player.characterId, session.level(data.experience), data);
  }

  // LocalPeer refreshes its own feed under the commerce lock. A solo reward
  // can commit after the room's binary return messages have already arrived.
  async refreshLocalProfile(session: LobbySession) {
    await this.updating;
    if (this.closed || this.session !== session) throw new RoomError("signed_out");
    const data = await session.profile();
    if (this.closed || this.session !== session) throw new RoomError("signed_out");
    return { data, packets: this.profileFrames(session, data) };
  }

  async saveLocalFavorite(session: LobbySession, data: Profile, payload: Buffer) {
    if (this.closed || this.session !== session) throw new RoomError("signed_out");
    this.favorites.initialize(data.loadout);
    await this.favorites.update(session, payload, true);
  }

  private async refreshProfile(session: LobbySession, played?: Played) {
    if (this.closed) return;
    const data = await session.profile();
    if (this.closed || (played && !this.feed.isReturning(played))) return;
    const result = played && session.result(played);
    if (played && !result) return;
    for (const message of this.profileFrames(session, data)) this.send(message);
    if (played && result) this.feed.showResult(played, result, this.send);
    return data;
  }

  private async itemRequest(session: LobbySession, payload: Uint8Array, local?: LocalItem) {
    await this.updating;
    if (this.closed) return;
    if (payload[0] === 0x4d) return this.favorites.update(session, payload);
    if (!session.channelId) throw new RoomError("no_channel");
    local?.beforeSpend(session);
    if (payload[0] === 0x48) {
      const receipt = await this.shop.purchase(session, payload);
      if (this.closed) return;
      this.send(receipt);
      const data = await this.refreshProfile(session);
      if (!this.closed) this.send(this.shop.list());
      return data;
    }
    if (payload.length !== 4 || payload[1] !== 4) throw new RoomError("invalid");
    const slot = new DataView(payload.buffer, payload.byteOffset, payload.length).getInt16(2, true);
    const operation = this.profile.drawOperation(slot);
    if (!operation) throw new RoomError("stale_item");
    const result = await session.draw(operation);
    this.profile.consumed();
    if (this.closed) return;
    this.send(boxReceipt(result.itemId));
    return this.refreshProfile(session);
  }

  sync(reset = false) {
    const session = this.session;
    if (this.closed || !session?.channelId) return;
    const played = this.feed.refresh(session, this.send, reset);
    if (played && session.result(played)) {
      this.updating = this.updating.then(async () => { await this.refreshProfile(session, played); }).catch(() => {
        if (!this.closed && this.feed.isReturning(played)) this.send(encodeChat({ scope: session.roomId ? "room" : "channel",
          characterId: 0, username: "系统", text: "角色资料刷新失败，请重新登录查询" }));
      });
    }
  }

  async receive(payload: Uint8Array, local?: LocalItem) {
    if (this.closed) return false;
    if (!this.handshake.versionAccepted || payload[0] === 0 || payload[0] === 0x0a) {
      this.send(this.handshake.receive(payload));
      return false;
    }
    if (payload[0] === 3 && !this.session && this.lobby.login) {
      let player: LobbySession | undefined;
      let initial: Buffer[];
      try {
        const input = localAccount(payload);
        payload.fill(0);
        player = await this.lobby.login(input, line => {
          if (this.closed) return;
          try { this.send(encodeChat(line)); }
          catch { /* A JSON peer may have sent text that CP936 cannot represent. */ }
        });
        if (this.closed) { await player.disconnect(); return false; }
        this.signingIn = player;
        const data = await player.profile();
        if (this.closed) return false;
        initial = [userStart(player.player),
          ...this.profileFrames(player, data),
          this.favorites.initialize(data.loadout), this.shop.list(), encodeDirectory(this.lobby.directory())];
      } catch (error) {
        await player?.disconnect();
        const code = error instanceof RoomError ? error.message : "";
        if (!this.closed) this.send(Buffer.of(1, code === "login_failed" ? 7 : code === "online" ? 4 : 9, 0, 0));
        return false;
      } finally { this.signingIn = undefined; payload.fill(0); }
      this.session = player;
      this.send(Buffer.of(1, 0, 0, 0));
      for (const message of initial) this.send(message);
      return true;
    }
    const item = payload[0] === 0x4d || payload[0] === 0x48 || payload[0] === 0x4e;
    if (!this.session || (!item && payload[0] !== 7 && payload[0] !== 0x41 && payload[0] !== 0x43)) {
      throw new Error("Unsupported connection state");
    }
    try {
      // This message only closes a report already issued to this viewer.
      // There is no client-provided score, reward or room identifier.
      if (payload.length === 3 && payload[0] === 0x41 && payload[1] === 6 && payload[2] === 0) {
        this.feed.confirm(this.session, this.send);
        return false;
      }
      if (item) {
        const profile = await this.itemRequest(this.session, payload, local);
        if (profile) local?.onProfile(profile);
        return false;
      }
      const result = await dispatch2012(this.session, payload);
      if (result?.type === "bots" && !this.closed) {
        this.send(encodeChat({ scope: "room", username: "系统", characterId: 0,
          text: "BOT 数量 " + result.room.botCount + "，难度 " + result.room.difficulty }));
      }
      this.sync(payload[0] === 7);
    } catch (error) {
      if (!(error instanceof RoomError || error instanceof EconomyError) || this.closed) throw error;
      if ((payload[0] === 0x48 && payload[1] === 1) || (payload[0] === 0x4e && payload[1] === 4)) {
        this.send(itemFailure(payload[0], error.message));
        if (error.message !== "game_busy" && error.message !== "no_channel") return false;
      }
      const scope = this.session.roomId ? "room" : "channel";
      this.send(encodeChat({ scope, username: "系统", characterId: 0,
        text: notices[error.message] ?? "操作未完成，请检查房间或频道" }));
    }
    return true;
  }

  async close() {
    this.closed = true;
    const session = this.session ?? this.signingIn;
    this.session = undefined;
    await Promise.all([session?.disconnect(), this.updating]);
  }
}
