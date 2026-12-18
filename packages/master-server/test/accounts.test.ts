import { expect, test } from "bun:test";
import { isRegistration, RegistrationLimit } from "../src/accounts.ts";
import { startServer } from "../src/main.ts";

const user = { username: "Test_1", password: "Test_Secret@1" };
const config = { hostname: "127.0.0.1", port: 0 } as const;

test("validate the exact payload, length boundaries and ASCII constraints", () => {
  for (const size of [4, 16]) {
    for (const length of [8, 32]) {
      expect(isRegistration({ username: "A".repeat(size), password: "~".repeat(length) })).toBe(true);
    }
  }
  for (const name of ["ab", "0".repeat(17), "abc_", "a-b-c", "中文名字", "abcde\n"]) {
    expect(isRegistration({ ...user, username: name })).toBe(name === "abc_");
  }
  for (const password of ["1".repeat(7), "1".repeat(33), "A word here", "Superfine\n", "中文密码测试样例"]) {
    expect(isRegistration({ ...user, password })).toBe(false);
  }
  for (const bad of [null, 123, [], {}, { ...user, admin: true }, { ...user, username: ["abcd"] }]) {
    expect(isRegistration(bad)).toBe(false);
  }
});

test("limit work in flight and allow attempts again after one minute", () => {
  const gate = new RegistrationLimit();
  expect(gate.enter(0)).toBe(true);
  expect(gate.enter(0)).toBe(true);
  expect(gate.enter(0)).toBe(false);
  gate.leave();
  gate.leave();
  for (let i = 0; i < 10; i++) {
    expect(gate.enter(1)).toBe(true);
    gate.leave();
  }
  expect(gate.enter(59_999)).toBe(false);
  expect(gate.enter(60_000)).toBe(true);
});

test("HTTP errors never echo a payload or database error", async () => {
  const app = startServer(config, {
    async ready() { return false; },
    async register() { throw new Error("private database details"); },
  });
  try {
    const url = `http://127.0.0.1:${app.server!.port}/api/auth/register`;
    const send = (body: string, type = "application/json") => fetch(url, {
      method: "POST", headers: { "content-type": type }, body, signal: AbortSignal.timeout(3000),
    });
    for (const data of ["{", "null", JSON.stringify({ ...user, username: "x" })]) {
      const result = await send(data);
      expect(result.status).toBe(400);
      expect(await result.json()).toEqual({ ok: false });
    }
    expect((await send(JSON.stringify(user), "text/plain")).status).toBe(400);
    for (let i = 0; i < 13; i++) {
      const result = await send(JSON.stringify(user));
      expect(result.status).toBe(i === 12 ? 429 : 503);
      expect(await result.json()).toEqual({ ok: false });
    }
  } finally {
    await app.stop(true);
  }
});
