import { expect, test } from "bun:test";
import { decodeShopList } from "../../tools/shop-offers.ts";
import { EconomyError } from "../src/economy.ts";
import { encodeOffers, itemFailure } from "../src/items2012.ts";
import { resolveLoadout, type InventoryItem } from "../src/loadouts.ts";
import { Lobby } from "../src/lobby.ts";
import { LocalCommerce } from "../src/local-commerce.ts";
import { LocalPeer } from "../src/local-play.ts";
import { ProfileFeed2012 } from "../src/profile2012.ts";
import { Rooms } from "../src/rooms.ts";
import { rules, starter } from "../src/rules.ts";

const item = (itemId: number, quantity = 1, expiresAt: string | null = null): InventoryItem =>
  ({ itemId, quantity, expiresAt, slot: null });
const input = { username: "Alpha", password: "fixture-only" };

// Real local binary handler and room registry, with an in-memory wallet.
function fixture() {
  const rooms = new Rooms();
  const state = { points: 1000, experience: "9007199254740993", error: "", interruptAfterPurchase: false,
    interruptAfterDraw: false, items: Object.values(starter).map(id => item(id)),
    transactions: [] as string[], draws: [] as string[], drawGate: undefined as Promise<void> | undefined };
  const unused = () => { throw new Error("Unexpected operation"); };
  const economy = {
    selectGroup: unused, equip: unused,
    async profile(character: number) {
      expect(character).toBe(42);
      if (state.interruptAfterPurchase && state.transactions.length) throw new Error("Profile unavailable");
      if (state.interruptAfterDraw && state.draws.length) throw new Error("Profile unavailable");
      const items = state.items.map(row => ({ ...row })).sort((a, b) => a.itemId - b.itemId);
      return { points: state.points, experience: state.experience, items, loadout: resolveLoadout(items, 0, []) };
    },
    async purchase(character: number, operation: string, id: number) {
      expect(character).toBe(42);
      state.transactions.push(operation);
      if (state.error) throw new EconomyError(state.error);
      const product = rules.shop.find(p => p.item === id)!;
      if (state.points < product.cost) throw new EconomyError("insufficient_points");
      let owned = state.items.find(row => row.itemId === id);
      if (owned?.expiresAt === null) throw new EconomyError("already_permanent");
      if (!owned) state.items.push(owned = item(id));
      const start = Date.parse(owned.expiresAt ?? "2030-01-01T00:00:00Z");
      owned.expiresAt = product.days && new Date(start + product.days * 86400000).toISOString();
      state.points -= product.cost;
      return { points: -product.cost, experience: 0, rules: rules.version, itemId: id };
    },
    async openBox(character: number, operation: string) {
      expect(character).toBe(42);
      expect(operation).toMatch(/^[a-f0-9-]{36}$/);
      if (state.drawGate) await state.drawGate;
      state.draws.push(operation);
      const box = state.items.find(row => row.itemId === rules.box);
      const chip = state.items.find(row => row.itemId === rules.decoder);
      if (!box || !chip) throw new EconomyError("materials_missing");
      box.quantity--;
      chip.quantity--;
      state.items = state.items.filter(row => row.quantity > 0);
      const prize = 309;
      const owned = state.items.find(row => row.itemId === prize);
      if (owned) owned.expiresAt = null;
      else state.items.push(item(prize));
      return { points: 0, experience: 0, rules: rules.version, itemId: prize };
    },
  };
  const accounts = { async authenticate() { return { characterId: 42, username: input.username }; } };
  const lobby = new Lobby({ rooms: new Rooms(), accounts, economy });
  const peer = new LocalPeer(lobby, rooms);
  async function connect() {
    await peer.begin();
    expect(await peer.authenticate({ ...input })).toBe(0);
    return peer.create(rooms);
  }
  return { peer, rooms, lobby, state, connect };
}

test("a purchase belongs to the sole waiting owner and cannot overlap another request", async () => {
  const { peer, rooms, state, connect } = fixture();
  try {
    await expect(peer.shopSnapshot()).rejects.toThrow();
    const room = await connect();
    const snapshot = await peer.shopSnapshot();
    const [first, second] = decodeShopList(snapshot.offers);
    expect(snapshot.progress.readBigUInt64LE(10)).toBe(9007199254740993n);
    expect(snapshot.loadout.readUInt16LE(2)).toBe(starter.class);
    expect(snapshot.defaults.readUInt16LE(1)).toBe(5);
    expect(snapshot.bag).toEqual(Buffer.of(0x9a, 0, 0));
    snapshot.offers.fill(0);
    rooms.join(room, 77);
    await expect(peer.buyOffer(first!.item, first!.offer)).rejects.toThrow();
    await rooms.leave(room, 77);
    await expect(peer.buyOffer(second!.item, first!.offer)).rejects.toThrow();
    expect(state.transactions).toEqual([]);
    const sale = peer.buyOffer(first!.item, first!.offer);
    await expect(peer.buyOffer(first!.item, first!.offer)).rejects.toThrow();
    await expect(peer.shopSnapshot()).rejects.toThrow();
    expect(() => peer.send("0a")).toThrow();
    const result = await sale;
    expect(result.ok).toBe(true);
    expect(result.snapshot.progress.readBigUInt64LE(18)).toBe(950n);
    expect(result.snapshot.bag.readUInt16LE(6)).toBe(first!.item);
    const next = decodeShopList(result.snapshot.offers)[0]!;
    expect(next.offer).not.toBe(first!.offer);
    await expect(peer.buyOffer(first!.item, first!.offer)).rejects.toThrow();
    const renewed = await peer.buyOffer(next.item, next.offer);
    expect(renewed.snapshot.bag.readUInt32LE(16) - result.snapshot.bag.readUInt32LE(16)).toBe(3 * 86400);
    expect(new Set(state.transactions).size).toBe(2);
    peer.send("410200");
    await peer.exact("410a");
    await peer.exact("99000000");
    await peer.exact("97000000");
    await expect(peer.buyOffer(second!.item, second!.offer)).rejects.toThrow();
  } finally { await peer.close(); }
  await expect(peer.shopSnapshot()).rejects.toThrow();
});

test("unpublished solo awards, expired slots and later purchases rebuild the entire inventory", async () => {
  const { peer, state, connect } = fixture();
  state.items.push(item(21, 1, "2030-01-01T00:00:00Z"));
  try {
    await connect();
    state.items.pop();
    state.items.push(item(rules.box, 3), item(rules.decoder, 2));
    state.points += 100;
    const before = await peer.shopSnapshot();
    expect((await peer.shopSnapshot()).bag).toEqual(before.bag);
    expect(before.progress.readUInt16LE(26)).toBe(3);
    const permanent = decodeShopList(before.offers)[4]!;
    const result = await peer.buyOffer(permanent.item, permanent.offer);
    expect(result.snapshot.progress.readBigUInt64LE(18)).toBe(600n);
    expect(result.snapshot.bag.readUInt16LE(1)).toBe(2);
    expect(result.snapshot.bag.readUInt16LE(6)).toBe(permanent.item);
    expect(result.snapshot.bag.readUInt16LE(27)).toBe(rules.decoder);
    expect(result.snapshot.bag.readUInt16LE(29)).toBe(2);
    expect((await peer.shopSnapshot()).bag).toEqual(result.snapshot.bag);
    const duplicate = decodeShopList(result.snapshot.offers)[4]!;
    const failure = await peer.buyOffer(duplicate.item, duplicate.offer);
    expect(failure).toEqual({ ok: false, hint: "BUY_FAIL_DUPLICATE_INFINITE_ITEM", snapshot: result.snapshot });
    const next = decodeShopList(result.snapshot.offers)[0]!;
    const added = await peer.buyOffer(next.item, next.offer);
    expect(added.snapshot.bag.readUInt16LE(1)).toBe(3);
    expect(added.snapshot.bag.readInt16LE(45)).toBe(result.snapshot.bag.readInt16LE(24));
  } finally { await peer.close(); }
});

test("a quote from the waiting room cannot be used during a match", async () => {
  const { peer, state, rooms, connect } = fixture();
  const gate = Promise.withResolvers<void>();
  const events = rooms.attach({
    instanceId: "fixture", address: "127.0.0.1", port: 27015, modes: [24],
    async load(command) { await gate.promise; return { ...command, type: "ready" }; },
    async release(command) { return { ...command, type: "released" }; },
    retire() { throw new Error("Unexpected host failure"); },
  });
  try {
    const room = await connect();
    state.items.push(item(rules.box), item(rules.decoder));
    const snapshot = await peer.shopSnapshot();
    const first = decodeShopList(snapshot.offers)[0]!;
    const slot = bagItem(snapshot.bag, rules.decoder)!.slot;
    const round = rooms.view(room).round;
    await rooms.chat(room, 42, "/bot 1", round);
    const start = rooms.start(room, 42, round);
    expect(rooms.view(room).phase).toBe("loading");
    await expect(peer.buyOffer(first.item, first.offer)).rejects.toThrow();
    await expect(peer.openBox(slot)).rejects.toThrow();
    gate.resolve();
    await start;
    expect(rooms.view(room).phase).toBe("joinable");
    await expect(peer.buyOffer(first.item, first.offer)).rejects.toThrow();
    await expect(peer.openBox(slot)).rejects.toThrow();
    expect(state.transactions).toEqual([]);
    expect(state.draws).toEqual([]);
  } finally {
    gate.resolve();
    await peer.close();
    await events.disconnected();
  }
});

function bagItem(bag: Buffer, itemId: number) {
  for (let pos = 3; pos < bag.length; pos += 21) {
    if (bag.readUInt16LE(pos + 3) === itemId) {
      return { slot: bag.readInt16LE(pos), quantity: bag.readUInt16LE(pos + 5) };
    }
  }
}

test("fresh solo awards use the live decoder slot and the first draw rotates it before a replay", async () => {
  const { peer, state, connect } = fixture();
  try {
    await connect();
    expect(bagItem((await peer.shopSnapshot()).bag, rules.decoder)).toBeUndefined();
    state.items.push(item(rules.box, 2), item(rules.decoder, 2));
    state.points += rules.reward.base;
    state.experience = String(BigInt(state.experience) + BigInt(rules.reward.xp));
    const before = await peer.shopSnapshot();
    const { slot, quantity } = bagItem(before.bag, rules.decoder)!;
    expect(slot).toBeGreaterThanOrEqual(0x4000);
    expect(slot).toBeLessThanOrEqual(0x7fff);
    expect(quantity).toBe(2);
    expect(bagItem(before.bag, rules.box)).toBeUndefined();
    expect(before.progress.readUInt16LE(26)).toBe(2);
    const draw = await peer.openBox(slot);
    expect(draw.ok).toBe(true);
    expect(draw.itemId).toBe(309);
    expect(draw.receipt.toString("hex")).toBe("4e040149750000ffff000004");
    expect(draw.snapshot.progress.readBigUInt64LE(10)).toBe(BigInt(state.experience));
    expect(draw.snapshot.progress.readBigUInt64LE(18)).toBe(BigInt(state.points));
    expect(draw.snapshot.progress.readUInt16LE(26)).toBe(1);
    expect(bagItem(draw.snapshot.bag, 309)).toEqual({ slot: 309, quantity: 1 });
    const chip = bagItem(draw.snapshot.bag, rules.decoder)!;
    expect(chip.slot).not.toBe(slot);
    expect(chip.quantity).toBe(1);
    expect(draw.snapshot.offers).toEqual(before.offers);
    expect(draw.snapshot.defaults).toEqual(before.defaults);
    expect(draw.snapshot.loadout).toEqual(before.loadout);
    expect(await peer.openBox(slot)).toEqual({ ok: false, receipt: itemFailure(0x4e, "stale_item"), snapshot: draw.snapshot });
    expect(state.draws).toHaveLength(1);

    const last = await peer.openBox(chip.slot);
    expect(last.ok).toBe(true);
    expect(last.itemId).toBe(309);
    expect(last.snapshot.progress.readUInt16LE(26)).toBe(0);
    expect(bagItem(last.snapshot.bag, rules.decoder)).toBeUndefined();
    expect(bagItem(last.snapshot.bag, 309)).toEqual({ slot: 309, quantity: 1 });
    expect(new Set(state.draws).size).toBe(2);
    peer.send("0a");
    await peer.read("05");
  } finally { await peer.close(); }
});

test("a draw rejects invalid slots, other room members and concurrent commerce", async () => {
  const { peer, rooms, state, connect } = fixture();
  const gate = Promise.withResolvers<void>();
  state.drawGate = gate.promise;
  state.items.push(item(rules.box), item(rules.decoder));
  try {
    await expect(peer.openBox(0x4000)).rejects.toThrow();
    const room = await connect();
    const snapshot = await peer.shopSnapshot();
    const { slot } = bagItem(snapshot.bag, rules.decoder)!;
    const wrongSlot = slot === 0x4000 ? 0x7fff : 0x4000;
    for (const invalid of [-1, rules.decoder, 0x3fff, 0x8000, NaN, slot + 0.25, wrongSlot]) {
      expect(await peer.openBox(invalid)).toEqual({ ok: false, receipt: itemFailure(0x4e, "stale_item"), snapshot });
    }
    const raw = Buffer.of(0x4e, 4, 0, 0);
    raw.writeInt16LE(slot, 2);
    expect(() => peer.send(raw)).toThrow();
    rooms.join(room, 77);
    await expect(peer.openBox(slot)).rejects.toThrow();
    await rooms.leave(room, 77);
    expect(state.draws).toEqual([]);

    const offer = decodeShopList(snapshot.offers)[0]!;
    const pending = peer.openBox(slot);
    await expect(peer.openBox(slot)).rejects.toThrow();
    await expect(peer.buyOffer(offer.item, offer.offer)).rejects.toThrow();
    await expect(peer.shopSnapshot()).rejects.toThrow();
    expect(() => peer.send("0a")).toThrow();
    gate.resolve();
    expect((await pending).ok).toBe(true);
    expect(state.draws).toHaveLength(1);
    expect(state.transactions).toEqual([]);
  } finally {
    gate.resolve();
    await peer.close();
  }
});

test("a valid chip slot without a box returns the binary failure and keeps the inventory", async () => {
  const { peer, state, connect } = fixture();
  state.items.push(item(rules.decoder));
  try {
    await connect();
    const snapshot = await peer.shopSnapshot();
    const slot = bagItem(snapshot.bag, rules.decoder)!.slot;
    expect(await peer.openBox(slot)).toEqual({ ok: false, receipt: itemFailure(0x4e, "materials_missing"), snapshot });
    expect(state.draws).toHaveLength(1);
    expect(await peer.shopSnapshot()).toEqual(snapshot);
    peer.send("0a");
    await peer.read("05");
  } finally { await peer.close(); }
});

test("a post-commit draw interruption cannot submit the same slot again", async () => {
  const { peer, state, connect, lobby } = fixture();
  state.items.push(item(rules.box, 2), item(rules.decoder, 2));
  try {
    await connect();
    const snapshot = await peer.shopSnapshot();
    const slot = bagItem(snapshot.bag, rules.decoder)!.slot;
    state.interruptAfterDraw = true;
    await expect(peer.openBox(slot)).rejects.toThrow("Profile unavailable");
    state.interruptAfterDraw = false;
    await expect(peer.openBox(slot)).rejects.toThrow();
    await expect(peer.shopSnapshot()).rejects.toThrow();
    expect(state.draws).toHaveLength(1);
    expect(state.items.find(row => row.itemId === rules.box)?.quantity).toBe(1);
    expect(state.items.find(row => row.itemId === rules.decoder)?.quantity).toBe(1);
    expect(state.items.find(row => row.itemId === 309)?.quantity).toBe(1);
  } finally { await peer.close(); }
  expect(lobby.directory().online).toBe(0);
});

test("declined requests keep the quote and consume only their own response", async () => {
  const { peer, state, connect } = fixture();
  try {
    await connect();
    const snapshot = await peer.shopSnapshot();
    const first = decodeShopList(snapshot.offers)[0]!;
    for (const [reason, hint] of [
      ["insufficient_points", "BUY_FAIL_NO_POINT"], ["not_for_sale", "BUY_FAIL_NOITEM"],
      ["game_busy", "BUY_FAIL_SYSTEM_ERROR"], ["no_channel", "BUY_FAIL_SYSTEM_ERROR"],
      ["operation_conflict", "BUY_FAIL_SYSTEM_ERROR"],
    ] as const) {
      state.error = reason;
      expect(await peer.buyOffer(first.item, first.offer)).toEqual({ ok: false, hint, snapshot });
      peer.send("0a");
      await peer.read("05");
    }
    state.error = "";
    expect((await peer.buyOffer(first.item, first.offer)).ok).toBe(true);
    expect(new Set(state.transactions).size).toBe(1);
  } finally { await peer.close(); }
});

test("a post-commit refresh interruption invalidates the shop without a second debit", async () => {
  const { peer, state, connect, lobby } = fixture();
  try {
    await connect();
    const first = decodeShopList((await peer.shopSnapshot()).offers)[0]!;
    state.interruptAfterPurchase = true;
    await expect(peer.buyOffer(first.item, first.offer)).rejects.toThrow("Profile unavailable");
    state.interruptAfterPurchase = false;
    await expect(peer.buyOffer(first.item, first.offer)).rejects.toThrow();
    await expect(peer.shopSnapshot()).rejects.toThrow();
    expect(state.transactions.length).toBe(1);
    expect(state.points).toBe(950);
  } finally { await peer.close(); }
  expect(lobby.directory().online).toBe(0);
});

test("invalid receipts, deltas and quote rotations cannot become a shop result", async () => {
  const { lobby, rooms, state } = fixture();
  const session = await lobby.loginLocal(input, rooms);
  try {
    const before = await session.profile();
    const feed = new ProfileFeed2012();
    const [, defaults, bag] = feed.frames(42, 1, before);
    state.items.push(item(4, 1, "2030-01-04T00:00:00Z"));
    state.points -= 50;
    const after = await session.profile();
    const [progress, delta] = feed.frames(42, 1, after);
    const offers = (active: number) => encodeOffers(rules.shop.map((product, i) =>
      ({ product, id: i ? 100000 + i : active })));
    const sale = Buffer.from("480101000000", "hex"), list = offers(100005);
    const bad = (bytes: Buffer, pos: number) => {
      const other = Buffer.from(bytes);
      other[pos] = other[pos]! ^ 1;
      return other;
    };
    const settle = (packets: Buffer[]) => new LocalCommerce(defaults!, bag!, offers(100000))
      .settle(session, 4, before, after, packets);
    expect(settle([sale, progress!, delta!, list]).ok).toBe(true);
    for (const reply of [
      [], [bad(sale, 5), progress!, delta!, list], [sale, progress!, list],
      [sale, bad(progress!, 1), delta!, list], [sale, bad(progress!, 18), delta!, list],
      [sale, progress!, delta!, offers(100000)], [sale, progress!, delta!, offers(100006)],
      [sale, progress!, delta!, bad(list, 38)],
      [sale, progress!, delta!, delta!, list], [sale, progress!, delta!.subarray(0, -1), list],
      [sale, progress!, bad(delta!, 8), list], [sale, progress!, bad(delta!, 5), list],
      [itemFailure(0x48, "insufficient_points"), list], [bad(itemFailure(0x48, "not_for_sale"), 7)],
    ]) expect(() => settle(reply)).toThrow();
  } finally { await session.disconnect(); }
});
