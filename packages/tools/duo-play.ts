import { join } from "node:path";
import type { BattleKitMask } from "../master-server/src/registered-room.ts";

export type Seat = 1 | 2;
export type Result = { ended: boolean; ct: number; t: number; remaining: number };
type Role = "world" | "seat1" | "seat2";
type Child = Bun.Subprocess<"pipe", "pipe", "pipe">;
const root = join(import.meta.dir, "../..");
const sandbox = "Sandbox: AppContainer, zero capabilities, read-only Bin, x86";
const trailer = "Sandbox: exit=0x00000000, timeout=no";
const maxLine = 65536 + "Duo: state 2 100000 ".length;
const maxSerial = 100000;

function requireDuo(ok: unknown, message: string): asserts ok {
  if (!ok) throw new Error("Duo " + message);
}

function payload(line: string, seat: Seat, serial: number, state: boolean) {
  const prefix = (state ? "Duo: state " : "Duo: command ") + seat + " " + serial + " ";
  requireDuo(line.startsWith(prefix), "unexpected seat, serial or message");
  const text = line.slice(prefix.length);
  requireDuo(state ? text.length >= 16 && text.length <= 65536 && text.length % 4 === 0
    : text.length === 44, "bad payload length");
  const bytes = Buffer.from(text, "base64");
  requireDuo((state ? bytes.length >= 12 && bytes.length <= 49152 : bytes.length === 32) &&
    bytes.toString("base64") === text && bytes.readUInt32LE() === (state ? 0x32564c44 : 0x32434c44) &&
    bytes.readUInt32LE(4) === seat && bytes.readUInt32LE(8) === serial, "invalid payload");
  return bytes;
}

function command(line: string, seat: Seat, serial: number) {
  const bytes = payload(line, seat, serial, false);
  const close = bytes.readUInt16LE(12);
  // The comparisons also reject infinities and NaNs.
  requireDuo(close <= 2 && bytes.readUInt16LE(14) <= 0x3fff &&
    Math.abs(bytes.readFloatLE(16)) <= 90 && Math.abs(bytes.readFloatLE(20)) <= 720 &&
    Math.abs(bytes.readFloatLE(24)) <= 500 && Math.abs(bytes.readFloatLE(28)) <= 500, "invalid controls");
  return { seat, close, bytes };
}

function result(line: string, serial: number, remaining: number): Result {
  const fields = /^Duo: end ([1-9]\d{0,5}) ([01]) (0|[1-9]\d?) (0|[1-9]\d?) ([012])$/.exec(line);
  requireDuo(fields && Number(fields[1]) === serial && Number(fields[5]) === remaining, "invalid result");
  const ended = fields[2] === "1", ct = Number(fields[3]), t = Number(fields[4]);
  requireDuo(ended === (remaining > 0) && (ended ? ct + t === 13 : ct + t <= 13), "inconsistent score");
  return { ended, ct, t, remaining };
}

// The supervisor can report that a single rendering process exited abnormally.
// A transport departure has no action bits and cannot acknowledge a win.
function disconnected(seat: Seat, serial: number) {
  const bytes = Buffer.alloc(32);
  bytes.writeUInt32LE(0x32434c44);
  bytes.writeUInt32LE(seat, 4);
  bytes.writeUInt32LE(serial, 8);
  bytes.writeUInt16LE(1, 12);
  return { seat, close: 1, bytes };
}

// Keep reading all three pipes, including the ones not currently selected.
// A supervisor may only publish a record that has already been requested.
export class Pipe {
  private readonly started = Promise.withResolvers<void>();
  readonly ready = this.started.promise;
  private readonly reads: ((line: string) => void)[] = [];
  private stage: "opening" | "running" | "done" | "clean" | "closed" | "interrupted" = "opening";
  private closing?: Promise<void>;
  private rendered = false;
  private dropped = false;
  private onDrop?: () => void;

  constructor(readonly role: Role, readonly child: Child, private liveSeat: boolean,
              private readonly worldRecord?: (line: string) => void) {}

  async controls(packet: Buffer, seat: Seat, serial: number) {
    if (this.dropped) return disconnected(seat, serial);
    const next = Promise.withResolvers<ReturnType<typeof command>>();
    requireDuo(!this.reads.length && (this.stage === "running" || this.stage === "interrupted"),
      this.role + " busy");
    this.onDrop = () => next.resolve(disconnected(seat, serial));
    this.reads.push(line => {
      const value = command(line, seat, serial);
      if (value.close) this.done();
      else if (serial >= 3) this.rendered = true;
      next.resolve(value);
    });
    try {
      try { await this.write(packet); }
      catch (error) {
        // The stdin close can race the supervisor's final stdout record.
        // A short write alone is never evidence of an isolated crash.
        if (!this.liveSeat || !this.rendered) throw error;
        const limit = setTimeout(() => next.reject(error), 1000);
        try {
          const result = await next.promise;
          if (!this.dropped) throw error;
          return result;
        } finally { clearTimeout(limit); }
      }
      return await next.promise;
    } finally { this.onDrop = undefined; }
  }

  expect<T>(parse: (line: string) => T): Promise<T> {
    requireDuo(this.reads.length < 2 && (this.stage === "opening" || this.stage === "running"),
      this.role + " not available");
    const next = Promise.withResolvers<T>();
    this.reads.push(line => next.resolve(parse(line)));
    return next.promise;
  }

  done() {
    requireDuo(this.stage === "running" && !this.reads.length, this.role + " incomplete reply");
    this.stage = "done";
  }

  private line(raw: string) {
    const line = raw.endsWith("\r") ? raw.slice(0, -1) : raw;
    requireDuo(line.length <= maxLine && !/[\r\0]/.test(line), this.role + " invalid line");
    if (/^(?:Seat: [12] (?:frame|frames)=|Seat kit: seat=|World view: (?:seat|left)=)[a-zA-Z0-9= .\/-]{1,220}$/.test(line))
      console.log(line);
    if (/^(Host error|UI: unsupported|World: unsupported)/.test(line))
      throw new Error("Duo " + this.role + " " + line.slice(0, 160));
    requireDuo(this.stage !== "interrupted", this.role + " extra data after interruption");
    if (this.stage === "opening") {
      requireDuo(line === sandbox, this.role + " missing sandbox");
      this.stage = "running";
      this.started.resolve();
    } else if (this.stage === "clean") {
      requireDuo(line === trailer, this.role + " bad sandbox exit");
      this.stage = "closed";
    } else if (this.liveSeat && this.rendered && this.stage === "running" &&
        /^Sandbox: exit=0x[0-9a-fA-F]{8}, timeout=no$/.test(line) && line !== trailer) {
      this.stage = "interrupted";
    } else if (line.startsWith("World kit:") || (this.worldRecord && line.startsWith("Pair: entered"))) {
      requireDuo(this.role === "world" && this.stage === "running" && this.worldRecord, "unexpected world record");
      this.worldRecord(line);
    } else if (line.startsWith("Duo:")) {
      const read = this.reads.shift();
      requireDuo(read && this.stage === "running", this.role + " unsolicited message");
      read(line);
    } else if (line === "Host: clean exit") {
      requireDuo(this.stage === "done", this.role + " premature exit");
      this.stage = "clean";
    } else {
      requireDuo(this.stage !== "closed" && !line.startsWith("Sandbox:") && line.length <= 8192,
        this.role + " unexpected diagnostic");
    }
  }

  async drain(failed: () => boolean, fail: (error: unknown) => void) {
    let pending = "";
    for await (const chunk of this.child.stdout) {
      if (failed()) continue;
      try {
        const text = pending + Buffer.from(chunk.buffer, chunk.byteOffset, chunk.byteLength).toString("latin1");
        let first = 0;
        for (let end = text.indexOf("\n"); end !== -1; end = text.indexOf("\n", first)) {
          this.line(text.slice(first, end));
          first = end + 1;
        }
        pending = text.slice(first);
        requireDuo(pending.length <= maxLine + 1, this.role + " oversized line");
      } catch (error) { fail(error); } // Drain to EOF even on malformed output.
    }
    const code = await this.child.exited;
    if (!failed() && !pending && this.stage === "interrupted" && code === 1) {
      // Both the final sandbox record and the actual supervisor exit must
      // agree. A world failure, malformed reply or failed check remains fatal.
      this.dropped = true;
      this.reads.length = 0;
      console.warn("Duo " + this.role + " renderer stopped unexpectedly. Removing that player.");
      this.onDrop?.();
      return;
    }
    requireDuo(code === 0, this.role + " exited " + code);
    requireDuo(!pending && this.stage === "closed", this.role + " incomplete shutdown");
  }

  async write(body: Buffer) {
    const frame = Buffer.allocUnsafe(body.length + 4);
    frame.writeUInt32LE(body.length);
    body.copy(frame, 4);
    requireDuo(!this.closing && this.child.exitCode === null &&
      await this.child.stdin.write(frame) === frame.length, this.role + " short write");
    await this.child.stdin.flush();
  }

  end() {
    return this.closing ??= (async () => {
      // A supervisor may already have closed its input after the final
      // record. All data was flushed, and its trailer and exit remain required.
      try { await this.child.stdin.end(); }
      catch (error) {
        if (this.stage === "opening" || this.stage === "running") throw error;
      }
    })();
  }
}

export type Controls = Pick<Pipe, "ready" | "end"> & {
  controls(state: Buffer, seat: Seat, serial: number): Promise<{ seat: Seat; close: number; bytes: Buffer }>;
};

type ObserveWorld = (seats: readonly Seat[], frames: readonly Buffer[]) => void;

export async function relay(world: Pipe, windows: Record<Seat, Controls>, expected: 1 | 2 | undefined, owner: number, guest: number,
                     leave: (seat: Seat) => Promise<void>, active: () => void, observe?: ObserveWorld): Promise<Result> {
  const identities = world.expect(line => requireDuo(line === "Duo: identities", "expected identities"));
  await Promise.all([world.ready, windows[1].ready, windows[2].ready, identities]);
  let outgoing = Buffer.alloc(8);
  outgoing.writeUInt32LE(owner);
  outgoing.writeUInt32LE(guest, 4);
  let online: Seat[] = [1, 2];
  for (let serial = 1; serial <= maxSerial; serial++) {
    active();
    const states = online.map(seat => world.expect(line => payload(line, seat, serial, true)));
    await world.write(outgoing);
    const packets = await Promise.all(states);
    active();
    observe?.(online, packets);
    const commands = await Promise.all(online.map((seat, index) =>
      windows[seat].controls(packets[index]!, seat, serial)));
    active();
    const remaining = commands.filter(input => input.close !== 1);
    const finished = commands.every(input => input.close === 2);
    requireDuo(finished || commands.every(input => input.close !== 2), "partial match acknowledgement");
    if (expected === 2) requireDuo(!commands.some(input => input.close === 1), "unexpected check departure");
    if (expected === 1) requireDuo(commands.every(input => !input.close || input.close === input.seat),
      "unexpected check departure");
    outgoing = Buffer.alloc(64);
    // Promise.all preserves seat order even when the second window answers first.
    for (const input of commands) {
      input.bytes.copy(outgoing, (input.seat - 1) * 32);
      if (input.close) await windows[input.seat].end();
      if (input.close === 1) {
        active();
        await leave(input.seat);
      }
    }
    online = remaining.map(input => input.seat);
    if (finished || !online.length) {
      active();
      const last = world.expect(line => {
        const value = result(line, serial, online.length);
        requireDuo(!expected || (value.ended && value.remaining === expected && online.includes(2)), "bad check result");
        world.done();
        return value;
      });
      await world.write(outgoing);
      const outcome = await last;
      await world.end();
      return outcome;
    }
  }
  throw new Error("Duo frame limit exceeded");
}

type BattleMode = "duo" | "check" | "both" | "network" | "probe";
function nativeMode(role: Role, mode: BattleMode, kitMask: BattleKitMask) {
  const kit = kitMask ? "-kit" + kitMask : "";
  if (mode === "network" || mode === "probe") {
    if (role !== "world") return "game-net-" + role + (mode === "probe" ? "-probe" : "") + kit;
    return "game-duo-world" + kit;
  }
  return "game-duo-" + role + (mode === "both" ? "-check-both" : mode === "check" ? "-check" : "") + kit;
}

// Each participant owns only its local native supervisors. A server owns
// the map alone. Desktop clients have no database or world input channel.
export async function supervised<T>(variant: BattleMode, run: (
    launch: (role: Role) => Pipe, active: () => void,
  ) => Promise<T>, signal?: AbortSignal,
    { kitMask = 0, worldRecord }: { kitMask?: BattleKitMask; worldRecord?: (line: string) => void } = {}): Promise<T> {
  signal?.throwIfAborted();
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));
  const pipes: Pipe[] = [], readers: Promise<void>[] = [];
  const failure = Promise.withResolvers<never>();
  let stopping = false;
  function fail(error: unknown) {
    if (!stopping) {
      stopping = true;
      failure.reject(error);
    }
  }
  function launch(role: Role) {
    requireDuo(!pipes.some(pipe => pipe.role === role) && !stopping, "duplicate or late start");
    const mode = nativeMode(role, variant, kitMask);
    const child = Bun.spawn([join(root, ".local/host/build/host-check.exe"), mode], {
      cwd: root, windowsHide: true, env, stdin: "pipe", stdout: "pipe", stderr: "pipe",
    });
    const pipe = new Pipe(role, child, variant === "duo" && role !== "world", role === "world" ? worldRecord : undefined);
    pipes.push(pipe);
    readers.push(pipe.drain(() => stopping, fail).catch(fail), (async () => {
      for await (const chunk of child.stderr) if (chunk.length) {
        const text = Buffer.from(chunk).toString("latin1", 0, 160).trim();
        const detail = /^Sandbox error at [a-zA-Z ]+: 0x[0-9a-fA-F]{8}$/.test(text) ? text : "stderr";
        fail(new Error("Duo " + role + " " + detail));
      }
    })().catch(fail), child.exited.then(() => {}).catch(fail));
    return pipe;
  }

  const timeout = variant === "probe" ? 80_000 :
    variant === "check" || variant === "both" ? 140_000 : 1_860_000;
  const timer = setTimeout(() => fail(new Error("Duo session timed out")), timeout);
  const abort = () => fail(signal?.reason);
  signal?.addEventListener("abort", abort, { once: true });
  try {
    const job = run(launch, () => requireDuo(!stopping, "stopping"));
    const outcome = await Promise.race([job, failure.promise]);
    await Promise.race([Promise.all(readers), failure.promise]);
    return outcome;
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener("abort", abort);
    stopping = true;
    // Closing the private inputs releases blocked guests. Only the supervisors
    // own the sandbox jobs, so let each one reap its process and drain both pipes.
    await Promise.allSettled([...pipes.map(pipe => pipe.end()), ...readers]);
  }
}

export async function playDuo(check: boolean, owner: number, guest: number,
                              leave: (seat: Seat) => Promise<void>, both = false): Promise<Result> {
  requireDuo(typeof both === "boolean" && (!both || check === true), "invalid two-seat check");
  requireDuo(typeof check === "boolean" && typeof leave === "function" && owner !== guest &&
    [owner, guest].every(id => Number.isInteger(id) && id > 0 && id <= 0x7fffffff), "invalid identities");
  return supervised(both ? "both" : check ? "check" : "duo", async (launch, active) => {
    const world = launch("world"), windows = { 1: launch("seat1"), 2: launch("seat2") };
    return relay(world, windows, both ? 2 : check ? 1 : undefined, owner, guest, leave, active);
  });
}
