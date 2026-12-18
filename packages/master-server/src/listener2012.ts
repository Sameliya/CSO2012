import { once } from "node:events";
import { connect, createServer, type Socket } from "node:net";
import { encodePlainFrame, GREETING_CANDIDATE, PlainFrameDecoder } from "./framing.ts";
import { BinaryLobbyPeer, type Lobby2012 } from "./binary-lobby.ts";

const host = "127.0.0.1";
const onlineIdleMs = 180_000;

// The private single-seat host completes the whole match inside receive().
// Only its start request can outlast the normal authenticated idle deadline.
export async function receive2012(
  socket: { readonly destroyed: boolean; setTimeout(ms: number): void },
  peer: Pick<BinaryLobbyPeer, "selected" | "online" | "receive">,
  payload: Uint8Array,
  soloStartMs?: number,
) {
  const extended = soloStartMs !== undefined && peer.selected &&
    payload.length === 2 && payload[0] === 0x41 && payload[1] === 4;
  if (extended) socket.setTimeout(soloStartMs);
  let changed = false;
  try {
    changed = await peer.receive(payload);
    return changed;
  } finally {
    if ((extended || changed) && peer.online && !socket.destroyed) socket.setTimeout(onlineIdleMs);
  }
}

export async function listen2012(port: number, lobby: Lobby2012, soloStartMs?: number) {
  if (soloStartMs !== undefined && (port !== 0 || !Number.isSafeInteger(soloStartMs) ||
      soloStartMs <= onlineIdleMs || soloStartMs > 2_147_483_647)) {
    throw new Error("Expected a private solo listener with a bounded start timeout");
  }
  const peers = new Map<Socket, BinaryLobbyPeer>();
  const cleanups = new Set<Promise<void>>();
  let closing: Promise<void> | undefined;
  function refresh() {
    if (closing) return;
    for (const [socket, peer] of peers) {
      if (!peer.selected || socket.destroyed) continue;
      try { peer.sync(); } catch { socket.destroy(); }
    }
  }
  const server = createServer(socket => {
    if (closing || socket.remoteAddress !== host || peers.size >= 32) { socket.destroy(); return; }
    const decoder = new PlainFrameDecoder();
    let outbound = 1, frames = 0, since = performance.now();
    let pending = 0;
    let queue = Promise.resolve();
    const peer = new BinaryLobbyPeer(lobby, payload => {
      if (closing || !socket.writable || socket.destroyed) return;
      if (socket.writableLength > 65536) { socket.destroy(); return; }
      socket.write(encodePlainFrame({ sequence: outbound, payload }));
      outbound = (outbound + 1) & 255;
    });
    peers.set(socket, peer);
    socket.on("error", () => socket.destroy());
    socket.once("close", () => {
      peers.delete(socket);
      const work = Promise.allSettled([peer.close(), queue]).then(() => refresh());
      cleanups.add(work);
      void work.finally(() => cleanups.delete(work));
    });
    socket.setNoDelay(true);
    socket.setTimeout(60_000, () => socket.destroy());
    socket.write(GREETING_CANDIDATE, "ascii");
    socket.on("data", chunk => {
      try {
        if (typeof chunk === "string") throw new Error("Binary stream required");
        const now = performance.now();
        if (now - since >= 1000) { since = now; frames = 0; }
        decoder.push(chunk, ({ payload }) => {
          // A loadout initialization can echo fourteen settings in a single read.
          if (++frames > 64 || pending >= 32 || payload.length > 1024) {
            payload.fill(0);
            throw new Error("Lobby request limit");
          }
          pending++;
          // Each connection owns its queue. A slow database lookup cannot be
          // overtaken by a coalesced channel selection or retain an offline player.
          queue = queue.then(async () => {
            if (!closing && !socket.destroyed && await receive2012(socket, peer, payload, soloStartMs)) refresh();
          }).catch(() => { socket.destroy(); }).finally(() => { payload.fill(0); pending--; });
        });
      } catch { socket.destroy(); }
    });
    socket.once("end", () => {
      try { decoder.finish(); } catch { socket.destroy(); }
    });
  });
  server.listen({ host, port });
  await once(server, "listening");
  const address = server.address();
  if (!address || typeof address === "string") { server.close(); throw new Error("Missing 2012 TCP port"); }
  // Other transports and independent hosts can change room state asynchronously.
  const tick = setInterval(refresh, 100);
  return {
    port: address.port, host,
    ready: () => server.listening && !closing,
    connections: () => peers.size,
    online: () => Array.from(peers.values()).filter(p => p.online).length,
    close() {
      if (!closing) {
        clearInterval(tick);
        const closed = Array.from(peers.keys(), socket => new Promise<void>(resolve => socket.once("close", () => resolve())));
        const stopped = new Promise<void>(resolve => server.close(() => resolve()));
        closing = Promise.all([stopped, ...closed]).then(async () => { await Promise.allSettled(cleanups); });
        for (const socket of peers.keys()) socket.destroy();
      }
      return closing;
    },
  };
}

// Self-test the running listener with a synthetic version and an explicit list
// refresh. This is deliberately independent of the server's frame encoder.
export async function check2012(port: number) {
  const socket = connect({ host, port });
  try {
    return await new Promise<Buffer>((resolve, reject) => {
      const hello = Buffer.from("~SERVERCONNECTED\r\n", "ascii");
      const request = Buffer.from("55010c0000431a0078563412efcdab90550201000a", "hex");
      let bytes = Buffer.alloc(0), sent = false;
      socket.once("error", reject);
      socket.once("close", () => reject(new Error("2012 check connection closed")));
      socket.setTimeout(4000, () => reject(new Error("2012 check timed out")));
      socket.on("data", chunk => {
        bytes = Buffer.concat([bytes, Buffer.from(chunk)]);
        if (bytes.length < hello.length) return;
        if (!sent) {
          if (!bytes.subarray(0, hello.length).equals(hello)) return reject(new Error("Unexpected greeting"));
          sent = true;
          socket.write(request);
        }
        const body = bytes.subarray(hello.length);
        if (body.length < 12) return;
        if (body.subarray(0, 8).toString("hex") !== "5501020000005502" || body[10] !== 5 || body[11] !== 1) {
          return reject(new Error("Unexpected version or directory"));
        }
        const end = 10 + body.readUInt16LE(8);
        if (body.length >= end) resolve(body.subarray(10, end));
      });
    });
  } finally {
    socket.destroy();
  }
}
