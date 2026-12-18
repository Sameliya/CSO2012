import { expect, test } from "bun:test";
import { listen2012, receive2012 } from "../src/listener2012.ts";

const start = Buffer.of(0x41, 4);
const matchMs = 1_870_000;

function fixture() {
  const waits: number[] = [];
  const socket = { destroyed: false, setTimeout(ms: number) { waits.push(ms); } };
  const pending = Promise.withResolvers<boolean>();
  const peer = { selected: true, online: true, receive: () => pending.promise };
  return { waits, socket, peer, pending };
}

test("solo start keeps the connection open only while the host owns the seat", async () => {
  for (const changed of [true, false]) {
    const { waits, socket, peer, pending } = fixture();
    const work = receive2012(socket, peer, start, matchMs);
    expect(waits).toEqual([matchMs]);
    pending.resolve(changed);
    expect(await work).toBe(changed);
    expect(waits).toEqual([matchMs, 180_000]);
  }
});

test("ordinary starts, unselected peers, readiness and malformed requests keep the original deadline", async () => {
  for (const [packet, selected, timeout] of [
    [start, true, undefined], [start, false, matchMs], [Buffer.of(0x41, 3, 2), true, matchMs],
    [Buffer.of(0x41, 4, 0), true, matchMs], [Buffer.of(0x0a), true, matchMs],
  ] as const) {
    const { waits, socket, peer, pending } = fixture();
    peer.selected = selected;
    const work = receive2012(socket, peer, packet, timeout);
    expect(waits).toEqual([]);
    pending.resolve(true);
    await work;
    expect(waits).toEqual([180_000]);
  }
});

test("failed solo starts restore the timer and a disconnected seat is not rearmed", async () => {
  for (const destroyed of [true, false]) {
    const { waits, socket, peer, pending } = fixture();
    const work = receive2012(socket, peer, start, matchMs);
    socket.destroyed = destroyed;
    pending.reject(new Error("host stopped"));
    await expect(work).rejects.toThrow("host stopped");
    expect(waits).toEqual(destroyed ? [matchMs] : [matchMs, 180_000]);
  }
});

test("the longer start timeout cannot be enabled on a fixed port or disabled with an invalid duration", async () => {
  const lobby = { directory() { throw new Error("Unused"); } };
  await expect(listen2012(19001, lobby, matchMs)).rejects.toThrow("private solo listener");
  for (const ms of [0, 180_000, 1_870_000.5, 2_147_483_648, NaN]) {
    await expect(listen2012(0, lobby, ms)).rejects.toThrow("bounded start timeout");
  }
});
