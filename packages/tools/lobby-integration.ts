import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import { connect, type Socket } from "node:net";
import { createInterface } from "node:readline";
import type { SQL } from "bun";
import { Accounts, type Registration } from "../master-server/src/accounts.ts";
import { startGateway } from "../master-server/src/gateway.ts";
import { check2012, listen2012 } from "../master-server/src/listener2012.ts";
import { startServer } from "../master-server/src/main.ts";
import type { Chat, Identity, Lobby } from "../master-server/src/lobby.ts";

const host = "127.0.0.1";
type Directory = ReturnType<Lobby["directory"]>;
type Snapshot = {
  channelId: number; directory: Directory;
  updates2012?: string[];
  rooms: { roomId: number; count: number; owner: string; botCount: number }[];
  room?: {
    roomId: number; round: number; ownerId: number; botCount: number; phase: string; matchId?: string;
    members: (Identity & { ready: boolean })[];
  };
};
type Messages = {
  identity: Identity; profile: { profile: { points: number; experience: string; items: unknown[] } };
  rooms: Snapshot; channels: { channelId: number; directory: Directory };
  chat: Chat & { payload2012: string }; error: { code: string };
  view2012: { rooms: string; players?: string };
};

// This is the project's local JSON socket, separate from the 2012 binary listener.
class Client {
  private readonly socket: Socket;
  private readonly lines: AsyncIterator<string>;
  private latest?: Snapshot;
  readonly memberUpdates: string[] = [];

  constructor(port: number) {
    this.socket = connect({ host, port });
    this.socket.on("error", () => this.socket.destroy());
    this.lines = createInterface({ input: this.socket })[Symbol.asyncIterator]();
  }

  send(command: object) { this.socket.write(JSON.stringify(command) + "\n"); }
  close() { this.socket.destroy(); }

  async read<K extends keyof Messages>(type: K, match?: (value: Messages[K]) => boolean): Promise<Messages[K]> {
    const deadline = setTimeout(() => this.close(), 8000);
    try {
      for (;;) {
        const line = await this.lines.next();
        assert(!line.done, "Connection closed or timed out waiting for " + type);
        const reply = JSON.parse(line.value);
        if (reply.type === "rooms") {
          this.latest = reply;
          if (reply.updates2012) this.memberUpdates.push(...reply.updates2012);
          // The test creates rooms only on channel 1. Check every push, even those we skip.
          if (reply.channelId === 2) {
            assert.equal(reply.room, undefined);
            assert.equal(reply.rooms.length, 0);
          }
          if (type !== "rooms" || (match && !match(reply))) continue;
        }
        // In particular, a stray chat message must never be silently skipped.
        assert.equal(reply.type, type);
        return reply;
      }
    } finally { clearTimeout(deadline); }
  }

  async login(account: Registration) {
    this.send({ type: "login", ...account });
    const identity = await this.read("identity");
    assert.equal(identity.username, account.username);
    assert(Number.isInteger(identity.characterId) && identity.characterId > 0);
    const { profile } = await this.read("profile");
    assert.equal(profile.points, 0);
    assert.equal(profile.experience, "0");
    assert.equal(profile.items.length, 5);
    assert.equal((await this.read("rooms")).channelId, 1);
    return identity.characterId;
  }

  async error(command: object, code: string) {
    this.send(command);
    assert.equal((await this.read("error")).code, code);
  }

  async request2012(hex: string) {
    this.send({ type: "request2012", hex });
    return this.read("view2012");
  }

  // This reply is ordered after earlier commands and all their pushes. Avoid sleeps
  // when asserting the absence of another channel's chat or hidden room updates.
  async snapshot() {
    this.send({ type: "channels" });
    const info = await this.read("channels");
    assert(this.latest);
    assert.equal(info.channelId, this.latest.channelId);
    assert.deepEqual(info.directory, this.latest.directory);
    return this.latest;
  }
}

async function register(origin: string): Promise<Registration> {
  const account = { username: "test_" + randomBytes(5).toString("hex"), password: randomBytes(16).toString("hex") };
  const result = await fetch(origin + "/api/auth/register", {
    method: "POST", headers: { "Content-Type": "application/json" },
    body: JSON.stringify(account), signal: AbortSignal.timeout(8000),
  });
  assert.equal(result.status, 201);
  await result.body?.cancel();
  return account;
}

export async function testLobby(db: SQL) {
  const [owner] = await db`SELECT current_user AS name`;
  assert.equal(owner.name, "preflight");
  const counts = async () => {
    const [row] = await db`SELECT (SELECT count(*) FROM matches) AS games, (SELECT count(*) FROM operations) AS operations`;
    return row;
  };
  const before = await counts();
  const accounts = new Accounts(db);
  const gateway = await startGateway(db, accounts);
  const clients: Client[] = [];
  function open() {
    const client = new Client(gateway.port);
    clients.push(client);
    return client;
  }
  let app: ReturnType<typeof startServer> | undefined;
  let original: Awaited<ReturnType<typeof listen2012>> | undefined;
  try {
    assert(gateway.ready());
    original = await listen2012(0, gateway.lobby);
    app = startServer({ hostname: host, port: 0 }, accounts, gateway, original);
    const origin = "http://" + host + ":" + app.server!.port;
    const status = await (await fetch(origin + "/api/status")).json() as Record<string, unknown>;
    assert.equal(status.gameReady, false);
    assert.equal(status.lobbyPort, original.port);
    assert.equal(status.servicePort, gateway.port);
    const first = await register(origin), second = await register(origin), third = await register(origin);
    const a = open(), b = open(), c = open();
    await a.error({ type: "create" }, "signed_out");
    await a.error({ type: "request2012", hex: "070101" }, "signed_out");
    const ownerId = await a.login(first);
    await b.error({ type: "login", ...first }, "online");
    const memberId = await b.login(second);
    const observerId = await c.login(third);
    assert.equal(new Set([ownerId, memberId, observerId]).size, 3);

    c.send({ type: "channel", channelId: 2 });
    const switched = await c.snapshot();
    assert.equal(switched.channelId, 2);
    assert.deepEqual(switched.directory.channels.map(x => x.online), [2, 1]);
    // Read live directory counts through the independent binary TCP listener.
    assert.equal((await check2012(original.port)).toString("hex"),
      "0501010100bbb3bec9b7fe000201d7d4d3c9c6b5b5c0203100020002d7d4d3c9c6b5b5c02032000100");
    a.send({ type: "channel_chat", text: "频道消息" });
    assert.equal((await a.read("chat")).scope, "channel");
    const line = await b.read("chat");
    assert.equal(line.characterId, ownerId);
    assert.equal(line.text, "频道消息");
    await c.snapshot();

    a.send({ type: "create" });
    const { room } = await a.snapshot();
    assert(room && room.ownerId === ownerId && room.botCount === 0);
    const seat = { roomId: room.roomId, round: room.round };
    const visible = await b.snapshot();
    assert.equal(visible.rooms.length, 1);
    assert.equal(visible.rooms[0]?.roomId, seat.roomId);
    assert.equal(visible.rooms[0]?.owner, first.username);
    await c.error({ type: "join", roomId: seat.roomId }, "room_missing");
    assert.equal((await c.snapshot()).channelId, 2);
    b.send({ type: "join", roomId: seat.roomId });
    assert.equal((await b.snapshot()).room?.members.length, 2);
    c.send({ type: "channel", channelId: 1 });
    const observer = await c.snapshot();
    assert.equal(observer.rooms[0]?.count, 2);
    assert.equal(observer.room, undefined);
    b.send({ type: "chat", ...seat, text: "房间消息" });
    assert.equal((await b.read("chat")).scope, "room");
    const roomChat = await a.read("chat");
    assert.equal(roomChat.text, "房间消息");
    assert.equal(roomChat.characterId, memberId);
    await c.snapshot();

    const bots = { type: "chat", ...seat, text: "/bot 9" };
    await b.error(bots, "not_owner");
    a.send(bots);
    assert.equal((await a.snapshot()).room?.botCount, 9);
    await a.error({ type: "start", ...seat }, "not_ready");
    b.send({ type: "ready", ...seat, ready: true });
    assert((await b.snapshot()).room?.members.some(m => m.characterId === memberId && m.ready));
    await a.error({ type: "start", ...seat }, "host_unavailable");
    const waiting = (await a.snapshot()).room;
    assert(waiting && waiting.phase === "waiting" && waiting.matchId === undefined);
    assert.equal(waiting.round, seat.round);

    a.close();
    const promoted = await b.read("rooms", s => s.room?.ownerId === memberId);
    assert.equal(promoted.room?.roomId, seat.roomId);
    assert.equal(promoted.room?.members.length, 1);
    assert.equal(promoted.room?.botCount, 9);
    assert.equal(promoted.directory.online, 2);
    const returning = open();
    assert.equal(await returning.login(first), ownerId);
    returning.send({ type: "join", roomId: seat.roomId });
    assert.equal((await returning.snapshot()).room?.ownerId, memberId);
    await returning.error(bots, "not_owner");
    returning.send({ type: "leave" });
    assert.equal((await returning.snapshot()).room, undefined);
    await b.error({ type: "chat", ...seat, text: "/start" }, "host_unavailable");
    b.send({ type: "leave" });
    assert.equal((await b.snapshot()).rooms.length, 0);
    assert.equal((await c.snapshot()).rooms.length, 0);

    // Use 2012 business payloads only after authenticating with the local service.
    // No login message for the original client is assumed here.
    const selected = await c.request2012("070102");
    assert.equal(selected.rooms, "97000000");
    assert.equal(Buffer.from(selected.players!, "hex").readUInt16LE(2), 1);
    const created = await returning.request2012("4100bedecaf70000101873030a0005020000000000000600000000");
    assert.equal(created.rooms, "970001000200f1800000bedecaf7001873011000");
    await c.error({ type: "request2012", hex: "4101020000" }, "room_missing");
    const joined = await b.request2012("4101020000");
    assert.equal(joined.rooms, "970001000200f1800000bedecaf7001873021000");
    await b.snapshot();
    await returning.snapshot();
    assert(b.memberUpdates[0]?.startsWith("4100"));
    assert(returning.memberUpdates[0]?.startsWith("4100"));
    assert(returning.memberUpdates[1]?.startsWith("4101"));
    returning.send({ type: "request2012", hex: "4302c4e3bac300" });
    const echo = await returning.read("chat");
    assert.equal(echo.payload2012, "4302" + Buffer.from(first.username, "ascii").toString("hex") + "00c4e3bac300");
    assert.equal((await b.read("chat")).text, "你好");
    await returning.read("view2012");
    await b.error({ type: "request2012", hex: "43022f626f74203900" }, "not_owner");
    await returning.request2012("43022f626f74203900");
    assert.equal((await b.snapshot()).room?.botCount, 9);
    await returning.error({ type: "request2012", hex: "4104" }, "not_ready");
    await b.request2012("410302");
    await returning.error({ type: "request2012", hex: "4104" }, "host_unavailable");
    await returning.request2012("410200");
    assert.equal((await b.snapshot()).room?.ownerId, memberId);
    const idBytes = (id: number) => {
      const output = Buffer.alloc(4);
      output.writeUInt32LE(id);
      return output.toString("hex");
    };
    assert.deepEqual(b.memberUpdates.slice(-4), [
      "4103" + idBytes(memberId) + "02", "4102" + idBytes(ownerId),
      "4103" + idBytes(memberId) + "00", "970302004002000001" + idBytes(memberId) + "00",
    ]);
    assert.equal((await b.request2012("410200")).rooms, "97000000");
    assert.equal((await c.snapshot()).rooms.length, 0);
    assert.deepEqual(c.memberUpdates, []);
    console.log("2012 samples: live directory via TCP, signed-in payloads via local test transport, CP936 rooms and chat passed");

    assert.deepEqual(await counts(), before);
    const wallets = await db`SELECT points, experience::text AS xp FROM wallets
      WHERE character_id IN (${ownerId}, ${memberId}, ${observerId})`;
    assert.equal(wallets.length, 3);
    for (const wallet of wallets) assert(wallet.points === 0 && wallet.xp === "0");
  } finally {
    try {
      await app?.stop(true);
      await original?.close();
      await gateway.close();
    } finally {
      for (const client of clients) client.close();
    }
  }
  assert.equal(gateway.lobby.directory().online, 0, "Gateway shutdown returned with online players");
  console.log("Local lobby: 3 TCP players, chat and channel isolation, 9 BOTs, owner drop, rejoin, no-host refusal and shutdown passed");
}
