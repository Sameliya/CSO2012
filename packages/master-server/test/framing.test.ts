import { expect, test } from "bun:test";
import { encodePlainFrame, GREETING_CANDIDATE, PlainFrameDecoder, type PlainFrame } from "../src/framing.ts";

test("the proposed welcome line is a separate 18-byte text message", () => {
  const bytes = new TextEncoder().encode(GREETING_CANDIDATE);
  expect(bytes.length).toBe(18);
  expect(bytes[0]).toBe(0x7e);
  expect(bytes[17]).toBe(0x0a);
  expect(new TextDecoder().decode(bytes.slice(1, 16))).toBe("SERVERCONNECTED");
});

test("one-byte reads and every two-part split yield the same complete frames", () => {
  const input = Uint8Array.of(0x55, 255, 3, 0, 0x55, 0, 1, 0x55, 0, 0, 0, 0x55, 1, 1, 0, 0x7e);
  const expected = [
    { sequence: 255, payload: Uint8Array.of(0x55, 0, 1) },
    { sequence: 0, payload: new Uint8Array(0) },
    { sequence: 1, payload: Uint8Array.of(0x7e) },
  ];
  function decode(parts: Uint8Array[]) {
    const decoder = new PlainFrameDecoder();
    const frames: PlainFrame[] = [];
    for (const chunk of parts) decoder.push(chunk, frame => frames.push(frame));
    decoder.finish();
    return frames;
  }
  for (let i = 0; i <= input.length; i++) {
    expect(decode([input.slice(0, i), input.slice(i)])).toEqual(expected);
  }
  expect(decode(Array.from(input, n => Uint8Array.of(n)))).toEqual(expected);
});

test("payload lengths are unsigned little-endian and exclude the four header bytes", () => {
  for (const size of [0, 1, 255, 256, 0x1234, 65535]) {
    const payload = new Uint8Array(size).fill(0x89);
    const encoded = encodePlainFrame({ sequence: 1, payload });
    expect(encoded.length).toBe(size + 4);
    expect(encoded.slice(0, 4)).toEqual(Uint8Array.of(0x55, 1, size & 255, size >>> 8));
    const decoder = new PlainFrameDecoder();
    const frames: PlainFrame[] = [];
    decoder.push(encoded, frame => frames.push(frame));
    encoded.fill(0);
    decoder.finish();
    expect(frames).toEqual([{ sequence: 1, payload }]);
  }
  expect(() => encodePlainFrame({ sequence: 1, payload: new Uint8Array(65536) })).toThrow();
  for (const sequence of [-1, 256, 0.5, NaN]) {
    expect(() => encodePlainFrame({ sequence, payload: new Uint8Array(0) })).toThrow();
  }
});

test("truncation, unknown framing and sequence gaps stop the local test decoder", () => {
  const ignore = () => {};
  for (const chunk of [Uint8Array.of(0x55), Uint8Array.of(0x55, 1, 2, 0, 7)]) {
    const decoder = new PlainFrameDecoder();
    decoder.push(chunk, ignore);
    expect(() => decoder.finish()).toThrow("Truncated frame");
  }
  const decoder = new PlainFrameDecoder();
  decoder.push(Uint8Array.of(0x55, 4, 0, 0), ignore);
  expect(() => decoder.push(Uint8Array.of(0x55, 6, 0, 0), ignore)).toThrow("sequence");
  expect(() => decoder.push(new Uint8Array(0), ignore)).toThrow("closed");
  expect(() => new PlainFrameDecoder().push(Uint8Array.of(0x16), ignore)).toThrow("marker");
});
