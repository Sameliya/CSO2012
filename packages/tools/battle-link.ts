import { createHash, createPrivateKey, randomBytes, timingSafeEqual, X509Certificate } from "node:crypto";
import { isIPv4, type Socket } from "node:net";
import { join } from "node:path";
import { connect, createServer, type TLSSocket } from "node:tls";

type Seat = 1 | 2;
export type BattleLink = {
  send(bytes: Buffer, sensitive?: boolean): Promise<void>;
  read(): Promise<Buffer>;
  close(): void;
};
export type ConnectedBattleLink = BattleLink & { readonly closed: Promise<void>; holdInput(): () => void };
type BattleKind = "guest" | "account";
type Listener = {
  invites: [string, string];
  connected: Promise<[ConnectedBattleLink, ConnectedBattleLink]>;
  close(): void;
};
const maxFrame = 49152;
const limit = 128;
const prefixes = { guest: "CSO1-", account: "CSA1-" } as const;
const proofMask = { guest: 0, account: 0x80 } as const;

function check(value: unknown, reason: string): asserts value {
  if (!value) throw new Error("Battle " + reason);
}

function address(host: string, port: number, timeout: number) {
  check(typeof host === "string" && isIPv4(host), "requires an explicit IPv4 address");
  const [a, b, , d] = host.split(".").map(Number);
  check((a === 127 || a === 10 || (a === 172 && b! >= 16 && b! <= 31) || (a === 192 && b === 168)) &&
    d !== 0 && d !== 255, "requires a loopback or private unicast address");
  check(Number.isInteger(port) && port >= 0 && port <= 65535, "invalid port");
  check(Number.isInteger(timeout) && timeout > 0 && timeout <= 0x7fffffff, "invalid timeout");
}

// The Windows CNG key exists only in memory. Read the certificate and PKCS#8
// key from an anonymous pipe, with neither in the command line or environment.
async function credentials() {
  const system = process.env.SystemRoot;
  check(system, "requires Windows");
  const shell = join(system, "System32/WindowsPowerShell/v1.0");
  const job = Bun.spawn([join(shell, "powershell.exe"), "-NoProfile", "-NonInteractive", "-File",
    join(import.meta.dir, "../../scripts/battle-cert.ps1")], {
    stdin: "ignore", stdout: "pipe", stderr: "pipe", windowsHide: true,
    env: { SystemRoot: system, PSModulePath: join(shell, "Modules") },
  });
  const [code, output, errors] = await Promise.all([job.exited, new Response(job.stdout).arrayBuffer(),
    new Response(job.stderr).arrayBuffer()]);
  const bytes = Buffer.from(output);
  try {
    check(code === 0 && !errors.byteLength && bytes.length > 4 && bytes.length < 8192, "certificate unavailable");
    const start = 4 + bytes.readUInt32LE();
    check(start > 4 && start < bytes.length, "invalid certificate");
    const cert = new X509Certificate(bytes.subarray(4, start));
    const key = createPrivateKey({ key: bytes.subarray(start), format: "der", type: "pkcs8" });
    check(cert.checkPrivateKey(key), "certificate key mismatch");
    return { cert: cert.toString(), key: key.export({ format: "pem", type: "pkcs8" }),
      pin: createHash("sha256").update(cert.raw).digest() };
  } finally { bytes.fill(0); }
}

// Fixed invitation body: IPv4, port, seat, SHA-256 of the leaf DER, 32 random
// bytes. The listener expires and consumes the capability, never the client.
function invite(prefix: string, host: string, port: number, seat: Seat, pin: Buffer, nonce: Buffer) {
  const data = Buffer.alloc(71);
  data.set(host.split(".").map(Number));
  data.writeUInt16BE(port, 4);
  data[6] = seat;
  pin.copy(data, 7);
  nonce.copy(data, 39);
  const message = prefix + data.toString("base64url");
  data.fill(0);
  return message;
}

type Reader = ReturnType<typeof Promise.withResolvers<Buffer>>;
type Writer = ReturnType<typeof Promise.withResolvers<void>>;

class Frames implements ConnectedBattleLink {
  private readonly ended = Promise.withResolvers<void>();
  readonly closed = this.ended.promise;
  private readonly ready: Buffer[] = [];
  private readonly waiting: Reader[] = [];
  private readonly sending = new Set<Writer>();
  private readonly size = Buffer.alloc(4);
  private body?: Buffer;
  private offset = 0;
  private error?: Error;
  private held = false;

  constructor(private readonly socket: TLSSocket, private readonly stopped: () => void,
              private readonly privateInput = false) {
    socket.setNoDelay(true);
    socket.on("data", data => {
      try {
        if (this.error) return;
        check(Buffer.isBuffer(data), "binary data expected");
        this.accept(data);
      } catch { this.stop("invalid frame or queue overflow"); }
      finally { if (this.privateInput && Buffer.isBuffer(data)) data.fill(0); }
    });
    socket.on("error", () => this.stop("connection failed"));
    socket.once("end", () => this.stop(this.offset || this.body ? "truncated frame" : "EOF"));
    socket.once("close", () => this.stop("connection closed"));
  }

  private accept(chunk: Buffer) {
    check(!this.held, "unexpected input");
    for (let at = 0; at < chunk.length;) {
      const dest = this.body ?? this.size;
      const count = Math.min(dest.length - this.offset, chunk.length - at);
      chunk.copy(dest, this.offset, at, at + count);
      at += count;
      this.offset += count;
      if (this.offset !== dest.length) continue;
      this.offset = 0;
      if (!this.body) {
        const n = this.size.readUInt32LE();
        check(n > 0 && n <= (this.privateInput ? 51 : maxFrame) && this.ready.length < limit, "invalid size");
        this.body = Buffer.allocUnsafe(n);
      } else {
        const reader = this.waiting.shift();
        if (reader) reader.resolve(this.body);
        else this.ready.push(this.body);
        this.body = undefined;
      }
    }
  }

  // Inside a request/response phase, refuse pipelined frames, including an
  // incomplete frame. Release the hold immediately before submitting a reply.
  holdInput() {
    if (this.error) throw this.error;
    check(!this.held && !this.offset && !this.body && !this.ready.length && !this.waiting.length, "unexpected input");
    this.held = true;
    return () => {
      if (this.error) throw this.error;
      this.held = false;
    };
  }

  async read() {
    // A terminal frame and the TLS close notification may arrive together.
    const next = this.ready.shift();
    if (next) return next;
    if (this.error) throw this.error;
    check(this.waiting.length < limit, "read queue full");
    const reader = Promise.withResolvers<Buffer>();
    this.waiting.push(reader);
    return reader.promise;
  }

  async send(bytes: Buffer, sensitive = false) {
    if (this.error) throw this.error;
    check(Buffer.isBuffer(bytes) && bytes.length > 0 && bytes.length <= maxFrame, "invalid frame size");
    check(this.sending.size < limit, "write queue full");
    const data = Buffer.allocUnsafe(bytes.length + 4);
    data.writeUInt32LE(bytes.length);
    bytes.copy(data, 4);
    const write = Promise.withResolvers<void>();
    this.sending.add(write);
    try {
      this.socket.write(data, err => {
        if (sensitive) data.fill(0);
        if (err) this.stop("write failed");
        else if (this.sending.delete(write)) write.resolve();
      });
    } catch {
      if (sensitive) data.fill(0);
      this.stop("write failed");
    }
    return write.promise;
  }

  private stop(reason: string, graceful = false) {
    if (this.error) return;
    this.error = new Error("Battle " + reason);
    if (this.privateInput) this.body?.fill(0);
    this.body = undefined;
    for (const reader of this.waiting.splice(0)) reader.reject(this.error);
    for (const write of this.sending) write.reject(this.error);
    this.sending.clear();
    if (graceful && !this.socket.destroyed) {
      // Give the peer a TLS close notification and flush any complete frame.
      const timer = setTimeout(() => this.socket.destroy(), 1000);
      this.socket.once("close", () => clearTimeout(timer));
      this.socket.end();
    } else this.socket.destroy();
    this.ended.resolve();
    this.stopped();
  }

  close(graceful = true) {
    if (this.privateInput) for (const packet of this.ready.splice(0)) packet.fill(0);
    this.stop("closed", graceful);
  }
}

export async function listenBattle(host: string, port: number, timeoutMs: number,
                                   kind: BattleKind = "guest"): Promise<Listener> {
  address(host, port, timeoutMs);
  const mask = proofMask[kind];
  const { cert, key, pin } = await credentials();
  const secrets = [randomBytes(32), randomBytes(32)];
  const links = new Map<Seat, Frames>();
  let accepted = 0;
  const pending = new Set<Socket>();
  const pair = Promise.withResolvers<[ConnectedBattleLink, ConnectedBattleLink]>();
  // The caller may still be delivering invitations at expiry.
  void pair.promise.catch(() => {});
  let closed = false, paired = false, deadline = 0;
  let timer: ReturnType<typeof setTimeout>;
  const server = createServer({ cert, key, minVersion: "TLSv1.2", handshakeTimeout: 5000 });
  server.maxConnections = 12;
  function stopListening() {
    clearTimeout(timer);
    if (server.listening) server.close();
    for (const socket of pending) socket.destroy();
    pending.clear();
    for (const nonce of secrets) nonce.fill(0);
  }
  function finish(reason: string) {
    if (closed) return;
    closed = true;
    stopListening();
    for (const link of links.values()) link.close();
    pair.reject(new Error("Battle " + reason));
  }
  server.on("connection", socket => {
    if (closed || paired || pending.size >= 10) { socket.destroy(); return; }
    pending.add(socket);
    socket.on("error", () => socket.destroy());
    socket.once("close", () => pending.delete(socket));
    socket.setTimeout(5000, () => socket.destroy());
  });
  server.on("tlsClientError", (_, socket) => socket.destroy());
  server.on("secureConnection", async socket => {
    if (closed || paired) { socket.destroy(); return; }
    let claimed = false;
    const lostSeat = () => {
      if (claimed && !paired) finish("seat disconnected before pairing");
    };
    const link = new Frames(socket, lostSeat, kind === "account");
    try {
      const hello = await link.read();
      const seat = hello[0]! ^ mask;
      try {
        check(!closed && performance.now() < deadline && hello.length === 33 &&
          (seat === 1 || seat === 2) && !links.has(seat) &&
          timingSafeEqual(hello.subarray(1), secrets[seat - 1]!), "invalid invitation");
      } finally { hello.fill(0); }
      secrets[seat - 1]!.fill(0);
      claimed = true;
      links.set(seat, link);
      pending.delete(socket);
      socket.setTimeout(0);
      await link.send(Buffer.of(seat | mask));
      if (!closed && ++accepted === 2) {
        paired = true;
        stopListening();
        pair.resolve([links.get(1)!, links.get(2)!]);
      }
    } catch {
      lostSeat();
      link.close(false);
    }
  });
  await new Promise<void>((resolve, reject) => {
    server.on("error", () => {
      finish("listener failed");
      reject(new Error("Battle listener failed"));
    });
    server.listen({ port, host }, resolve);
  });
  const endpoint = server.address();
  check(endpoint && typeof endpoint !== "string", "listener unavailable");
  deadline = performance.now() + timeoutMs;
  timer = setTimeout(() => finish("invitation expired"), timeoutMs);
  return {
    invites: [invite(prefixes[kind], host, endpoint.port, 1, pin, secrets[0]!),
      invite(prefixes[kind], host, endpoint.port, 2, pin, secrets[1]!)],
    connected: pair.promise,
    close() { finish("closed"); },
  };
}

export async function joinBattle(invitation: string, timeoutMs: number,
                                 kind: BattleKind = "guest"): Promise<{ seat: Seat; link: ConnectedBattleLink }> {
  const prefix = prefixes[kind];
  const mask = proofMask[kind];
  check(typeof invitation === "string" && invitation.length === prefix.length + 95 &&
    invitation.startsWith(prefix), "invalid invitation");
  const data = Buffer.from(invitation.slice(prefix.length), "base64url");
  const seat = data[6];
  check(data.length === 71 && prefix + data.toString("base64url") === invitation &&
    (seat === 1 || seat === 2), "invalid invitation");
  const host = data.subarray(0, 4).join("."), port = data.readUInt16BE(4);
  check(port, "invalid port");
  address(host, port, timeoutMs);
  // A new self-signed certificate is generated for every room. Authenticate
  // the exact certificate before writing even the first application byte.
  const socket = connect({ host, port, rejectUnauthorized: false, minVersion: "TLSv1.2" });
  const link = new Frames(socket, () => {});
  const timer = setTimeout(() => link.close(false), timeoutMs);
  try {
    await new Promise<void>((resolve, reject) => {
      const failed = () => reject(new Error("Battle TLS handshake failed"));
      socket.once("close", failed);
      socket.once("secureConnect", () => {
        socket.off("close", failed);
        resolve();
      });
    });
    const peer = socket.getPeerCertificate();
    check(peer?.raw && timingSafeEqual(data.subarray(7, 39), createHash("sha256").update(peer.raw).digest()),
      "certificate mismatch");
    const proof = Buffer.concat([Buffer.of(seat | mask), data.subarray(39)]);
    try { await link.send(proof, true); }
    finally { proof.fill(0); }
    check((await link.read()).equals(Buffer.of(seat | mask)), "seat mismatch");
    return { seat, link };
  } catch (error) {
    link.close(false);
    throw error;
  } finally {
    data.fill(0);
    clearTimeout(timer);
  }
}
