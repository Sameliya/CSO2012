import { expect, spyOn, test } from "bun:test";
import type { Registration } from "../src/accounts.ts";
import { Lobby, type Chat } from "../src/lobby.ts";
import { Rooms } from "../src/rooms.ts";

// In-memory fixtures only. No listener, user accounts or database.
const input = (username: string): Registration => ({ username, password: "fixture-only" });
function setup() {
  const rooms = new Rooms();
  const accounts = {
    async authenticate({ username, password }: Registration) {
      const names = ["Alpha", "Bravo", "Charlie", "Delta"];
      const index = names.findIndex(name => name.toLowerCase() === username.toLowerCase());
      if (index < 0 || password !== "fixture-only") return null;
      return { characterId: index + 11, username: names[index]! };
    },
  };
  const unused = () => { throw new Error("unexpected operation"); };
  const economy = {
    async profile(characterId: number) {
      return { points: characterId, experience: "25", items: [],
        loadout: { character: 49, active: 0, groups: [[36, 6, 161, 31]] } };
    },
    purchase: unused, openBox: unused, equip: unused, selectGroup: unused,
  };
  const lobby = new Lobby({ accounts, economy, rooms, levelAt: xp => xp === 25n ? 3 : 1 });
  return { lobby, rooms };
}

test("local login authenticates with the master and shares online identity and profile", async () => {
  const { lobby, rooms } = setup();
  const local = new Rooms();
  await expect(lobby.loginLocal({ username: "Alpha", password: "incorrect" }, local)).rejects.toThrow("login_failed");
  await expect(lobby.loginLocal(input("Alpha"), rooms)).rejects.toThrow("invalid_room_pool");
  expect(lobby.directory().online).toBe(0);
  const session = await lobby.loginLocal(input("alpha"), local);
  expect(session.player).toEqual({ username: "Alpha", characterId: 11 });
  expect(() => session.create()).toThrow("no_channel");
  const profile = await session.profile();
  expect(profile.points).toBe(11);
  expect(session.level(profile.experience)).toBe(3);
  await expect(lobby.login(input("Alpha"), () => {})).rejects.toThrow("online");
  await expect(lobby.loginLocal(input("Alpha"), new Rooms())).rejects.toThrow("online");
  session.enter(2);
  const room = session.create(24, 115, { name: "巨树", capacity: 12 });
  expect(room.members).toEqual([{ characterId: 11, ready: false, column: 1 }]);
  await session.chat(room, "/bot 9 7");
  expect(local.view(room.roomId).botCount).toBe(9);
  expect(rooms.list()).toHaveLength(0);
  await session.disconnect();
  expect(local.list()).toHaveLength(0);
  expect(lobby.directory().online).toBe(0);
  const publicPlayer = await lobby.login(input("Alpha"), () => {});
  await expect(lobby.loginLocal(input("alpha"), local)).rejects.toThrow("online");
  await session.disconnect();
  expect(() => session.players()).toThrow("signed_out");
  expect(() => session.profile()).toThrow("signed_out");
  expect(await publicPlayer.profile()).toEqual(profile);
  await publicPlayer.disconnect();
  const again = await lobby.loginLocal(input("Alpha"), local);
  expect(again.player).toEqual(session.player);
  await again.disconnect();
});

test("equal channel and room numbers never bridge public and private audiences", async () => {
  const { lobby } = setup();
  const inbox: Chat[] = [];
  const a = await lobby.login(input("Alpha"), line => inbox.push(line));
  const b = await lobby.login(input("Bravo"), () => {});
  const c = await lobby.loginLocal(input("Charlie"), new Rooms());
  const d = await lobby.loginLocal(input("Delta"), new Rooms());
  const inboxC = spyOn(c, "deliver");
  const inboxD = spyOn(d, "deliver");
  const sessions = [a, b, c, d];
  for (const session of sessions) session.enter(2);
  expect(lobby.directory().channels.map(channel => channel.online)).toEqual([0, 4]);
  const checkAudience = () => {
    expect(a.players()).toEqual([a.player, b.player]);
    expect(b.players()).toEqual([a.player, b.player]);
    expect(c.players()).toEqual([c.player]);
    expect(d.players()).toEqual([d.player]);
  };
  checkAudience();
  b.channelChat("公共频道");
  c.channelChat("私人频道");
  const publicRoom = a.create();
  b.join(publicRoom.roomId);
  expect(c.list()).toEqual([]);
  expect(() => c.join(publicRoom.roomId)).toThrow("room_missing");
  const first = c.create(), second = d.create();
  expect([publicRoom.roomId, first.roomId, second.roomId]).toEqual([1, 1, 1]);
  checkAudience();
  expect(a.list().map(room => room.ownerId)).toEqual([a.player.characterId]);
  expect(b.list()).toEqual(a.list());
  expect(c.list()).toEqual([first]);
  expect(d.list()).toEqual([second]);
  await b.chat(publicRoom, "公共房间");
  await c.chat(first, "私人房间");
  await d.chat(second, "另一私人房间");
  expect(inbox.map(line => line.text)).toEqual(["公共频道", "公共房间"]);
  expect(inboxC.mock.calls.map(([line]) => line.text)).toEqual(["私人频道", "私人房间"]);
  expect(inboxD.mock.calls.map(([line]) => line.text)).toEqual(["另一私人房间"]);
  inboxC.mockRestore();
  inboxD.mockRestore();
  await Promise.all(sessions.map(session => session.disconnect()));
  expect(lobby.directory().online).toBe(0);
});

test("racing public and private attempts share the login limiter and one online registry", async () => {
  const { lobby } = setup();
  const results = await Promise.allSettled([
    lobby.login(input("Alpha"), () => {}),
    lobby.loginLocal(input("alpha"), new Rooms()),
    lobby.loginLocal(input("Bravo"), new Rooms()),
  ]);
  const winners = results.filter(r => r.status === "fulfilled");
  expect(winners).toHaveLength(1);
  expect(results.filter(r => r.status === "rejected").map(r => r.reason.message).sort()).toEqual(["login_busy", "online"]);
  expect(lobby.directory().online).toBe(1);
  await winners[0]!.value.disconnect();
  expect(lobby.directory().online).toBe(0);
});
