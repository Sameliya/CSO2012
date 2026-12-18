import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import type { SQL } from "bun";
import { Accounts } from "../master-server/src/accounts.ts";
import { openOriginalShop } from "./original-commerce.ts";
import { Rooms } from "../master-server/src/rooms.ts";
import { checkRegistered, LocalPeer } from "../master-server/src/local-play.ts";
import { startGateway } from "../master-server/src/gateway.ts";
import { startServer } from "../master-server/src/main.ts";
import { Economy } from "../master-server/src/economy.ts";
import { activeSecondaryFromFavorites } from "../master-server/src/items2012.ts";
import { deagle, prizes, rules, starter, type SoloSecondary } from "../master-server/src/rules.ts";
import { listen2012 } from "../master-server/src/listener2012.ts";
import { BinaryClient } from "./binary-integration.ts";

async function recordedDraws(db: SQL, character: number) {
  const rows = await db<{ request: unknown; receipt: { itemId: number }; points_delta: number; experience: string }[]>`
    SELECT request, receipt, points_delta, experience_delta::text AS experience
    FROM operations WHERE character_id=${character} AND kind='draw'`;
  return rows.map(row => {
    const itemId = row.receipt.itemId;
    assert(prizes.includes(itemId));
    assert.deepEqual(row.request,{ box: rules.box, key: rules.decoder });
    assert.deepEqual(row.receipt,{ itemId, points: 0, experience: 0, rules: rules.version });
    assert.equal(row.points_delta,0);
    assert.equal(row.experience,"0");
    return itemId;
  });
}

async function verifyPreflight(db: SQL) {
  const [instance] = await db`SELECT current_user AS role, inet_server_addr()::text AS host, inet_server_port() AS port,
    current_setting('data_directory') AS folder`;
  assert.equal(instance.role, "preflight");
  assert.equal(instance.host, "127.0.0.1/32");
  assert.equal(instance.port, Number(Bun.env.CSO_CHECK_PORT));
  assert.match(instance.folder, /[\\/]cso2012-check-[0-9a-f]{32}[\\/]data$/i);
}

// This test intentionally has no user-provided identity, server URL or speed
// setting. Its temporary cluster is removed by the Windows check wrapper.
export async function testAccountGame(db: SQL) {
  await verifyPreflight(db);
  const input = { username: "game_" + randomBytes(4).toString("hex"), password: randomBytes(16).toString("hex") };
  const accounts = new Accounts(db), economy = new Economy(db);
  const gateway = await startGateway(db,accounts);
  const lobby = gateway.lobby;
  const app = startServer({ hostname: "127.0.0.1", port: 0 },accounts,gateway);
  try {
    const response = await fetch("http://127.0.0.1:" + app.server!.port + "/api/auth/register", {
      method: "POST", headers: { "content-type": "application/json" },
      body: JSON.stringify(input), redirect: "error", signal: AbortSignal.timeout(6000),
    });
    assert.equal(response.status, 201);
    assert.deepEqual(await response.json(), { ok: true, username: input.username });
    assert.equal(await checkRegistered(db,lobby,{ test: "cancel" }), 0);
    assert.equal(await checkRegistered(db,lobby,{ test: "guest" }), 3);
    assert.equal(lobby.directory().online,0);
    const other = await lobby.login(input, () => {});
    const id = other.player.characterId;
    try {
      assert.equal((await other.profile()).points, 0);
      assert.equal(await checkRegistered(db,lobby,{ test: "taken", input }), 0);
      assert.equal(lobby.directory().online,1);
      assert.equal(lobby.name(id),input.username);
    } finally { await other.disconnect(); }
    assert.equal((await db`SELECT 1 FROM operations WHERE character_id=${id}`).length,0);
    console.log("Game login: native page, cancel, guest, wrong password and duplicate online rejection passed.");
    assert.equal(await checkRegistered(db,lobby,{ test: "login", input }),0);
    assert.equal(lobby.directory().online,0);
    const nativeDraws = await recordedDraws(db,id);
    assert.equal(nativeDraws.length,1);
    const unspent = 2 - nativeDraws.length;
    const after = await lobby.login(input, () => {});
    try {
      assert.equal(after.player.characterId,id);
      const saved = await after.profile();
      assert.equal(saved.points,rules.reward.base * 2);
      assert.equal(saved.experience,String(rules.reward.xp * 2));
      for (const item of [rules.decoder, rules.box])
        assert.equal(saved.items.find(i => i.itemId === item)?.quantity,unspent);
      for (const itemId of nativeDraws)
        assert.deepEqual(saved.items.find(i => i.itemId === itemId),{ itemId, quantity: 1, expiresAt: null, slot: null });
      const matches = await db`SELECT m.id, m.final_report, m.instance_id, m.completed_at, o.receipt
        FROM matches m JOIN participants p ON p.match_id=m.id
        JOIN operations o ON o.character_id=p.character_id AND o.matched_game=m.id
        WHERE p.character_id=${id} AND o.kind='reward' ORDER BY m.registered_at`;
      assert.equal(matches.length,2);
      assert.notEqual(matches[0].id,matches[1].id);
      for (const [i, match] of matches.entries()) {
        const report = match.final_report;
        assert(match.completed_at && match.instance_id === "solo-2012");
        assert.equal(report.bots,[9,4][i]);
        assert.equal(report.characterId,id);
        assert.equal(report.ct + report.t,13);
        assert.equal(report.restarts,12);
        assert.equal(report.matchId,match.id);
        assert.deepEqual(await economy.completeSolo(report),match.receipt);
      }
      assert.deepEqual(await after.profile(),saved);
      console.log("Game login: same character after sign-out, 200 points, 120 XP,",unspent,
        "box and chip pairs. Replays paid nothing extra.");
      console.log("Game login: original draw receipt and permanent prize survived sign-out.");
    } finally { await after.disconnect(); }
    // Spend only this character's verified completion grants through the
    // normal binary lobby. A replay must not consume another pair or pay twice.
    const server = await listen2012(0,lobby);
    const buyer = new BinaryClient(server.port);
    try {
      await buyer.begin();
      const xp = 120n, wallet = { xp, points: 200, boxes: unspent };
      const initial = [...nativeDraws.map(item => ({ item, amount: 1 })),{ item: rules.decoder, amount: unspent }];
      assert.equal(await buyer.enter(input, 2, { ...wallet, items: initial }),id);
      await buyer.exact("99000000");
      await buyer.exact("97000000");
      const request = buyer.draw(), slot = buyer.decoder;
      buyer.send(request,request);
      const prize = await buyer.boxResult();
      assert(prizes.includes(prize));
      const remaining = unspent - 1;
      await buyer.progress(id,{ ...wallet, boxes: remaining });
      const opened = await buyer.changes();
      assert.deepEqual(opened.removed,[slot]);
      const changes = nativeDraws.includes(prize) ? [] : [{ item: prize, amount: 1 }];
      if (remaining) changes.push({ item: rules.decoder, amount: remaining });
      assert.deepEqual(opened.items,changes);
      await buyer.exact("4e0400" + Buffer.from("LOTTERY_FAIL_USEITEM").toString("hex") + "00");
      const order = buyer.buy(15);
      buyer.send(order,order);
      await buyer.exact("480101000000");
      await buyer.progress(id,{ xp, points: 100, boxes: remaining });
      const goods = await buyer.changes();
      assert.equal(goods.items.length,1);
      assert.equal(goods.items[0]!.item,15);
      assert(Math.abs(goods.items[0]!.expires! - Date.now()/1000 - 10*86400) < 15);
      await buyer.offersList();
      await buyer.exact("480100" + Buffer.from("BUY_FAIL_NOITEM").toString("hex") + "00");
      buyer.send("4d020a0f00", "0a");
      await buyer.read("0501");
      const owned = await economy.profile(id);
      assert.equal(owned.points,100);
      assert.equal(owned.experience,"120");
      for (const item of [rules.decoder,rules.box])
        assert.equal(owned.items.find(row => row.itemId === item)?.quantity ?? 0,remaining);
      for (const itemId of new Set([...nativeDraws,prize]))
        assert.deepEqual(owned.items.find(row => row.itemId === itemId),{ itemId, quantity: 1, expiresAt: null, slot: null });
      assert.equal(owned.items.find(row => row.itemId === 15)?.quantity,1);
      assert.deepEqual((await recordedDraws(db,id)).sort((a,b) => a - b),[...nativeDraws,prize].sort((a,b) => a - b));
      assert.equal((await db`SELECT 1 FROM operations WHERE character_id=${id}`).length,4 + nativeDraws.length);
      console.log("2012 TCP: two match grants funded one box, one ten-day rental and equipment. No duplicate spending.");
    } finally {
      buyer.close();
      await server.close();
    }
    // Only this disposable account can drive the actual confirmation. Keep
    // the normal login -> owner -> cancel -> return check independent of it.
    const rooms = new Rooms({ economy });
    const peer = new LocalPeer(lobby,rooms);
    try {
      await peer.begin();
      assert.equal(await peer.authenticate({...input}),0);
      const room = await peer.create(rooms);
      const before = rooms.view(room);
      assert.equal(before.ownerId,id);
      const previous = await peer.shopSnapshot();
      assert.equal(previous.progress.readBigUInt64LE(18),100n);
      await openOriginalShop(id,peer,"shop","test-order");
      assert.deepEqual(rooms.view(room),before);
      const now = await economy.profile(id);
      assert.equal(now.points,0);
      const rental = now.items.find(row => row.itemId === 21);
      assert(rental?.expiresAt && Math.abs(Date.parse(rental.expiresAt)/1000 - Date.now()/1000 - 10*86400) < 30);
      assert.equal((await db`SELECT 1 FROM operations WHERE character_id=${id}`).length,5 + nativeDraws.length);
      await openOriginalShop(id,peer,"stock","close");
      assert.deepEqual(await economy.profile(id),now);
      console.log("Game login: native AK47 purchase confirmed once, 100 points spent, ten-day rental and inventory verified.");
    } finally { await peer.close(); }
    // Selecting an unverified equipped weapon must not overwrite the saved loadout.
    const saved = await economy.profile(id);
    assert.equal(saved.loadout.groups[saved.loadout.active]![0],15);
    assert.equal(await checkRegistered(db,lobby,{ test: "login", input }),2);
    assert.deepEqual(await economy.profile(id),saved);
    assert.equal(lobby.directory().online,0);
    console.log("Game login: unsupported equipment kept intact, no active player, disposable test only.");
  } finally {
    await app.stop(true);
    await gateway.close();
  }
}

export async function testAccountEquipment(db: SQL) {
  await verifyPreflight(db);
  const identity = () => ({ username: "game_" + randomBytes(4).toString("hex"), password: randomBytes(16).toString("hex") });
  const input = identity(), visitorInput = identity();
  const accounts = new Accounts(db), economy = new Economy(db);
  assert(await accounts.register(input));
  assert(await accounts.register(visitorInput));
  const player = await accounts.authenticate(input);
  assert(player);
  const id = player.characterId;
  const active = 1;
  await economy.selectGroup(id,active);
  const gateway = await startGateway(db,accounts);
  const lobby = gateway.lobby, login = { test: "login", input } as const;
  async function withRoom(check: (peer: LocalPeer, rooms: Rooms, roomId: number) => Promise<void>) {
    const rooms = new Rooms({ economy }), peer = new LocalPeer(lobby,rooms,true);
    try {
      await peer.begin();
      assert.equal(await peer.authenticate({ ...input }),0);
      assert.equal(peer.player.characterId,id);
      await assert.rejects(peer.shopSnapshot(), /Unexpected local game state/);
      const roomId = await peer.create(rooms);
      await check(peer,rooms,roomId);
    } finally { await peer.close(); }
    assert.equal(lobby.directory().online,0);
  }
  async function state(secondary: SoloSecondary, points: number, experience: number) {
    const profile = await economy.profile(id);
    const groups = [0,1,2].map(group => [starter.primary, group === active ? secondary : starter.secondary,
      starter.knife, starter.throwable]);
    assert.deepEqual(profile.loadout, { character: starter.class, active, groups });
    assert.equal(profile.points,points);
    assert.equal(profile.experience,String(experience));
    return profile;
  }
  try {
    const fresh = await state(starter.secondary,0,0);
    await withRoom(async (peer,rooms,roomId) => {
      const shown = await peer.shopSnapshot();
      assert.throws(() => peer.send("4d02150400"), /Unexpected local game state/);
      const consumption = peer.openBox(1);
      await assert.rejects(peer.equipSecondary(deagle,shown), /Unexpected local game state/);
      assert.equal((await consumption).ok,false);
      const visitor = await lobby.loginLocal(visitorInput,rooms);
      try {
        visitor.enter(2);
        visitor.join(roomId);
        await assert.rejects(peer.equipSecondary(starter.secondary,shown), /Unexpected local game state/);
      } finally { await visitor.disconnect(); }
      const denied = await peer.equipSecondary(deagle,shown);
      assert.equal(denied.ok,false);
      assert(denied.snapshot.loadout.equals(shown.loadout));
    });
    assert.deepEqual(await economy.profile(id),fresh);
    assert.equal((await db`SELECT 1 FROM operations WHERE character_id=${id}`).length,0);
    console.log("Equipment refused without inventory, outside the private owner room and while processing a consumption request.");

    assert.equal(await checkRegistered(db,lobby,login,"purchase"),0);
    assert.equal(lobby.directory().online,0);
    const rented = await state(deagle,50,60);
    const rental = rented.items.find(item => item.itemId === deagle);
    assert(rental?.quantity === 1 && rental.slot === "secondary" && rental.expiresAt &&
      Math.abs(Date.parse(rental.expiresAt) - Date.now() - 3 * 86400_000) < 30_000);
    const paid = await db`SELECT receipt, points_delta FROM operations WHERE character_id=${id} AND kind='purchase'`;
    assert.equal(paid.length,1);
    assert.equal(paid[0]!.points_delta,-50);
    assert.deepEqual(paid[0]!.receipt,{ itemId: deagle, expiresAt: new Date(rental.expiresAt).toISOString(),
      points: -50, experience: 0, rules: rules.version });
    console.log("Native shop purchased item 4 for 50 earned coins and saved a three-day rental in the active preset.");

    assert.equal(await checkRegistered(db,lobby,login,"play"),0);
    assert.equal(lobby.directory().online,0);
    await state(starter.secondary,150,120);
    const [saved] = await db`SELECT item_id FROM loadouts WHERE character_id=${id} AND group_id=${active} AND slot='secondary'`;
    assert.equal(saved.item_id,starter.secondary);
    console.log("The same native login completed 13 Deagle rounds, returned to the room, settled once and switched back to USP.");

    await withRoom(async peer => {
      const shown = await peer.shopSnapshot();
      await economy.selectGroup(id,2);
      const stale = await peer.equipSecondary(deagle,shown);
      assert.equal(stale.ok,false);
      assert.equal(stale.snapshot.loadout[4],2);
      assert.equal(activeSecondaryFromFavorites(stale.snapshot.loadout),starter.secondary);
      await economy.selectGroup(id,active);
      await openOriginalShop(id,peer,"stock","equip-deagle");
      const selected = await peer.shopSnapshot();
      assert.equal(activeSecondaryFromFavorites(selected.loadout),deagle);
      const setEnd = async (fromNow: number) => {
        const changed = await db`UPDATE inventory SET expires_at=statement_timestamp() + ${fromNow} * interval '1 second'
          WHERE character_id=${id} AND item_id=${deagle} AND expires_at IS NOT NULL RETURNING item_id`;
        assert.equal(changed.length,1);
      };
      await setEnd(-1);
      await assert.rejects(economy.equip(id,deagle,active,true), /cannot_equip/);
      const expired = await peer.equipSecondary(deagle,selected);
      assert.equal(expired.ok,false);
      assert.equal(activeSecondaryFromFavorites(expired.snapshot.loadout),starter.secondary);
      await setEnd(12);
      await openOriginalShop(id,peer,"stock","expire-usp");
      const [preference] = await db`SELECT item_id FROM loadouts WHERE character_id=${id} AND group_id=${active} AND slot='secondary'`;
      assert.equal(preference.item_id,starter.secondary);
      console.log("Native warehouse saved the selected USP while the displayed Deagle expired during the request.");
      await setEnd(12);
      await openOriginalShop(id,peer,"stock","expire-deagle");
      const [delivered] = await db`SELECT l.item_id, i.expires_at <= statement_timestamp() AS expired
        FROM loadouts l JOIN inventory i USING (character_id,item_id)
        WHERE l.character_id=${id} AND l.group_id=${active} AND l.slot='secondary'`;
      assert.equal(delivered.item_id,deagle);
      assert.equal(delivered.expired,true);
      assert.equal(activeSecondaryFromFavorites((await peer.shopSnapshot()).loadout),starter.secondary);
      console.log("Native warehouse accepted the saved Deagle reply after expiry, rendered USP and closed successfully.");
    });
    assert(!(await state(starter.secondary,150,120)).items.some(item => item.itemId === deagle));
    assert.equal(await checkRegistered(db,lobby,login,"expired"),0);
    assert.equal(lobby.directory().online,0);
    const final = await state(starter.secondary,250,180);
    console.log("Stale presets and expired equipment were refused. The native warehouse and the next match both used the permanent USP.");

    const ledger = await db<{ kind: string; points_delta: number; receipt: unknown }[]>`
      SELECT kind, points_delta, receipt FROM operations WHERE character_id=${id} ORDER BY applied_at`;
    assert.deepEqual(ledger.map(row => [row.kind,row.points_delta]), [["reward",100],["purchase",-50],["reward",100],["reward",100]]);
    for (const row of ledger.filter(entry => entry.kind === "reward"))
      assert.deepEqual(row.receipt,{ points:100, experience:60, rules:rules.version });
    const games = await db`SELECT m.final_report FROM matches m JOIN participants p ON p.match_id=m.id
      WHERE p.character_id=${id} AND m.completed_at IS NOT NULL ORDER BY m.registered_at`;
    assert.equal(games.length,3);
    for (const { final_report: report } of games) {
      assert.equal(report.characterId,id);
      assert.equal(report.rounds,13);
      assert.equal(report.restarts,12);
      assert.equal(report.ct + report.t,13);
    }
    console.log("Disposable ledger verified", ledger.map(row => [row.kind,row.points_delta]),
      "balance", final.points, "XP", final.experience);
  } finally { await gateway.close(); }
}
