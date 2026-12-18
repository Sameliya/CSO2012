import assert from "node:assert/strict";
import { randomBytes, randomUUID } from "node:crypto";
import type { SQL } from "bun";
import { Accounts } from "../master-server/src/accounts.ts";
import { BattleEconomy, battleInstance, battleProfile, type BattleCompletion, type BattleReceipt } from "../master-server/src/battle-economy.ts";
import { localDatabase, migrate, readDatabaseInput } from "../master-server/src/database.ts";
import { Economy, type SoloCompletion } from "../master-server/src/economy.ts";
import { Lobby } from "../master-server/src/lobby.ts";
import { createRegisteredRoom, type BattleSeat } from "../master-server/src/registered-room.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { deagle, rules, starter } from "../master-server/src/rules.ts";
import { requireBattlePreflight } from "./registered-battle.ts";

// Callback fixtures are available only to this test in the Windows disposable cluster.
export async function testBattleLedger(db: SQL, port?: number) {
  await requireBattlePreflight(db, port);

  const accounts = new Accounts(db), economy = new Economy(db), ledger = new BattleEconomy(db);
  async function createAccount() {
    const login = { username: "ledger_" + randomBytes(4).toString("hex"), password: randomBytes(16).toString("hex") };
    assert(await accounts.register(login));
    const player = await accounts.authenticate(login);
    assert(player);
    return { login, id: player.characterId };
  }
  // Register seat two first to make the wallet lock order differ from the seat order.
  const guest = await createAccount(), owner = await createAccount();
  const members = [owner.id, guest.id] as const;
  const lobby = new Lobby({ accounts, economy, rooms: new Rooms({ economy }) });
  const profile = async (id: number) => {
    const data = await economy.profile(id);
    return battleProfile(data, data.items);
  };
  const balances = () => Promise.all(members.map(profile));
  const reward = (games: number): BattleReceipt => ({ points: 100, experience: 60, balance: 100 * games,
    xp: String(60 * games), boxes: games, chips: games });
  const initial = { balance: 0, xp: "0", boxes: 0, chips: 0 };

  async function ensureAbsent(matchId: string) {
    const [row] = await db`SELECT EXISTS(SELECT 1 FROM matches WHERE id = ${matchId}) AS match,
      EXISTS(SELECT 1 FROM participants WHERE match_id = ${matchId}) AS members,
      EXISTS(SELECT 1 FROM operations WHERE matched_game = ${matchId}) AS rewards`;
    assert.deepEqual(row, { match: false, members: false, rewards: false });
  }

  async function verifyRecords(report: BattleCompletion) {
    const { matchId, retained, ct, t } = report;
    const rows = await db<{
      instance_id: string; mode_id: number; map_id: number; completed_at: Date; final_report: unknown;
      character_id: number; kind: string | null; request: unknown; receipt: { rules: string } | null;
      points_delta: number | null; experience_delta: string | null;
    }[]>`
      SELECT m.instance_id, m.mode_id, m.map_id, m.completed_at, m.final_report, p.character_id,
        o.kind, o.request, o.receipt, o.points_delta, o.experience_delta
      FROM matches m JOIN participants p ON p.match_id = m.id
      LEFT JOIN operations o ON o.matched_game = m.id AND o.character_id = p.character_id
      WHERE m.id = ${matchId} ORDER BY p.character_id`;
    assert.deepEqual(rows.map(row => row.character_id), [...members].sort((a, b) => a - b));
    for (const row of rows) {
      assert(row.completed_at);
      assert.equal(row.instance_id, battleInstance);
      assert.equal(row.mode_id, 24);
      assert.equal(row.map_id, 115);
      assert.deepEqual(row.final_report, { ...report, rounds: 13, restarts: 12, bots: 1, difficulty: 7,
        modeId: 24, mapId: 115, winner: ct > t ? "ct" : "t" });
      if (retained.includes(row.character_id)) {
        assert.equal(row.kind, "reward");
        assert.equal(row.points_delta, 100);
        assert.equal(Number(row.experience_delta), 60);
        assert.deepEqual(row.request, row.final_report);
        assert.equal(row.receipt?.rules, rules.version);
      } else {
        assert.equal(row.kind, null);
        assert.equal(row.request, null);
        assert.equal(row.receipt, null);
      }
    }
  }

  async function playFixture(departures: BattleSeat[]) {
    const room = createRegisteredRoom(db, lobby);
    try {
      assert.deepEqual(await Promise.all([room.login(2, guest.login), room.login(1, owner.login)]), [0, 0]);
      const before = await balances();
      assert.deepEqual(await Promise.all([room.profile(1), room.profile(2)]), before);
      if (!departures.length) await assert.rejects(lobby.login(owner.login, () => {}), /online/);
      return await room.run(async (first, second, leave, signal) => {
        assert.deepEqual([first, second], members);
        assert.deepEqual(lobby.directory().channels.map(row => row.online), [0, 2]);
        for (const seat of departures) await leave(seat);
        assert(!signal.aborted);
        // No award can appear while the trusted completion callback is still running.
        assert.deepEqual(await balances(), before);
        const remaining = 2 - departures.length;
        assert.equal(lobby.directory().online, remaining);
        return { ended: remaining !== 0, ct: 3, t: remaining ? 10 : 1, remaining };
      });
    } finally {
      await room.close();
      assert.equal(lobby.directory().online, 0);
    }
  }

  assert.deepEqual(await balances(), [initial, initial]);
  const two = await playFixture([]);
  assert.deepEqual(two.receipts, [reward(1), reward(1)]);
  const twoReport: BattleCompletion = { matchId: two.matchId, instanceId: battleInstance, members, retained: members,
    ct: two.outcome.ct, t: two.outcome.t };
  await verifyRecords(twoReport);
  const one = await playFixture([1]);
  assert.notEqual(one.matchId, two.matchId);
  assert.deepEqual(one.receipts, [null, reward(2)]);
  await verifyRecords({ ...twoReport, matchId: one.matchId, retained: [null, guest.id] });
  const beforeEmpty = await balances();
  const empty = await playFixture([2, 1]);
  assert.deepEqual(empty.receipts, [null, null]);
  await ensureAbsent(empty.matchId);
  assert.deepEqual(await balances(), beforeEmpty);

  const next = { ...twoReport, matchId: randomUUID() };
  const concurrent = await Promise.all(Array.from({ length: 5 }, () => ledger.complete(next)));
  for (const receipt of concurrent) assert.deepEqual(receipt, [reward(2), reward(3)]);
  assert.deepEqual(await new BattleEconomy(db).complete(next), concurrent[0]);
  await verifyRecords(next);
  for (const change of [
    { ct: 12, t: 1 }, { retained: [owner.id, null] },
    { members: [guest.id, owner.id], retained: [guest.id, owner.id] },
  ]) {
    await assert.rejects(ledger.complete({ ...next, ...change } as BattleCompletion), /result_conflict/);
  }

  const score = { characterId: owner.id, kills: 0, deaths: 0, won: false };
  await assert.rejects(economy.settle(next.matchId, battleInstance, [score]), /result_conflict/);
  const solo: SoloCompletion = { matchId: next.matchId, instanceId: "solo-2012", characterId: owner.id,
    bots: 1, modeId: 24, mapId: 115, rounds: 13, restarts: 12, ct: 0, t: 13 };
  await assert.rejects(economy.completeSolo(solo), /result_conflict/);
  const soloId = randomUUID();
  await economy.completeSolo({ ...solo, matchId: soloId });
  await assert.rejects(ledger.complete({ ...next, matchId: soloId }), /result_conflict/);
  const reserved = randomUUID();
  await economy.registerMatch({ matchId: reserved, instanceId: battleInstance, modeId: 24, mapId: 115, members: [...members] });
  await assert.rejects(ledger.complete({ ...next, matchId: reserved }), /result_conflict/);

  const variants = [{ ...next, matchId: randomUUID() }];
  variants.push({ ...variants[0]!, ct: 9, t: 4 });
  const collision = await Promise.allSettled(variants.map(value => ledger.complete(value)));
  const result = collision.findIndex(value => value.status === "fulfilled");
  assert.notEqual(result, -1);
  assert.equal(collision.filter(value => value.status === "fulfilled").length, 1);
  await verifyRecords(variants[result]!);
  await assert.rejects(ledger.complete(variants[1 - result]!), /result_conflict/);

  // The larger character ID is updated last, so overflow proves both wallets and both material stacks roll back.
  const rollback = { ...next, matchId: randomUUID() };
  const [stock] = await db`UPDATE inventory SET quantity = 2147483647
    WHERE character_id = ${owner.id} AND item_id = ${rules.decoder} RETURNING quantity`;
  assert.equal(stock.quantity, 2147483647);
  const beforeRollback = await balances();
  await assert.rejects(ledger.complete(rollback), /integer out of range/);
  assert.deepEqual(await balances(), beforeRollback);
  await ensureAbsent(rollback.matchId);
  await db`UPDATE inventory SET quantity = ${beforeRollback[0]!.boxes}
    WHERE character_id = ${owner.id} AND item_id = ${rules.decoder}`;
  assert.deepEqual(await ledger.complete(rollback), [reward(5), reward(5)]);

  // A new P1 is current and an exact match replay returns the original historical receipt.
  await economy.purchase(owner.id, randomUUID(), deagle);
  await economy.equip(owner.id, deagle, 0, true);
  const relogin = createRegisteredRoom(db, lobby);
  try {
    assert.equal(await relogin.login(1, owner.login), 0);
    assert.equal(lobby.directory().online, 1);
    assert.deepEqual(await relogin.profile(1), { balance: 450, xp: "300", boxes: 5, chips: 5 });
    const [equipped] = await db`SELECT item_id FROM loadouts
      WHERE character_id = ${owner.id} AND group_id = 0 AND slot = 'secondary'`;
    assert.equal(equipped.item_id, deagle);
  } finally { await relogin.close(); }
  await db`UPDATE inventory SET expires_at = now() - interval '1 second'
    WHERE character_id = ${owner.id} AND item_id = ${deagle}`;
  const expired = createRegisteredRoom(db, lobby);
  try {
    assert.equal(await expired.login(1, owner.login), 0);
    assert.deepEqual(await expired.profile(1), { balance: 450, xp: "300", boxes: 5, chips: 5 });
    const { loadout } = await economy.profile(owner.id);
    assert.equal(loadout.groups[loadout.active]?.[1], starter.secondary);
    const [preference] = await db`SELECT item_id FROM loadouts
      WHERE character_id = ${owner.id} AND group_id = 0 AND slot = 'secondary'`;
    assert.equal(preference.item_id, deagle);
    assert.deepEqual(await ledger.complete(twoReport), two.receipts);
  } finally { await expired.close(); }
  console.log("Battle account ledger: original seats, completed and departed outcomes, concurrent replay, conflicts, rollback and effective inventory passed.");
}

if (import.meta.main) {
  const { port, password } = await readDatabaseInput();
  const db = localDatabase(port, "preflight", password);
  try {
    await requireBattlePreflight(db, port);
    await migrate(db);
    await testBattleLedger(db, port);
  } finally {
    await db.close();
  }
}
