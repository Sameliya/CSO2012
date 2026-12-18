import { expect, test } from "bun:test";
import { join } from "node:path";
import { playDuo, supervised } from "../../tools/duo-play.ts";

type Frame = readonly [number | null, number | null];
type Options = {
  frames?: Frame[]; check?: boolean; both?: boolean; maxSize?: boolean; earlyExit?: boolean;
  edit?: (role: number, line: string) => string;
  fault?: "launch" | "short" | "leave" | "stderr" | "exit" | "flush" | "stall";
  ids?: [number, number];
  crash?: { seat: 1 | 2; serial: number; code?: number; tail?: string; afterReply?: boolean };
};
const header = "Sandbox: AppContainer, zero capabilities, read-only Bin, x86";
const trailer = "Sandbox: exit=0x00000000, timeout=no";
const root = join(import.meta.dir, "../../..");

function packet(seat: number, serial: number, close: number | null, maxSize = false) {
  const state = close === null;
  const data = Buffer.alloc(state ? maxSize ? 49152 : 12 : 32);
  data.writeUInt32LE(state ? 0x32564c44 : 0x32434c44);
  data.writeUInt32LE(seat, 4);
  data.writeUInt32LE(serial, 8);
  if (!state) {
    data.writeUInt16LE(close, 12);
    data.writeUInt16LE(0x3fff, 14);
    data.writeFloatLE(-90, 16);
    data.writeFloatLE(720, 20);
    data.writeFloatLE(500, 24);
    data.writeFloatLE(-500, 28);
  }
  return data;
}

// No executables are started. Each simulated process responds only after
// its framed input has been flushed, and exits only when its input closes.
class Supervisor {
  private out!: ReadableStreamDefaultController<Uint8Array>;
  private err!: ReadableStreamDefaultController<Uint8Array>;
  private readonly exit = Promise.withResolvers<number>();
  readonly stdout = new ReadableStream<Uint8Array>({ start: ctrl => { this.out = ctrl; } });
  readonly stderr = new ReadableStream<Uint8Array>({ start: ctrl => { this.err = ctrl; } });
  readonly exited = this.exit.promise;
  exitCode: number | null = null;
  writes = 0;
  flushes = 0;
  closes = 0;
  pending?: Buffer;

  constructor(readonly role: number, private options: Options, private respond: (frame: Buffer) => void) {
    this.say(header);
    this.say("Ordinary setup log");
    if (!role) this.say("Duo: identities");
    if (role === 2 && options.fault === "stderr") this.err.enqueue(Buffer.of(10));
  }

  interrupt() {
    const { code = 1, tail = "Sandbox: exit=0x00000001, timeout=no" } = this.options.crash!;
    this.say(tail);
    this.out.close();
    this.err.close();
    this.exitCode = code;
    this.exit.resolve(code);
  }

  say(line: string) {
    if (this.options.earlyExit && (line.startsWith("Duo: end ") ||
        (line.startsWith("Duo: command ") && Buffer.from(line.split(" ")[4]!, "base64").readUInt16LE(12)))) {
      this.out.enqueue(Buffer.from(line + "\r\nHost: clean exit\r\n" + trailer + "\r\n"));
      this.out.close();
      this.err.close();
      this.exitCode = 0;
      this.exit.resolve(0);
      return;
    }
    const bytes = Buffer.from((this.options.edit?.(this.role, line) ?? line) + "\r\n", "latin1");
    // Split both a protocol token and CRLF; long states cross several reads.
    this.out.enqueue(bytes.subarray(0, 3));
    for (let i = 3; i < bytes.length - 1; i += 8000)
      this.out.enqueue(bytes.subarray(i, Math.min(i + 8000, bytes.length - 1)));
    this.out.enqueue(bytes.subarray(-1));
  }

  readonly stdin = {
    write: (bytes: Buffer) => {
      expect(this.pending).toBeUndefined();
      expect(this.exitCode).toBeNull();
      expect(bytes.readUInt32LE()).toBe(bytes.length - 4);
      this.pending = Buffer.from(bytes.subarray(4));
      this.writes++;
      return bytes.length - Number(this.options.fault === "short");
    },
    flush: async () => {
      await Promise.resolve();
      if (this.options.fault === "flush") throw new Error("flush failed");
      const bytes = this.pending!;
      this.pending = undefined;
      this.flushes++;
      this.respond(bytes);
    },
    end: async () => {
      this.closes++;
      if (this.exitCode !== null) throw new Error("input already closed");
      this.say("Host: clean exit");
      this.say(trailer);
      this.out.close();
      this.err.close();
      await Promise.resolve();
      this.exitCode = this.options.fault === "exit" ? 124 : 0;
      this.exit.resolve(this.exitCode);
    },
  };
}

async function simulate(options: Options = {}) {
  const { check = true, frames = [[0, 0], [1, 0], [null, 2]], ids = [101, 0x7fffffff] } = options;
  const children: Supervisor[] = [], left: number[] = [];
  let serial = 0, pending = 0, leaving = false;
  function reply(role: number, bytes: Buffer) {
    if (options.fault === "stall") return;
    const frame = frames[serial - 1]!;
    if (!role) {
      if (!serial) {
        expect(bytes.length).toBe(8);
        expect([bytes.readUInt32LE(), bytes.readUInt32LE(4)]).toEqual(ids);
      } else {
        expect(bytes.length).toBe(64);
        for (const [index, close] of frame.entries()) {
          const slot = index + 1;
          const control = bytes.subarray(index * 32, index * 32 + 32);
          if (options.crash?.seat === slot && close === 1) {
            const leaving = packet(slot, serial, close);
            leaving.fill(0, 14);
            expect(control).toEqual(leaving);
          } else expect(control).toEqual(close === null ? Buffer.alloc(32) : packet(slot, serial, close));
          if (close === 1) expect(left).toContain(slot);
        }
        if (serial === frames.length) {
          const players = frame.filter(value => value === 2).length;
          children[0]!.say("Duo: end " + serial + (players ? " 1 6 7 " : " 0 2 1 ") + players);
          return;
        }
      }
      const next = frames[serial++]!;
      pending = next.filter(value => value !== null).length;
      if (options.crash?.afterReply && serial > options.crash.serial &&
          next[options.crash.seat - 1] !== null) pending--;
      for (const [index, close] of next.entries()) {
        if (close === null) continue;
        const seat = index + 1;
        children[0]!.say("Duo: state " + seat + " " + serial + " " +
          packet(seat, serial, null, options.maxSize).toString("base64"));
      }
      return;
    }
    expect(bytes).toEqual(packet(role, serial, null, options.maxSize));
    if (--pending) return;
    // Both states have arrived. Seat two answers first.
    for (const seat of [2, 1]) {
      const close = frame[seat - 1]!;
      if (close === null) continue;
      const crash = options.crash;
      if (crash?.seat === seat) {
        if (crash.serial === serial && !crash.afterReply) {
          children[seat]!.interrupt();
          continue;
        }
        if (serial > crash.serial) continue;
      }
      children[seat]!.say("Renderer: tick " + serial);
      children[seat]!.say("Duo: command " + seat + " " + serial + " " +
        packet(seat, serial, close).toString("base64"));
      if (crash?.seat === seat && crash.afterReply && crash.serial === serial) children[seat]!.interrupt();
    }
  }

  const spawn = Bun.spawn;
  const fake = ((args: string[], config: { cwd: string; env: object }) => {
    const role = children.length;
    if (options.fault === "launch" && role === 2) throw new Error("launch failed");
    expect(role).toBeLessThan(3);
    expect(args).toEqual([join(root, ".local/host/build/host-check.exe"),
      "game-duo-" + ["world", "seat1", "seat2"][role] + (options.both ? "-check-both" : check ? "-check" : "")]);
    expect(config).toMatchObject({ cwd: root, stdin: "pipe", stdout: "pipe", stderr: "pipe", windowsHide: true });
    for (const key of Object.keys(config.env))
      expect(key).toMatch(/^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i);
    const child = new Supervisor(role, options, bytes => reply(role, bytes));
    children.push(child);
    return child;
  }) as unknown as typeof Bun.spawn;
  Bun.spawn = fake;
  try {
    expect(Bun.spawn).toBe(fake);
    const outcome = await playDuo(check, ids[0], ids[1], async seat => {
      expect(leaving).toBe(false);
      leaving = true;
      await Promise.resolve();
      if (options.fault === "leave") throw new Error("leave failed");
      left.push(seat);
      leaving = false;
    }, options.both);
    expect(children.length).toBe(3);
    for (const child of children) expect(child.flushes).toBe(child.writes);
    return { outcome, left, writes: children.map(child => child.writes) };
  } finally {
    Bun.spawn = spawn;
    for (const child of children) {
      expect(child.closes).toBe(1);
      expect(child.exitCode).not.toBeNull();
    }
  }
}

test("each window sees only its own states and the survivor continues", async () => {
  for (const maxSize of [false, true]) {
    expect(await simulate({ maxSize })).toEqual({
      outcome: { ended: true, ct: 6, t: 7, remaining: 1 }, left: [1], writes: [4, 2, 3],
    });
  }
});

test("a terminal command and clean exit can arrive together before stdin is closed", async () => {
  expect((await simulate({ earlyExit: true })).outcome).toEqual({ ended: true, ct: 6, t: 7, remaining: 1 });
});

test("the second check requires both original seats through the same final frame", async () => {
  const frames: Frame[] = [[0, 0], [0, 0], [2, 2]];
  expect(await simulate({ both: true, frames })).toEqual({
    outcome: { ended: true, ct: 6, t: 7, remaining: 2 }, left: [], writes: [4, 3, 3],
  });
  await expect(simulate({ both: true, frames, check: false })).rejects.toThrow("invalid two-seat check");
  for (const frame of [[1, 0], [0, 1], [1, 1]] as const)
    await expect(simulate({ both: true, frames: [frame], fault: "leave" })).rejects.toThrow("check departure");
  for (const frame of [[2, 0], [0, 2], [1, 2], [2, 1]] as const)
    await expect(simulate({ both: true, frames: [frame] })).rejects.toThrow("partial");
  for (const end of ["3 1 6 7 1", "3 0 6 7 2", "3 1 6 6 2", "2 1 6 7 2"])
    await expect(simulate({ both: true, frames, edit: (_, line) =>
      line.startsWith("Duo: end ") ? "Duo: end " + end : line })).rejects.toThrow("Duo");
});

test("live exits stay ordered, departed slots are blank and both seats may finish", async () => {
  expect(await simulate({ check: false, frames: [[1, 1]] })).toEqual({
    outcome: { ended: false, ct: 2, t: 1, remaining: 0 }, left: [1, 2], writes: [2, 1, 1],
  });
  expect(await simulate({ check: false, frames: [[0, 1], [0, null], [1, null]] })).toEqual({
    outcome: { ended: false, ct: 2, t: 1, remaining: 0 }, left: [2, 1], writes: [4, 3, 1],
  });
  expect(await simulate({ check: false, frames: [[2, 2]] })).toEqual({
    outcome: { ended: true, ct: 6, t: 7, remaining: 2 }, left: [], writes: [2, 1, 1],
  });
});

test("the relay rejects out-of-order and noncanonical lines and incomplete shutdown", async () => {
  for (const change of [
    (s: string) => s.replace(header, "unexpected sandbox"),
    (s: string) => s.replace("Duo: identities", "Duo: identities\nDuo: identities"),
    (s: string) => s.replace("Duo: state 1 1 ", "Duo: state 2 1 "),
    (s: string) => s.replace("Duo: state 2 1 ", "Duo: state 2 01 "),
    (s: string) => s.startsWith("Duo: state 1 ") ? s + "    " : s,
    (s: string) => s.startsWith("Duo: command ") ? s.slice(0, -2) + "B=" : s,
    (s: string) => s.startsWith("Duo: command 2 ") ? s + "\n" + s : s,
    (s: string) => s.replace("Duo: end 3", "Duo: end 2"),
    (s: string) => s.replace(" 1 6 7 1", " 1 6 6 1"),
    (s: string) => s.replace(" 1 6 7 1", " 1 6 7 2"),
    (s: string) => s.replace(" 1 6 7 1", " 0 6 7 1"),
    (s: string) => s.replace("Host: clean exit", "Duo: extra"),
    (s: string) => s.replace(trailer, "Sandbox: exit=0x00000000, timeout=yes"),
    (s: string) => s.replace("Ordinary setup log", "x".repeat(65560)),
  ]) await expect(simulate({ edit: (_, line) => change(line) })).rejects.toThrow("Duo");
});

test("state and command bodies bind the magic, serial, seat and finite controls", async () => {
  for (const type of ["state", "command"]) {
    const mutations = [
      (b: Buffer) => b.writeUInt32LE(0), (b: Buffer) => b.writeUInt32LE(2, 4),
      (b: Buffer) => b.writeUInt32LE(3, 8),
    ];
    if (type === "command") {
      mutations.push((b: Buffer) => b.writeUInt16LE(3, 12), (b: Buffer) => b.writeUInt16LE(0x4000, 14));
      for (const [offset, limit] of [[16, 90], [20, 720], [24, 500], [28, 500]] as const)
        for (const value of [NaN, Infinity, -Infinity, limit + 1, -limit - 1])
          mutations.push((b: Buffer) => b.writeFloatLE(value, offset));
    }
    for (const mutate of mutations) {
      await expect(simulate({ edit: (_, line) => {
        const prefix = "Duo: " + type + " 1 1 ";
        if (!line.startsWith(prefix)) return line;
        const bytes = Buffer.from(line.slice(prefix.length), "base64");
        mutate(bytes);
        return prefix + bytes.toString("base64");
      }})).rejects.toThrow("Duo");
    }
  }
});

test("invalid identities, mixed terminal commands and unexpected check departures fail", async () => {
  for (const id of [0, -1, 1.5, Infinity, 101, 0x80000000])
    await expect(simulate({ ids: [101, id] })).rejects.toThrow("invalid identities");
  for (const frame of [[1, 2], [2, 0], [0, 2]] as const)
    await expect(simulate({ check: false, frames: [frame] })).rejects.toThrow("partial");
  for (const frame of [[2, 2], [0, 1], [1, 1]] as const)
    await expect(simulate({ frames: [frame] })).rejects.toThrow("check departure");
});

test("spawn, stream, callback and host errors drain every opened supervisor", async () => {
  for (const fault of ["launch", "short", "flush", "stderr", "exit", "leave"] as const)
    await expect(simulate({ fault })).rejects.toThrow();
  for (const diagnostic of ["Host error", "World: unsupported", "UI: unsupported"])
    await expect(simulate({ edit: (role, line) => role === 2 && line === "Ordinary setup log"
      ? diagnostic + " fixture" : line })).rejects.toThrow("seat2 " + diagnostic);
});

test("both session deadlines close the three inputs and await a stalled world's exit", async () => {
  const schedule = globalThis.setTimeout;
  const deadlines: number[] = [];
  globalThis.setTimeout = ((callback: () => void, ms: number) => {
    deadlines.push(ms);
    return schedule(callback, 0);
  }) as typeof schedule;
  try {
    for (const check of [true, false])
      await expect(simulate({ check, fault: "stall" })).rejects.toThrow("Duo session timed out");
    expect(deadlines).toEqual([140_000, 1_860_000]);
  } finally { globalThis.setTimeout = schedule; }
});

test("host shutdown releases a supervised world blocked on its command pipe", async () => {
  const child = new Supervisor(0, {}, () => {});
  const spawn = Bun.spawn;
  Bun.spawn = (() => child) as unknown as typeof Bun.spawn;
  try {
    const stop = new AbortController();
    const reason = new Error("Battle host shut down");
    const session = supervised("network", async launch => {
      const world = launch("world");
      const identities = world.expect(line => expect(line).toBe("Duo: identities"));
      await Promise.all([world.ready, identities]);
      stop.abort(reason);
      await world.expect(() => {});
    }, stop.signal);
    await expect(session).rejects.toBe(reason);
    expect(child.closes).toBe(1);
    expect(child.exitCode).toBe(0);
  } finally { Bun.spawn = spawn; }
});

test("an acknowledged live renderer failure leaves the world and the other seat running", async () => {
  for (const seat of [1, 2] as const) for (const afterReply of [false, true]) {
    const frames: Frame[] = [[0, 0], [0, 0], [0, 0]];
    if (seat === 1) frames.push([1, 0], [null, 0], [null, 2]);
    else frames.push([0, 1], [0, null], [2, null]);
    const result = await simulate({ check: false, frames, crash: { seat, serial: afterReply ? 3 : 4, afterReply } });
    expect(result.left).toEqual([seat]);
    expect(result.outcome).toEqual({ ended: true, ct: 6, t: 7, remaining: 1 });
  }
});

test("a renderer crash requires an active window and matching exit evidence", async () => {
  const frames: Frame[] = [[0, 0], [0, 0], [0, 0], [1, 0], [null, 2]];
  const crash = { seat: 1, serial: 4 } as const;
  for (const value of [
    { ...crash, serial: 3 }, { ...crash, code: 0 }, { ...crash, code: 124 },
    { ...crash, tail: trailer }, { ...crash, tail: "Sandbox: exit=0x00000001, timeout=yes" },
    { ...crash, tail: "Sandbox: exit=0x00000001, timeout=no\r\nDuo: extra" },
  ]) await expect(simulate({ check: false, frames, crash: value })).rejects.toThrow("Duo");
  await expect(simulate({ check: true, frames, crash })).rejects.toThrow("Duo");
});
