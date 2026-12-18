import { expect, test } from "bun:test";
import { randomUUID } from "node:crypto";
import type { SQL } from "bun";
import type { Registration } from "../src/accounts.ts";
import { BattleEconomy, battleInstance, type BattleCompletion } from "../src/battle-economy.ts";
import { Lobby } from "../src/lobby.ts";
import { resolveLoadout, type InventoryItem } from "../src/loadouts.ts";
import { createRegisteredRoom, type BattleSeat } from "../src/registered-room.ts";
import { Rooms } from "../src/rooms.ts";
import { deagle, starter } from "../src/rules.ts";

const db = { begin() { throw new Error("Unexpected database call"); } } as unknown as SQL;

class TestLobby extends Lobby {
  privateRooms?: Rooms;
  override async loginLocal(input: Registration, rooms: Rooms) {
    this.privateRooms = rooms;
    return super.loginLocal(input, rooms);
  }
}

function fixture(wait = Promise.resolve()) {
  const players = [{ characterId: 42, username: "FixtureA" }, { characterId: 17, username: "FixtureB" },
    { characterId: 21, username: "FixtureC" }];
  const inputs = players.map(({ username }) => ({ username, password: randomUUID().replaceAll("-", "") }));
  const kits = [
    { active: 1, savedGroup: 1, prefersDeagle: false, rented: false, otherPrimary: false },
    { active: 2, savedGroup: 2, prefersDeagle: false, rented: false, otherPrimary: false },
  ];
  const lobby = new TestLobby({
    accounts: { async authenticate(input) {
      await wait;
      const index = inputs.findIndex(p => p.username === input.username && p.password === input.password);
      return players[index] ?? null;
    } },
    rooms: new Rooms(),
    economy: {
      async profile(characterId) {
        const items: InventoryItem[] = Object.values(starter)
          .map(itemId => ({ itemId, quantity: 1, expiresAt: null, slot: null }));
        const kit = kits[players.findIndex(player => player.characterId === characterId)];
        const choices = [];
        if (kit?.rented) items.push({ itemId: deagle, quantity: 1, expiresAt: "2100-01-01", slot: null });
        if (kit?.prefersDeagle) choices.push({ group: kit.savedGroup, slot: "secondary", itemId: deagle });
        if (kit?.otherPrimary) {
          items.push({ itemId: 15, quantity: 1, expiresAt: "2100-01-01", slot: null });
          choices.push({ group: kit.active, slot: "primary", itemId: 15 });
        }
        return { points: 0, experience: "0", loadout: resolveLoadout(items, kit?.active ?? 0, choices), items };
      },
      async purchase() { throw new Error("Unexpected purchase"); },
      async openBox() { throw new Error("Unexpected box opening"); },
      async equip() { throw new Error("Unexpected equipment write"); },
      async selectGroup() { throw new Error("Unexpected equipment write"); },
    },
  });
  const room = createRegisteredRoom(db, lobby);
  const first = inputs[0]!, second = inputs[1]!, third = inputs[2]!;
  async function pair() {
    expect(await Promise.all([room.login(2, second), room.login(1, first)])).toEqual([0, 0]);
  }
  return { lobby, room, first, second, third, pair,
    kit(seat: BattleSeat, changes: Partial<typeof kits[number]>) { Object.assign(kits[seat - 1]!, changes); } };
}

test("battle login accepts an equipped rental and rejects a different active weapon", async () => {
  const { room, lobby, first, second, kit } = fixture();
  try {
    await expect(room.profile(1)).rejects.toThrow("battle_seat_unavailable");
    expect(await room.login(1, { ...first, username: "Unknown" })).toBe(1);
    kit(1, { rented: true, prefersDeagle: true, otherPrimary: true });
    expect(await room.login(1, first)).toBe(5);
    expect(lobby.directory().online).toBe(0);
    kit(1, { otherPrimary: false });
    expect(await room.login(2, first)).toBe(0);
    expect(await room.login(1, first)).toBe(2);
    expect(await room.login(2, second)).toBe(2);
    await expect(lobby.login(first, () => {})).rejects.toThrow("online");
    expect(await room.profile(2)).toEqual({ balance: 0, xp: "0", boxes: 0, chips: 0 });
    await expect(room.run(async () => { throw new Error("Unexpected play"); }))
      .rejects.toThrow("battle_room_unavailable");
  } finally {
    await room.close();
  }
  expect(lobby.directory().online).toBe(0);
});

test("closing during login releases the identity obtained by the pending authentication", async () => {
  const gate = Promise.withResolvers<void>();
  const { room, lobby, first } = fixture(gate.promise);
  const pending = room.login(1, first);
  expect(await room.login(1, first)).toBe(3);
  const closing = room.close();
  gate.resolve();
  expect(await pending).toBe(4);
  await closing;
  expect(lobby.directory().online).toBe(0);
  expect(room.close()).toBe(closing);
});

test("departing first transfers ownership to the original second seat and double departure drains the lease", async () => {
  const { room, lobby, first, second, third, pair } = fixture();
  const ordinary = await lobby.login(third, () => {});
  ordinary.enter(2);
  try {
    await pair();
    const result = await room.run(async (owner, guest, leave, signal, kitMask) => {
      expect([owner, guest]).toEqual([42, 17]);
      expect(kitMask).toBe(0);
      const pool = lobby.privateRooms!;
      const [active] = pool.list();
      expect(active).toMatchObject({ phase: "loading", instanceId: battleInstance, ownerId: owner,
        capacity: 12, channelId: 2, name: "巨树", botCount: 1, difficulty: 7,
        limits: { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 },
        members: [{ characterId: owner, column: 1, ready: true }, { characterId: guest, column: 2, ready: true }] });
      expect(ordinary.list()).toEqual([]);
      expect(ordinary.players()).toEqual([ordinary.player]);
      expect(() => pool.join(active!.roomId, ordinary.player.characterId)).toThrow("room_locked");
      await leave(1);
      expect(pool.view(active!.roomId)).toMatchObject({ ownerId: guest,
        members: [{ characterId: guest, column: 2, ready: true }] });
      expect(lobby.directory().online).toBe(2);
      expect(await room.login(1, second)).toBe(4);
      const reconnected = await lobby.login(first, () => {});
      await reconnected.disconnect();
      await leave(2);
      expect(signal.aborted).toBe(false);
      expect(pool.list()).toEqual([]);
      return { ended: false, ct: 1, t: 2, remaining: 0 };
    });
    expect(result).toMatchObject({ outcome: { ended: false, ct: 1, t: 2, remaining: 0 }, receipts: [null, null] });
    expect(lobby.directory().online).toBe(1);
    await expect(room.run(async () => { throw new Error("Unexpected play"); }))
      .rejects.toThrow("battle_room_unavailable");
  } finally {
    await room.close();
    await ordinary.disconnect();
  }
});

test("bad outcomes, nonmembers and room ownership changes fail closed and unlock the original accounts", async () => {
  {
    const { room, lobby, pair } = fixture();
    await pair();
    await expect(room.run(async () => ({ ended: true, ct: 0, t: 13, remaining: 1 })))
      .rejects.toThrow("invalid_battle_result");
    expect(lobby.directory().online).toBe(0);
    expect(lobby.privateRooms!.list()).toEqual([]);
    await room.close();
  }
  {
    const { room, lobby, pair } = fixture();
    await pair();
    await expect(room.run(async (_a, _b, leave) => {
      await expect(leave(3 as BattleSeat)).rejects.toThrow("battle_seat_unavailable");
      return { ended: true, ct: 0, t: 13, remaining: 2 };
    })).rejects.toThrow("battle_seat_unavailable");
    expect(lobby.directory().online).toBe(0);
    await room.close();
  }
  {
    const { room, lobby, pair } = fixture();
    await pair();
    await expect(room.run(async (owner, guest) => {
      const pool = lobby.privateRooms!;
      pool.transfer(pool.list()[0]!.roomId, owner, guest);
      return { ended: true, ct: 6, t: 7, remaining: 2 };
    })).rejects.toThrow("battle_roster_conflict");
    expect(lobby.directory().online).toBe(0);
    await room.close();
  }
  {
    const { room, lobby, pair } = fixture();
    await pair();
    await expect(room.run(async (owner) => {
      const pool = lobby.privateRooms!, { roomId } = pool.list()[0]!;
      await pool.leave(roomId, owner);
      pool.join(roomId, owner);
      return { ended: true, ct: 7, t: 6, remaining: 2 };
    })).rejects.toThrow("battle_roster_conflict");
    expect(lobby.directory().online).toBe(0);
    await room.close();
  }
});

test("the world handoff rejects unsupported equipment selected after authentication", async () => {
  const { room, lobby, pair, kit } = fixture();
  await pair();
  kit(2, { otherPrimary: true });
  await expect(room.run(async () => { throw new Error("Unexpected play"); })).rejects.toThrow("invalid_native_settings");
  expect(lobby.directory().online).toBe(0);
  expect(lobby.privateRooms!.list()).toEqual([]);
  await room.close();
});

test.each([0, 1, 2, 3])("the world handoff snapshots both original seats with kit mask %i", async mask => {
  const { pair, room, kit } = fixture();
  // Both seats had a rental at sign-in. Its active group and expiry may change before play.
  for (const seat of [1, 2] as const) kit(seat, { rented: true, prefersDeagle: true });
  await pair();
  if (!(mask & 1)) kit(1, { rented: false });
  if (!(mask & 2)) kit(2, { active: 0 });
  try {
    const outcome = await room.run(async (owner, guest, leave, _signal, snapshot) => {
      expect([owner, guest, snapshot]).toEqual([42, 17, mask]);
      await leave(1);
      expect(snapshot).toBe(mask);
      await leave(2);
      return { ended: false, ct: 0, t: 0, remaining: 0 };
    });
    expect(outcome.receipts).toEqual([null, null]);
  } finally {
    await room.close();
  }
});

test("cancelling the room prevents a callback that returned after abort from reaching settlement", async () => {
  const { room, lobby, pair } = fixture();
  await pair();
  const started = Promise.withResolvers<void>();
  const running = room.run(async (_a, _b, _leave, signal) => {
    const aborted = Promise.withResolvers<void>();
    signal.addEventListener("abort", () => aborted.resolve(), { once: true });
    started.resolve();
    await aborted.promise;
    return { ended: true, ct: 0, t: 13, remaining: 2 };
  });
  await Promise.race([started.promise, running]);
  const closing = room.close();
  await expect(running).rejects.toThrow("battle_room_closed");
  await closing;
  expect(lobby.directory().online).toBe(0);
});

test("only canonical battle reports with an original retained seat can reach PostgreSQL", async () => {
  const economy = new BattleEconomy(db);
  const report: BattleCompletion = { matchId: randomUUID(), instanceId: battleInstance, members: [2, 1],
    retained: [2, 1], ct: 0, t: 13 };
  for (const change of [
    { matchId: "x" }, { instanceId: "solo-2012" }, { members: [1, 1] }, { members: [0x80000000, 2] },
    { members: [1, 2, 3] }, { retained: [1, 2] }, { retained: [2, undefined] }, { retained: [null, null] },
    { ct: 1 }, { ct: -1, t: 14 }, { ct: 1.5, t: 11.5 }, { t: "13" }, { kills: 10 }, { won: true },
  ]) {
    await expect(economy.complete({ ...report, ...change } as BattleCompletion))
      .rejects.toThrow("invalid_battle_report");
  }
  await expect(economy.complete(report)).rejects.toThrow("Unexpected database call");
});
