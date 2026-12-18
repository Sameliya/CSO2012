import assert from "node:assert/strict";
import { join } from "node:path";
import { listenBattle } from "./battle-link.ts";
import { RemoteSeat, bounded, type SessionMode } from "./battle-session.ts";
import { relay, supervised, type Seat } from "./duo-play.ts";

export type BattleConfig = { host: string; port: number };
export function battleConfig(source: string): BattleConfig {
  const { battle } = Bun.TOML.parse(source) as { battle?: Partial<BattleConfig> };
  if (!battle) return { host: "127.0.0.1", port: 0 };
  if (typeof battle.host !== "string" || typeof battle.port !== "number" ||
      !Number.isInteger(battle.port) || battle.port < 0 || battle.port > 65535)
    throw new Error("Invalid [battle] host or port in server.config.toml");
  return { host: battle.host, port: battle.port };
}
type Options = { mode: SessionMode; automatic: boolean; drop?: Seat };
const root = join(import.meta.dir, "../..");

// The automatic path launches separate Bun clients on loopback, through
// exactly the same stdin and TLS boundaries as the independent desktop.
async function desktop(invite: string, mode: SessionMode, seat: Seat, drop: boolean) {
  const env = Object.fromEntries(Object.entries(process.env).filter(([name]) =>
    /^(?:SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(name)));
  const child = Bun.spawn([process.execPath, join(root, "packages/tools/battle-client.ts"), drop ? "drop" : mode], {
    env, cwd: root, windowsHide: true, stdin: "pipe", stdout: "pipe", stderr: "pipe",
  });
  const read = async (stream: ReadableStream<Uint8Array>) => {
    const decoder = new TextDecoder();
    let log = "";
    for await (const part of stream) {
      if (log.length < 16384) log += decoder.decode(part, { stream: true });
    }
    return log;
  };
  const out = read(child.stdout), err = read(child.stderr);
  try {
    await child.stdin.write(invite + "\n");
    await child.stdin.flush();
  } finally { await child.stdin.end(); }
  const [code, text, errors] = await Promise.all([child.exited, out, err]);
  for (const line of (text + "\n" + errors).split(/\r?\n/)) {
    if (/^(?:Seat: |Battle |Duo |Wrong battle |Invalid |Missing )[a-zA-Z0-9 .:=\/-]{1,155}$/.test(line) &&
        !line.includes("CSO1-")) console.log(line);
  }
  assert.equal(code, 0, "Independent desktop " + seat + " failed");
  assert.equal(errors.length, 0, "Independent desktop diagnostic");
  assert(text.includes("Battle peer " + seat + " connected."));
  if (mode === "probe") {
    assert(text.includes("Seat: " + seat + " frames=" + (drop ? 213 : 360) +
      " round=1 ammo=3 icons=200 shots=1 reload=1 actors=2 retained=" + (drop ? 0 : 1)), "Probe HUD and input");
    if (drop) assert(text.includes("dropped the transport at frame 215"));
    else assert(text.includes("departing=1 ct=2 t=0"), "Departure must reach the remaining HUD");
  }
}

export async function playBattle(config: BattleConfig, options: Options, owner: number, guest: number,
                                  leave: (seat: Seat) => Promise<void>, signal?: AbortSignal) {
  const { automatic, mode, drop } = options;
  if (automatic && config.host !== "127.0.0.1") throw new Error("Automatic checks require loopback");
  if ((!automatic && mode !== "network") || (!!drop !== (mode === "probe"))) throw new Error("Invalid battle request");
  signal?.throwIfAborted();
  const listener = await listenBattle(config.host, config.port, automatic ? 25_000 : 180_000);
  const launched: Promise<void>[] = [];
  let seats: RemoteSeat[] = [];
  const abort = () => listener.close();
  signal?.addEventListener("abort", abort, { once: true });
  try {
    signal?.throwIfAborted();
    if (automatic) {
      for (const seat of [1, 2] as const) {
        const task = desktop(listener.invites[seat - 1]!, mode, seat, drop === seat);
        void task.catch(() => listener.close());
        launched.push(task);
      }
    } else {
      // These are bearer invitations for this one room. Only an interactive
      // local console may show them. Do not redirect them to a log.
      if (!process.stdout.isTTY) throw new Error("Use a local interactive console for invitations");
      console.log("生命之树 · 双人房已开启。两位玩家分别双击 Join-CSO2012.exe 或运行 Start-CSO2012.cmd -join，粘贴各自的邀请。");
      console.log("邀请三分钟有效，每人只能用一次。请私下交给对应的玩家。");
      for (const seat of [1, 2] as const) console.log("玩家 " + seat + "  " + listener.invites[seat - 1]);
    }
    const links = await listener.connected;
    signal?.throwIfAborted();
    const first = new RemoteSeat(1, links[0], mode), second = new RemoteSeat(2, links[1], mode);
    seats = [first, second];
    const expected = mode === "check" ? 1 : mode === "both" ? 2 : undefined;
    console.log("Battle server", mode, "paired two TLS desktops.");
    const outcome = await supervised(mode, (launch, active) =>
      relay(launch("world"), { 1: first, 2: second }, expected, owner, guest, leave, active), signal);
    await bounded(Promise.all(launched), 10_000, "desktops");
    signal?.throwIfAborted();
    for (const { seat, stats } of seats)
      console.log("Battle seat", seat, "frames", stats.frames, "tick", stats.tick, "backlog", stats.highestLag,
        "shots", stats.shots, "distance", Math.round(stats.distance), "afterLeave", stats.afterLeave,
        "moving", stats.continued, "loss", stats.loss);
    if (mode === "probe") {
      const lost = drop === 1 ? first.stats : second.stats;
      const kept = drop === 1 ? second.stats : first.stats;
      assert(lost.loss && !kept.loss && !outcome.ended && !outcome.remaining, "Isolated TLS loss");
      assert(lost.highestLag >= 8 && lost.frames >= 215 && kept.frames >= 362 &&
        kept.afterLeave >= 50 && kept.continued >= 8 && kept.movedAfter > 5 && kept.tick - lost.tick >= 100, "Independent world clock");
      for (const { stats } of seats) assert(stats.shots === 1 && stats.distance > 10, "Independent player motion");
    }
    return outcome;
  } catch (error) {
    signal?.throwIfAborted();
    throw error;
  } finally {
    signal?.removeEventListener("abort", abort);
    listener.close();
    await Promise.allSettled([...seats.map(seat => seat.end()), ...launched]);
  }
}
