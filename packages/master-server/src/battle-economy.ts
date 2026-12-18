import { randomUUID } from "node:crypto";
import type { SQL, TransactionSQL } from "bun";
import { awardMaterials, EconomyError, record } from "./economy.ts";
import { rules } from "./rules.ts";

export const battleInstance = "battle-account-2012";
export const battleRounds = 13;

export type BattleProfile = {
  balance: number;
  xp: string;
  boxes: number;
  chips: number;
};
export type BattleReceipt = BattleProfile & { points: number; experience: number };
export type BattleReceipts = [BattleReceipt | null, BattleReceipt | null];
export type BattleCompletion = {
  matchId: string;
  instanceId: typeof battleInstance;
  members: readonly [number, number];
  retained: readonly [number | null, number | null];
  ct: number;
  t: number;
};

type Wallet = { points: number; experience: string };
type Stock = readonly { itemId: number; quantity: number }[];
type StoredReceipt = BattleReceipt & { rules: string };
const points = rules.reward.base, experience = rules.reward.xp;
const maxInt = 0x7fffffff;

export function battleProfile({ points: balance, experience: xp }: Wallet, items: Stock): BattleProfile {
  return { balance, xp, boxes: items.find(i => i.itemId === rules.box)?.quantity ?? 0,
    chips: items.find(i => i.itemId === rules.decoder)?.quantity ?? 0 };
}

function check(ok: unknown, code: string): asserts ok {
  if (!ok) throw new EconomyError(code);
}

function isPair(value: unknown): boolean {
  return Array.isArray(value) && value.length === 2 && Reflect.ownKeys(value).length === 3 &&
    Object.hasOwn(value, 0) && Object.hasOwn(value, 1);
}

function reportFor(event: BattleCompletion) {
  check(event && typeof event === "object" &&
    (Object.getPrototypeOf(event) === Object.prototype || Object.getPrototypeOf(event) === null), "invalid_battle_report");
  const keys = ["matchId", "instanceId", "members", "retained", "ct", "t"];
  check(Reflect.ownKeys(event).length === keys.length && keys.every(key => Object.hasOwn(event, key)),
    "invalid_battle_report");
  const { matchId, instanceId, members, retained, ct, t } = event;
  check(typeof matchId === "string" && /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(matchId) &&
    instanceId === battleInstance && isPair(members) && isPair(retained), "invalid_battle_report");
  const [first, second] = members, [keptFirst, keptSecond] = retained;
  check([first, second].every(id => Number.isSafeInteger(id) && id > 0 && id <= maxInt) && first !== second &&
    (keptFirst === first || keptFirst === null) && (keptSecond === second || keptSecond === null) &&
    (keptFirst !== null || keptSecond !== null) && Number.isInteger(ct) && Number.isInteger(t) &&
    ct >= 0 && t >= 0 && ct + t === battleRounds, "invalid_battle_report");
  return { matchId, instanceId, modeId: 24, mapId: 115, bots: 1, difficulty: 7, rounds: battleRounds,
    restarts: battleRounds - 1, members: [first, second] as const, retained: [keptFirst, keptSecond] as const,
    ct, t, winner: ct > t ? "ct" : "t" };
}

type BattleReport = ReturnType<typeof reportFor>;

function unpack(receipt: StoredReceipt): BattleReceipt {
  check(receipt && typeof receipt === "object" && Object.keys(receipt).length === 7 &&
    receipt.rules === rules.version && receipt.points === points && receipt.experience === experience &&
    Number.isInteger(receipt.balance) && receipt.balance >= points && receipt.balance <= maxInt &&
    [receipt.boxes, receipt.chips].every(n => Number.isInteger(n) && n > 0 && n <= maxInt) &&
    typeof receipt.xp === "string" && /^[1-9][0-9]{0,18}$/.test(receipt.xp) &&
    BigInt(receipt.xp) >= BigInt(experience) && BigInt(receipt.xp) <= 0x7fffffffffffffffn, "result_conflict");
  const { balance, xp, boxes, chips } = receipt;
  return { points, experience, balance, xp, boxes, chips };
}

async function replay(tx: TransactionSQL, report: BattleReport, json: string) {
  const { matchId, instanceId, modeId, mapId, retained } = report;
  const [match] = await tx`
    SELECT id FROM matches
    WHERE id = ${matchId} AND instance_id = ${instanceId} AND mode_id = ${modeId}
      AND map_id = ${mapId} AND rules = ${rules.version} AND completed_at IS NOT NULL
      AND final_report = ${json}::text::jsonb`;
  check(match, "result_conflict");
  const participants = await tx<{ character_id: number }[]>`
    SELECT character_id FROM participants WHERE match_id = ${matchId} ORDER BY character_id`;
  const ordered = report.members.toSorted((a, b) => a - b);
  check(participants.length === ordered.length && ordered.every((id, i) => participants[i]?.character_id === id),
    "result_conflict");
  const operations = await tx<{ character_id: number; receipt: StoredReceipt; identical: boolean }[]>`
    SELECT character_id, receipt, kind = 'reward' AND request = ${json}::text::jsonb
      AND points_delta = ${points} AND experience_delta = ${experience} AS identical
    FROM operations WHERE matched_game = ${matchId}`;
  const receipts: BattleReceipts = [null, null];
  check(operations.length === retained.filter(id => id !== null).length, "result_conflict");
  for (const operation of operations) {
    const seat = retained.indexOf(operation.character_id);
    check(operation.identical && seat >= 0 && receipts[seat] === null, "result_conflict");
    receipts[seat] = unpack(operation.receipt);
  }
  return receipts;
}

// Only the private registered room calls this after the supervisor exits cleanly.
// The match row, original roster, awards and receipt snapshots share a transaction.
export class BattleEconomy {
  constructor(private readonly db: SQL) {}

  async complete(event: BattleCompletion): Promise<BattleReceipts> {
    const report = reportFor(event);
    const { matchId, instanceId, modeId, mapId, members, retained } = report;
    const json = JSON.stringify(report);
    return this.db.begin(async tx => {
      const [created] = await tx`
        INSERT INTO matches (id, instance_id, mode_id, map_id, rules)
        VALUES (${matchId}, ${instanceId}, ${modeId}, ${mapId}, ${rules.version})
        ON CONFLICT (id) DO NOTHING RETURNING id`;
      // A separate statement sees the committed winner of a concurrent insert.
      if (!created) return replay(tx, report, json);
      const receipts: BattleReceipts = [null, null];
      // Wallet changes take the same row locks in the same order as ordinary settlement.
      for (const id of members.toSorted((a, b) => a - b)) {
        await tx`INSERT INTO participants (match_id, character_id) VALUES (${matchId}, ${id})`;
        const seat = retained.indexOf(id);
        if (seat === -1) continue;
        const [wallet] = await tx<Wallet[]>`
          UPDATE wallets SET points = points + ${points}, experience = experience + ${experience}
          WHERE character_id = ${id} RETURNING points, experience::text AS experience`;
        check(wallet, "player_missing");
        await tx`
          DELETE FROM inventory WHERE character_id = ${id} AND item_id IN (${rules.box}, ${rules.decoder})
            AND expires_at <= now()`;
        const items = await awardMaterials(tx, id);
        const receipt = { points, experience, ...battleProfile(wallet, items), rules: rules.version };
        await record(tx, id, randomUUID(), "reward", report, receipt, matchId);
        receipts[seat] = unpack(receipt);
      }
      await tx`UPDATE matches SET final_report = ${json}::text::jsonb, completed_at = now() WHERE id = ${matchId}`;
      return receipts;
    });
  }
}
