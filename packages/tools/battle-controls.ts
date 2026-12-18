// Match DuoCommand::valid in dedicated-host/duo-flow.hpp. The reply serial
// identifies the rendered state. The world consumes one new serial per frame.
const command = 0x32434c44;
const maxSerial = 100000;
const maxQueue = 64;
const holdMs = 200;
// Duck, forward, back, turn left/right, move left/right, run. All other
// buttons are pulses and must never be synthesized for a missing reply.
const movement = 0x0004 | 0x0008 | 0x0010 | 0x0080 | 0x0100 | 0x0200 | 0x0400 | 0x1000;

type Input = {
  serial: number; time: number; buttons: number;
  pitch: number; yaw: number; forward: number; side: number;
};

function validSerial(n: number) {
  return Number.isInteger(n) && n >= 1 && n <= maxSerial;
}

function validAim(pitch: number, yaw: number) {
  return Number.isFinite(pitch) && Math.abs(pitch) <= 90 && Number.isFinite(yaw) && Math.abs(yaw) <= 720;
}

export class BattleControls {
  private readonly queue: Input[] = [];
  private readonly sampledAt = new Float64Array(maxQueue);
  private sent = 0;
  private accepted = 0;
  private sampled = 0;
  private now = 0;
  private minimum = 1;
  private closing = 0;
  private ended = false;
  private pitch = 0;
  private yaw = 0;
  private held?: Input;

  constructor(private readonly seat: 1 | 2) {
    if (seat !== 1 && seat !== 2) throw new Error("Invalid battle seat");
  }

  get received(): number { return this.accepted; }

  private checkTime(now: number) {
    if (!Number.isFinite(now) || now < this.now) throw new Error("Invalid battle input clock");
  }

  private close(code: number) {
    this.closing = code;
    this.queue.length = 0;
    this.held = undefined;
  }

  push(packet: Buffer, sent: number, now: number): void {
    this.checkTime(now);
    if (this.closing || this.ended) throw new Error("Battle input after close");
    if (!Buffer.isBuffer(packet) || packet.length !== 32 || packet.readUInt32LE(0) !== command ||
        packet.readUInt32LE(4) !== this.seat) throw new Error("Invalid battle command");
    const serial = packet.readUInt32LE(8);
    if (!validSerial(sent) || sent < this.sent || serial !== this.accepted + 1 || serial > sent)
      throw new Error("Out-of-order battle reply");
    const close = packet.readUInt16LE(12), buttons = packet.readUInt16LE(14);
    const pitch = packet.readFloatLE(16), yaw = packet.readFloatLE(20);
    const forward = packet.readFloatLE(24), side = packet.readFloatLE(28);
    if (close > 2 || buttons > 0x3fff || !validAim(pitch, yaw) ||
        !(Math.abs(forward) <= 500 && Math.abs(side) <= 500)) throw new Error("Invalid battle controls");

    if (close) {
      // A terminal reply takes priority even if the motion queue is full.
      this.close(close);
    } else if (serial >= this.minimum && this.sampled - serial < maxQueue) {
      // A reply to an already sampled frame has spent part of its budget
      // in transit. Receiving it late must not renew that budget.
      const time = serial <= this.sampled ? this.sampledAt[serial % maxQueue]! : now;
      if (now - time <= holdMs) {
        if (this.queue.length >= maxQueue) throw new Error("Too many pending battle controls");
        this.queue.push({ serial, time, buttons, pitch, yaw, forward, side });
      }
    }
    this.accepted = serial;
    this.sent = sent;
    this.now = now;
  }

  resetAim(pitch: number, yaw: number, serial: number): void {
    if (this.ended || !validAim(pitch, yaw) || !validSerial(serial) || serial < this.minimum || serial <= this.sampled)
      throw new Error("Invalid battle aim reset");
    this.minimum = serial;
    this.pitch = pitch;
    this.yaw = yaw;
    this.held = undefined;
    while (this.queue.length && this.queue[0]!.serial < serial) this.queue.shift();
  }

  disconnect(): void {
    if (!this.ended && !this.closing) this.close(1);
  }

  sample(serial: number, now: number): Buffer {
    this.checkTime(now);
    if (this.ended || !validSerial(serial) || serial !== this.sampled + 1)
      throw new Error("Out-of-order battle frame");
    this.sampled = serial;
    this.sampledAt[serial % maxQueue] = now;
    this.now = now;
    const out = Buffer.alloc(32);
    out.writeUInt32LE(command, 0);
    out.writeUInt32LE(this.seat, 4);
    out.writeUInt32LE(serial, 8);
    if (this.closing) {
      this.ended = true;
      out.writeUInt16LE(this.closing, 12);
      return out;
    }

    let pulses = 0;
    while (this.queue.length && this.queue[0]!.serial <= serial) {
      const input = this.queue.shift()!;
      if (now - input.time > holdMs) continue;
      pulses |= input.buttons & ~movement;
      this.pitch = input.pitch;
      this.yaw = input.yaw;
      this.held = input;
    }
    out.writeFloatLE(this.pitch, 16);
    out.writeFloatLE(this.yaw, 20);
    const held = this.held;
    if (held && now - held.time <= holdMs) {
      out.writeUInt16LE(pulses | (held.buttons & movement), 14);
      out.writeFloatLE(held.forward, 24);
      out.writeFloatLE(held.side, 28);
    }
    return out;
  }
}
