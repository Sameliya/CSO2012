import { expect, test } from "bun:test";
import { once } from "node:events";
import { connect, type Socket } from "node:net";
import { check2012, listen2012 } from "../src/listener2012.ts";
import { Connection2012, encodeDirectory, parse2012, type Directory } from "../src/protocol2012.ts";
import { parseConfig, startServer } from "../src/main.ts";

const host = "127.0.0.1";
const hello = Buffer.from("~SERVERCONNECTED\r\n", "ascii");
const version = Buffer.from("00431a0078563412efcdab90", "hex");
const frames = Buffer.from("55ff0c0000431a0078563412efcdab90550001000a", "hex");
const response = "550102000000550213000501010100b1beb5d8000102c9fabbaf000000";
function local(online = 0): Directory {
  return { id: 1, name: "本地", online, channels: [{ id: 2, name: "生化", capacity: 32, online }] };
}
function read(socket: Socket, length: number) {
  return new Promise<Buffer>((resolve, reject) => {
    const timer = setTimeout(() => finish(new Error("TCP read timeout")), 2500);
    let bytes = Buffer.alloc(0);
    function finish(error?: Error) {
      socket.off("data", append);
      socket.off("close", ended);
      clearTimeout(timer);
      if (error) reject(error); else resolve(bytes);
    }
    function ended() { finish(new Error("TCP closed early")); }
    function append(chunk: Buffer | string) {
      bytes = Buffer.concat([bytes, Buffer.from(chunk)]);
      if (bytes.length >= length) finish();
    }
    socket.on("data", append);
    socket.on("close", ended);
  });
}
async function client(port: number) {
  const socket = connect({ host, port });
  socket.on("error", () => socket.destroy());
  expect(await read(socket, hello.length)).toEqual(hello);
  return socket;
}

test("the lobby is local-only, independent of HTTP and compatible with existing local config", async () => {
  const example = await Bun.file(new URL("../../../server.config.example.toml", import.meta.url)).text();
  expect(parseConfig(example, "lobby")).toEqual({ hostname: host, port: 19001 });
  expect(parseConfig('[http]\nhost="127.0.0.1"\nport=8080', "lobby").port).toBe(19001);
  expect(parseConfig('[lobby]\nhost="127.0.0.1"\nport=0', "lobby").port).toBe(0);
  expect(() => parseConfig('[lobby]\nhost="0.0.0.0"\nport=19001', "lobby")).toThrow();
  expect(() => parseConfig('[lobby]\nhost="127.0.0.1"\nport=65536', "lobby")).toThrow();
});

test("fixed version, refresh and channel selection vectors, including nonzero buffer offsets", () => {
  expect(parse2012(frames.subarray(4, 16))).toEqual({
    type: "version", family: 0x43, build: 26, fieldA: 0x12345678, fieldB: 0x90abcdef,
  });
  expect(parse2012(Buffer.of(10))).toEqual({ type: "refresh" });
  expect(parse2012(Buffer.of(7, 1, 2))).toEqual({ type: "select", serverId: 1, channelId: 2 });
  for (const invalid of [version.subarray(0, 11), Buffer.concat([version, Buffer.of(0)]),
    Buffer.of(10, 0), Buffer.of(7, 1), Buffer.of(7, 1, 2, 3), Buffer.of(99), Buffer.alloc(0)]) {
    expect(() => parse2012(invalid)).toThrow();
  }
  for (const wrong of [Buffer.of(0x0a), Buffer.of(7, 1, 2), Buffer.from(version).fill(0, 1, 2),
    Buffer.from(version).fill(0x19, 2, 3)]) {
    expect(() => new Connection2012({ directory: local }).receive(wrong)).toThrow();
  }
  const c = new Connection2012({ directory: local });
  expect(c.receive(version)).toEqual(Uint8Array.of(0, 0));
  expect(() => c.receive(version)).toThrow("version");
  expect(() => c.receive(Buffer.of(7, 1, 2))).toThrow("signed-in");
});

test("CP936 directory uses NUL terminators, little endian status and no silent replacement", () => {
  expect(encodeDirectory(local()).toString("hex")).toBe("0501010100b1beb5d8000102c9fabbaf000000");
  expect(encodeDirectory(local(400)).subarray(-2).toString("hex")).toBe("9001");
  expect(encodeDirectory({ id: 1, name: "怀旧服", online: 0, channels: [
    { id: 1, name: "自由频道 1", capacity: 32, online: 0 }, { id: 2, name: "自由频道 2", capacity: 32, online: 0 },
  ] }).toString("hex")).toBe("0501010100bbb3bec9b7fe000201d7d4d3c9c6b5b5c0203100000002d7d4d3c9c6b5b5c02032000000");
  for (const name of ["", "A\0B", "🎯", "名".repeat(16)]) {
    expect(() => encodeDirectory({ ...local(), name })).toThrow();
  }
  expect(() => encodeDirectory({ ...local(), channels: [] })).toThrow();
});

test("two sockets keep independent sequence numbers across fragmentation, wrap and live refresh", async () => {
  let online = 0;
  const server = await listen2012(0, { directory: () => local(online) });
  const app = startServer({ hostname: host, port: 0 }, undefined, undefined, server);
  try {
    const status = await (await fetch("http://127.0.0.1:" + app.server!.port + "/api/status")).json();
    expect(status).toMatchObject({ lobbyReady: true, lobbyHost: host, lobbyPort: server.port, gameReady: false });
    const [a, b] = await Promise.all([client(server.port), client(server.port)]);
    expect(server.connections()).toBe(2);
    a.write(frames.subarray(0, 3));
    const replyB = read(b, response.length / 2);
    b.write(frames);
    expect((await replyB).toString("hex")).toBe(response);
    const replyA = read(a, response.length / 2);
    a.write(frames.subarray(3));
    expect((await replyA).toString("hex")).toBe(response);
    online = 2;
    const next = read(a, 23);
    a.write(Buffer.of(0x55, 1, 1, 0, 0x0a));
    expect((await next).toString("hex")).toBe("550313000501010100b1beb5d8000102c9fabbaf000200");
    const closed = once(b, "close", { signal: AbortSignal.timeout(2000) });
    b.write(Buffer.of(0x55, 2, 1, 0, 0x0a)); // sequence 1 was skipped
    await closed;
    await check2012(server.port);
    const stopped = once(a, "close", { signal: AbortSignal.timeout(2000) });
    await server.close();
    await stopped;
    expect(server.ready()).toBe(false);
    expect(server.connections()).toBe(0);
    const replacement = await listen2012(server.port, { directory: local });
    try { await check2012(replacement.port); } finally { await replacement.close(); }
  } finally {
    await server.close();
    await app.stop(true);
  }
});

test("unexpected transport, out-of-order requests and malformed frames close only their own connection", async () => {
  const server = await listen2012(0, { directory: local });
  try {
    for (const bytes of ["16", "550001000a", "5500010000", "55000000", "55000300070102", "55000200fffe"]) {
      const peer = await client(server.port);
      const closed = once(peer, "close", { signal: AbortSignal.timeout(2000) });
      peer.write(Buffer.from(bytes, "hex"));
      await closed;
    }
    await check2012(server.port);
  } finally { await server.close(); }
});
