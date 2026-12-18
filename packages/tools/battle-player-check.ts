import assert from "node:assert/strict";
import { join } from "node:path";
import { isRegistration, type Registration } from "../master-server/src/accounts.ts";
import type { BattleKitMask } from "../master-server/src/registered-room.ts";
import { joinBattle, listenBattle } from "./battle-link.ts";
import { bounded, RemoteSeat } from "./battle-session.ts";
import { relay, supervised, type Seat } from "./duo-play.ts";

type Mode = "probe" | "check" | "both";
type Command = Mode | "prepare" | `${"account" | "store"}-${Mode}`;
export type Desktop = { code: number; out: string; err: string };
export type AccountPlayerStep = { action: 0; status: 0 } |
  { action: 1 | 2; status: 0 | 1 | 2 | 3 | 4 | 5; input: Registration };
export type StorePlayerAction = 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8;
const loopback = "127.0.0.1";
const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
  /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));

async function pipeDesktop(root: string, command: Command, payload: Buffer, beforeAuth?: Promise<void>): Promise<Desktop> {
  const child = Bun.spawn([join(root, "Join-CSO2012.exe"), "--" + command], {
    cwd: root, env, windowsHide: true, stdin: "pipe", stdout: "pipe", stderr: "pipe",
  });
  const send = async (bytes: Buffer) => {
    assert(await child.stdin.write(bytes) === bytes.length, "Short desktop input");
    await child.stdin.flush();
  };
  const deliver = async () => {
    try {
      if (!beforeAuth) await send(payload);
      else {
        // Pair first so the other seat can log in before the duplicate-account attempt.
        await send(payload.subarray(0, 101));
        await Promise.race([beforeAuth, child.exited.then(() => {
          throw new Error("Portable account player closed before the check input");
        })]);
        await send(payload.subarray(101));
      }
    } finally { await child.stdin.end(); }
  };
  const [code, out, err] = await Promise.all([
    child.exited, new Response(child.stdout).text(), new Response(child.stderr).text(), deliver(),
  ]);
  return { code, out, err };
}

async function desktop(root: string, command: Command, line: string): Promise<Desktop> {
  const payload = Buffer.from(line + "\n", "utf8");
  try {
    const report = await pipeDesktop(root, command, payload);
    assert(!line || command === "prepare" || (!report.out.includes(line) && !report.err.includes(line)),
      "Input appeared in diagnostics");
    return report;
  } finally { payload.fill(0); }
}

export function encodeAccountPlayerInput(mode: Mode, invitation: string, steps: readonly AccountPlayerStep[],
                                         actions?: readonly StorePlayerAction[]) {
  assert((mode === "probe" || mode === "check" || mode === "both") && /^CSA1-[A-Za-z0-9_-]{95}$/.test(invitation),
    "Account player requires a preflight mode and a local account invitation");
  const invite = Buffer.from(invitation.slice(5), "base64url");
  try {
    assert(invite.length === 71 && invite.readUInt32BE(0) === 0x7f000001, "Account player requires loopback");
  } finally { invite.fill(0); }
  assert(steps.length >= 1 && steps.length <= 8, "Invalid account player preflight length");
  if (actions) {
    assert(actions.length <= 6 && actions.every((action, index) => Number.isInteger(action) &&
      action >= 1 && action <= 8 && (action !== 7 || index === actions.length - 1)),
    "Invalid store action plan");
    assert(steps.at(-1)?.action === 1, "Store actions require a successful login");
  }
  const endOfLogin = 102 + steps.length * 52;
  const payload = Buffer.alloc(endOfLogin + (actions ? 1 + actions.length : 0));
  try {
    payload.write(invitation, "ascii");
    payload[100] = 10;
    payload[101] = steps.length;
    for (const [i, step] of steps.entries()) {
      const { action, status } = step;
      const terminal = action === 0 || (action === 1 && status === 0);
      assert(terminal === (i === steps.length - 1), "Invalid account player preflight sequence");
      const start = 102 + i * 52;
      if (action === 0) {
        assert(status === 0, "Invalid cancellation status");
        continue;
      }
      assert((action === 1 || action === 2) && Number.isInteger(status) && status >= 0 &&
        (action === 1 ? status <= 5 : (status === 0 || status === 1 || status === 3 || status === 4)) &&
        isRegistration(step.input) && /^game_[a-f0-9]{8}$/i.test(step.input.username),
        "Invalid account player preflight input");
      const { username, password } = step.input;
      payload.set([status, action, username.length, password.length], start);
      payload.write(username, start + 4, 16, "ascii");
      payload.write(password, start + 20, 32, "ascii");
    }
    if (actions) {
      payload[endOfLogin] = actions.length;
      payload.set(actions, endOfLogin + 1);
    }
    return payload;
  } catch (error) {
    payload.fill(0);
    throw error;
  }
}

async function runAccountPreflight(root: string, mode: Mode, invitation: string, steps: readonly AccountPlayerStep[],
                                   beforeAuth?: Promise<void>, actions?: readonly StorePlayerAction[]): Promise<Desktop> {
  const payload = encodeAccountPlayerInput(mode, invitation, steps, actions);
  try {
    const report = await pipeDesktop(root, actions ? `store-${mode}` : `account-${mode}`, payload, beforeAuth);
    const diagnostics = report.out + report.err;
    assert(!/CS[OA]1-[A-Za-z0-9_-]{95}/.test(diagnostics) && !diagnostics.includes(invitation) &&
      steps.every(step => step.action === 0 ||
        (!diagnostics.includes(step.input.username) && !diagnostics.includes(step.input.password))),
      "Sensitive input appeared in account player diagnostics");
    return report;
  } finally { payload.fill(0); }
}

export function runAccountPlayer(root: string, mode: Mode, invitation: string,
                                 steps: readonly AccountPlayerStep[], beforeAuth?: Promise<void>): Promise<Desktop> {
  return runAccountPreflight(root, mode, invitation, steps, beforeAuth);
}

export function runStorePlayer(root: string, mode: Mode, invitation: string, steps: readonly AccountPlayerStep[],
                               actions: readonly StorePlayerAction[]): Promise<Desktop> {
  return runAccountPreflight(root, mode, invitation, steps, undefined, actions);
}

export async function prepareBattlePlayer(root: string, archive: string) {
  const { code, out, err } = await desktop(root, "prepare", archive);
  assert(code === 0 && !err && out.trim() === "原版文件校验通过。", "Portable original-file preparation failed");
}

async function preflight(first: string, archive: string) {
  await prepareBattlePlayer(first, archive);
  const badInvite = await desktop(first, "probe", "invalid");
  assert(badInvite.code === 1 && /^邀请无效/.test(badInvite.err), "Malformed invitation or diagnostic encoding");

  const room = await listenBattle(loopback, 0, 25_000);
  const tasks: Promise<Desktop>[] = [];
  try {
    const altered = Buffer.from(room.invites[0].slice(5), "base64url");
    altered[7]! ^= 1;
    const badPin = await desktop(first, "probe", "CSO1-" + altered.toString("base64url"));
    altered.fill(0);
    assert(badPin.code === 1 && /^服务器证书与邀请不符/.test(badPin.err), "Mismatched TLS pin was accepted");

    const active = desktop(first, "probe", room.invites[0]);
    tasks.push(active);
    void active.catch(() => room.close());
    const peer = await joinBattle(room.invites[1], 12_000);
    const [desktopLink] = await room.connected;
    try {
      const duplicate = await desktop(first, "prepare", "");
      assert(duplicate.code === 1 && /^此文件夹已有加入器在运行/.test(duplicate.err), "Concurrent preparation was accepted");

      await desktopLink.send(Buffer.from("CSO2012-1/1/network"));
      const failed = await bounded(active, 8_000, "mode rejection");
      assert(failed.code === 1 && /^房间模式与加入器不匹配/.test(failed.err), "Unexpected room mode was accepted");
    } finally { peer.link.close(); }
    await prepareBattlePlayer(first, "");
    console.log("Player preflight passed: UTF-8, invitation syntax, certificate pin, room mode and directory lock.");
  } finally {
    room.close();
    await Promise.allSettled(tasks);
  }
}

export function verifySeatKit(lines: readonly string[], seat: Seat, kitMask: BattleKitMask) {
  const records = lines.filter(line => line.startsWith("Seat kit:"));
  if (!kitMask) {
    assert.equal(records.length, 0, "Unexpected equipment in a starter room");
    return records;
  }
  const deagle = !!(kitMask & 1 << (seat - 1));
  const weapon = deagle ? 26 : 16;
  const ammunition = deagle ? [[7, 70], [6, 70], [7, 69]] : [[12, 24], [11, 24], [12, 23]];
  const prefix = `Seat kit: seat=${seat} mask=${kitMask} `;
  assert.equal(records.length, 4, "Missing original weapon and ammunition evidence");
  let previous = 0;
  for (const [index, [clip, reserve]] of ammunition.entries()) {
    const row = records[index]!;
    const stage = /^frame=([1-9]\d{0,5}) weapon=(16|26) clip=(\d+) reserve=(\d+)$/.exec(row.slice(prefix.length));
    assert(row.startsWith(prefix) && stage && Number(stage[1]) > previous && Number(stage[1]) <= 100000 &&
      Number(stage[2]) === weapon && Number(stage[3]) === clip && Number(stage[4]) === reserve,
    "Incorrect original pistol, shot or reload on seat " + seat);
    previous = Number(stage[1]);
  }
  const summary = records[3]!;
  assert(summary.startsWith(prefix) &&
    new RegExp(`^weapon=${weapon} ammo=3 icons=200 hands=[1-9]\\d* remoteModels=[1-9]\\d*` +
      " shots=1 reload=[1-9]\\d* localAudio=[1-9]\\d* remoteAudio=[1-9]\\d* reloadAudio=[1-9]\\d*$")
      .test(summary.slice(prefix.length)), "Original hands, models or sound missing on seat " + seat);
  return records;
}

export function verifyBattlePlayer(report: Desktop, seat: Seat, mode: Mode, kitMask: BattleKitMask = 0) {
  assert(report.code === 0 && !report.err, "Portable player " + seat + " failed or failed sandbox cleanup");
  const lines = report.out.trim().split(/\r?\n/);
  assert(lines.includes("玩家 " + seat + " 已进图。按 Esc 释放鼠标，再按一次离场。"), "Missing player ready record");
  const summaries = lines.filter(line => line.startsWith("Seat: " + seat + " frames="));
  assert.equal(summaries.length, 1, "Missing player summary");
  const summary = /^Seat: [12] frames=(\d+) round=(\d+) ammo=3 icons=200 shots=1 reload=[1-9]\d* actors=2 retained=([01])$/.exec(summaries[0]!);
  assert(summary, "Original HUD, weapon or actor checks failed");
  const [, frames, round, retained] = summary;
  if (mode === "probe") assert(Number(frames) === 360 && round === "1");
  else if (mode === "check" && seat === 1) assert(Number(frames) >= 200 && round === "2" && retained === "0");
  else assert(Number(frames) >= 200 && round === "13" && retained === (mode === "check" ? "1" : "0"));
  return [summaries[0]!, ...verifySeatKit(lines, seat, kitMask)].join("\n");
}

async function checkMatch(roots: [string, string], mode: Mode) {
  const room = await listenBattle(loopback, 0, 25_000);
  const tasks = roots.map((root, index) => {
    const task = desktop(root, mode, room.invites[index]!);
    void task.catch(() => room.close());
    return task;
  });
  const seats: RemoteSeat[] = [];
  try {
    const links = await room.connected;
    const one = new RemoteSeat(1, links[0], mode), two = new RemoteSeat(2, links[1], mode);
    seats.push(one, two);
    const departures: Seat[] = [];
    const expected = mode === "check" ? 1 : mode === "both" ? 2 : undefined;
    const result = await supervised(mode, (launch, active) =>
      relay(launch("world"), { 1: one, 2: two }, expected, 301, 922, async seat => { departures.push(seat); }, active));
    const reports = await bounded(Promise.all(tasks), 10_000, "portable players");
    console.log(verifyBattlePlayer(reports[0]!, 1, mode));
    console.log(verifyBattlePlayer(reports[1]!, 2, mode));
    if (mode === "probe") {
      assert(!result.ended && result.remaining === 0 && departures.length === 2);
      for (const { stats } of seats) assert(!stats.loss && stats.shots === 1 && stats.distance > 10);
    } else {
      assert(result.ended && result.remaining === expected && result.ct + result.t === 13);
      assert(mode === "check" ? departures.length === 1 && departures[0] === 1 : departures.length === 0);
    }
    for (const { seat, stats } of seats) {
      console.log("Player " + seat + " protocol frames=" + stats.frames + " tick=" + stats.tick +
        " shots=" + stats.shots + " distance=" + Math.round(stats.distance) + " transport-loss=" + stats.loss);
    }
    console.log(mode + " passed, score " + result.ct + ":" + result.t + ", players remaining " + result.remaining + ".");
  } finally {
    room.close();
    await Promise.allSettled([...seats.map(seat => seat.end()), ...tasks]);
  }
}

if (import.meta.main) {
  try {
    const [mode, first, second, archive = ""] = Bun.argv.slice(2);
    assert(Bun.argv.length <= 6 && (mode === "prepare" || mode === "all" || mode === "probe" || mode === "check" || mode === "both")
      && first && second && first.toLowerCase() !== second.toLowerCase(), "Choose a mode and two distinct portable roots");
    if (mode === "prepare") {
      await Promise.all([prepareBattlePlayer(first, archive), prepareBattlePlayer(second, archive)]);
      console.log("Both portable roots verified.");
    } else {
      await preflight(first, archive);
      await prepareBattlePlayer(second, archive);
      const modes: Mode[] = mode === "all" ? ["probe", "check", "both"] : [mode];
      for (const next of modes) await checkMatch([first, second], next);
    }
  } catch (error) {
    const message = error instanceof Error ? error.message : "";
    console.error(message && !/CS[OA]1-/.test(message) ? message : "Portable player check failed.");
    process.exitCode = 1;
  }
}
