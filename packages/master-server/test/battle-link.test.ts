import { expect, test } from "bun:test";
import { connect as tcp, createServer, type Socket } from "node:net";
import { once } from "node:events";
import { connect, type TLSSocket } from "node:tls";
import { createHash } from "node:crypto";
import { listenBattle, joinBattle } from "../../tools/battle-link.ts";

const host = "127.0.0.1";
const decode = (invitation: string) => Buffer.from(invitation.slice(5), "base64url");
function change(invitation: string, patch: (bytes: Buffer) => void) {
  const bytes = decode(invitation);
  patch(bytes);
  return "CSO1-" + bytes.toString("base64url");
}

function frame(body: Buffer) {
  const data = Buffer.alloc(4 + body.length);
  data.writeUInt32LE(body.length);
  body.copy(data, 4);
  return data;
}

async function rawClient(invitation: string): Promise<TLSSocket> {
  const bytes = decode(invitation);
  const socket = connect({ host, port: bytes.readUInt16BE(4), rejectUnauthorized: false });
  socket.on("error", () => socket.destroy());
  await once(socket, "secureConnect");
  expect(socket.getProtocol()).toMatch(/^TLSv1\.[23]$/);
  expect(createHash("sha256").update(socket.getPeerCertificate().raw).digest().equals(bytes.subarray(7, 39))).toBe(true);
  const proof = frame(Buffer.concat([bytes.subarray(6, 7), bytes.subarray(39)]));
  socket.write(proof.subarray(0, 3));
  await Bun.sleep(5);
  socket.write(proof.subarray(3));
  const [reply] = await once(socket, "data");
  expect(reply).toEqual(frame(Buffer.of(bytes[6]!)));
  return socket;
}

test("only explicit private unicast endpoints and positive bounded deadlines are accepted", async () => {
  for (const bad of ["0.0.0.0", "localhost", "127.0.0.0", "127.0.0.255", "172.15.1.1", "172.32.0.1",
    "224.0.0.1", "255.255.255.255", "192.168.1.255", "192.168.01.1", "10.0.0.0", "::1", "127.1", "8.8.8.8"])
    await expect(listenBattle(bad, 0, 100)).rejects.toThrow("Battle");
  for (const port of [-1, NaN, Infinity, 65536, 3.4])
    await expect(listenBattle(host, port, 100)).rejects.toThrow("invalid port");
  for (const timeout of [0, -1, 0x80000000, Infinity, 2.5])
    await expect(listenBattle(host, 0, timeout)).rejects.toThrow("timeout");
  for (const invite of ["", "CSO1-", "CSO1-" + "A".repeat(95), "CSO1-" + "A".repeat(94) + "="])
    await expect(joinBattle(invite, 100)).rejects.toThrow("invalid invitation");
});

test("role-bound one-use invitations, exact certificate pins and binary round trips", async () => {
  const listener = await listenBattle(host, 0, 4000);
  try {
    const [one, two] = listener.invites;
    const first = decode(one), second = decode(two);
    expect(first.length).toBe(71);
    expect(first.subarray(7, 39).equals(second.subarray(7, 39))).toBe(true);
    expect(first.subarray(39).equals(second.subarray(39))).toBe(false);
    for (const bad of [one + " ", one.slice(1), one.slice(0, -1) + "=", change(one, bytes => bytes[6] = 3),
      change(one, bytes => bytes.writeUInt16BE(0, 4)), change(one, bytes => bytes.fill(0, 0, 4))])
      await expect(joinBattle(bad, 1000)).rejects.toThrow("Battle");
    const wrongPin = change(one, bytes => bytes[9] = bytes[9]! ^ 1);
    await expect(joinBattle(wrongPin, 1000)).rejects.toThrow("certificate mismatch");
    const wrongSeat = change(one, bytes => bytes[6] = 2);
    await expect(joinBattle(wrongSeat, 1000)).rejects.toThrow("Battle");
    const wrongSecret = change(one, bytes => bytes[57] = bytes[57]! ^ 1);
    await expect(joinBattle(wrongSecret, 1000)).rejects.toThrow("Battle");
    const guest = await joinBattle(two, 1000);
    expect(guest.seat).toBe(2);
    await expect(joinBattle(two, 1000)).rejects.toThrow("Battle");
    const owner = await joinBattle(one, 1000);
    expect(owner.seat).toBe(1);
    const [a, b] = await listener.connected;
    await expect(joinBattle(one, 1000)).rejects.toThrow("Battle");
    const payloads = [Buffer.of(0), Buffer.alloc(49152, 0xa5), Buffer.from("private test")];
    const receives = payloads.map(() => a.read());
    await Promise.all(payloads.map(bytes => owner.link.send(bytes)));
    expect(await Promise.all(receives)).toEqual(payloads);
    const copy = Buffer.from("sample");
    const sent = b.send(copy);
    copy.fill(0);
    await sent;
    expect(await guest.link.read()).toEqual(Buffer.from("sample"));
    await expect(b.send(Buffer.alloc(0))).rejects.toThrow("invalid frame size");
    await expect(b.send(Buffer.alloc(49153))).rejects.toThrow("invalid frame size");
    const waiting = b.read();
    listener.close();
    await expect(waiting).rejects.toThrow("closed");
    await expect(b.send(Buffer.of(1))).rejects.toThrow("closed");
    await expect(guest.link.read()).rejects.toThrow("Battle");
    owner.link.close();
    guest.link.close();
  } finally { listener.close(); }
}, 10000);

test("the last complete frames precede a truncated TLS stream failure", async () => {
  const listener = await listenBattle(host, 0, 3000);
  try {
    const raw = await rawClient(listener.invites[0]);
    const { link } = await joinBattle(listener.invites[1], 2000);
    const [a] = await listener.connected;
    const packet = frame(Buffer.alloc(49152, 0x6f));
    raw.write(packet.subarray(0, 1));
    await Bun.sleep(5);
    raw.end(Buffer.concat([packet.subarray(1), frame(Buffer.of(1, 2)), frame(Buffer.of(3)).subarray(0, 4)]));
    await Bun.sleep(25);
    expect(await a.read()).toEqual(Buffer.alloc(49152, 0x6f));
    expect(await a.read()).toEqual(Buffer.of(1, 2));
    await expect(a.read()).rejects.toThrow("Battle");
    await expect(a.send(Buffer.of(4))).rejects.toThrow("Battle");
    raw.destroy();
    link.close();
  } finally { listener.close(); }
});

test("oversize and empty wire frames close only the offending seat", async () => {
  const listener = await listenBattle(host, 0, 3000);
  try {
    const raw = await Promise.all(listener.invites.map(rawClient));
    const [a, b] = await listener.connected;
    raw[0]!.write(Buffer.alloc(4));
    await expect(a.read()).rejects.toThrow("invalid frame");
    raw[1]!.write(frame(Buffer.of(1)));
    expect(await b.read()).toEqual(Buffer.of(1));
    raw[1]!.write(Buffer.of(1, 0xc0, 0, 0));
    await expect(b.read()).rejects.toThrow("invalid frame");
    for (const sock of raw) sock.destroy();
  } finally { listener.close(); }
});

test("queues are FIFO and bounded, closing rejects outstanding reads and writes", async () => {
  const listener = await listenBattle(host, 0, 3000);
  try {
    const first = await rawClient(listener.invites[0]);
    const second = await joinBattle(listener.invites[1], 1500);
    const [a, b] = await listener.connected;
    const packets = Array.from({ length: 129 }, (_, i) => frame(Buffer.of(i)));
    first.write(Buffer.concat(packets));
    await Bun.sleep(25);
    for (let i = 0; i < 128; i++) expect(await a.read()).toEqual(Buffer.of(i));
    await expect(a.read()).rejects.toThrow("queue overflow");
    const reads = Array.from({ length: 128 }, () => b.read());
    const writes = Array.from({ length: 128 }, () => b.send(Buffer.alloc(49152)));
    const overflow = Promise.allSettled([b.read(), b.send(Buffer.of(0))]);
    b.close();
    const over = await overflow;
    for (const error of over) expect(error.status === "rejected" && error.reason.message).toContain("queue full");
    for (const settled of await Promise.allSettled([...reads, ...writes]))
      expect(settled.status).toBe("rejected");
    first.destroy();
    second.link.close();
  } finally { listener.close(); }
});

test("half-paired listeners expire or reject a departed seat without reusing it", async () => {
  const expired = await listenBattle(host, 0, 220);
  const first = await joinBattle(expired.invites[0], 1000);
  await expect(expired.connected).rejects.toThrow("expired");
  await expect(first.link.read()).rejects.toThrow("Battle");
  await expect(joinBattle(expired.invites[1], 500)).rejects.toThrow("Battle");
  expired.close();
  const gone = await listenBattle(host, 0, 2000);
  try {
    const { link } = await joinBattle(gone.invites[0], 1000);
    link.close();
    const message = await gone.connected.then(() => "unexpected success", error => error.message);
    expect(message).toContain("disconnected");
  } finally { gone.close(); }
});

test("pairing cancels join timeouts and late invitation replay cannot reopen the listener", async () => {
  const listener = await listenBattle(host, 0, 250);
  try {
    const [p, q] = await Promise.all(listener.invites.map(secret => joinBattle(secret, 200)));
    const [a, b] = await listener.connected;
    await Bun.sleep(325);
    await p!.link.send(Buffer.of(3));
    expect(await a.read()).toEqual(Buffer.of(3));
    await b.send(Buffer.of(4));
    expect(await q!.link.read()).toEqual(Buffer.of(4));
    p!.link.close();
    q!.link.close();
  } finally { listener.close(); }
});

test("closing while another client has not started TLS releases the pending listener", async () => {
  const listener = await listenBattle(host, 0, 2000);
  const client = tcp({ host, port: decode(listener.invites[0]).readUInt16BE(4) });
  try {
    await once(client, "connect");
    client.on("error", () => client.destroy());
    const done = new Promise<void>(resolve => client.once("close", () => resolve()));
    listener.close();
    await expect(listener.connected).rejects.toThrow("closed");
    await done;
  } finally { client.destroy(); listener.close(); }
});

test("a race for one seat has one winner and both peers can finish with buffered data", async () => {
  const listener = await listenBattle(host, 0, 3000);
  try {
    const races = await Promise.allSettled([joinBattle(listener.invites[1], 1500), joinBattle(listener.invites[1], 1500)]);
    expect(races.filter(r => r.status === "fulfilled").length).toBe(1);
    const winner = races.find(r => r.status === "fulfilled")!;
    const { link } = await joinBattle(listener.invites[0], 1500);
    const [a, b] = await listener.connected;
    const messages = Array.from({ length: 64 }, (_, i) => Buffer.of(i, 0, 2));
    await Promise.all(messages.map(message => link.send(message)));
    link.close();
    await Bun.sleep(20);
    for (const message of messages) expect(await a.read()).toEqual(message);
    await expect(a.read()).rejects.toThrow("Battle");
    await winner.value.link.send(Buffer.of(4));
    expect(await b.read()).toEqual(Buffer.of(4));
    winner.value.link.close();
  } finally { listener.close(); }
});

test("a stalled TLS handshake obeys the invitation join deadline", async () => {
  let pending: Socket | undefined;
  const server = createServer(socket => { pending = socket; socket.resume(); });
  server.listen(0, host);
  try {
    await once(server, "listening");
    const bound = server.address();
    if (!bound || typeof bound === "string") throw new Error("Expected loopback");
    const body = Buffer.alloc(71);
    body.set([127, 0, 0, 1]);
    body.writeUInt16BE(bound.port, 4);
    body[6] = 1;
    const message = await joinBattle("CSO1-" + body.toString("base64url"), 120)
      .then(() => "unexpected success", error => error.message);
    expect(message).toContain("Battle");
  } finally { pending?.destroy(); server.close(); }
});

test("each room has a new pin and neither room accepts another room's proof", async () => {
  const first = await listenBattle(host, 0, 3000);
  try {
    const second = await listenBattle(host, 0, 3000);
    try {
      const original = decode(first.invites[0]), replacement = decode(second.invites[0]);
      expect(original.subarray(7, 39).equals(replacement.subarray(7, 39))).toBe(false);
      expect(original.subarray(39).equals(replacement.subarray(39))).toBe(false);
      const stale = change(first.invites[0], bytes => replacement.copy(bytes, 4, 4, 6));
      await expect(joinBattle(stale, 1000)).rejects.toThrow("certificate mismatch");
      const other = change(second.invites[0], bytes => original.copy(bytes, 39, 39));
      await expect(joinBattle(other, 1000)).rejects.toThrow("Battle");
      const [p, q] = await Promise.all(second.invites.map(secret => joinBattle(secret, 1000)));
      await second.connected;
      p!.link.close();
      q!.link.close();
    } finally { second.close(); }
  } finally { first.close(); }
});

test("account invite and proof are distinct even when the prefix is rewritten", async () => {
  const guest = await listenBattle(host, 0, 4000);
  const account = await listenBattle(host, 0, 4000, "account");
  try {
    await expect(joinBattle(account.invites[0], 1000)).rejects.toThrow("invalid invitation");
    await expect(joinBattle(guest.invites[0], 1000, "account")).rejects.toThrow("invalid invitation");
    await expect(joinBattle("CSO1-" + account.invites[0].slice(5), 1000)).rejects.toThrow("Battle");
    await expect(joinBattle("CSA1-" + guest.invites[0].slice(5), 1000, "account")).rejects.toThrow("Battle");
    const [one, two] = await Promise.all([
      joinBattle(account.invites[0], 1000, "account"), joinBattle(account.invites[1], 1000, "account"),
    ]);
    const [first, second] = await account.connected;
    await one.link.send(Buffer.alloc(51, 0xa1), true);
    expect(await first.read()).toEqual(Buffer.alloc(51, 0xa1));
    await second.send(Buffer.of(2));
    expect(await two.link.read()).toEqual(Buffer.of(2));
    await two.link.send(Buffer.alloc(52));
    await expect(second.read()).rejects.toThrow("invalid frame");
    account.close();
    await one.link.closed;
  } finally {
    account.close();
    guest.close();
  }
});
