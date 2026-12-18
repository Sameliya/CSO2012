import { join } from "node:path";
import { localDatabase, readDatabaseInput } from "../master-server/src/database.ts";
import { battleConfig } from "../tools/battle-server.ts";
import { serveRegisteredBattle } from "../tools/registered-battle.ts";

export async function runAccountServer() {
  try {
    if (Bun.argv.length !== 3 || Bun.argv[2] !== "--battle-account")
      throw new Error("Invalid account battle entry");
    const file = Bun.file(join(import.meta.dir, "../../server.config.toml"));
    const config = battleConfig(await file.exists() ? await file.text() : "");
    const { port, password } = await readDatabaseInput();
    const db = localDatabase(port, "cso_runtime", password);
    const stop = new AbortController();
    const end = () => stop.abort();
    process.once("SIGINT", end);
    process.once("SIGTERM", end);
    try {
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
  } catch {
    console.error("账号双人服启动或对局未完成。请检查本机配置和服务端状态。");
    process.exitCode = 1;
  }
}
