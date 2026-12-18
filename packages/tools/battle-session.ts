import type { BattleKitMask } from "../master-server/src/registered-room.ts";
import type { BattleLink } from "./battle-link.ts";
import { BattleControls } from "./battle-controls.ts";
import type { Controls, Seat } from "./duo-play.ts";

export type SessionMode = "network" | "probe" | "check" | "both";
export const liveMode = (mode: SessionMode) => mode === "network" || mode === "probe";
export function startPacket(seat: Seat, mode: SessionMode, kitMask: BattleKitMask = 0) {
  if (kitMask === 0) return Buffer.from(`CSO2012-1/${seat}/${mode}`, "ascii");
  if (kitMask !== 1 && kitMask !== 2 && kitMask !== 3) throw new Error("Invalid battle kit");
  return Buffer.from(`CSO2012-2/${seat}/${mode}/${kitMask}`, "ascii");
}

export function readStartPacket(packet: Buffer, seat: Seat, mode: SessionMode, account: boolean): BattleKitMask {
  if (packet.equals(startPacket(seat, mode))) return 0;
  if (account) {
    for (const mask of [1, 2, 3] as const) {
      if (packet.equals(startPacket(seat, mode, mask))) return mask;
    }
  }
  throw new Error("Wrong battle version or mode");
}
const startupTicks = [1, 350, 940] as const;
const startupTimeout = 30_000;
const replyTimeout = 6_000;

export async function bounded<T>(job: Promise<T>, ms: number, stage: string) {
  const timeout = Promise.withResolvers<never>();
  const timer = setTimeout(() => timeout.reject(new Error("Battle timeout at " + stage)), ms);
  try { return await Promise.race([job, timeout.promise]); }
  finally { clearTimeout(timer); }
}

// DuoState::actors writes one 74-byte pose per present slot and 69 extra
// bytes after the local pose. The native reader validates the variable records.
export function viewState(data: Buffer, seat: Seat, serial: number,
                          previous?: { tick: number; round: number; mask: number; ended: boolean }) {
  const prefixBytes = 36, poseBytes = 74, localBytes = 69, recordCountsBytes = 12;
  if (!Buffer.isBuffer(data) || data.length < prefixBytes || data.length > 49152 ||
      data.readUInt32LE() !== 0x32564c44 || (seat !== 1 && seat !== 2) ||
      data.readUInt32LE(4) !== seat || data.readUInt32LE(8) !== serial || serial < 1 || serial > 100000)
    throw new Error("Wrong battle state");
  const tick = data.readUInt32LE(12), round = data.readUInt32LE(16), flags = data.readUInt32LE(20);
  const mask = data.readUInt32LE(24);
  const ended = !!(flags & 8);
  if (tick < 1 || tick > 183000 || !round || round > 13 || flags > 15 || ((flags & 8) && round !== 13) ||
      (mask !== 7 && mask !== (seat === 1 ? 5 : 6))) throw new Error("Invalid battle roster or time");
  if ((serial <= startupTicks.length && (tick !== startupTicks[serial - 1] || round !== 1 || flags)) ||
      (previous && (tick <= previous.tick || round < previous.round || round > previous.round + 1)))
    throw new Error("Battle time out of order");
  if (previous && (previous.ended || (mask & previous.mask) !== mask)) throw new Error("Unexpected battle state");
  const actors = mask === 7 ? 3 : 2;
  if (data.length < prefixBytes + actors * poseBytes + localBytes + recordCountsBytes)
    throw new Error("Incomplete battle state");
  const base = prefixBytes + (seat === 2 && (mask & 1) ? poseBytes : 0);
  const x = data.readFloatLE(base + 4), y = data.readFloatLE(base + 8);
  const pitch = data.readFloatLE(base + 28), yaw = data.readFloatLE(base + 32);
  const health = data.readFloatLE(base + 110), fixAngle = data.readUInt32LE(base + 118);
  const dead = data.readUInt32LE(base + 130);
  if (![x, y, pitch, yaw].every(value => Math.abs(value) <= 65536) ||
      !(Math.abs(health) <= 1000000) || fixAngle > 2 || dead > 4) throw new Error("Invalid battle player state");
  return { serial, tick, round, mask, ended, alive: health > 0 && dead === 0, fixAngle, x, y, pitch, yaw };
}

export class RemoteSeat implements Controls {
  readonly ready: Promise<void>;
  private readonly input: BattleControls;
  private state?: ReturnType<typeof viewState>;
  private closing = false;
  private done = false;
  private wake?: () => void;
  private error?: Error;
  private readonly reader: Promise<void>;
  private lastReply = 0;
  private first?: { x: number; y: number };
  private retained?: { x: number; y: number };
  private acknowledged = false;
  readonly stats = { frames: 0, highestLag: 0, progress: 0, shots: 0, distance: 0, afterLeave: 0,
    continued: 0, movedAfter: 0, loss: false, ended: false, tick: 0 };

  constructor(readonly seat: Seat, private readonly link: BattleLink, private readonly mode: SessionMode,
              private readonly waitForReceipt = false, kitMask: BattleKitMask = 0) {
    if (kitMask && !waitForReceipt) throw new Error("Invalid guest battle kit");
    this.input = new BattleControls(seat);
    this.ready = bounded(link.send(startPacket(seat, mode, kitMask)), startupTimeout, "start");
    this.reader = this.receive().catch(error => this.drop(error));
  }

  private drop(error: unknown) {
    if (this.closing || this.done) return;
    if (!liveMode(this.mode) || this.input.received < startupTicks.length || this.state?.ended)
      this.error = error instanceof Error ? error : new Error("Battle connection failed", { cause: error });
    else {
      this.stats.loss = true;
      this.input.disconnect();
    }
    this.closing = true;
    this.wake?.();
    this.link.close();
  }

  private async receive() {
    await this.ready;
    while (!this.closing) {
      const packet = await this.link.read();
      if (this.closing) return;
      const now = performance.now();
      const serial = this.state?.serial ?? 0;
      const closing = packet.length === 32 ? packet.readUInt16LE(12) : -1;
      if (closing < 0 || (closing === 2) !== !!(this.state?.ended && packet.readUInt32LE(8) === serial))
        throw new Error("Unexpected end acknowledgement");
      this.input.push(packet, serial, now);
      this.lastReply = now;
      if (closing) this.closing = true;
      this.wake?.();
    }
  }

  private async waitForReply(serial: number) {
    if (this.input.received >= serial || this.closing) return;
    const pending = Promise.withResolvers<void>();
    this.wake = () => {
      if (this.input.received >= serial || this.closing) pending.resolve();
    };
    try { await bounded(pending.promise, serial <= startupTicks.length ? startupTimeout : replyTimeout, "frame reply"); }
    catch (error) { this.drop(error); }
    finally { this.wake = undefined; }
  }

  // The DLL still receives one command batch for every server frame.
  // Only pre-spawn, final acknowledgements and the deterministic regression
  // mode wait for rendering. Normal play never waits for a slow desktop.
  async controls(data: Buffer, seat: Seat, serial: number) {
    const previous = this.state;
    if (this.done || this.wake || seat !== this.seat || serial !== (previous?.serial ?? 0) + 1)
      throw new Error("Unexpected battle frame");
    const v = viewState(data, seat, serial, previous);
    if (serial >= startupTicks.length &&
        (serial === startupTicks.length || v.fixAngle || v.round !== previous?.round || (v.alive && !previous?.alive)))
      this.input.resetAim(v.pitch, v.yaw, serial);
    this.state = v;
    const live = liveMode(this.mode) && serial > startupTicks.length && !v.ended;
    if (live && (serial - this.input.received > 100 || performance.now() - this.lastReply > 3000))
      this.drop(new Error("Stalled battle client"));
    if (!this.closing) {
      // Let the reader drain complete replies before classifying transport loss.
      void this.link.send(data).catch(() => this.link.close());
      if (!live) await this.waitForReply(serial);
    }
    if (this.done) throw new Error("Battle seat closed");
    if (this.error) throw this.error;
    const bytes = this.input.sample(serial, performance.now());
    const close = bytes.readUInt16LE(12);
    if (v.ended !== (close === 2)) throw new Error("Missing match confirmation");
    this.acknowledged = close === 2;
    const stats = this.stats;
    stats.frames = serial;
    stats.tick = v.tick;
    stats.ended = v.ended;
    if (serial >= startupTicks.length) {
      this.first ??= v;
      stats.distance = Math.max(stats.distance, Math.hypot(v.x - this.first.x, v.y - this.first.y));
      if (bytes.readUInt16LE(14) & 1) stats.shots++;
      if (serial > this.input.received) stats.progress++;
      stats.highestLag = Math.max(stats.highestLag, serial - this.input.received);
      if (v.mask !== 7) {
        this.retained ??= v;
        stats.afterLeave++;
        if (bytes.readFloatLE(24) || bytes.readFloatLE(28)) stats.continued++;
        stats.movedAfter = Math.max(stats.movedAfter, Math.hypot(v.x - this.retained.x, v.y - this.retained.y));
      }
    }
    return { seat, close, bytes };
  }

  end() {
    if (!this.done) {
      this.done = true;
      this.closing = true;
      this.wake?.();
      if (!this.waitForReceipt || !this.acknowledged) this.link.close();
    }
    return this.reader;
  }
}
