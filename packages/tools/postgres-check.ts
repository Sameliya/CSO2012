import { SQL } from "bun";
import assert from "node:assert/strict";
import { testRegistration } from "./registration-check.ts";
import { testEconomy } from "./economy-check.ts";
import { testSoloEconomy } from "./solo-economy-check.ts";
import { testLobby } from "./lobby-integration.ts";
import { testBinaryLobby } from "./binary-integration.ts";
import { localDatabase, migrate, readDatabaseInput } from "../master-server/src/database.ts";

// The Windows check supplies a fresh cluster and a random password for this run.
const option = Bun.argv[2];
const accountBattle = option === "--check-battle-account";
const storeBattle = option === "--check-battle-store";
const battleCheck = accountBattle || storeBattle;
const checkInput = battleCheck ? await readDatabaseInput() : undefined;
if (storeBattle && !checkInput?.players) throw new Error("Specify two prepared players with -BattleStore.");
const port = checkInput?.port ?? Number(process.env.CSO_CHECK_PORT);
const password = checkInput?.password ?? process.env.CSO_CHECK_PASSWORD;
if (!Number.isInteger(port) || port <= 0 || port > 65535 || !password) {
  throw new Error("Start this check with scripts/check-windows.ps1");
}

const db = new SQL({
  adapter: "postgres",
  hostname: "127.0.0.1", port, username: "preflight", password,
  database: "postgres", max: 1, connectionTimeout: 5, tls: false,
});

try {
  const battlePreflight = battleCheck ? (await import("./registered-battle.ts")).requireBattlePreflight : undefined;
  if (battlePreflight) await battlePreflight(db, port);
  const [server] = await db`SELECT current_setting('server_version') AS version,
    current_setting('server_encoding') AS encoding, inet_server_addr()::text AS host`;
  assert.equal(server.encoding, "UTF8");
  assert.equal(server.host, "127.0.0.1/32");
  await db`CREATE TEMP TABLE preflight (id integer PRIMARY KEY, note text NOT NULL)`;
  const original = "中文事务测试";
  await db.begin(async tx => {
    await tx`INSERT INTO preflight VALUES (1, ${original})`;
  });
  const cancel = new Error("intentional rollback");
  await assert.rejects(db.begin(async tx => {
    await tx`UPDATE preflight SET note = 'changed' WHERE id = 1`;
    throw cancel;
  }), error => error === cancel);
  const rows = await db`SELECT note FROM preflight`;
  assert.equal(rows.length, 1);
  assert.equal(rows[0].note, original);
  console.log(`PostgreSQL ${server.version}: loopback, UTF-8, commit and rollback passed`);
  const pool = localDatabase(port, "preflight", password);
  try {
    const createOwn = option === "--owner-room" || option === "--check-owner-room";
    const network = option === "--battle" || option === "--check-battle";
    if (battlePreflight) {
      await battlePreflight(pool, port);
      await migrate(pool);
      if (storeBattle) {
        const { testBattleStore } = await import("./registered-battle-check.ts");
        await testBattleStore(pool, checkInput!.players!);
      } else {
        const { testRegisteredBattles } = await import("./registered-battle-check.ts");
        await testRegisteredBattles(pool, checkInput?.players);
        if (!checkInput?.players) {
          const { testBattleLedger } = await import("./check-battle-ledger.ts");
          await testBattleLedger(pool, port);
        }
      }
    } else if (network || option === "--duo" || option === "--check-duo") {
      const [instance] = await pool`SELECT current_user AS role, inet_server_port() AS port,
        current_setting('data_directory') AS folder`;
      assert.equal(instance.role, "preflight");
      assert.equal(instance.port, port);
      assert.match(instance.folder, /[\\/]cso2012-check-[0-9a-f]{32}[\\/]data$/i);
      await migrate(pool);
      const { startDuoRoom, startBattleRoom } = await import("./duo-room.ts");
      if (network) {
        const { battleConfig } = await import("./battle-server.ts");
        const check = option === "--check-battle";
        const file = Bun.file("server.config.toml");
        const address = battleConfig(!check && await file.exists() ? await file.text() : "");
        await startBattleRoom(pool, check, address);
      } else await startDuoRoom(pool, option === "--check-duo");
    } else if (option === "--check-pair") {
      await migrate(pool);
      const { testPairLobby } = await import("./pair-lobby-check.ts");
      const { pairRoomCheck } = await import("./pair-room-check.ts");
      await testPairLobby(pool,pairRoomCheck);
    } else if (option === "--check-account") {
      await migrate(pool);
      const { testAccountGame } = await import("./account-game-check.ts");
      await testAccountGame(pool);
    } else if (option === "--check-account-equipment") {
      await migrate(pool);
      const { testAccountEquipment } = await import("./account-game-check.ts");
      await testAccountEquipment(pool);
    } else if (createOwn || option === "--original-lobby" || option === "--check-original-lobby" ||
        option === "--solo-lobby" || option === "--check-solo-lobby") {
      await migrate(pool);
      const { testNativeRoom } = await import("./native-room.ts");
      const mode = option === "--solo-lobby" || option === "--owner-room" ? "solo" :
        option === "--check-solo-lobby" || option === "--check-owner-room" ? "check-solo" :
        option === "--original-lobby" ? "manual" : "check";
      await testNativeRoom(pool, mode, createOwn);
    } else {
      await testRegistration(pool);
      await testEconomy(pool);
      await testLobby(pool);
      await testBinaryLobby(pool);
      await testSoloEconomy(pool);
      if (Bun.env.CSO_CHECK_NATIVE === "1") {
        const { testNativeRoom } = await import("./native-room.ts");
        await testNativeRoom(pool);
      }
    }
  } finally {
    await pool.close();
  }
} finally {
  await db.close();
}
