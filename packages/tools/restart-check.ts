import assert from "node:assert/strict";
import { randomUUID } from "node:crypto";
import { Accounts } from "../master-server/src/accounts.ts";
import { localDatabase } from "../master-server/src/database.ts";
import { Economy } from "../master-server/src/economy.ts";
import { startServer } from "../master-server/src/main.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { prizes } from "../master-server/src/rules.ts";

const username = process.env.CSO_CHECK_USER ?? "";
const password = process.env.CSO_TEST_PASSPHRASE ?? "";
const expected = Number(process.env.CSO_CHECK_EXPECT);
assert(/^probe_[a-f0-9]{8}$/.test(username) && /^[a-f0-9]{32}$/.test(password));
assert(expected === 201 || expected === 409);
const db = localDatabase(Number(Bun.env.CSO_PG_PORT), "cso_runtime", Bun.env.CSO_PG_PASSWORD ?? "");
const accounts = new Accounts(db);
const economy = new Economy(db);
const instanceId = "restart-fixture";
const service = startServer({ hostname: "127.0.0.1", port: 0 }, accounts);

async function check() {
  const [dbRole] = await db`SELECT current_user AS role, current_setting('cluster_name') AS cluster,
    has_table_privilege('accounts','DELETE') AS can_remove, has_table_privilege('accounts','UPDATE') AS can_edit`;
  assert.equal(dbRole.role, "cso_runtime");
  assert.equal(dbRole.cluster, "reunion_restart_test");
  assert.equal(dbRole.can_remove || dbRole.can_edit, false);
  const input = { username, password };
  const response = await fetch(`http://127.0.0.1:${service.server!.port}/api/auth/register`, {
    method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(input),
    signal: AbortSignal.timeout(5_000),
  });
  assert.equal(response.status, expected);
  const identity = await accounts.authenticate(input);
  assert(identity);
  const player = identity.characterId;
  const scores = [{ characterId: player, won: true, kills: 4, deaths: 1 }];
  if (expected === 201) {
    const before = await economy.profile(player);
    assert.equal(before.points, 0);
    assert.equal(before.items.length, 5);
    const rooms = new Rooms({ economy });
    const { roomId, round } = rooms.create(player);
    const events = rooms.attach({
      instanceId, address: "127.0.0.1", port: 27015, modes: [24],
      async load(command) {
        assert.equal(command.botCount, 9);
        assert.equal(command.mapName, "bzm_bigtree");
        return { ...command, type: "ready" };
      },
      async release(command) { return { ...command, type: "released" }; },
      retire() { throw new Error("Unexpected retirement"); },
    });
    await rooms.chat(roomId, player, "/bot 9", round);
    const matchId = await rooms.start(roomId, player, round);
    assert.equal(rooms.target(roomId, player, matchId).instanceId, instanceId);
    const report = { type: "finished", sequence: 2, instanceId, matchId, scores } as const;
    await Promise.all([events.finished(report), events.finished(report)]);
    assert.equal(rooms.view(roomId).round, round + 1);
    await rooms.leave(roomId, player);
    await events.disconnected();
    const after = await economy.profile(player);
    assert.equal(after.points, 160);
    assert.equal(after.experience, "72");
    await economy.purchase(player, randomUUID(), 15);
    await economy.equip(player, 15, 1);
    await economy.selectGroup(player, 1);
    await economy.openBox(player, randomUUID());
  }
  const profile = await economy.profile(player);
  assert.equal(profile.points, 60);
  assert.equal(profile.experience, "72");
  assert.equal(profile.items.length, 7);
  assert.equal(profile.items.find(i => i.slot === "primary")?.itemId, 15);
  assert.deepEqual(profile.loadout, { character: 49, active: 1, groups: [
    [36, 6, 161, 31], [15, 6, 161, 31], [36, 6, 161, 31],
  ] });
  const history = await db`SELECT kind, operation_id, matched_game, receipt FROM operations
    WHERE character_id = ${player}`;
  assert.equal(history.length, 3);
  for (const row of history) {
    if (row.kind === "reward") {
      const [receipt] = await economy.settle(row.matched_game, instanceId, scores);
      assert.deepEqual(receipt?.receipt, row.receipt);
    } else if (row.kind === "purchase") {
      assert.deepEqual(await economy.purchase(player, row.operation_id, 15), row.receipt);
    } else {
      assert.equal(row.kind, "draw");
      assert.deepEqual(await economy.openBox(player, row.operation_id), row.receipt);
      assert(prizes.includes(row.receipt.itemId) && profile.items.some(i => i.itemId === row.receipt.itemId));
    }
  }
  assert.deepEqual(await economy.profile(player), profile);
  console.log(`HTTP ${expected}, local authentication, synthetic match, 60 points / 72 XP, equipment and draw replay passed`);
}
try {
  await check();
} finally {
  await service.stop(true);
  await db.close();
}
