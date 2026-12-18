import { expect, test } from "bun:test";
import { createSocket } from "node:dgram";
import { once } from "node:events";
import { connect } from "node:net";
import { checkRunningMaster, parseConfig, startServer } from "../src/main.ts";

const host = "127.0.0.1";
const config = (port: string) => `[http]\nhost="${host}"\nport=${port}`;

test("only accept a valid local HTTP endpoint", async () => {
  const example = Bun.file(new URL("../../../server.config.example.toml", import.meta.url));
  expect(parseConfig(await example.text())).toEqual({ hostname: host, port: 8080 });
  expect(() => parseConfig(config("80").replace(host, "0.0.0.0"))).toThrow();
  for (const bad of ["-1", "65536", '"8000"', "0.5"]) {
    expect(() => parseConfig(config(bad))).toThrow();
  }
  expect(() => parseConfig("")).toThrow();
});

test("health is independent from registration and game readiness", async () => {
  const app = startServer(parseConfig(config("0")));
  try {
    const url = `http://${host}:${app.server!.port}`;
    const response = await fetch(url + "/health", { signal: AbortSignal.timeout(3000) });
    expect(response.status).toBe(200);
    expect(await response.json()).toEqual({ status: "ok" });
    const available = await (await fetch(url + "/api/status")).json();
    expect(available).toMatchObject({ registration: false, gameReady: false });
    const unavailable = await fetch(url + "/api/auth/register", {
      method: "POST", headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "Test_01", password: "abcdefgh" }),
    });
    expect(unavailable.status).toBe(503);
    expect((await fetch(url + "/unknown")).status).toBe(404);
  } finally {
    await app.stop(true);
  }
});

test("a separate launcher requires a running matching service without taking ownership", async () => {
  let status: Record<string, unknown> = { registration: true, lobbyPort: 19001,
    gameReady: false, lobbyReady: true, lobbyHost: host };
  const server = Bun.serve({ hostname: host, port: 0, fetch: () => Response.json(status) });
  const port = server.port!;
  try {
    const address = "http://127.0.0.1:" + port + "/";
    await expect(checkRunningMaster(0)).rejects.toThrow("fixed");
    expect(await checkRunningMaster(port)).toBe(address);
    const valid = status;
    for (const change of [{ registration: false }, { lobbyReady: false }, { lobbyHost: "192.0.2.1" }]) {
      status = { ...valid, ...change };
      await expect(checkRunningMaster(port)).rejects.toThrow("lobby unavailable");
    }
    for (const invalid of [0, -1, 65536, "19001", undefined]) {
      status = { ...valid, lobbyPort: invalid };
      await expect(checkRunningMaster(port)).rejects.toThrow("lobby unavailable");
    }
  } finally { await server.stop(true); }
});

test("Bun.listen accepts a loopback TCP stream", async () => {
  const server = Bun.listen({
    hostname: host, port: 0,
    socket: { data(socket, data) { socket.write(data); } },
  });
  const client = connect({ host, port: server.port });
  try {
    const payload = Buffer.from("local test");
    const reply = new Promise<Buffer>((resolve, reject) => {
      let bytes = Buffer.alloc(0);
      client.on("data", chunk => {
        bytes = Buffer.concat([bytes, typeof chunk === "string" ? Buffer.from(chunk) : chunk]);
        if (bytes.length >= payload.length) resolve(bytes);
      });
      client.once("error", reject);
      client.setTimeout(3000, () => reject(new Error("TCP timed out")));
    });
    client.write(payload);
    expect(await reply).toEqual(payload);
  } finally {
    client.destroy();
    server.stop(true);
  }
});

test("Bun.udpSocket exchanges a loopback datagram", async () => {
  const server = await Bun.udpSocket({
    hostname: host, port: 0,
    socket: { data(socket, data, port, address) { socket.send(data, port, address); } },
  });
  const client = createSocket("udp4");
  try {
    client.bind(0, host);
    await once(client, "listening", { signal: AbortSignal.timeout(3000) });
    const reply = once(client, "message", { signal: AbortSignal.timeout(3000) });
    const payload = Buffer.from("local UDP test");
    client.send(payload, server.port, host);
    const [data, peer] = await reply;
    expect(data).toEqual(payload);
    expect(peer.port).toBe(server.port);
  } finally {
    client.close();
    server.close();
  }
});

test("GBK decoder handles a fixed Chinese sample", () => {
  const input = Uint8Array.of(0xd6, 0xd0, 0xce, 0xc4);
  expect(new TextDecoder("gbk", { fatal: true }).decode(input)).toBe("中文");
});
