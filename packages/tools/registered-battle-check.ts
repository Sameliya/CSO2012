import type { SQL } from "bun";
import assert from "node:assert/strict";
import { createHash, randomBytes, randomUUID } from "node:crypto";
import { join } from "node:path";
import { isRegistration, type Registration } from "../master-server/src/accounts.ts";
import { battleInstance } from "../master-server/src/battle-economy.ts";
import { Economy } from "../master-server/src/economy.ts";
import type { BattleKitMask } from "../master-server/src/registered-room.ts";
import { deagle, prizes, rules, starter } from "../master-server/src/rules.ts";
import { renderBattleClient } from "./battle-client.ts";
import { joinBattle, type BattleLink } from "./battle-link.ts";
import {
  runAccountPlayer, runStorePlayer, verifyBattlePlayer, verifySeatKit,
  type AccountPlayerStep, type StorePlayerAction,
} from "./battle-player-check.ts";
import { bounded, type SessionMode } from "./battle-session.ts";
import type { Seat } from "./duo-play.ts";
import { requireBattlePreflight, serveRegisteredBattle } from "./registered-battle.ts";

type Mode = Exclude<SessionMode, "network">;
type StoreExpectation = readonly [action: StorePlayerAction, profile: string];
type Player = {
  input: Registration;
  before: string;
  reward?: string;
  drop?: boolean;
  register?: boolean;
  store?: readonly StoreExpectation[];
};
const config = { host: "127.0.0.1", port: 0 };
const initial = "0/0/0/0", firstAward = "100/60/1/1";
const seats = [1, 2] as const;
const environment = /^(?:SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i;

async function open(invite: string, mode: Mode) {
  // The client validation suite never sends fixture input to a private-LAN host.
  assert(invite.startsWith("CSA1-") && invite.length === 100, "Expected an account check invitation");
  const address = Buffer.from(invite.slice(5), "base64url");
  try { assert(address.subarray(0, 4).equals(Buffer.of(127, 0, 0, 1)), "Account check requires loopback"); }
  finally { address.fill(0); }
  const { seat, link } = await joinBattle(invite, 10_000, "account");
  try {
    assert((await bounded(link.read(), 30_000, "account room")).equals(Buffer.from("CSO2012-A1/" + seat + "/" + mode)),
      "The room did not confirm the account protocol");
    return { seat, link };
  } catch (error) {
    link.close();
    throw error;
  }
}

function request(action: 1 | 2, input: Registration) {
  assert(isRegistration(input) && /^game_[0-9a-f]{8}$/.test(input.username), "Expected a fixture identity");
  const frame = Buffer.alloc(51);
  frame.set([action, input.username.length, input.password.length]);
  frame.write(input.username, 3, "ascii");
  frame.write(input.password, 19, "ascii");
  return frame;
}

async function act(link: BattleLink, action: 1 | 2, input: Registration, status: number) {
  const frame = request(action, input);
  try { await bounded(link.send(frame, true), 8000, "account request"); }
  finally { frame.fill(0); }
  assert((await bounded(link.read(), 8000, "account status")).equals(Buffer.of(action, status)),
    "Unexpected account action status " + action + "/" + status);
}

async function expectMessage(link: BattleLink, expected: string) {
  assert((await bounded(link.read(), 15_000, "account message")).equals(Buffer.from(expected)),
    "Account profile or settlement did not match the stored balance");
}

async function expectClose(link: BattleLink) {
  await assert.rejects(bounded(link.read(), 8000, "account close"), /Battle (?:EOF|connection closed|closed|connection failed)/);
}

async function client(invite: string, mode: Mode, player: Player, kitMask: BattleKitMask) {
  const { seat, link } = await open(invite, mode);
  try {
    await act(link, 1, player.input, 0);
    await expectMessage(link, "CSO2012-P1/" + seat + "/" + player.before);
    const { close, round, kitMask: startedKit } = await renderBattleClient(mode, seat, link, player.drop === true, true);
    assert(startedKit === kitMask, "Unexpected active equipment at start");
    assert.equal(round, mode === "probe" ? 1 : mode === "check" && seat === 1 ? 2 : 13, "Unexpected departure round");
    assert.equal(close, player.reward ? 2 : 1, "Unexpected terminal acknowledgement");
    if (player.reward) await expectMessage(link, "CSO2012-R1/" + seat + "/100/60/" + player.reward);
    await expectClose(link);
    console.log("Account peer " + seat + " verified " + (player.reward ? "settlement" : "departure") + ".");
  } finally {
    player.input.password = "";
    link.close();
  }
}

async function desktop(invite: string, mode: Mode, seat: Seat, player: Player, kitMask: BattleKitMask) {
  const child = Bun.spawn([process.execPath, import.meta.path, "--player", mode], {
    stdin: "pipe", stdout: "pipe", stderr: "pipe", windowsHide: true,
    env: Object.fromEntries(Object.entries(process.env).filter(([key]) => environment.test(key))),
  });
  const out = new Response(child.stdout).text(), err = new Response(child.stderr).text();
  const timer = setTimeout(() => { if (child.exitCode === null) child.kill(); }, 150_000);
  const payload = Buffer.from(JSON.stringify({ invite, player, kitMask }));
  try {
    try {
      assert(await child.stdin.write(payload) === payload.length, "Short independent account client input");
      await child.stdin.flush();
    } finally {
      payload.fill(0);
      await child.stdin.end();
    }
    const [code, output, errors] = await Promise.all([child.exited, out, err]);
    assert([invite, player.input.username, player.input.password].every(secret =>
      !output.includes(secret) && !errors.includes(secret)), "Private account data appeared in a child report");
    if (code !== 0 || errors.trim()) {
      const stage = errors.trim();
      if (/^Account check peer failed at [A-Za-z0-9 .-]{1,120}$/.test(stage)) console.error(stage);
      throw new Error("Independent account client " + seat + " failed");
    }
    const status = "Account peer " + seat + " verified " + (player.reward ? "settlement" : "departure") + ".";
    const lines = output.split(/\r?\n/);
    assert(lines.includes(status), "Independent account client did not confirm its outcome");
    for (const record of verifySeatKit(lines, seat, kitMask)) console.log(record);
    console.log(status);
  } finally {
    clearTimeout(timer);
    if (child.exitCode === null) child.kill();
    await child.exited;
  }
}

async function withPeers(invites: readonly [string, string], run: (one: BattleLink, two: BattleLink) => Promise<void>) {
  const [one, two] = await Promise.all(invites.map(invite => open(invite, "probe")));
  try { await run(one!.link, two!.link); }
  finally { one!.link.close(); two!.link.close(); }
}

async function checkAuthentication(db: SQL, credentials: readonly [Registration, Registration]) {
  const paired = await serveRegisteredBattle(db, config, undefined, {
    mode: "probe",
    clients: invites => withPeers(invites, async (one, two) => {
      try {
        await act(one, 2, credentials[0], 0);
        await act(one, 2, credentials[0], 1);
        await act(two, 2, credentials[1], 0);
        await act(one, 1, credentials[0], 0);
        await expectMessage(one, "CSO2012-P1/1/" + initial);
        await act(two, 1, credentials[0], 2);
        const invalid = { username: credentials[1].username, password: randomBytes(16).toString("hex") };
        try { await act(two, 1, invalid, 1); }
        finally { invalid.password = ""; }
        await two.send(Buffer.alloc(51));
        await expectClose(one);
      } finally { two.close(); }
    }),
  });
  assert.equal(paired, undefined, "A canceled sign-in started a world");
  const limited = await serveRegisteredBattle(db, config, undefined, {
    mode: "probe",
    clients: invites => withPeers(invites, async (one, two) => {
      const invalid = { username: credentials[1].username, password: randomBytes(16).toString("hex") };
      try {
        for (let attempt = 0; attempt < 12; attempt++) await act(two, 1, invalid, 1);
        await act(two, 1, invalid, 3);
        await expectClose(one);
      } finally { invalid.password = ""; }
    }),
  });
  assert.equal(limited, undefined, "Repeated failed sign-in started a world");
  await assert.rejects(serveRegisteredBattle(db, config, undefined, {
    mode: "probe",
    clients: invites => withPeers(invites, async (_one, two) => {
      const bad = request(1, credentials[1]);
      bad[18] = 1;
      try { await two.send(bad, true); }
      finally { bad.fill(0); }
      await expectClose(two);
    }),
  }), /Account battle invalid account frame/);
  const missing = await serveRegisteredBattle(db, config, undefined, {
    mode: "probe",
    async clients(invites) {
      const peer = await joinBattle(invites[0], 5000, "account");
      peer.link.close();
    },
  });
  assert.equal(missing, undefined, "An unpaired seat started a world");
  console.log("Account registration, duplicate online, failed login, attempt limits, malformed input, sign-in cancellation and pairing cleanup passed.");
}

function balance(seat: Seat, value: string) {
  const [coins, xp, boxes, chips] = value.split("/");
  return "seat=" + seat + " coins=" + coins + " xp=" + xp + " boxes=" + boxes + " chips=" + chips;
}

function expectLines(lines: readonly string[], prefix: string, expected: readonly string[], seat: Seat) {
  const found = lines.filter(line => line.startsWith(prefix));
  assert(found.length === expected.length && found.every((line, index) => line === expected[index]),
    "Unexpected " + prefix + " evidence for seat " + seat);
}

export function verifyStoreActions(lines: readonly string[], seat: Seat, actions: readonly StoreExpectation[]) {
  const expected = actions.filter(([action]) => action !== 7).map(([action, profile]) =>
    "Store action: " + balance(seat, profile).replace(" coins=", " op=" + action + " coins="));
  expectLines(lines, "Store action:", expected, seat);
  expectLines(lines, "Store cancelled:", actions.at(-1)?.[0] === 7 ? ["Store cancelled: seat=" + seat] : [], seat);
  return expected;
}

const nativeStates: Record<Exclude<StorePlayerAction, 7>, RegExp> = {
  1: /^0,1,2,[01]$/, 2: /^0,1,2,3,[01]$/, 3: /^0,0$/, 4: /^0,0$/,
  5: /^0,4,0$/, 6: /^0,4,5,4,0$/, 8: /^0$/,
};

function verifyStoreNative(lines: readonly string[], seat: Seat, before: string, actions: readonly StoreExpectation[]) {
  const records = lines.filter(line => line.startsWith("Store native:"));
  const steps = actions.filter(([action]) => action !== 7);
  assert(records.length === steps.length, "Missing original GameUI reports for seat " + seat);
  for (const [index, [action, after]] of steps.entries()) {
    assert(action !== 7);
    const prefix = `Store native: seat=${seat} op=${action} states=`;
    const record = records[index]!;
    const native = /^([0-5](?:,[0-5])*) buys=([01]) draws=([01]) equips=([01]) code=(\d)$/.exec(record.slice(prefix.length));
    const insufficient = action === 2 && before === after;
    const buys = Number(action === 2 && !insufficient), draws = Number(action === 6), equips = Number(action === 3 || action === 4);
    const code = buys ? 1 : draws ? 6 : equips ? 8 : 0;
    const states = insufficient ? /^0,1,1,1$/ : nativeStates[action];
    assert(record.startsWith(prefix) && native && states.test(native[1]!) &&
      Number(native[2]) === buys && Number(native[3]) === draws && Number(native[4]) === equips && Number(native[5]) === code,
    "Unexpected original GameUI report for seat " + seat + " action " + action);
    before = after;
  }
  return records;
}

async function portableDesktop(root: string, invite: string, mode: Mode, seat: Seat, player: Player, kitMask: BattleKitMask) {
  const steps: AccountPlayerStep[] = [];
  if (player.register) steps.push({ action: 2, status: 0, input: player.input });
  steps.push({ action: 1, status: 0, input: player.input });
  const report = player.store
    ? await runStorePlayer(root, mode, invite, steps, player.store.map(([action]) => action))
    : await runAccountPlayer(root, mode, invite, steps);
  const lines = report.out.trim().split(/\r?\n/);
  if (report.code !== 0 || report.err) {
    const detail = report.err.trim();
    if (/^[\p{Script=Han}\p{P}\p{Zs}0-9]{1,120}$/u.test(detail)) console.error(detail);
    throw new Error("Portable account player " + seat + " failed");
  }
  const profile = "Account profile: " + balance(seat, player.before);
  expectLines(lines, "Account profile", [profile], seat);
  const receipts = player.reward ? ["Account receipt: " +
    balance(seat, player.reward).replace(" coins=", " earnedCoins=100 earnedXP=60 coins=")] : [];
  expectLines(lines, "Account receipt", receipts, seat);
  console.log(profile);
  if (player.store) {
    const native = verifyStoreNative(lines, seat, player.before, player.store);
    for (const record of verifyStoreActions(lines, seat, player.store)) console.log(record);
    for (const record of native) console.log(record);
  }
  for (const receipt of receipts) console.log(receipt);
  if (player.store?.at(-1)?.[0] === 7) {
    assert(!lines.some(line => line.includes("已进图") || /^Seat(?: kit)?:/.test(line)),
      "Preparation cancellation started a portable match");
    console.log("Portable account peer " + seat + " canceled before entering the map.");
    return;
  }
  console.log(verifyBattlePlayer(report, seat, mode, kitMask));
  console.log("Portable account peer " + seat + " verified " + (player.reward ? "settlement" : "departure") + ".");
}

async function checkedMatch(db: SQL, mode: Mode, players: readonly [Player, Player], portable?: [string, string],
                            kitMask: BattleKitMask = 0) {
  console.log(`Account battle ${mode} started, equipment mask ${kitMask}.`);
  const result = await serveRegisteredBattle(db, config, undefined, {
    mode,
    async clients(invites) {
      const jobs = seats.map(seat => {
        const index = seat - 1;
        return portable
          ? portableDesktop(portable[index]!, invites[index]!, mode, seat, players[index]!, kitMask)
          : desktop(invites[index]!, mode, seat, players[index]!, kitMask);
      });
      const settled = await Promise.allSettled(jobs);
      const failed = settled.find(result => result.status === "rejected");
      if (failed) throw failed.reason;
    },
  });
  assert(result, "Expected a registered match");
  const { outcome, matchId, receipts } = result;
  const expected = mode === "both" ? 2 : mode === "check" ? 1 : 0;
  assert.equal(outcome.ended, expected > 0);
  assert.equal(outcome.remaining, expected);
  assert.equal(receipts.filter(Boolean).length, expected);
  if (expected) assert.equal(outcome.ct + outcome.t, 13);
  if (mode === "check") assert(!receipts[0] && receipts[1], "A departed seat received an award");
  console.log(`Account battle ${mode} verified mask ${kitMask}, world exit, score ${outcome.ct}:${outcome.t}, ` +
    `${expected} eligible seats.`);
  return { id: matchId, ct: outcome.ct, t: outcome.t };
}

async function checkStoreCancellation(db: SQL, root: string, player: Player) {
  const result = await serveRegisteredBattle(db, config, undefined, {
    mode: "probe",
    async clients(invites) {
      const active = portableDesktop(root, invites[0], "probe", 1, player, 0);
      void active.catch(() => {});
      const waiting = (async () => {
        const { link } = await open(invites[1], "probe");
        try {
          await assert.rejects(bounded(link.read(), 45_000, "preparation cancellation"),
            /Battle (?:EOF|connection closed|closed|connection failed)/);
        } finally { link.close(); }
      })();
      await Promise.all([active, waiting]);
    },
  });
  assert(!result, "A canceled preparation started a match");
}

type Wallet = { id: number; points: number; experience: string; boxes: number; chips: number; operations: number };
async function wallet(db: SQL, input: Registration): Promise<Wallet> {
  const [row] = await db<Wallet[]>`
    SELECT c.id, w.points, w.experience::text AS experience,
      COALESCE(b.quantity, 0) AS boxes, COALESCE(d.quantity, 0) AS chips,
      (SELECT count(*)::int FROM operations o WHERE o.character_id = c.id AND o.kind = 'reward') AS operations
    FROM accounts a JOIN characters c ON c.account_id = a.id JOIN wallets w ON w.character_id = c.id
    LEFT JOIN inventory b ON b.character_id = c.id AND b.item_id = ${rules.box}
    LEFT JOIN inventory d ON d.character_id = c.id AND d.item_id = ${rules.decoder}
    WHERE a.username_key = lower(${input.username}::text COLLATE "C")`;
  assert(row, "Fixture wallet not found");
  return row;
}

async function checkLedger(db: SQL, scored: (Awaited<ReturnType<typeof checkedMatch>> &
                           { retained: readonly [boolean, boolean] })[],
                           unfinished: string, players: [Wallet, Wallet]) {
  const [one, two] = players;
  for (const [index, player] of players.entries()) {
    const paid = scored.filter(match => match.retained[index]).length;
    assert.deepEqual([player.points, player.experience, player.boxes, player.chips, player.operations],
      [100 * paid - 50, String(60 * paid), paid, paid, paid], "Wallet does not match earned rewards and rental");
    const purchases = await db<{ points_delta: number; item: string; matched_game: string | null }[]>`
      SELECT points_delta, request->>'itemId' AS item, matched_game
      FROM operations WHERE character_id = ${player.id} AND kind = 'purchase'`;
    assert.deepEqual(purchases.map(p => [p.points_delta, p.item, p.matched_game]), [[-50, String(deagle), null]],
      "Each fixture must have exactly one normal rental purchase");
  }
  await checkMatchLedger(db, scored, [one.id, two.id]);
  await checkUnfinished(db, unfinished);
}

async function checkMatchLedger(db: SQL, scored: readonly (Awaited<ReturnType<typeof checkedMatch>> &
                                 { retained: readonly [boolean, boolean] })[], ids: [number, number]) {
  for (const { id, ct, t, retained } of scored) {
    const [row] = await db`SELECT final_report AS report, completed_at IS NOT NULL AS complete
      FROM matches WHERE id = ${id} AND instance_id = ${battleInstance}`;
    assert(row?.complete && row.report.rounds === 13 && row.report.restarts === 12 &&
      row.report.ct === ct && row.report.t === t && row.report.winner === (ct > t ? "ct" : "t"),
      "Verified native result missing from the ledger");
    assert.deepEqual(row.report.members, ids);
    assert.deepEqual(row.report.retained, ids.map((player, index) => retained[index] ? player : null));
    const participants = await db<{ character_id: number }[]>`
      SELECT character_id FROM participants WHERE match_id = ${id} ORDER BY character_id`;
    assert.deepEqual(participants.map(p => p.character_id), ids.toSorted((a, b) => a - b));
    const rewards = await db<{ character_id: number; points_delta: number; xp: string }[]>`
      SELECT character_id, points_delta, experience_delta::text AS xp FROM operations
      WHERE matched_game = ${id} AND kind = 'reward' ORDER BY character_id`;
    assert.deepEqual(rewards.map(r => [r.character_id, r.points_delta, r.xp]),
      ids.filter((_player, index) => retained[index]).sort((a, b) => a - b).map(player => [player, 100, "60"]));
  }
}

async function checkUnfinished(db: SQL, ...unfinished: string[]) {
  for (const id of unfinished) {
    const incomplete = await db`SELECT id FROM matches WHERE id = ${id}`;
    assert.equal(incomplete.length, 0, "An incomplete world wrote a match");
  }
}

async function rent(economy: Economy, player: number, group: number) {
  const receipt = await economy.purchase(player, randomUUID(), deagle);
  assert(receipt.itemId === deagle && receipt.points === -50 && receipt.expiresAt &&
    Date.parse(receipt.expiresAt) > Date.now(), "Expected one active Deagle rental bought with earned points");
  await economy.selectGroup(player, group);
  await economy.equip(player, deagle, group, true);
  const { loadout } = await economy.profile(player);
  assert(loadout.active === group && loadout.groups[group]?.[1] === deagle, "Active equipment group was not saved");
}

function freshCredentials() {
  const root = randomBytes(4).toString("hex").slice(0, 7);
  return seats.map(seat => ({
    username: "game_" + root + seat, password: randomBytes(16).toString("hex"),
  })) as [Registration, Registration];
}

export async function testRegisteredBattles(db: SQL, portable?: [string, string]) {
  await requireBattlePreflight(db);
  const credentials = freshCredentials();
  const [one, two] = credentials;
  try {
    if (!portable) await checkAuthentication(db, credentials);
    const baseline = await checkedMatch(db, "both", [
      { input: one, before: initial, reward: firstAward, register: !!portable },
      { input: two, before: initial, reward: firstAward, register: !!portable },
    ], portable);
    const economy = new Economy(db);
    const first = (await wallet(db, one)).id, second = (await wallet(db, two)).id;
    await rent(economy, first, 1);
    const ownerEquipped = await checkedMatch(db, "both", [
      { input: one, before: "50/60/1/1", reward: "150/120/2/2" },
      { input: two, before: firstAward, reward: "200/120/2/2" },
    ], portable, 1);

    await economy.selectGroup(first, 0);
    const { loadout } = await economy.profile(first);
    assert(loadout.active === 0 && loadout.groups[0]?.[1] === starter.secondary && loadout.groups[1]?.[1] === deagle,
      "Inactive rental changed the starter group or lost its preference");
    await rent(economy, second, 2);
    const handedOff = await checkedMatch(db, "check", [
      { input: one, before: "150/120/2/2" },
      { input: two, before: "150/120/2/2", reward: "250/180/3/3" },
    ], portable, 2);

    await economy.selectGroup(first, 1);
    const bothEquipped = await checkedMatch(db, "both", [
      { input: one, before: "150/120/2/2", reward: "250/180/3/3" },
      { input: two, before: "250/180/3/3", reward: "350/240/4/4" },
    ], portable, 3);
    const unfinished = await checkedMatch(db, "probe", [
      { input: one, before: "250/180/3/3", drop: !portable }, { input: two, before: "350/240/4/4" },
    ], portable, 3);
    const balances = [await wallet(db, one), await wallet(db, two)] as [Wallet, Wallet];
    await checkLedger(db, [
      { ...baseline, retained: [true, true] }, { ...ownerEquipped, retained: [true, true] },
      { ...handedOff, retained: [false, true] }, { ...bothEquipped, retained: [true, true] },
    ], unfinished.id, balances);
    console.log("Account re-login balances and PostgreSQL agreed after four scored rooms and two 50-coin rentals. " +
      (portable ? "Early exits" : "Transport loss") + " wrote no award.");
    for (const [index, { points, experience, boxes, chips }] of balances.entries())
      console.log(`Account wallet seat=${index + 1} coins=${points} xp=${experience} boxes=${boxes} chips=${chips}`);
  } finally {
    one.password = two.password = "";
  }
}

async function checkStoreWallet(db: SQL, input: Registration, expected: string, awards: number) {
  const value = await wallet(db, input);
  assert([value.points, value.experience, value.boxes, value.chips].join("/") === expected &&
    value.operations === awards, "Store check wallet and award count disagree");
  return value.id;
}

async function checkStorePurchases(db: SQL, ids: readonly [number, number], spent: boolean) {
  const rows = await db<{ character_id: number; kind: string; points_delta: number; item: number }[]>`
    SELECT character_id, kind, points_delta, (receipt->>'itemId')::int AS item
    FROM operations WHERE kind IN ('purchase', 'draw') ORDER BY kind DESC`;
  if (!spent) {
    assert.equal(rows.length, 0, "A zero-balance purchase created a transaction");
    return;
  }
  const [purchase, draw] = rows;
  assert(rows.length === 2 && purchase?.character_id === ids[0] && purchase.kind === "purchase" &&
    purchase.points_delta === -50 && purchase.item === deagle &&
    draw?.character_id === ids[0] && draw.kind === "draw" &&
    draw.points_delta === 0 && prizes.includes(draw.item),
  "Expected one real rental and one prize for the purchasing seat only");
  const economy = new Economy(db);
  const [owner, peer] = await Promise.all(ids.map(id => economy.profile(id)));
  assert(owner?.items.some(item => item.itemId === deagle && item.quantity === 1 &&
    item.expiresAt && Date.parse(item.expiresAt) > Date.now()) &&
    owner.items.some(item => item.itemId === draw.item && item.quantity === 1 && item.expiresAt === null) &&
    peer?.items.every(item => item.itemId !== deagle && !prizes.includes(item.itemId)),
  "The rental and permanent prize must be present only in the purchasing seat's inventory");
}

export async function testBattleStore(db: SQL, portable: [string, string]) {
  await requireBattlePreflight(db);
  assert(portable[0].toLowerCase() !== portable[1].toLowerCase(), "Use two independently prepared players");
  const playerDigests = () => Promise.all(portable.map(async root =>
    createHash("sha256").update(await Bun.file(join(root, "Join-CSO2012.exe")).bytes()).digest("hex")));
  const digests = await playerDigests();
  assert(digests[0] === digests[1], "The prepared players use different builds");
  console.log("Prepared portable player SHA256 " + digests[0]);
  const [one, two] = freshCredentials();
  const afterPurchase = "50/60/1/1", afterDraw = "50/60/0/0";
  const firstFinal = "150/120/1/1", secondFinal = "200/120/2/2";
  try {
    console.log("Store check: register two players, then earn their first rewards via the existing account check.");
    const baseline = await checkedMatch(db, "both", [
      { input: one, before: initial, register: true, reward: firstAward },
      { input: two, before: initial, register: true, reward: firstAward },
    ], portable);
    const ids: [number, number] = [
      await checkStoreWallet(db, one, firstAward, 1), await checkStoreWallet(db, two, firstAward, 1),
    ];
    await checkStorePurchases(db, ids, false);

    console.log("Store check: rent and equip the Deagle, cancel and confirm one box, then play equipped.");
    const equipped = await checkedMatch(db, "both", [
      { input: one, before: firstAward, reward: firstFinal,
        store: [[1, firstAward], [2, afterPurchase], [3, afterPurchase], [5, afterPurchase], [6, afterDraw]] },
      { input: two, before: firstAward, reward: secondFinal, store: [[8, firstAward]] },
    ], portable, 1);
    await checkStorePurchases(db, ids, true);

    console.log("Store check: re-login, inspect inventory, verify persisted equipment in play and leave early.");
    const retained = await checkedMatch(db, "probe", [
      { input: one, before: firstFinal, store: [[8, firstFinal]] },
      { input: two, before: secondFinal, store: [[8, secondFinal]] },
    ], portable, 1);

    console.log("Store check: equip the starter USP and verify both seats can leave the new match.");
    const swapped = await checkedMatch(db, "probe", [
      { input: one, before: firstFinal, store: [[4, firstFinal]] },
      { input: two, before: secondFinal, store: [] },
    ], portable);
    const { loadout } = await new Economy(db).profile(ids[0]);
    assert(loadout.groups[loadout.active]?.[1] === starter.secondary, "USP swap did not persist");

    console.log("Store check: cancel preparation while the other seat is still signing in.");
    await checkStoreCancellation(db, portable[0], { input: one, before: firstFinal, store: [[7, firstFinal]] });
    await checkStoreWallet(db, one, firstFinal, 2);
    await checkStoreWallet(db, two, secondFinal, 2);
    await checkStorePurchases(db, ids, true);
    await checkMatchLedger(db, [
      { ...baseline, retained: [true, true] }, { ...equipped, retained: [true, true] },
    ], ids);
    await checkUnfinished(db, retained.id, swapped.id);

    console.log("Store check: a newly registered player cannot spend with an empty wallet.");
    const [unfunded] = freshCredentials();
    try {
      await checkStoreCancellation(db, portable[0], {
        input: unfunded, before: initial, register: true, store: [[2, initial], [7, initial]],
      });
      await checkStoreWallet(db, unfunded, initial, 0);
      await checkStorePurchases(db, ids, true);
    } finally { unfunded.password = ""; }
    const [total] = await db`SELECT count(*)::int AS count FROM matches`;
    assert(total?.count === 2, "A canceled or unfinished battle wrote a settlement");
    assert((await playerDigests()).every(digest => digest === digests[0]), "A player build changed during verification");
    console.log("Store check passed: two original 13-round matches, one 50-coin rental, one permanent prize, " +
      "persisted equipment, cancellation and unchanged balances after early exits.");
  } finally {
    one.password = two.password = "";
  }
}

if (import.meta.main) {
  try {
    const [, , action, mode] = Bun.argv;
    assert(action === "--player" && (mode === "both" || mode === "check" || mode === "probe"), "Invalid account check peer");
    const { invite, player, kitMask } = await Bun.stdin.json() as { invite: string; player: Player; kitMask: BattleKitMask };
    await client(invite, mode, player, kitMask);
  } catch (error) {
    const message = error instanceof Error ? error.message : "";
    console.error(/^([A-Za-z0-9 .-]{1,120})$/.test(message) ? "Account check peer failed at " + message :
      "Account check peer failed at an unexpected stage");
    process.exitCode = 1;
  }
}
