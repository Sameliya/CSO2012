import { expect, test } from "bun:test";
import { BattleControls } from "../../tools/battle-controls.ts";

const attack = 1, jump = 2, duck = 4, forward = 8, secondary = 1 << 11, reload = 1 << 13;

function packet(serial: number, options: {
  seat?: number; close?: number; buttons?: number; pitch?: number; yaw?: number; forward?: number; side?: number;
} = {}) {
  const out = Buffer.alloc(32);
  out.writeUInt32LE(0x32434c44);
  out.writeUInt32LE(options.seat ?? 1, 4);
  out.writeUInt32LE(serial, 8);
  out.writeUInt16LE(options.close ?? 0, 12);
  out.writeUInt16LE(options.buttons ?? 0, 14);
  out.writeFloatLE(options.pitch ?? 0, 16);
  out.writeFloatLE(options.yaw ?? 0, 20);
  out.writeFloatLE(options.forward ?? 0, 24);
  out.writeFloatLE(options.side ?? 0, 28);
  return out;
}

test("each seat takes the three warm-up replies once, then holds only movement and aim", () => {
  for (const seat of [1,2] as const) {
    const input = new BattleControls(seat);
    expect(input.received).toBe(0);
    for (const serial of [1,2,3]) {
      const frame = packet(serial, { seat, pitch: 10, yaw: -60, forward: 400, side: -10,
        buttons: attack | jump | duck | forward | secondary | reload });
      input.resetAim(0, 10, serial);
      input.push(frame, serial, serial * 1000);
      const expected = Buffer.from(frame);
      frame.fill(0);
      expect(input.received).toBe(serial);
      const result = input.sample(serial, serial * 1000 + 1);
      expect(result).toEqual(expected);
      result.fill(255);
    }
    for (const [serial, time] of [[4,3020], [5,3200]] as const)
      expect(input.sample(serial, time)).toEqual(packet(serial, {
        seat, pitch: 10, yaw: -60, forward: 400, side: -10, buttons: duck | forward,
      }));
    expect(input.sample(6, 3200.01)).toEqual(packet(6, { seat, pitch: 10, yaw: -60 }));
    expect(input.sample(7, 5000)).toEqual(packet(7, { seat, pitch: 10, yaw: -60 }));
    expect(input.received).toBe(3);
  }
});

test("backlogged presses survive a release while view and movement come from the newest eligible reply", () => {
  const input = new BattleControls(1);
  for (let i = 1; i <= 4; i++) input.sample(i, i * 20);
  input.push(packet(1, { buttons: attack | forward, forward: 500, yaw: 300 }), 5, 90);
  input.push(packet(2, { buttons: attack | jump | reload, pitch: 30 }), 5, 91);
  input.push(packet(3, { buttons: secondary | duck, forward: -300 }), 5, 92);
  input.push(packet(4, { side: 20, yaw: -200 }), 5, 93);
  const pulses = attack | jump | reload | secondary;
  expect(input.sample(5, 95)).toEqual(packet(5, { buttons: pulses, side: 20, yaw: -200 }));
  expect(input.sample(6, 120)).toEqual(packet(6, { side: 20, yaw: -200 }));
  input.push(packet(5, { buttons: attack, yaw: 30 }), 7, 135);
  input.push(packet(6, { buttons: 0, yaw: 31 }), 7, 136);
  expect(input.sample(7, 140)).toEqual(packet(7, { buttons: attack, yaw: 31 }));
  expect(input.sample(8, 141)).toEqual(packet(8, { yaw: 31 }));
});

test("delayed or stale replies advance the receive serial without replaying old actions", () => {
  const input = new BattleControls(1);
  input.resetAim(4, 12, 1);
  input.sample(1, 0);
  input.sample(2, 100);
  input.sample(3, 200);
  input.push(packet(1, { buttons: attack, yaw: 330 }), 4, 201);
  input.push(packet(2, { buttons: jump, yaw: 331 }), 4, 201);
  expect(input.sample(4, 301)).toEqual(packet(4, { pitch: 4, yaw: 12 }));
  input.push(packet(3, { buttons: reload, forward: 123, yaw: 332 }), 5, 310);
  expect(input.sample(5, 320)).toEqual(packet(5, { buttons: reload, forward: 123, yaw: 332 }));
  expect(input.sample(6, 401)).toEqual(packet(6, { yaw: 332 }));
  for (let i = 7; i <= 70; i++) input.sample(i, 401 + i);
  input.push(packet(4, { buttons: attack, forward: 100 }), 71, 480);
  expect(input.received).toBe(4);
  expect(input.sample(71, 481)).toEqual(packet(71, { yaw: 332 }));
});

test("respawn discards held, queued and in-flight controls from the prior aim", () => {
  const input = new BattleControls(1);
  input.push(packet(1, { buttons: attack, forward: 20, yaw: 67 }), 1, 1);
  input.sample(1, 2);
  input.sample(2, 3);
  input.sample(3, 4);
  input.push(packet(2, { buttons: jump, side: -500, yaw: 68 }), 4, 5);
  input.resetAim(-20, -179.5, 4);
  input.push(packet(3, { buttons: reload, pitch: 50 }), 4, 6);
  expect(input.received).toBe(3);
  expect(input.sample(4, 7)).toEqual(packet(4, { pitch: -20, yaw: -179.5 }));
  input.push(packet(4, { buttons: attack, yaw: 88 }), 5, 8);
  expect(input.sample(5, 9)).toEqual(packet(5, { buttons: attack, yaw: 88 }));
  input.push(packet(5, { buttons: secondary }), 6, 10);
  input.push(packet(6, { buttons: jump, yaw: 22 }), 6, 11);
  input.resetAim(20, 180, 6);
  expect(input.sample(6, 12)).toEqual(packet(6, { buttons: jump, yaw: 22 }));
});

test("close, finish and disconnect take precedence and emit a single empty terminal response", () => {
  for (const close of [1,2]) {
    const input = new BattleControls(2);
    input.sample(1, 0);
    input.push(packet(1, { seat: 2, buttons: attack, yaw: 20 }), 2, 5);
    input.push(packet(2, { seat: 2, close, buttons: 0x3fff, yaw: 400, side: -100 }), 2, 6);
    expect(input.received).toBe(2);
    expect(() => input.push(packet(3, { seat: 2 }), 3, 7)).toThrow();
    input.disconnect();
    expect(input.sample(2, 1000)).toEqual(packet(2, { seat: 2, close }));
    expect(() => input.sample(3, 1001)).toThrow();
    expect(() => input.push(packet(3, { seat: 2 }), 3, 1001)).toThrow();
    expect(() => input.resetAim(0, 0, 3)).toThrow();
  }
  const input = new BattleControls(1);
  input.push(packet(1, { buttons: reload, pitch: -90 }), 1, 0);
  input.disconnect();
  input.disconnect();
  expect(input.received).toBe(1);
  expect(input.sample(1, 1)).toEqual(packet(1, { close: 1 }));
  const stale = new BattleControls(1);
  stale.sample(1, 0);
  stale.resetAim(10, 20, 2);
  stale.push(packet(1, { close: 1 }), 2, 500);
  expect(stale.sample(2, 501)).toEqual(packet(2, { close: 1 }));
});

test("validate the 32-byte native limits, magic, seat, clock and serial without consuming rejected data", () => {
  for (const bad of [0, 3, 1.5, NaN]) expect(() => new BattleControls(bad as 1)).toThrow();
  const input = new BattleControls(1);
  const wrong = packet(1);
  wrong[0] = 0;
  const invalid = [wrong, packet(0), packet(2), packet(1, { seat: 2 }), packet(1, { buttons: 0x4000 }),
    packet(1, { close: 3 }), packet(1, { close: 1, pitch: NaN }), Buffer.alloc(33), new Uint8Array(packet(1)) as Buffer];
  for (let i = 0; i < 32; i++) invalid.push(packet(1).subarray(0,i));
  for (const [offset, limit] of [[16,90],[20,720],[24,500],[28,500]] as const)
    for (const n of [Infinity, -Infinity, NaN, limit+1, -limit-1]) {
      const bytes = packet(1);
      bytes.writeFloatLE(n, offset);
      invalid.push(bytes);
    }
  for (const bytes of invalid) expect(() => input.push(bytes, 1, 10)).toThrow();
  for (const n of [-1, 0, 1.5, 100001, Infinity, NaN]) {
    expect(() => input.push(packet(1), n, 0)).toThrow();
    expect(() => input.sample(n, 0)).toThrow();
    expect(() => input.resetAim(0, 0, n)).toThrow();
  }
  for (const n of [NaN, Infinity, -1]) {
    expect(() => input.sample(1, n)).toThrow();
    expect(() => input.push(packet(1), 1, n)).toThrow();
  }
  expect(() => input.resetAim(NaN, 0, 1)).toThrow();
  expect(() => input.resetAim(91, 0, 1)).toThrow();
  expect(() => input.resetAim(0, -721, 1)).toThrow();
  expect(input.received).toBe(0);
  const exact = packet(1, { buttons: 0x3fff, pitch: -90, yaw: 720, forward: 500, side: -500 });
  input.push(exact, 3, 1.5);
  expect(() => input.push(packet(1), 3, 2)).toThrow();
  expect(() => input.push(packet(2), 2, 2)).toThrow();
  expect(() => input.push(packet(2), 3, 1)).toThrow();
  expect(() => input.sample(2, 2)).toThrow();
  expect(() => input.sample(1, 1)).toThrow();
  expect(input.sample(1, 1.5)).toEqual(exact);
  expect(() => input.sample(1, 2)).toThrow();
  expect(() => input.resetAim(0, 0, 1)).toThrow();
  expect(() => input.push(packet(2), 3, 1)).toThrow();
  input.push(packet(2), 3, 2);
  expect(input.received).toBe(2);
});

test("64 queued controls are bounded, never sampled early, and can be superseded by an exit", () => {
  for (const terminal of [false,true]) {
    const input = new BattleControls(1);
    for (let serial = 1; serial <= 64; serial++)
      input.push(packet(serial, { yaw: serial, buttons: serial === 2 ? attack : 0 }), 65, serial);
    expect(() => input.push(packet(65), 65, 65)).toThrow();
    expect(input.received).toBe(64);
    if (terminal) {
      input.push(packet(65, { close: 1 }), 65, 65);
      expect(input.sample(1, 66)).toEqual(packet(1, { close: 1 }));
    } else {
      expect(input.sample(1, 66)).toEqual(packet(1, { yaw: 1 }));
      input.push(packet(65), 65, 67);
      expect(input.sample(2, 68)).toEqual(packet(2, { yaw: 2, buttons: attack }));
      expect(input.sample(3, 69)).toEqual(packet(3, { yaw: 3 }));
    }
  }
});

test("one seat can leave while the other continues to the exact native serial limit", () => {
  const owner = new BattleControls(1), guest = new BattleControls(2);
  owner.push(packet(1, { buttons: attack, yaw: -15, forward: 95 }), 1, 0);
  owner.sample(1, 0);
  owner.disconnect();
  expect(owner.sample(2, 20)).toEqual(packet(2, { close: 1 }));
  guest.resetAim(20, 35, 1);
  expect(guest.sample(1, 0)).toEqual(packet(1, { seat: 2, pitch: 20, yaw: 35 }));
  const bytes = packet(1, { seat: 2, yaw: 36, side: -100 });
  for (let n = 2; n <= 100000; n++) {
    bytes.writeUInt32LE(n - 1, 8);
    guest.push(bytes, n, n * 20);
    const out = guest.sample(n, n * 20);
    if (out.readUInt32LE(8) !== n || out.readUInt32LE(12) || out.readFloatLE(28) !== -100)
      throw new Error("Incorrect input at frame " + n);
  }
  guest.push(packet(100000, { seat: 2 }), 100000, 2000001);
  expect(guest.received).toBe(100000);
  expect(() => guest.push(packet(100001, { seat: 2 }), 100001, 2000010)).toThrow();
  expect(() => guest.sample(100001, 2000010)).toThrow();
});
