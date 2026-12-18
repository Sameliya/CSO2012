import { expect, test } from "bun:test";
import { Lobby, type Chat } from "../src/lobby.ts";
import { Rooms } from "../src/rooms.ts";

function setup() {
  const rooms = new Rooms();
  const accounts = {
    async authenticate({ username, password }: { username: string; password: string }) {
      const id = ["Alpha", "Bravo", "Charlie", "Delta"].indexOf(username) + 1;
      return id && password === "localtest" ? { characterId: id, username } : null;
    },
  };
  const unused = () => { throw new Error("unexpected transaction"); };
  const economy = { profile: unused, purchase: unused, selectGroup: unused, equip: unused, openBox: unused };
  const inbox = new Map<string, Chat[]>();
  const lobby = new Lobby({ accounts, economy, rooms }, [
    { id: 1, name: "自由", capacity: 3 }, { id: 2, name: "练习", capacity: 1 },
  ]);
  async function login(username: string, password = "localtest") {
    const lines: Chat[] = [];
    const session = await lobby.login({ username, password }, line => lines.push(line));
    inbox.set(username, lines);
    return session;
  }
  return { lobby, rooms, inbox, login };
}

test("only one racing login wins, old sessions cannot act on a reconnected character", async () => {
  const { login, lobby } = setup();
  await expect(login("Alpha", "wrong")).rejects.toThrow("login_failed");
  expect(lobby.directory().online).toBe(0);
  const attempts = await Promise.allSettled([login("Alpha"), login("Alpha")]);
  const active = attempts.filter(a => a.status === "fulfilled");
  expect(active).toHaveLength(1);
  expect(attempts.find(a => a.status === "rejected")?.reason.message).toBe("online");
  const first = active[0]!.value;
  expect(() => first.create()).toThrow("no_channel");
  first.enter(1);
  first.create();
  await first.disconnect();
  const second = await login("Alpha");
  second.enter(1);
  second.create();
  await first.disconnect();
  expect(() => first.enter(1)).toThrow("signed_out");
  expect(() => first.create()).toThrow("signed_out");
  expect(() => first.profile()).toThrow("signed_out");
  expect(lobby.directory().online).toBe(1);
  expect(second.list()).toHaveLength(1);
  await second.disconnect();
});

test("channel counts, capacity and failed switches preserve the previous membership", async () => {
  const { login, lobby } = setup();
  const a = await login("Alpha"), b = await login("Bravo");
  a.enter(1);
  b.enter(2);
  b.enter(2);
  expect(() => a.enter(2)).toThrow("channel_full");
  expect(() => a.enter(7)).toThrow("invalid_channel");
  expect(a.channelId).toBe(1);
  expect(lobby.directory().channels.map(c => c.online)).toEqual([1, 1]);
  await b.disconnect();
  a.enter(2);
  expect(lobby.directory().channels.map(c => c.online)).toEqual([0, 1]);
  const r = a.create();
  expect(() => a.enter(1)).toThrow("already_in_room");
  expect(a.list()[0]?.roomId).toBe(r.roomId);
  await a.disconnect();
  expect(lobby.directory().channels.map(c => c.online)).toEqual([0, 0]);
});

test("chat stays with its audience, commands and room ids cannot cross channels", async () => {
  const { login, inbox } = setup();
  const a = await login("Alpha"), b = await login("Bravo"), c = await login("Charlie"), d = await login("Delta");
  a.enter(1); b.enter(1); c.enter(2); d.enter(1);
  expect(() => a.channelChat("/bot 9")).toThrow("not_in_room");
  expect(() => a.channelChat("x\ny")).toThrow("invalid_chat");
  a.channelChat("来玩吗");
  const r = a.create();
  expect(c.list()).toEqual([]);
  expect(() => c.join(r.roomId)).toThrow("room_missing");
  b.join(r.roomId);
  d.channelChat("大厅消息");
  expect(() => a.channelChat("串房")).toThrow("already_in_room");
  await b.chat(r, "进来了");
  await expect(b.chat(r, "/bot 9")).rejects.toThrow("not_owner");
  await a.chat(r, "/bot 9");
  expect(inbox.get("Alpha")).toEqual([
    { scope: "channel", characterId: 1, username: "Alpha", text: "来玩吗" },
    { scope: "room", characterId: 2, username: "Bravo", text: "进来了" },
  ]);
  expect(inbox.get("Bravo")).toEqual(inbox.get("Alpha"));
  expect(inbox.get("Charlie")).toEqual([]);
  expect(inbox.get("Delta")?.map(m => m.text)).toEqual(["来玩吗", "大厅消息"]);
  expect(a.list()[0]?.botCount).toBe(9);
  expect(a.list()[0]?.members).toHaveLength(2);
  await Promise.all([a.disconnect(), b.disconnect(), c.disconnect(), d.disconnect()]);
});

test("only live room members can change a round, no host leaves the lobby intact", async () => {
  const { login, rooms } = setup();
  const a = await login("Alpha"), b = await login("Bravo");
  a.enter(1); b.enter(1);
  const r = a.create();
  b.join(r.roomId);
  expect(() => b.ready({ ...r, round: 2 }, true)).toThrow("stale_round");
  expect(() => b.transfer(r, b.player.characterId)).toThrow("not_owner");
  expect(() => b.configure(r, 3, 5)).toThrow("not_owner");
  a.configure(r, 3, 5);
  expect(a.list()[0]?.mapName).toBe("de_dust2");
  a.transfer(r, b.player.characterId);
  await expect(a.start(r)).rejects.toThrow("not_owner");
  await expect(b.start(r)).rejects.toThrow("not_ready");
  a.ready(r, true);
  await expect(b.start(r)).rejects.toThrow("host_unavailable");
  expect(a.list()[0]?.phase).toBe("waiting");
  await b.disconnect();
  expect(a.list()[0]?.ownerId).toBe(a.player.characterId);
  expect(a.list()[0]?.members).toEqual([{ characterId: 1, ready: false, column: 1 }]);
  await a.chat(r, "/bot 9");
  await expect(a.chat(r, "/start")).rejects.toThrow("host_unavailable");
  await a.leave();
  expect(rooms.list()).toEqual([]);
  await a.disconnect();
});
