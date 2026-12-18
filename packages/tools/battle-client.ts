import { createInterface } from "node:readline";
import { joinBattle, type BattleLink } from "./battle-link.ts";
import { readStartPacket, bounded, viewState, type SessionMode } from "./battle-session.ts";
import { supervised, type Seat } from "./duo-play.ts";

// A private invitation is read once, never passed on a command line or to
// the game process. Automated peers also enter through this stdin boundary.
async function readInvitation() {
  if (process.stdin.isTTY) console.log("输入本场邀请并按回车。请只使用来自房主的邀请。");
  const input = createInterface({ input: process.stdin, terminal: false });
  try {
    const line = await input[Symbol.asyncIterator]().next();
    if (line.done || typeof line.value !== "string" || line.value.length > 110)
      throw new Error("Missing invitation");
    return line.value.trim();
  } finally { input.close(); process.stdin.pause(); }
}

export async function renderBattleClient(mode: SessionMode, seat: Seat, link: BattleLink, drop: boolean, account = false) {
  if (drop && mode !== "probe") throw new Error("Invalid probe");
  const start = await bounded(link.read(), 200_000, "waiting room");
  const kitMask = readStartPacket(start, seat, mode, account);
  return supervised(mode, async (launch, active) => {
    const viewer = launch(seat === 1 ? "seat1" : "seat2");
    await bounded(viewer.ready, 30_000, "viewer start");
    let previous: ReturnType<typeof viewState> | undefined;
    for (let serial = 1; serial <= 100000; serial++) {
      const startup = serial <= 3;
      const data = await bounded(link.read(), startup ? 38_000 : 10_000, "map");
      const state = viewState(data, seat, serial, previous);
      previous = state;
      active();
      const result = await bounded(viewer.controls(data, seat, serial), startup ? 30_000 : 6000, "viewer reply");
      if (state.ended !== (result.close === 2)) throw new Error("Invalid viewer finish");
      active();
      // The probe creates a real backlog, then severs TLS without a quit
      // packet. The other computer must still be able to play.
      if (drop && serial === 100) await Bun.sleep(450);
      if (drop && serial === 215) {
        link.close();
        viewer.done();
        await viewer.end();
        console.log("Battle probe dropped the transport at frame " + serial);
        return { close: 1, round: state.round, kitMask };
      }
      await bounded(link.send(result.bytes), 6000, "send controls");
      if (result.close) {
        await viewer.end();
        console.log("Battle peer " + seat + " stopped at frame " + serial + " round " + state.round);
        return { close: result.close, round: state.round, kitMask };
      }
    }
    throw new Error("View frame limit exceeded");
  }, undefined, { kitMask });
}

export async function runBattleClient(mode: SessionMode, invitation: string, drop: boolean) {
  if (drop && mode !== "probe") throw new Error("Invalid probe");
  const { seat, link } = await joinBattle(invitation, 12_000);
  try {
    console.log("Battle peer " + seat + " connected. Waiting for both players.");
    await renderBattleClient(mode, seat, link, drop);
  } finally { link.close(); }
}

if (import.meta.main) {
  try {
    const mode = Bun.argv[2] ?? "network";
    const drop = mode === "drop";
    if (Bun.argv.length > 3 || !["drop", "network", "probe", "check", "both"].includes(mode))
      throw new Error("Unknown battle mode");
    await runBattleClient(drop ? "probe" : mode as SessionMode, await readInvitation(), drop);
  } catch (error) {
    const reason = error instanceof Error ? error.message : "";
    // Only controlled error messages. No invitation or system paths.
    console.error(/^(?:Battle |Duo |Wrong battle |Invalid |View frame |Missing )[a-zA-Z0-9 .:-]{1,140}$/.test(reason)
      ? reason : "Battle client could not start or the connection was lost.");
    process.exitCode = 1;
  }
}
