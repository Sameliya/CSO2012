import { expect, test } from "bun:test";
import { BinaryLobbyPeer, joinTarget, userStart, userUpdate } from "../src/binary-lobby.ts";
import { Lobby } from "../src/lobby.ts";
import { Rooms, type DedicatedHost, type HostLoad, type RoomOptions } from "../src/rooms.ts";
import { encodeResult } from "../src/results2012.ts";

const create = "4100bedecaf70000101873030a0005020000000000000600000000";
const join = "4101010000";
const leave = "410200";
const endpoint = "44057f0000018769";
const emptyProfile = { points: 0, experience: "0", items: [],
  loadout: { character: 49, active: 0, groups: [[36,6,161,31], [36,6,161,31], [36,6,161,31]] } };
function login(name = "Alpha") {
  return Buffer.concat([Buffer.of(3), Buffer.from(name), Buffer.of(0, 9, 0),
    Buffer.from("testOnly"), Buffer.alloc(25)]);
}

function setup(options: RoomOptions = {}) {
  const rooms = new Rooms(options);
  const accounts = {
    async authenticate({ username }: { username: string }) {
      const characterId = ["Alpha", "Bravo", "Charlie"].indexOf(username) + 1;
      return characterId ? { characterId, username } : null;
    },
  };
  const unused = () => { throw new Error("Unexpected transaction"); };
  const economy = { profile: async () => emptyProfile, selectGroup: unused, equip: unused, purchase: unused, openBox: unused };
  const lobby = new Lobby({ rooms, accounts, economy });
  async function connect(name?: string) {
    const messages: string[] = [];
    const peer = new BinaryLobbyPeer(lobby, data => messages.push(Buffer.from(data).toString("hex")));
    const request = (hex: string) => peer.receive(Buffer.from(hex, "hex"));
    await request("00431a0078563412efcdab90");
    expect(messages.splice(0)).toEqual(["0000"]);
    if (name) {
      await peer.receive(login(name));
      await request("070101");
      expect(peer.selected).toBe(true);
    }
    const targets = () => messages.filter(hex => hex.startsWith("4405"));
    return { peer, request, messages, targets };
  }
  return { accounts, economy, lobby, rooms, connect };
}

// This fixture advertises metadata only. No listeners or external systems are involved.
function attach(rooms: Rooms, native2012?: boolean, address = "127.0.0.1") {
  const loading = Promise.withResolvers<HostLoad>();
  const proceed = Promise.withResolvers<void>();
  const departures: [string, number][] = [];
  const host: DedicatedHost = {
    instanceId: "fixture", port: 27015, modes: [24], native2012, address,
    async load(command) {
      loading.resolve(command);
      await proceed.promise;
      return { ...command, type: "ready" };
    },
    depart(matchId, player) { departures.push([matchId, player]); },
    async release(command) { return { ...command, type: "released" }; },
    retire() { throw new Error("Unexpected host failure"); },
  };
  const events = rooms.attach(host);
  return { loading: loading.promise, ready: proceed.resolve, departures, events };
}

test("local identity samples preserve CP936 display names and the player identifier", () => {
  const player = { characterId: 42, username: "测试" };
  expect(userStart(player).toString("hex")).toBe("952a00000050343200b2e2cad400000000");
  expect(userUpdate(player).toString("hex")).toBe("9d2a00000002000000b2e2cad400");
});

test("failed account and profile lookups publish no roster and leave the same connection retryable", async () => {
  const { lobby, economy, connect } = setup();
  const { peer, messages } = await connect();
  const unknown = login("Unknown");
  expect(await peer.receive(unknown)).toBe(false);
  expect(unknown.every(byte => byte === 0)).toBe(true);
  expect(messages.splice(0)).toEqual(["01070000"]);
  economy.profile = async () => { throw new Error("Profile unavailable"); };
  expect(await peer.receive(login())).toBe(false);
  expect(messages.splice(0)).toEqual(["01090000"]);
  expect(lobby.directory().online).toBe(0);
  expect(peer.online).toBe(false);
  await expect(peer.receive(Buffer.of(7, 1, 1))).rejects.toThrow("Unsupported connection state");
  economy.profile = async () => emptyProfile;
  expect(await peer.receive(login())).toBe(true);
  expect(messages[0]).toBe("01000000");
  expect(messages.slice(1).map(m => m.slice(0, 2))).toEqual(["95", "9d", "98", "9a", "4d", "48", "05"]);
  expect(peer.online).toBe(true);
  expect(peer.selected).toBe(false);
  await peer.close();
  expect(lobby.directory().online).toBe(0);
});

test("disconnect before account lookup completes releases any late identity without loading a profile", async () => {
  const { lobby, accounts, economy, connect } = setup();
  const gate = Promise.withResolvers<void>();
  const lookup = accounts.authenticate;
  accounts.authenticate = async input => { await gate.promise; return lookup(input); };
  let reads = 0;
  economy.profile = async () => { reads++; return emptyProfile; };
  const { peer, messages } = await connect();
  const result = peer.receive(login());
  await peer.close();
  gate.resolve();
  expect(await result).toBe(false);
  expect(messages).toEqual([]);
  expect(reads).toBe(0);
  expect(lobby.directory().online).toBe(0);
});

test("disconnect during profile loading releases the reservation without disturbing a new login", async () => {
  const { lobby, economy, connect } = setup();
  const reading = Promise.withResolvers<void>(), gate = Promise.withResolvers<void>();
  economy.profile = async () => { reading.resolve(); await gate.promise; return emptyProfile; };
  const { peer, messages } = await connect();
  const result = peer.receive(login());
  await reading.promise;
  expect(peer.online).toBe(false);
  expect(lobby.directory().online).toBe(1);
  await peer.close();
  expect(lobby.directory().online).toBe(0);
  economy.profile = async () => emptyProfile;
  const replacement = await connect("Alpha");
  gate.resolve();
  expect(await result).toBe(false);
  expect(messages).toEqual([]);
  expect(lobby.directory().online).toBe(1);
  await replacement.peer.close();
});

test("each ready native match publishes a single target to members, even with repeated refreshes", async () => {
  const { rooms, connect } = setup();
  const host = attach(rooms, true);
  const owner = await connect("Alpha"), observer = await connect("Bravo");
  await owner.request(create);
  await owner.request("43022f626f74203900");
  const starting = owner.request("4104");
  const load = await host.loading;
  expect(load.limits).toEqual({ winLimit: 3, killLimit: 10, timeLimit: 5, roundTime: 2 });
  owner.peer.sync();
  expect(owner.targets()).toEqual([]);
  host.ready();
  await starting;
  owner.peer.sync(true);
  observer.peer.sync();
  expect(owner.targets()).toEqual([endpoint]);
  expect(observer.targets()).toEqual([]);
  await host.events.finished({ type: "finished", sequence: 2, instanceId: load.instanceId, matchId: load.matchId,
    scores: [{ characterId: 1, won: true, kills: 0, deaths: 0 }] });
  owner.peer.sync();
  await owner.request("4104");
  expect(rooms.view(1).matchId).not.toBe(load.matchId);
  expect(owner.targets()).toEqual([endpoint, endpoint]);
  await owner.peer.close();
  await observer.peer.close();
});

test("departures during host load are delivered once at readiness and leavers receive no target", async () => {
  const { rooms, connect } = setup();
  const host = attach(rooms, true);
  const owner = await connect("Alpha"), guest = await connect("Bravo");
  await owner.request(create);
  await guest.request(join);
  await guest.request("410302");
  const starting = owner.request("4104");
  const load = await host.loading;
  await guest.request(leave);
  expect(host.departures).toEqual([]);
  host.ready();
  await starting;
  guest.peer.sync(true);
  expect(guest.targets()).toEqual([]);
  expect(owner.targets()).toEqual([endpoint]);
  expect(host.departures).toEqual([[load.matchId, 2]]);
  await guest.request(join);
  expect(guest.targets()).toEqual([endpoint]);
  await owner.peer.close();
  guest.peer.sync();
  expect(host.departures).toEqual([[load.matchId, 2], [load.matchId, 1]]);
  expect(rooms.view(1)).toMatchObject({ ownerId: 2, matchId: load.matchId, phase: "joinable" });
  expect(guest.targets()).toEqual([endpoint]);
  await guest.peer.close();
  expect(rooms.list()).toEqual([]);
});

test("binary clients only receive verified local 2012 targets", async () => {
  for (const [native, address] of [[undefined, "127.0.0.1"], [true, "192.0.2.1"]] as const) {
    const { rooms, connect } = setup();
    const host = attach(rooms, native, address);
    const owner = await connect("Alpha");
    await owner.request(create);
    await owner.request("43022f626f74203900");
    host.ready();
    await owner.request("4104");
    expect(rooms.view(1).phase).toBe("joinable");
    owner.peer.sync(true);
    expect(owner.targets()).toEqual([]);
    await owner.peer.close();
  }
  expect(() => joinTarget({ address: "192.0.2.1", port: 27015 })).toThrow();
  for (const port of [0, 1.5, 65536]) expect(() => joinTarget({ address: "127.0.0.1", port })).toThrow();
});

const outcome = { characterId: 42, won: true, kills: 2, deaths: 1, points: 140, experience: 60 };
test("ordinary reports have a static header, signed scores and a distinct tail per mode", () => {
  const sample = encodeResult({ modeId: 24, rows: [outcome] });
  expect(sample.toString("hex")).toBe("41060000000001182a000000010200010001003c0000008c000000" + "00".repeat(40));
  for (const [modeId, capacity, size] of [[24, 16, 59], [3, 32, 60]] as const) {
    const rows = Array.from({ length: capacity }, (_, i) => ({ ...outcome, characterId: i + 1,
      kills: 65535, deaths: 32768, won: false }));
    const packet = encodeResult({ modeId, rows });
    expect(packet.length).toBe(8 + size * capacity);
    expect(packet[6]).toBe(capacity);
    const last = 8 + size * (capacity - 1);
    expect(packet.readUInt32LE(last)).toBe(capacity);
    expect(packet.readInt16LE(last + 5)).toBe(32767);
    expect(packet.readInt16LE(last + 7)).toBe(32767);
    expect(packet[last + 9]).toBe(0);
    expect(packet[last + 10]).toBe(1);
    expect(() => encodeResult({ modeId, rows: [...rows, outcome] })).toThrow();
    expect(() => encodeResult({ modeId, rows: [] })).toThrow();
    expect(() => encodeResult({ modeId, rows: [outcome, outcome] })).toThrow();
    expect(() => encodeResult({ modeId, rows: [{ ...outcome, points: 65536 }] })).toThrow();
  }
});

function resultFixture(fail = false) {
  let calls = 0;
  const fixture = setup({ economy: {
    async registerMatch() {},
    async settle(_match, _instance, scores) {
      calls++;
      if (fail) throw new Error("commit failed");
      // Use distinct amounts to prove the packet carries the settled receipts.
      return scores.map(s => ({ character_id: s.characterId,
        receipt: { points: 190 + s.characterId, experience: 30 + s.characterId, rules: "fixture" } }));
    },
  } });
  const host = attach(fixture.rooms, true);
  host.ready();
  async function play() {
    const owner = await fixture.connect("Alpha");
    const guest = await fixture.connect("Bravo");
    await owner.request(create);
    await guest.request(join);
    await owner.request("43022f626f74203900");
    await guest.request("410302");
    await owner.request("4104");
    guest.peer.sync();
    const load = await host.loading;
    const finish = () => host.events.finished({ type: "finished", sequence: 2, instanceId: load.instanceId,
      matchId: load.matchId, scores: load.members.map(characterId => ({
        characterId, won: characterId === 1, kills: 3, deaths: 1,
      })) });
    return { owner, guest, finish, load };
  }
  return { ...fixture, play, calls: () => calls };
}

test("native handback and confirmation are once per recipient and consume no second reward", async () => {
  const { play, calls, connect, rooms } = resultFixture();
  const { owner, guest, finish, load } = await play();
  const observer = await connect("Charlie");
  await owner.request("410600");
  expect(owner.messages).not.toContain("4404");
  const saving = finish();
  owner.peer.sync();
  expect(owner.messages.some(m => m.startsWith("4106"))).toBe(false);
  await saving;
  for (const player of [owner, guest, observer]) player.peer.sync();
  // A no-op item echo waits for any post-settlement profile update.
  for (const player of [owner, guest]) await player.request("4d02003100");
  for (const player of [owner, guest]) {
    player.peer.sync();
    const [report] = player.messages.filter(m => m.startsWith("4106"));
    expect(report).toBeDefined();
    const data = Buffer.from(report!, "hex");
    expect(data.length).toBe(8 + 2 * 59);
    expect(data[6]).toBe(2);
    expect(data.readUInt16LE(23)).toBe(191);
    expect(data.readUInt16LE(23 + 59)).toBe(192);
    expect(data.readUInt16LE(19)).toBe(31);
    expect(data.readUInt16LE(19 + 59)).toBe(32);
    expect(player.messages.filter(m => m.startsWith("44"))).toEqual([endpoint, "4403"]);
    expect(player.messages.indexOf("4403")).toBeLessThan(player.messages.indexOf(report!));
  }
  expect(observer.messages.some(m => m.startsWith("44") || m.startsWith("4106"))).toBe(false);
  expect(rooms.result(1, 3, load.matchId, 1)).toBeUndefined();
  await owner.request("410600");
  await owner.request("410600");
  expect(owner.messages.filter(m => m === "4404")).toHaveLength(1);
  expect(guest.messages).not.toContain("4404");
  await guest.request("410302");
  await owner.request("4104");
  await guest.request("410600");
  expect(guest.messages).not.toContain("4404");
  expect(rooms.result(1, 1, load.matchId, 1)).toBeUndefined();
  expect(calls()).toBe(1);
  await Promise.all([owner.peer.close(), guest.peer.close(), observer.peer.close()]);
});

test("a late profile only shows remaining participants and cannot follow a leaver back into the room", async () => {
  const { play, economy } = resultFixture();
  const { owner, guest, finish } = await play();
  await finish();
  const gate = Promise.withResolvers<void>(), reading = Promise.withResolvers<void>();
  let reads = 0;
  economy.profile = async () => { if (++reads === 2) reading.resolve(); await gate.promise; return emptyProfile; };
  guest.peer.sync();
  owner.peer.sync();
  await reading.promise;
  await guest.request(leave);
  await guest.request(join);
  owner.peer.sync();
  gate.resolve();
  for (const player of [owner, guest]) await player.request("4d02003100");
  expect(guest.messages.some(m => m.startsWith("4106"))).toBe(false);
  expect(owner.messages.filter(m => m.startsWith("410600000000011801000000"))).toHaveLength(1);
  await guest.request("410600");
  expect(guest.messages).not.toContain("4404");
  await Promise.all([guest.peer.close(), owner.peer.close()]);
});

test("failure to commit still ends a native session but publishes no report", async () => {
  const { play, calls } = resultFixture(true);
  const { owner, guest, finish } = await play();
  await expect(finish()).rejects.toThrow("settlement_failed");
  owner.peer.sync();
  await owner.request("410600");
  expect(owner.messages.filter(m => m.startsWith("44"))).toEqual([endpoint, "4403"]);
  expect(owner.messages.some(m => m.startsWith("4106"))).toBe(false);
  expect(calls()).toBe(1);
  await Promise.all([guest.peer.close(), owner.peer.close()]);
});
