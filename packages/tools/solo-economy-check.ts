import assert from "node:assert/strict";
import { randomBytes, randomUUID } from "node:crypto";
import type { SQL } from "bun";
import { Accounts } from "../master-server/src/accounts.ts";
import { Economy, EconomyError, type SoloCompletion } from "../master-server/src/economy.ts";
import { rules } from "../master-server/src/rules.ts";

export async function testSoloEconomy(db: SQL) {
  const [server] = await db`SELECT current_user AS role, inet_server_addr()::text AS host,
    inet_server_port() AS port, current_setting('data_directory') AS directory`;
  assert.equal(server.role, "preflight");
  assert.equal(server.host, "127.0.0.1/32");
  assert.equal(server.port, Number(Bun.env.CSO_CHECK_PORT));
  assert.match(server.directory, /[\\/]cso2012-check-[0-9a-f]{32}[\\/]data$/i);

  const accounts = new Accounts(db);
  async function freshPlayer() {
    const login = { username: "S_" + randomBytes(6).toString("hex"), password: randomBytes(16).toString("hex") };
    assert(await accounts.register(login));
    const identity = await accounts.authenticate(login);
    assert(identity);
    return identity.characterId;
  }
  const characterId = await freshPlayer(), other = await freshPlayer();
  const economy = new Economy(db);
  const event: SoloCompletion = { matchId: randomUUID(), instanceId: "solo-2012", characterId,
    bots: 9, modeId: 24, mapId: 115, rounds: 13, restarts: 12, ct: 0, t: 13 };
  const receipt = { points: rules.reward.base, experience: rules.reward.xp, rules: rules.version };
  async function checkBalance(games: number) {
    const profile = await economy.profile(characterId);
    assert.equal(profile.points, games * receipt.points);
    assert.equal(profile.experience, String(games * receipt.experience));
    for (const itemId of [rules.box, rules.decoder]) {
      assert.equal(profile.items.find(i => i.itemId === itemId)?.quantity ?? 0, games);
    }
    assert.equal((await db`SELECT 1 FROM operations WHERE character_id = ${characterId}`).length, games);
  }
  async function checkAbsent(id: string) {
    assert.equal((await db`SELECT 1 FROM matches WHERE id = ${id}`).length, 0);
    assert.equal((await db`SELECT 1 FROM participants WHERE match_id = ${id}`).length, 0);
    assert.equal((await db`SELECT 1 FROM operations WHERE matched_game = ${id}`).length, 0);
  }

  const invalid: unknown[] = [null, [], {}, Object.defineProperty({ ...event }, "bonus", { value: 1 })];
  for (const key of Object.keys(event)) {
    invalid.push(Object.fromEntries(Object.entries(event).filter(([name]) => name !== key)));
  }
  for (const change of [
    { matchId: "invalid" }, { matchId: event.matchId.replaceAll("-", "") }, { instanceId: "other" },
    { characterId: 0 }, { characterId: 1.5 }, { characterId: 0x80000000 }, { bots: 0 }, { bots: 12 },
    { bots: NaN }, { bots: 1.5 }, { bots: "9" }, { modeId: 3 }, { mapId: 5 }, { rounds: 12 }, { restarts: 11 },
    { ct: 1 }, { ct: -1, t: 14 }, { ct: 14, t: -1 }, { ct: 0.5, t: 12.5 }, { t: "13" },
    { kills: 0 }, { deaths: 0 }, { won: true }, { points: 999 }, { completed: false },
  ]) invalid.push({ ...event, ...change });
  for (const bad of invalid) {
    await assert.rejects(economy.completeSolo(bad as SoloCompletion), /invalid_solo_report/);
  }
  await assert.rejects(economy.completeSolo({ ...event, characterId: 0x7fffffff }), /player_missing/);
  await checkAbsent(event.matchId);
  await checkBalance(0);

  const paid = await Promise.all(Array.from({ length: 4 }, () => economy.completeSolo({ ...event })));
  for (const result of paid) assert.deepEqual(result, receipt);
  assert.deepEqual(await new Economy(db).completeSolo(event), receipt);
  const rows = await db`
    SELECT m.instance_id, m.mode_id, m.map_id, m.rules, m.completed_at, m.final_report, p.character_id,
      o.kind, o.request, o.receipt, o.points_delta, o.experience_delta
    FROM matches m JOIN participants p ON p.match_id = m.id
    LEFT JOIN operations o ON o.matched_game = m.id AND o.character_id = p.character_id
    WHERE m.id = ${event.matchId}`;
  assert.equal(rows.length, 1);
  const row = rows[0];
  assert(row.completed_at);
  assert.equal(row.instance_id, event.instanceId);
  assert.equal(row.mode_id, event.modeId);
  assert.equal(row.map_id, event.mapId);
  assert.equal(row.rules, receipt.rules);
  assert.equal(row.character_id, characterId);
  assert.equal(row.kind, "reward");
  assert.deepEqual(row.final_report, event);
  assert.deepEqual(row.request, event);
  assert.deepEqual(row.receipt, receipt);
  assert.equal(row.points_delta, receipt.points);
  assert.equal(Number(row.experience_delta), receipt.experience);
  for (const change of [{ characterId: other }, { bots: 11 }, { ct: 1, t: 12 }]) {
    await assert.rejects(economy.completeSolo({ ...event, ...change }), /result_conflict/);
  }
  assert.equal((await economy.profile(other)).points, 0);
  await checkBalance(1);

  // The same match ID cannot be used by both the standard and solo paths.
  const score = { characterId, kills: 0, deaths: 0, won: false };
  await assert.rejects(economy.settle(event.matchId, event.instanceId, [score]), /result_conflict/);
  const registered = { ...event, matchId: randomUUID(), characterId: other };
  await economy.registerMatch({ matchId: registered.matchId, instanceId: registered.instanceId,
    mapId: registered.mapId, modeId: registered.modeId, members: [other] });
  await assert.rejects(economy.completeSolo(registered), /result_conflict/);
  await economy.settle(registered.matchId, registered.instanceId, [{ ...score, characterId: other }]);
  await assert.rejects(economy.completeSolo(registered), /result_conflict/);

  // Force the second material update to overflow after the wallet has been credited.
  const retry = { ...event, matchId: randomUUID(), ct: 13, t: 0, bots: 1 };
  await db`UPDATE inventory SET quantity = 2147483647 WHERE character_id = ${characterId} AND item_id = ${rules.decoder}`;
  const before = await economy.profile(characterId);
  await assert.rejects(economy.completeSolo(retry), /integer out of range/);
  assert.deepEqual(await economy.profile(characterId), before);
  await checkAbsent(retry.matchId);
  await db`UPDATE inventory SET quantity = 1 WHERE character_id = ${characterId} AND item_id = ${rules.decoder}`;
  assert.deepEqual(await economy.completeSolo(retry), receipt);
  await checkBalance(2);

  const next = { ...event, matchId: randomUUID(), bots: 11 };
  const variants = [next, { ...next, ct: 7, t: 6 }];
  const race = await Promise.allSettled(variants.map(value => economy.completeSolo(value)));
  const winner = race.findIndex(result => result.status === "fulfilled");
  assert(winner >= 0);
  const conflict = race[1 - winner]!;
  assert(conflict.status === "rejected" && conflict.reason instanceof EconomyError);
  assert.equal(conflict.reason.message, "result_conflict");
  assert.deepEqual(await economy.completeSolo(variants[winner]!), receipt);
  await checkBalance(3);
  console.log("Solo economy checks passed for exact reports, concurrent retries, conflicts, materials and rollback.");
}
