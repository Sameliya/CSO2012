import { randomInt, randomUUID } from "node:crypto";
import type { SQL, TransactionSQL } from "bun";
import { deagle, equipment, isSoloSecondary, prizes, rules } from "./rules.ts";
import { resolveLoadout, type InventoryItem, type Selection } from "./loadouts.ts";

export interface PlayerScore {
  characterId: number;
  kills: number;
  deaths: number;
  won: boolean;
}

export interface Match {
  matchId: string;
  instanceId: string;
  modeId: number;
  mapId: number;
  members: number[];
}

export type SoloCompletion = {
  matchId: string;
  instanceId: "solo-2012";
  characterId: number;
  bots: number;
  modeId: 24;
  mapId: 115;
  rounds: 13;
  restarts: 12;
  ct: number;
  t: number;
};

type Receipt = {
  itemId?: number;
  expiresAt?: string | null;
  points: number;
  experience: number;
  rules: string;
};

export class EconomyError extends Error {}

function requireState(ok: unknown, code: string): asserts ok {
  if (!ok) throw new EconomyError(code);
}

function isId(n: number) {
  return Number.isSafeInteger(n) && n > 0 && n <= 2147483647;
}

function soloReport(event: SoloCompletion): SoloCompletion {
  requireState(event && typeof event === "object" &&
    (Object.getPrototypeOf(event) === Object.prototype || Object.getPrototypeOf(event) === null), "invalid_solo_report");
  // Snapshot the exact fields before the first await. Rooms assigns a canonical randomUUID().
  const { matchId, instanceId, characterId, bots, modeId, mapId, rounds, restarts, ct, t } = event;
  const report = { matchId, instanceId, characterId, bots, modeId, mapId, rounds, restarts, ct, t };
  const keys = Object.keys(report);
  requireState(Reflect.ownKeys(event).length === keys.length && keys.every(key => Object.hasOwn(event, key)) &&
    typeof matchId === "string" && /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(matchId) &&
    instanceId === "solo-2012" && isId(characterId) && Number.isInteger(bots) && bots >= 1 && bots <= 11 &&
    modeId === 24 && mapId === 115 && rounds === 13 && restarts === 12 &&
    Number.isInteger(ct) && Number.isInteger(t) && ct >= 0 && t >= 0 && ct + t === rounds, "invalid_solo_report");
  return report;
}

async function lockWallet(tx: TransactionSQL, player: number) {
  const [wallet] = await tx`SELECT points FROM wallets WHERE character_id = ${player} FOR UPDATE`;
  requireState(wallet, "player_missing");
}

export function awardMaterials(tx: TransactionSQL, player: number) {
  return tx<{ itemId: number; quantity: number }[]>`
    INSERT INTO inventory (character_id, item_id, quantity)
      VALUES (${player}, ${rules.box}, 1), (${player}, ${rules.decoder}, 1)
      ON CONFLICT (character_id, item_id) DO UPDATE SET quantity = inventory.quantity + 1
      RETURNING item_id AS "itemId", quantity`;
}

async function consume(tx: TransactionSQL, player: number, item: number) {
  const [removed] = await tx`
    DELETE FROM inventory WHERE character_id = ${player} AND item_id = ${item} AND quantity = 1
      AND (expires_at IS NULL OR expires_at > now()) RETURNING item_id`;
  if (removed) return;
  const [used] = await tx`
    UPDATE inventory SET quantity = quantity - 1
    WHERE character_id = ${player} AND item_id = ${item} AND quantity > 1
      AND (expires_at IS NULL OR expires_at > now()) RETURNING item_id`;
  requireState(used, "materials_missing");
}

export async function record(tx: TransactionSQL, player: number, operation: string,
  kind: "reward" | "purchase" | "draw", request: object, receipt: Receipt, match: string | null = null) {
  await tx`
    INSERT INTO operations
      (character_id, operation_id, kind, request, receipt, points_delta, experience_delta, matched_game)
    VALUES (${player}, ${operation}, ${kind}, ${JSON.stringify(request)}::text::jsonb,
      ${JSON.stringify(receipt)}::text::jsonb, ${receipt.points}, ${receipt.experience}, ${match})`;
}

// Only the master process accepts match reports, never an HTTP client.
export class Economy {
  constructor(private readonly db: SQL) {}

  // Only the master may call this after verifying the live host's end and original seat.
  // A completed solo game proves participation and team totals, without a personal score.
  async completeSolo(event: SoloCompletion): Promise<Receipt> {
    const report = soloReport(event);
    const { matchId, instanceId, characterId, modeId, mapId } = report;
    const json = JSON.stringify(report);
    return this.db.begin(async tx => {
      const [created] = await tx`
        INSERT INTO matches (id, instance_id, mode_id, map_id, rules)
        VALUES (${matchId}, ${instanceId}, ${modeId}, ${mapId}, ${rules.version})
        ON CONFLICT (id) DO NOTHING RETURNING id`;
      if (!created) {
        // This separate statement sees the committed winner of a concurrent insert.
        // An unfinished registration or a normal multiplayer score array cannot match.
        const [prior] = await tx<{ receipt: Receipt }[]>`
          SELECT o.receipt FROM matches m JOIN operations o ON o.matched_game = m.id
          WHERE m.id = ${matchId} AND m.instance_id = ${instanceId} AND m.mode_id = ${modeId} AND m.map_id = ${mapId}
            AND m.completed_at IS NOT NULL AND m.final_report = ${json}::text::jsonb
            AND o.character_id = ${characterId} AND o.kind = 'reward' AND o.request = m.final_report
            AND o.receipt->>'rules' = m.rules
            AND NOT EXISTS (SELECT 1 FROM participants WHERE match_id = m.id AND character_id <> o.character_id)`;
        requireState(prior, "result_conflict");
        return prior.receipt;
      }
      const receipt = { points: rules.reward.base, experience: rules.reward.xp, rules: rules.version };
      await lockWallet(tx, characterId);
      await tx`INSERT INTO participants (match_id, character_id) VALUES (${matchId}, ${characterId})`;
      await tx`UPDATE wallets SET points = points + ${receipt.points}, experience = experience + ${receipt.experience}
               WHERE character_id = ${characterId}`;
      await awardMaterials(tx, characterId);
      await record(tx, characterId, randomUUID(), "reward", report, receipt, matchId);
      await tx`UPDATE matches SET final_report = ${json}::text::jsonb, completed_at = now() WHERE id = ${matchId}`;
      return receipt;
    });
  }

  async registerMatch(match: Match) {
    const { matchId, instanceId, modeId, mapId, members } = match;
    const capacity = modeId === 24 && mapId === 115 ? 16 : modeId === 3 && mapId === 5 ? 32 : 0;
    requireState(instanceId.length > 0 && members.length > 0 && members.length <= capacity &&
      members.every(isId) && new Set(members).size === members.length, "invalid_match");
    await this.db.begin(async tx => {
      await tx`INSERT INTO matches (id, instance_id, mode_id, map_id, rules)
          VALUES (${matchId}, ${instanceId}, ${modeId}, ${mapId}, ${rules.version})`;
      for (const id of members) {
        await tx`INSERT INTO participants (match_id, character_id) VALUES (${matchId}, ${id})`;
      }
    });
  }

  async settle(matchId: string, instanceId: string, scores: PlayerScore[]) {
    requireState(scores.length > 0 && scores.length <= 32, "invalid_report");
    const ordered = scores.map(({ characterId, kills, deaths, won }) => {
      requireState(isId(characterId) && [kills, deaths].every(n => Number.isInteger(n) && n >= 0 && n <= 65535)
        && typeof won === "boolean", "invalid_score");
      return { characterId, kills, deaths, won };
    }).sort((a, b) => a.characterId - b.characterId);
    const report = JSON.stringify(ordered);
    return this.db.begin(async tx => {
      const [match] = await tx`
        SELECT instance_id, rules, completed_at, final_report = ${report}::text::jsonb AS identical
        FROM matches WHERE id = ${matchId} FOR UPDATE`;
      requireState(match && match.instance_id === instanceId, "wrong_instance");
      if (match.completed_at) {
        requireState(match.identical, "result_conflict");
      } else {
        requireState(match.rules === rules.version, "rules_changed");
        const players = await tx`
          SELECT character_id FROM participants WHERE match_id = ${matchId} ORDER BY character_id`;
        requireState(players.length === ordered.length &&
          ordered.every((score, i) => score.characterId === players[i].character_id), "roster_mismatch");
        const rule = rules.reward;
        for (const score of ordered) {
          const player = score.characterId;
          const kills = Math.min(score.kills, rule.maxPaidKills);
          const points = rule.base + kills * rule.perKill + (score.won ? rule.win : 0);
          const experience = rule.xp + kills * rule.xpPerKill;
          await lockWallet(tx, player);
          await tx`UPDATE wallets SET points = points + ${points}, experience = experience + ${experience}
                   WHERE character_id = ${player}`;
          await awardMaterials(tx, player);
          await record(tx, player, randomUUID(), "reward", score,
            { points, experience, rules: rules.version }, matchId);
        }
        await tx`UPDATE matches SET final_report = ${report}::text::jsonb, completed_at = now() WHERE id = ${matchId}`;
      }
      return Array.from(await tx<{character_id: number; receipt: Receipt}[]>`
          SELECT character_id, receipt FROM operations WHERE matched_game = ${matchId} ORDER BY character_id`);
    });
  }

  private async spend(player: number, operation: string, kind: "purchase" | "draw", request: object,
    apply: (tx: TransactionSQL) => Promise<Receipt>) {
    return this.db.begin(async tx => {
      await lockWallet(tx, player);
      const [existing] = await tx`
        SELECT kind, request = ${JSON.stringify(request)}::text::jsonb AS identical, receipt
        FROM operations WHERE character_id = ${player} AND operation_id = ${operation}`;
      if (existing) {
        requireState(existing.kind === kind && existing.identical, "operation_conflict");
        return existing.receipt as Receipt;
      }
      const result = await apply(tx);
      await record(tx, player, operation, kind, request, result);
      return result;
    });
  }

  purchase(player: number, operation: string, itemId: number) {
    return this.spend(player, operation, "purchase", { itemId }, async tx => {
      const product = rules.shop.find(p => p.item === itemId);
      requireState(product, "not_for_sale");
      const [debited] = await tx`
        UPDATE wallets SET points = points - ${product.cost}
        WHERE character_id = ${player} AND points >= ${product.cost} RETURNING points`;
      requireState(debited, "insufficient_points");
      const [item] = await tx`
        INSERT INTO inventory (character_id, item_id, expires_at)
        VALUES (${player}, ${product.item}, now() + (${product.days}::integer * interval '24 hours'))
        ON CONFLICT (character_id, item_id) DO UPDATE SET expires_at =
          GREATEST(inventory.expires_at, now()) + (${product.days}::integer * interval '24 hours')
        WHERE inventory.expires_at IS NOT NULL RETURNING expires_at`;
      requireState(item, "already_permanent");
      return { itemId, expiresAt: item.expires_at?.toISOString() ?? null, points: -product.cost,
        experience: 0, rules: rules.version };
    });
  }

  openBox(player: number, operation: string) {
    return this.spend(player, operation, "draw", { box: rules.box, key: rules.decoder }, async tx => {
      await consume(tx, player, rules.box);
      await consume(tx, player, rules.decoder);
      const itemId = prizes[randomInt(prizes.length)]!;
      await tx`
        INSERT INTO inventory (character_id, item_id) VALUES (${player}, ${itemId})
        ON CONFLICT (character_id, item_id) DO UPDATE SET expires_at = NULL`;
      return { itemId, points: 0, experience: 0, rules: rules.version };
    });
  }

  async selectGroup(player: number, group: number) {
    requireState(Number.isInteger(group) && group >= 0 && group <= 2, "unsupported_slot");
    const [changed] = await this.db`UPDATE wallets SET active_group = ${group}
      WHERE character_id = ${player} RETURNING character_id`;
    requireState(changed, "player_missing");
  }

  async equip(player: number, itemId: number, group?: number, activeSecondary = false) {
    const slot = equipment.get(itemId);
    requireState(slot, "unsupported_slot");
    requireState(group === undefined || (Number.isInteger(group) && group >= 0 && group <= 2 &&
      (slot !== "class" || group === 0)), "unsupported_slot");
    requireState(!activeSecondary || (group !== undefined && isSoloSecondary(itemId)), "unsupported_slot");
    await this.db.begin(async tx => {
      await lockWallet(tx, player);
      const [equipped] = await tx`
        INSERT INTO loadouts (character_id, group_id, slot, item_id)
          SELECT i.character_id, COALESCE(${slot === "class" ? 0 : group ?? null}::smallint, w.active_group),
            ${slot}, i.item_id FROM inventory i JOIN wallets w USING (character_id)
          WHERE i.character_id = ${player} AND i.item_id = ${itemId} AND (i.expires_at IS NULL OR i.expires_at > now())
            AND (NOT ${activeSecondary}::boolean OR (w.active_group = ${group ?? null}::smallint AND
              CASE WHEN ${itemId === deagle}::boolean THEN i.expires_at > statement_timestamp()
                ELSE i.expires_at IS NULL END))
        ON CONFLICT (character_id, group_id, slot) DO UPDATE SET item_id = EXCLUDED.item_id RETURNING item_id`;
      requireState(equipped, "cannot_equip");
    });
  }

  async profile(player: number) {
    const [row] = await this.db<{
      points: number; experience: string; active: number; choices: Selection[]; items: InventoryItem[];
    }[]>`
      SELECT w.points, w.experience::text AS experience, w.active_group AS active,
        COALESCE((SELECT jsonb_agg(jsonb_build_object(
          'group', l.group_id, 'slot', l.slot, 'itemId', l.item_id))
          FROM loadouts l WHERE l.character_id = w.character_id), '[]'::jsonb) AS choices,
        COALESCE((SELECT jsonb_agg(jsonb_build_object(
          'itemId', i.item_id, 'quantity', i.quantity, 'expiresAt', i.expires_at, 'slot', NULL)
          ORDER BY i.item_id)
          FROM inventory i
          WHERE i.character_id = w.character_id AND (i.expires_at IS NULL OR i.expires_at > now())
        ), '[]'::jsonb) AS items
      FROM wallets w WHERE w.character_id = ${player}`;
    requireState(row, "player_missing");
    const { points, experience, items, active, choices } = row;
    const loadout = resolveLoadout(items, active, choices);
    return { points, experience, items, loadout };
  }
}
