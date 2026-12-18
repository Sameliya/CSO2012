import assert from "node:assert/strict";
import type { SQL } from "bun";
import { Accounts } from "../master-server/src/accounts.ts";
import { migrate } from "../master-server/src/database.ts";
import { startServer } from "../master-server/src/main.ts";
import { join } from "node:path";

// Run only in the preflight's throwaway cluster, never in the local player database.
export async function testRegistration(db: SQL) {
  const [owner] = await db`SELECT current_user AS name`;
  assert.equal(owner.name, "preflight");
  await migrate(db);
  await migrate(db);
  const accounts = new Accounts(db);
  const app = startServer({ hostname: "127.0.0.1", port: 0 }, accounts);
  try {
    const root = `http://127.0.0.1:${app.server!.port}`;
    const status = await (await fetch(root + "/api/status")).json() as Record<string, unknown>;
    assert.equal(status.registration, true);
    assert.equal(status.gameReady, false);
    const password = crypto.randomUUID().slice(0, 24);
    const send = (username: string) => fetch(root + "/api/auth/register", {
      method: "POST", headers: { "content-type": "application/json; charset=utf-8" },
      body: JSON.stringify({ username, password }), signal: AbortSignal.timeout(10_000),
    });
    const results = await Promise.all([send("First_Player"), send("first_PLAYER")]);
    assert.deepEqual(results.map(x => x.status).sort(), [201, 409]);
    for (const result of results) {
      const response = await result.json() as Record<string, unknown>;
      assert.equal(response.ok, result.status === 201);
      assert(!JSON.stringify(response).includes(password));
    }
    const rows = await db`
      SELECT a.password_hash, w.points, w.experience FROM accounts a
      JOIN characters c ON c.account_id = a.id JOIN wallets w ON w.character_id = c.id`;
    assert.equal(rows.length, 1);
    assert.equal(rows[0].points, 0);
    assert.equal(Number(rows[0].experience), 0);
    const defaults = await db`
      SELECT item_id FROM inventory JOIN loadouts USING (character_id, item_id)
      WHERE quantity = 1 AND expires_at IS NULL ORDER BY item_id`;
    assert.deepEqual(Array.from(defaults, (r: {item_id: number}) => r.item_id), [6, 31, 36, 49, 161]);
    assert(await Bun.password.verify(password, rows[0].password_hash));
    assert(!await Bun.password.verify("incorrect", rows[0].password_hash));
    const identity = await accounts.authenticate({ username: "FIRST_PLAYER", password });
    assert(identity && identity.characterId > 0);
    assert.deepEqual(Object.keys(identity).sort(), ["characterId", "username"]);
    assert.equal(await accounts.authenticate({ username: "first_player", password: "incorrect" }), null);
    assert.equal(await accounts.authenticate({ username: "unknown_user", password }), null);
    await db`ALTER TABLE wallets ADD CONSTRAINT intentional_failure CHECK (false) NOT VALID`;
    assert.equal((await send("Rollback")).status, 503);
    assert.equal((await db`SELECT id FROM accounts`).length, 1);
    assert.equal((await db`SELECT id FROM characters`).length, 1);
    await db`ALTER TABLE wallets DROP CONSTRAINT intentional_failure`;
    assert.equal((await send("Rollback")).status, 201);
    console.log("Registration: migration, case-folded uniqueness, password hash and rollback passed");
    if (process.platform === "win32" && Bun.env.CSO_LAUNCHER_TEST === "1") {
      const checker = join(import.meta.dir, "../../.local/launcher/LauncherChecks.exe");
      const gui = Bun.spawn([checker, root + "/", "--register"], {
        env: { ...process.env, CSO_CHECK_PASSWORD: undefined, CSO_CHECK_PORT: undefined },
        stdout: "inherit", stderr: "inherit", windowsHide: true,
      });
      assert.equal(await gui.exited, 0);
      const registered = await db`SELECT a.id FROM accounts a
        JOIN characters c ON c.account_id = a.id JOIN wallets w ON w.character_id = c.id
        WHERE left(a.username, 4) = 'gui_'`;
      assert.equal(registered.length, 1);
    }
  } finally {
    await app.stop(true);
  }
}
