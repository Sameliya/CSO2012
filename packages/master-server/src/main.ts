import { Elysia } from "elysia";
import type { PlayStatus } from "./local-play.ts";
import { Accounts, isRegistration, RegistrationLimit } from "./accounts.ts";
import { localDatabase, readDatabaseInput } from "./database.ts";
import { join } from "node:path";
import { startGateway } from "./gateway.ts";
import { check2012, listen2012 } from "./listener2012.ts";

export function parseConfig(source: string, section: "http" | "lobby" = "http") {
  const config = Bun.TOML.parse(source) as Partial<Record<typeof section, { host?: unknown; port?: unknown }>>;
  const endpoint = config[section] ?? (section === "lobby" ? { host: "127.0.0.1", port: 19001 } : undefined);
  if (endpoint?.host !== "127.0.0.1") {
    throw new Error("Local server only supports " + section + ".host = 127.0.0.1");
  }
  const { port } = endpoint;
  if (typeof port !== "number" || !Number.isInteger(port) || port < 0 || port > 65535) {
    throw new Error(section + ".port must be an integer between 0 and 65535");
  }
  return { hostname: endpoint.host, port } as const;
}

export function startServer(
  config: ReturnType<typeof parseConfig>,
  accounts?: Pick<Accounts, "register" | "ready">,
  gateway?: Pick<Awaited<ReturnType<typeof startGateway>>, "ready" | "port" | "lobby">,
  original?: Awaited<ReturnType<typeof listen2012>>,
) {
  const limit = new RegistrationLimit();
  return new Elysia({ serve: { maxRequestBodySize: 4096 } })
    .onError(({ code, status }) => {
      if (code === "NOT_FOUND") return status(404, { ok: false });
      if (code === "PARSE" || code === "VALIDATION") return status(400, { ok: false });
      return status(503, { ok: false });
    })
    .get("/health", () => ({ status: "ok" }))
    .get("/api/status", async ({ set }) => {
      set.headers["cache-control"] = "no-store";
      const registration = await accounts?.ready() ?? false;
      const lobbyReady = original?.ready() ?? false;
      return {
        registration, lobbyReady, gameReady: false,
        gameStatus: lobbyReady ? "大厅在线 · 原版待接入" : "大厅离线",
        ...(lobbyReady && original ? { lobbyHost: original.host, lobbyPort: original.port,
          binaryConnections: original.connections(), binaryPlayers: original.online() } : {}),
        ...(gateway?.ready() ? { servicePort: gateway.port, directory: gateway.lobby.directory() } : {}),
      };
    })
    .post("/api/auth/register", async ({ request, body, status, set }) => {
      set.headers["cache-control"] = "no-store";
      const type = request.headers.get("content-type")?.split(";")[0]?.trim().toLowerCase();
      if (type !== "application/json" || !isRegistration(body)) return status(400, { ok: false });
      if (!accounts) return status(503, { ok: false });
      if (!limit.enter()) return status(429, { ok: false });
      try {
        if (!await accounts.register(body)) return status(409, { ok: false });
        return status(201, { ok: true, username: body.username });
      } finally {
        limit.leave();
      }
    })
    .listen(config);
}

async function launchWindow(url: string, check: boolean, play?: () => Promise<PlayStatus>) {
  const launcher = join(import.meta.dir, "../../../.local/launcher/Reunion.exe");
  // Start child processes with a minimal Windows environment. No database credentials.
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(systemroot|windir|temp|tmp|appdata|localappdata|userprofile|programdata|programfiles(\(x86\))?|path|comspec|os|username|userdomain|homedrive|homepath)$/i.test(key)));
  const args = [launcher, "--api", url];
  if (check) args.push("--check-window");
  if (play && !check) {
    // Local Start button only. No HTTP or lobby endpoint accepts launch
    // requests, user data or credentials from this control pipe.
    args.push("--local-play");
    const desktop = Bun.spawn(args, { env, stdin: "pipe", stdout: "pipe", stderr: "ignore" });
    try {
      for await (const bytes of desktop.stdout) {
        if (bytes.length !== 1 || bytes[0] !== 0x50) throw new Error("Unexpected launcher action");
        const outcome = await play();
        if (await desktop.stdin.write(Buffer.of(outcome)) !== 1) throw new Error("Launcher closed");
        await desktop.stdin.flush();
      }
      if (await desktop.exited !== 0) throw new Error("Local play launcher stopped");
      return;
    } finally {
      if (desktop.exitCode === null) desktop.kill();
      await desktop.exited;
    }
  }
  const gui = Bun.spawn(args, { env, stdout: "inherit", stderr: "inherit" });
  const exitCode = await gui.exited;
  if (exitCode !== 0) throw new Error(`Launcher exited with code ${exitCode}`);
  if (check) console.log("Local launcher reached the running master and rendered a hidden window.");
}

// A separately launched window never owns the database or the lobby.
export async function checkRunningMaster(port: number) {
  if (!Number.isInteger(port) || port < 1 || port > 65535) throw new Error("A fixed local HTTP port is required");
  const url = "http://127.0.0.1:" + port + "/";
  const response = await fetch(url + "api/status", {
    signal: AbortSignal.timeout(5000), redirect: "error",
  });
  const status = await response.json() as Record<string, unknown>;
  const expected = status.lobbyHost === "127.0.0.1" && status.lobbyReady === true;
  const lobby = status.lobbyPort;
  if (!response.ok || status.registration !== true || !expected ||
      typeof lobby !== "number" || !Number.isInteger(lobby) || lobby < 1 || lobby > 65535) {
    throw new Error("2012 lobby unavailable");
  }
  return url;
}

async function runLocal() {
  const local = Bun.file(new URL("../../../server.config.toml", import.meta.url));
  const example = Bun.file(new URL("../../../server.config.example.toml", import.meta.url));
  const source = (await local.exists()) ? local : example;
  const text = await source.text();
  const config = parseConfig(text);
  const check = process.argv.includes("--check");
  if (process.argv.includes("--connect")) {
    let url;
    try { url = await checkRunningMaster(config.port); }
    catch {
      console.error("No local 2012 lobby. Start Start-Server.cmd first.");
      process.exitCode = 1;
      return;
    }
    await launchWindow(url, check);
    return;
  }
  const db = Bun.env.CSO_PG_PORT
    ? localDatabase(Number(Bun.env.CSO_PG_PORT), "cso_runtime", Bun.env.CSO_PG_PASSWORD ?? "")
    : undefined;
  const accounts = db && new Accounts(db);
  if (accounts && !await accounts.ready()) throw new Error("Cannot connect to the local accounts database");
  let gateway: Awaited<ReturnType<typeof startGateway>> | undefined;
  let original: Awaited<ReturnType<typeof listen2012>> | undefined;
  let app: ReturnType<typeof startServer>;
  try {
    if (accounts && db) {
      gateway = await startGateway(db, accounts);
      const lobby = parseConfig(text, "lobby");
      original = await listen2012(check ? 0 : lobby.port, gateway.lobby);
    }
    app = startServer({ ...config, port: check ? 0 : config.port }, accounts, gateway, original);
  } catch (error) {
    await original?.close();
    await gateway?.close();
    await db?.close();
    throw error;
  }
  const url = `http://127.0.0.1:${app.server!.port}/`;
  console.log(`Local service: ${url}  Registration: ${accounts ? "on" : "off"}`);
  if (original && gateway) {
    console.log(`2012 lobby TCP: ${original.host}:${original.port}  Local JSON TCP: 127.0.0.1:${gateway.port}`);
  }
  if (process.argv.includes("--console")) {
    console.log("Open another terminal and run Start-CSO2012.cmd -connect to launch the registration window.");
  }
  let stopping = false;
  async function shutdown() {
    if (stopping) return;
    stopping = true;
    await app.stop(true);
    await original?.close();
    await gateway?.close();
    await db?.close();
  }
  process.on("SIGINT", shutdown);
  process.on("SIGTERM", shutdown);
  if (process.argv.includes("--console") && !check && !process.argv.includes("--launcher")) {
    console.log("Press Enter to stop the server and the local database.");
    process.stdin.once("data", () => {
      process.stdin.pause();
      void shutdown();
    });
  }
  if (check || process.argv.includes("--launcher")) {
    try {
      if (check) {
        const response = await fetch(url + "api/status", { signal: AbortSignal.timeout(5000) });
        const result = await response.json() as Record<string, unknown>;
        if (!response.ok || result.registration !== true) throw new Error("Registration unavailable");
        if (!original || !gateway || result.lobbyReady !== true || result.lobbyPort !== original.port
          || result.servicePort !== gateway.port || result.gameReady !== false) throw new Error("Lobby unavailable");
        await check2012(original.port);
        console.log("2012 TCP: greeting, synthetic version and directory refresh passed. Original game unverified.");
        console.log("Startup check passed");
      }
      if (process.argv.includes("--launcher")) {
        const lobby = gateway?.lobby;
        const play = !check && db && lobby ? async () => {
          const { playRegistered } = await import("./local-play.ts");
          return playRegistered(db,lobby);
        } : undefined;
        await launchWindow(url, check, play);
      }
    } finally {
      await shutdown();
    }
  }
}

async function runBattleAccount() {
  if (Bun.argv.length !== 3) throw new Error("Invalid account battle entry");
  const { port, password } = await readDatabaseInput();
  const db = localDatabase(port, "cso_runtime", password);
  const stop = new AbortController();
  const end = () => stop.abort();
  process.once("SIGINT", end);
  process.once("SIGTERM", end);
  try {
    const { battleConfig } = await import("../../tools/battle-server.ts");
    const { serveRegisteredBattle } = await import("../../tools/registered-battle.ts");
    const file = Bun.file(new URL("../../../server.config.toml", import.meta.url));
    const config = battleConfig(await file.exists() ? await file.text() : "");
    const result = await serveRegisteredBattle(db, config, stop.signal);
    if (result?.outcome.ended)
      console.log("原版 13 回合结束。人类 " + result.outcome.ct + "，僵尸 " + result.outcome.t + "。");
    else console.log("本场已关闭。");
  } catch (error) {
    if (!stop.signal.aborted) throw error;
  } finally {
    process.off("SIGINT", end);
    process.off("SIGTERM", end);
    await db.close();
  }
}

if (import.meta.main) {
  if (Bun.argv.includes("--battle-account")) {
    try { await runBattleAccount(); }
    catch {
      console.error("账号双人服启动或对局未完成。请检查本机配置和服务端状态。");
      process.exitCode = 1;
    }
  } else await runLocal();
}
