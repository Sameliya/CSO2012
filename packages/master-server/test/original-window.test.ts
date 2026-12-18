import { expect, test } from "bun:test";
import { readGesture } from "../../tools/original-window.ts";

test("WinForms gestures retain the original coordinates and the expected page", () => {
  for (let page = 1; page <= 5; ++page) {
    const gesture = Number(page < 4);
    const click = Buffer.of(page, gesture, 255, 3, 255, 2);
    expect(readGesture(page, click)).toEqual(Buffer.concat([Buffer.of(6, 0), click]));
    expect(readGesture(page, Buffer.of(page, gesture, 0, 0, 0, 0))).toHaveLength(8);
    for (const bad of [
      Buffer.of(page, 1 - gesture, 0, 0, 0, 0),
      Buffer.of(page, gesture, 0, 4, 0, 0),
      Buffer.of(page, gesture, 0, 0, 0, 3),
      Buffer.of(page + 1, gesture, 1, 0, 5, 0),
      click.subarray(0, 5), Buffer.concat([click, click]),
    ]) expect(() => readGesture(page, bad)).toThrow("Unexpected");
  }
  expect(readGesture(6, Buffer.of(6))).toBeUndefined();
  for (const page of [-1, 0, 1.5, 6, 7, NaN])
    expect(() => readGesture(page, Buffer.of(page, 0, 0, 0, 0, 0))).toThrow("Unexpected");
});

test("solo lobby ends with a one-byte acknowledgement of the ready page", () => {
  for (let page = 1; page < 5; ++page) {
    const click = Buffer.of(page, Number(page < 4), 255, 3, 255, 2);
    expect(readGesture(page, click, 5)).toEqual(readGesture(page, click));
    expect(() => readGesture(page, Buffer.of(page), 5)).toThrow("Unexpected");
    expect(() => readGesture(page, Buffer.of(page, Number(page >= 4), 0, 0, 0, 0), 5)).toThrow("Unexpected");
  }
  expect(readGesture(5, Buffer.of(5), 5)).toBeUndefined();
  for (const invalid of [Buffer.of(4), Buffer.of(6), Buffer.of(5, 5), Buffer.of(5, 0, 0, 0, 0, 0)])
    expect(() => readGesture(5, invalid, 5)).toThrow("Unexpected");
  expect(() => readGesture(6, Buffer.of(6), 5)).toThrow("Unexpected");
  expect(() => readGesture(5, Buffer.of(5))).toThrow("Unexpected");
  expect(() => readGesture(4, Buffer.of(4), 4 as 5)).toThrow("Unexpected");
});
