import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import { connect, type Socket } from "node:net";
import type { SQL } from "bun";
import { Accounts, type Registration } from "../master-server/src/accounts.ts";
import { startGateway } from "../master-server/src/gateway.ts";
import { listen2012 } from "../master-server/src/listener2012.ts";
import { startServer } from "../master-server/src/main.ts";

const host = "127.0.0.1";
const hello = Buffer.from("~SERVERCONNECTED\r\n", "ascii");
const version = Buffer.from("00431a0078563412efcdab90", "hex");
const localText = new TextDecoder("gbk", { fatal: true });
const fromHex = (text: string) => Buffer.from(text, "hex");

type Wallet = { xp?: bigint; points?: number; level?: number; boxes?: number };
type Inventory = { item: number; amount: number; expires?: number };

// Independent reader and writer. They never use the server codec, identity
// registry or JSON protocol. Data below belongs only to the temporary cluster.
export class BinaryClient {
  private socket: Socket;
  private seq = 1;
  private incoming = 1;
  private received = Buffer.alloc(0);
  private closed = false;
  private available = Promise.withResolvers<void>();
  constructor(port: number) {
    this.socket = connect({ host, port });
    this.socket.on("error", () => this.socket.destroy());
    this.socket.once("close", () => { this.closed = true; this.available.resolve(); });
    this.socket.on("data", chunk => {
      this.received = Buffer.concat([this.received, Buffer.from(chunk)]);
      this.available.resolve();
      this.available = Promise.withResolvers<void>();
    });
  }
  close() { this.socket.destroy(); }

  private async take(amount: number, wait = 6000) {
    const timeout = setTimeout(() => this.close(), wait);
    try {
      while (this.received.length < amount) {
        assert(!this.closed, "Socket closed or timed out waiting for binary lobby message");
        await this.available.promise;
      }
      const bytes = this.received.subarray(0, amount);
      this.received = this.received.subarray(amount);
      return bytes;
    } finally { clearTimeout(timeout); }
  }

  send(...packets: (Buffer | string)[]) {
    const frames = packets.map(message => {
      const packet = typeof message === "string" ? fromHex(message) : message;
      const header = Buffer.of(0x55, this.seq++ & 255, 0, 0);
      header.writeUInt16LE(packet.length, 2);
      return Buffer.concat([header, packet]);
    });
    this.socket.write(Buffer.concat(frames));
  }

  async read(prefix: string, wait = 6000) {
    const header = await this.take(4, wait);
    assert.equal(header[0], 0x55);
    assert.equal(header[1], this.incoming++ & 255);
    const packet = await this.take(header.readUInt16LE(2));
    assert.equal(packet.subarray(0, prefix.length / 2).toString("hex"), prefix);
    return packet;
  }

  async exact(hex: string) {
    const packet = await this.read(hex);
    assert.equal(packet.length, hex.length / 2);
    return packet;
  }

  async begin() {
    assert((await this.take(hello.length)).equals(hello));
    this.send(version);
    await this.exact("0000");
  }

  attempt(account: Registration, channel?: number) {
    const name = Buffer.from(account.username, "ascii");
    const local = Buffer.from(account.password, "ascii");
    const packet = Buffer.concat([Buffer.of(3), name, Buffer.of(0, local.length + 1, 0), local, Buffer.alloc(25)]);
    if (channel) this.send(packet, Buffer.of(7, 1, channel)); else this.send(packet);
    packet.fill(0);
    local.fill(0);
  }

  async progress(id: number, { xp = 0n, points = 0, level = 1, boxes = 0 }: Wallet) {
    const packet = await this.read("9d");
    assert.equal(packet.length, 28);
    assert.equal(packet.readUInt32LE(1), id);
    assert.equal(packet.readUInt32LE(5), 0x100a8);
    assert.equal(packet[9], level);
    assert.equal(packet.readBigUInt64LE(10), xp);
    assert.equal(packet.readBigUInt64LE(18), BigInt(points));
    assert.equal(packet.readUInt16LE(26), boxes);
  }

  decoder = 0;
  async changes(code: "98" | "9a" = "9a") {
    const packet = await this.read(code);
    let offset = 3;
    const entries = new Map<number, Inventory>();
    const removed: number[] = [];
    for (let i = 0; i < packet.readUInt16LE(1); i++) {
      const slot = packet.readInt16LE(offset);
      assert(slot > 0);
      const state = packet[offset + 2];
      offset += 3;
      if (state === 0) {
        removed.push(slot);
        if (slot === this.decoder) this.decoder = 0;
        continue;
      }
      assert.equal(state, 1);
      const item = packet.readUInt16LE(offset);
      assert.notEqual(item, 166, "box count belongs in the profile");
      if (item === 165) {
        assert(slot >= 0x4000);
        this.decoder = slot;
      } else assert.equal(slot, code === "98" ? i + 1 : item);
      assert.equal(packet[offset + 4], item === 165 ? 0 : 1);
      assert.equal(packet[offset + 5], 0);
      assert.equal(packet.readUInt32LE(offset + 6), 0);
      const expires = packet.readUInt32LE(offset + 10);
      assert.equal(packet.readUInt32LE(offset + 14), 0);
      assert(!entries.has(slot));
      entries.set(slot, { item, amount: packet.readUInt16LE(offset + 2), ...(expires && { expires }) });
      offset += 18;
    }
    assert.equal(packet.length, offset);
    return { removed, items: Array.from(entries.values()) };
  }

  draw() {
    assert(this.decoder > 0);
    const request = Buffer.of(0x4e, 4, 0, 0);
    request.writeInt16LE(this.decoder, 2);
    return request;
  }

  private offers = new Map<number, number>();
  async offersList() {
    const packet = await this.read("480005");
    assert.equal(packet.length, 143);
    const next = new Map<number, number>();
    for (const [i, [item, days, price]] of ([[4,3,50], [15,10,100], [21,10,100], [14,30,250], [12,-1,500]] as const).entries()) {
      const at = 3 + 28 * i;
      assert.equal(packet.readUInt32LE(at), item);
      assert.equal(packet[at + 4], 1);
      assert.equal(packet[at + 5], 1);
      const offer = packet.readUInt32LE(at + 6);
      assert(offer > 0 && !Array.from(next.values()).includes(offer));
      next.set(item, offer);
      assert.equal(packet.readInt16LE(at + 10), days);
      assert.equal(packet.readUInt32LE(at + 15), price);
      assert(packet.subarray(at + 19, at + 28).equals(Buffer.alloc(9)));
    }
    this.offers = next;
  }

  buy(item: number) {
    const id = this.offers.get(item);
    assert(id);
    const packet = Buffer.of(0x48, 1, 0, 0, 0, 0);
    packet.writeUInt32LE(id, 2);
    return packet;
  }

  async boxResult() {
    const packet = await this.read("4e0401");
    assert.equal(packet.length, 12);
    const product = packet.readUInt32LE(3);
    assert.equal(packet.readInt16LE(7), -1);
    assert.equal(packet.readUInt16LE(9), 0);
    assert.equal(packet[11], product === 374 ? 3 : 4);
    return new Map([[30025,309], [30024,304], [30008,148], [30011,213]]).get(product) ?? product;
  }

  async enter(account: Registration, channel: number | ((directory: Buffer, playerId: number) => Promise<void>), expected: Wallet & {
    items?: Inventory[]; active?: number; primaryB?: number;
  } = {}) {
    this.attempt(account, typeof channel === "number" ? channel : undefined);
    await this.exact("01000000");
    const player = await this.read("95");
    const id = player.readUInt32LE(1);
    assert(id > 0);
    const name = player.indexOf(0, 5) + 1;
    assert.equal(player.subarray(name, -4).toString("ascii"), account.username);
    assert(player.subarray(-4).equals(Buffer.alloc(4)));
    await this.progress(id, expected);
    assert.deepEqual(await this.changes("98"), {
      removed: [], items: [49, 36, 6, 161, 31].map(item => ({ item, amount: 1 })),
    });
    assert.deepEqual(await this.changes(), { removed: [], items: expected.items ?? [] });
    const favorites = await this.read("4d023100");
    assert.equal(favorites.length, 31);
    assert.equal(favorites[4], expected.active ?? 0);
    assert.equal(favorites.readUInt16LE(5), 1024);
    const echoes = [Buffer.of(0x4d, 2, 0, 49, 0), Buffer.of(0x4d, 2, 1, favorites[4]!, 0)];
    for (let group = 0; group < 3; group++) {
      for (let i = 0; i < 4; i++) {
        const item = favorites.readUInt16LE(7 + 8 * group + 2 * i);
        assert.equal(item, group === 1 && i === 0 ? expected.primaryB ?? 36 : [36, 6, 161, 31][i]);
        echoes.push(Buffer.of(0x4d, 2, 10 * (group + 1) + i, item & 255, item >>> 8));
      }
    }
    await this.offersList();
    const directory = await this.read("0501010100");
    if (typeof channel === "function") await channel(directory, id);
    this.send(...echoes);
    return id;
  }

  async notice(expected: string, scope: "channel" | "room" = "room") {
    const packet = await this.read(scope === "channel" ? "4301" : "4302");
    const split = packet.indexOf(0, 2);
    assert.equal(localText.decode(packet.subarray(2, split)), "系统");
    assert(localText.decode(packet.subarray(split + 1, -1)).includes(expected));
  }
}

export async function testBinaryLobby(db: SQL) {
  const [who] = await db`SELECT current_user AS name, inet_server_addr()::text AS ip`;
  assert.equal(who.name, "preflight");
  assert.equal(who.ip, host + "/32");
  const accounts = new Accounts(db);
  const gateway = await startGateway(db, accounts);
  const server = await listen2012(0, gateway.lobby);
  const app = startServer({ hostname: host, port: 0 }, accounts, gateway, server);
  const root = "http://" + host + ":" + app.server!.port;
  const clients: BinaryClient[] = [];
  const open = () => {
    const peer = new BinaryClient(server.port);
    clients.push(peer);
    return peer;
  };
  async function register() {
    const account = { username: "wire_" + randomBytes(4).toString("hex"), password: randomBytes(16).toString("hex") };
    const response = await fetch(root + "/api/auth/register", {
      method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(account),
      signal: AbortSignal.timeout(8000),
    });
    assert.equal(response.status, 201);
    await response.body?.cancel();
    return account;
  }
  const idHex = (id: number) => {
    const buf = Buffer.alloc(4);
    buf.writeUInt32LE(id);
    return buf.toString("hex");
  };
  try {
    const first = await register(), second = await register(), third = await register();
    const a = open(), b = open(), c = open();
    await Promise.all([a.begin(), b.begin(), c.begin()]);
    a.attempt({ ...first, password: randomBytes(12).toString("hex") });
    await a.exact("01070000");
    assert.equal(server.online(), 0);
    const owner = await a.enter(first, 1);
    await a.exact("99000000");
    await a.exact("97000000");
    b.attempt(first);
    await b.exact("01040000");
    const guest = await b.enter(second, 1);
    const observed = await b.read("99000100");
    assert.equal(observed.readUInt32LE(4), owner);
    await b.exact("97000000");
    assert.equal((await a.read("9901")).readUInt32LE(2), guest);
    await c.enter(third, 2);
    await c.exact("99000000");
    await c.exact("97000000");
    const status = await (await fetch(root + "/api/status")).json() as Record<string, unknown>;
    assert.equal(status.binaryConnections, 3);
    assert.equal(status.binaryPlayers, 3);
    assert.equal(status.gameReady, false);
    a.send("4301c4e3bac300");
    const channelChat = "4301" + Buffer.from(first.username).toString("hex") + "00c4e3bac300";
    await a.exact(channelChat);
    await b.exact(channelChat);

    a.send("4100bedecaf70000101873030a0005020000000000000600000000");
    const room = await a.read("4100" + idHex(owner) + "010000c11f000004000000bedecaf700187310030a0005020001010001");
    assert.equal(room.readUInt32LE(35), owner);
    await b.exact("9902" + idHex(owner));
    await b.exact("97010100f1800000bedecaf7001873011000");
    c.send("4101010000");
    await c.read("4301"); // denied in the wrong channel, no room information
    b.send("4101010000");
    await b.read("4100" + idHex(owner) + "010000c11f000004000000bedecaf700187310030a0005020001010002");
    await a.read("4101" + idHex(guest));
    const chat = "4302" + Buffer.from(second.username).toString("hex") + "00c4e3bac300";
    b.send("4302c4e3bac300", "43022f626f74203900");
    await a.exact(chat);
    await b.exact(chat);
    await b.notice("房主");
    a.send("43022f626f74203900", "4105000000000400000003010100", "4104");
    await a.notice("BOT 数量 9");
    for (const peer of [a, b]) await peer.exact("4104c11f000004000000bedecaf700187310030a00050203010100");
    await a.notice("其他玩家准备");
    b.send("410302");
    for (const peer of [a, b]) await peer.exact("4103" + idHex(guest) + "02");
    a.send("4104");
    await a.notice("原版对局服务尚未就绪");
    a.close();
    await b.exact("4102" + idHex(owner));
    await b.exact("4103" + idHex(guest) + "00");
    await b.exact("970301004002000001" + idHex(guest) + "00");
    // Temporary cluster only. Verify 64-bit XP and an account past level 14.
    await db`UPDATE wallets SET experience = 4294967296, points = 123 WHERE character_id = ${owner}`;
    const hasLevels = await Bun.file(new URL("../../.local/host/catalog/client-2012.json", import.meta.url)).exists();
    await db`INSERT INTO inventory (character_id, item_id, quantity) VALUES (${owner}, 165, 2), (${owner}, 166, 2)`;
    const d = open();
    await d.begin();
    const details = { xp: 4294967296n, points: 123, level: hasLevels ? 72 : 1 };
    assert.equal(await d.enter(first, 1, { ...details, boxes: 2, items: [{ item: 165, amount: 2 }] }), owner);
    await d.exact("99000000");
    await d.exact("970001000100f1800000bedecaf7001873011003");
    b.send("410200");
    await b.exact("410a");
    await b.read("99000100" + idHex(owner));
    await b.exact("97000000");
    await d.read("9901" + idHex(guest));
    await d.exact("97020100");
    // Wrong slot, another account and a duplicate valid request must not spend a second pair.
    const selected = d.draw();
    const oldKey = d.decoder;
    c.send(selected);
    await c.exact("4e04004c4f54544552595f4641494c5f5553454954454d00");
    d.send("4e042400", selected, selected);
    await d.exact("4e04004c4f54544552595f4641494c5f5553454954454d00");
    const prizeItem = await d.boxResult();
    await d.progress(owner, { ...details, boxes: 1 });
    const updated = await d.changes();
    assert.deepEqual(updated.removed, [oldKey]);
    assert.notEqual(oldKey, d.decoder);
    assert.deepEqual(updated.items[1], { item: 165, amount: 1 });
    const reward = updated.items[0]!.item;
    assert.equal(prizeItem, reward);
    await d.exact("4e04004c4f54544552595f4641494c5f5553454954454d00");
    const spent = await db`SELECT receipt FROM operations WHERE character_id = ${owner} AND kind = 'draw'`;
    assert.equal(spent.length, 1);
    assert.equal(spent[0].receipt.itemId, reward);
    const stock = await db`SELECT quantity FROM inventory WHERE character_id = ${owner} AND item_id IN (165,166)`;
    assert.equal(stock.length, 2);
    assert(stock.every((row: { quantity: number }) => row.quantity === 1));
    // A purchase uses the current offer, never a caller-chosen item or price.
    const order = d.buy(4);
    d.send(d.buy(12), order, order);
    await d.exact("4801004255595f4641494c5f4e4f5f504f494e5400");
    await d.exact("480101000000");
    await d.progress(owner, { ...details, boxes: 1, points: 73 });
    const purchased = await d.changes();
    assert.equal(purchased.items.length, 1);
    assert.equal(purchased.items[0]!.item, 4);
    assert(Math.abs(purchased.items[0]!.expires! - Date.now() / 1000 - 3 * 86400) < 10);
    await d.offersList();
    assert(!d.buy(4).equals(order));
    await d.exact("480100" + Buffer.from("BUY_FAIL_NOITEM").toString("hex") + "00");
    d.send("4d020a0400", "4d02140f00", "4d02150400", "4d02010100", "0a");
    await d.notice("配装栏", "channel");
    await d.notice("未拥有", "channel");
    await d.read("0501");
    const [wallet] = await db`SELECT points, active_group FROM wallets WHERE character_id = ${owner}`;
    assert.equal(wallet.points, 73);
    assert.equal(wallet.active_group, 1);
    const groups = await db`SELECT group_id, item_id FROM loadouts
      WHERE character_id = ${owner} AND slot = 'secondary' ORDER BY group_id`;
    assert.deepEqual(Array.from(groups, (r: { group_id: number; item_id: number }) => [r.group_id, r.item_id]), [[0,6],[1,4]]);
    c.send("0a");
    const list = await c.read("0501");
    assert.equal(list.readUInt16LE(-2 + list.length), 1);
    await server.close();
    assert.equal(gateway.lobby.directory().online, 0);
    assert.equal(server.connections(), 0);
    console.log("Binary TCP: 3 authenticated players, five starting items, channel/room updates, BOTs, disconnect, 64-bit XP, points, draw, purchase, replay rejection and grouped equipment passed");
  } finally {
    for (const peer of clients) peer.close();
    await app.stop(true);
    await server.close();
    await gateway.close();
  }
}
