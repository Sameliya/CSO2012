import { createServer, type Socket } from "node:net";
import { once } from "node:events";
import { join } from "node:path";
import type { SQL } from "bun";
import type { Accounts } from "./accounts.ts";
import { Lobby, type LobbySession } from "./lobby.ts";
import { Economy, EconomyError } from "./economy.ts";
import { Rooms, RoomError } from "./rooms.ts";
import { apply2012, encodeChat } from "./rooms2012.ts";
import { MemberFeed2012 } from "./members2012.ts";
import { levelCurve, type LevelRow } from "./profile2012.ts";
import { rules, equipment, prizes } from "./rules.ts";

type Peer = {
  socket: Socket;
  session?: LobbySession;
  feed?: MemberFeed2012;
  pending: number;
  busy: Promise<void>;
  rate: number;
  buffer: string;
};
type Command = Record<string, unknown>;
interface Item { id: number; name: string; category: number }
const local = "127.0.0.1";
const errors: Record<string,string> = {
  not_owner: "只有房主能操作", not_ready: "请等其他成员准备", invalid_command: "可用命令 /bot 9、/bot 0 或 /start",
  room_missing: "房间已经关闭", room_full: "人数超过上限，请减少 BOT", need_opponent: "请添加 BOT 或等待队友",
  host_unavailable: "当前没有可用的独立对局进程", room_locked: "请等待本局结束", player_missing: "角色不存在",
  already_in_room: "请先退出当前房间", stale_round: "回合已结束", not_in_room: "请先进入房间",
  insufficient_points: "金币不足，完成对局可以获得金币", already_permanent: "已拥有该永久物品",
  materials_missing: "需要密码箱和解码芯片各一件", unsupported_slot: "这件物品不能在当前模式使用",
  cannot_equip: "物品不可用或已过期", not_for_sale: "商品暂不可用", operation_conflict: "重复的操作编号",
  login_failed: "账号或密码错误", login_busy: "尝试过于频繁，请稍后重试", online: "该账号已经登录",
  signed_out: "请先登录", invalid_chat: "消息无效", invalid: "请求格式不正确", game_busy: "请在等待阶段修改装备",
  invalid_channel: "该频道不存在", channel_full: "该频道已满", no_channel: "请先选择频道",
  unsupported_map: "不支持该模式与地图组合",
  invalid_capacity: "房间人数超出地图限制", invalid_name: "房间名无效", rooms_full: "房间数已满",
  unsupported_bot_teams: "仅传统 BOT 模式支持分队设置",
  load_failed: "独立对局载入失败", load_timeout: "独立对局启动超时",
};
function requireValue(value: unknown, code = "invalid"): asserts value {
  if (!value) throw new RoomError(code);
}
function positive(n: unknown): n is number {
  return typeof n === "number" && Number.isSafeInteger(n) && n > 0 && n <= 0x7fffffff;
}
function validGuid(n: unknown): n is string {
  return typeof n === "string" && /^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/i.test(n);
}
function send(p: Peer, message: object) {
  const socket = p.socket;
  if (!socket.writable || socket.destroyed) return;
  if (socket.writableLength > 256 * 1024) { socket.destroy(); return; }
  socket.write(JSON.stringify(message) + "\n");
}

export async function startGateway(db: SQL, accounts: Accounts) {
  const economy = new Economy(db);
  const rooms = new Rooms({ economy });
  const peers = new Set<Peer>();
  const pending = new Set<Promise<void>>();
  const source = Bun.file(join(import.meta.dir, "../../../.local/host/catalog/client-2012.json"));
  const { items, levels }: { items: Item[]; levels?: LevelRow[] } =
    await source.exists() ? await source.json() : { items: [] };
  const lobby = new Lobby({ accounts, economy, rooms, levelAt: levelCurve(levels) });
  const wanted = new Set([rules.box, rules.decoder, ...equipment.keys(), ...prizes]);
  const catalog = items.filter(i => wanted.has(i.id)).map(i => ({
    id: i.id, name: i.name, slot: equipment.get(i.id) ?? "", cost: rules.shop.find(s => s.item === i.id)?.cost ?? 0,
    days: rules.shop.find(s => s.item === i.id)?.days ?? 0,
  }));
  if (items.length && catalog.length !== wanted.size) throw new Error("Incomplete local item catalog");
  let closing = false;
  let shutdown: Promise<void> | undefined;
  let viewKey = "";
  const ready = () => !closing;
  function track(work: Promise<void>) {
    pending.add(work);
    void work.then(() => pending.delete(work), () => pending.delete(work));
  }
  async function profile(p: Peer) {
    if (!p.session) return;
    send(p, { type: "profile", profile: await p.session.profile() });
  }
  function sync(force = false) {
    const list = rooms.list();
    const directory = lobby.directory();
    const key = JSON.stringify([directory, list]);
    if (!force && key === viewKey) return;
    viewKey = key;
    for (const p of peers) {
      if (!p.session?.channelId) continue;
      const channelId = p.session.channelId;
      const publicList = list.filter(room => room.channelId === channelId).map(room => ({
        roomId: room.roomId, name: room.name, owner: lobby.name(room.ownerId), phase: room.phase,
        modeId: room.modeId, mapId: room.mapId, capacity: room.capacity,
        count: room.members.length, botCount: room.botCount,
      }));
      const room = list.find(r => r.roomId === p.session?.roomId);
      const current = room && {
        roomId: room.roomId, name: room.name, ownerId: room.ownerId, phase: room.phase, botCount: room.botCount,
        modeId: room.modeId, mapId: room.mapId, capacity: room.capacity,
        difficulty: room.difficulty, round: room.round, matchId: room.matchId,
        members: room.members.map(m => ({ ...m, username: lobby.name(m.characterId) })),
      };
      const players = p.session.players();
      const updates2012 = p.feed?.update(room, players);
      send(p, { type: "rooms", channelId, directory, rooms: publicList, room: current, players, updates2012 });
    }
  }
  async function handle(p: Peer, msg: Command) {
    if (p.socket.destroyed || closing) return;
    if (msg.type === "login") {
      requireValue(!p.session && typeof msg.username === "string" && typeof msg.password === "string");
      const session = await lobby.login({ username: msg.username, password: msg.password }, line => {
        let payload2012: string | undefined;
        try { payload2012 = encodeChat(line).toString("hex"); } catch { /* no lossless 2012 representation */ }
        send(p, { type: "chat", ...line, payload2012 });
      });
      if (p.socket.destroyed || closing) return session.disconnect();
      try {
        session.enter(1);
        p.session = session;
        send(p, { type: "identity", ...session.player, catalog });
        await profile(p);
      } catch (e) {
        p.session = undefined;
        await session.disconnect();
        throw e;
      }
      sync(true);
      return;
    }
    const session = p.session;
    requireValue(session, "signed_out");
    // Local integration transport only. A binary business request has no way
    // to choose a character or change the account bound to this JSON socket.
    if (msg.type === "request2012") {
      requireValue(typeof msg.hex === "string" && /^(?:[0-9a-f]{2}){1,259}$/i.test(msg.hex));
      const view = await apply2012(session, Buffer.from(msg.hex, "hex"));
      p.feed ??= new MemberFeed2012();
      send(p, { type: "view2012", players: view.players?.toString("hex"), rooms: view.rooms.toString("hex") });
      sync(true);
      return;
    }
    if (msg.type === "profile") { await profile(p); return; }
    if (msg.type === "channels") {
      send(p, { type: "channels", channelId: session.channelId, directory: lobby.directory() });
      return;
    }
    if (msg.type === "channel") {
      requireValue(positive(msg.channelId));
      session.enter(msg.channelId);
    } else if (msg.type === "channel_chat") {
      requireValue(typeof msg.text === "string", "invalid_chat");
      session.channelChat(msg.text);
      return;
    } else if (msg.type === "create") {
      session.create();
    } else if (msg.type === "join") {
      requireValue(positive(msg.roomId));
      session.join(msg.roomId);
    } else if (msg.type === "leave") {
      await session.leave();
    } else if (msg.type === "buy" || msg.type === "draw" || msg.type === "equip") {
      if (msg.type === "equip") {
        requireValue(positive(msg.itemId));
        await session.equip(msg.itemId);
        send(p, { type: "notice", message: "已经装备 " + (catalog.find(i => i.id === msg.itemId)?.name ?? msg.itemId) });
      } else {
        requireValue(validGuid(msg.operation));
        requireValue(msg.type === "draw" || positive(msg.itemId));
        const receipt = msg.type === "buy" ? await session.buy(msg.operation, Number(msg.itemId))
          : await session.draw(msg.operation);
        const name = catalog.find(i => i.id === receipt.itemId)?.name ?? receipt.itemId;
        send(p, { type: "notice", message: (msg.type === "buy" ? "购买成功  " : "破译获得  ") + name, itemId: receipt.itemId });
      }
      await profile(p);
      return;
    } else {
      requireValue(session.roomId, "not_in_room");
      requireValue(positive(msg.roomId) && positive(msg.round), "stale_round");
      const seat = { roomId: msg.roomId, round: msg.round };
      if (msg.type === "ready") {
        requireValue(typeof msg.ready === "boolean");
        session.ready(seat, msg.ready);
      } else if (msg.type === "start") {
        await session.start(seat);
      } else if (msg.type === "transfer") {
        requireValue(positive(msg.successor));
        session.transfer(seat, msg.successor);
      } else if (msg.type === "configure") {
        requireValue(positive(msg.modeId) && positive(msg.mapId));
        session.configure(seat, msg.modeId, msg.mapId);
      } else if (msg.type === "chat") {
        requireValue(typeof msg.text === "string", "invalid_chat");
        if ((await session.chat(seat, msg.text)).type === "chat") return;
      } else throw new RoomError("invalid");
    }
    sync(true);
  }
  const server = createServer(socket => {
    if (!ready() || peers.size >= 32 || socket.remoteAddress !== local) { socket.destroy(); return; }
    socket.setNoDelay(true);
    socket.setTimeout(60_000, () => socket.destroy());
    socket.setEncoding("utf8");
    const p: Peer = { socket, pending: 0, busy: Promise.resolve(), rate: 0, buffer: "" };
    peers.add(p);
    socket.on("data", chunk => {
      p.buffer += chunk;
      let at;
      while ((at = p.buffer.indexOf("\n")) !== -1) {
        if (at > 2048 || ++p.rate > 180) { socket.destroy(); return; }
        let msg: Command;
        try { msg = JSON.parse(p.buffer.slice(0, at)) as Command; }
        catch { socket.destroy(); return; }
        p.buffer = p.buffer.slice(at + 1);
        if (!msg || typeof msg !== "object" || typeof msg.type !== "string") { socket.destroy(); return; }
        if (msg.type === "ping") continue;
        if (++p.pending > 12) { socket.destroy(); return; }
        p.busy = p.busy.then(() => handle(p, msg)).catch(e => {
          const label = e instanceof RoomError || e instanceof EconomyError ? errors[e.message] : undefined;
          send(p, { type: "error", code: label ? e.message : "unavailable", message: label ?? "操作未完成，请稍后重试" });
          sync(true);
        }).finally(() => { p.pending--; });
      }
      if (p.buffer.length > 2048) socket.destroy();
    });
    socket.on("error", () => socket.destroy());
    socket.once("close", () => {
      peers.delete(p);
      const cleanup = p.session?.disconnect();
      track(Promise.allSettled([p.busy, cleanup]).then(() => { if (!closing) sync(true); }));
    });
  });
  server.listen({ host: local, port: 0 });
  await once(server, "listening");
  const address = server.address();
  if (!address || typeof address === "string") throw new Error("No lobby port");
  const tick = setInterval(() => sync(), 100);
  const reset = setInterval(() => {
    for (const p of peers) p.rate = 0;
  }, 1000);
  return {
    port: address.port, ready, lobby,
    close() {
      return shutdown ??= (async () => {
        closing = true;
        clearInterval(tick);
        clearInterval(reset);
        // Bun can report server.close before the individual socket close events.
        // Those handlers detach sessions and register all asynchronous cleanup.
        const active = Array.from(peers);
        const closed = active.map(p => new Promise<void>(resolve => p.socket.once("close", () => resolve())));
        const stopped = new Promise<void>(resolve => server.close(() => resolve()));
        for (const p of active) p.socket.destroy();
        await Promise.all([stopped, ...closed]);
        await Promise.allSettled(pending);
      })();
    },
  };
}
