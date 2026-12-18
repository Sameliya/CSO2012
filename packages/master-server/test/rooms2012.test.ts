import { expect, test } from "bun:test";
import { encodeArrival, encodeDeparture, encodePlayers } from "../src/protocol2012.ts";
import { apply2012, encodeChat, encodeRoomAdded, encodeRoomCount, encodeRoomRemoved,
  encodeRooms, parseRoomRequest } from "../src/rooms2012.ts";
import { Lobby, type Chat } from "../src/lobby.ts";
import { Rooms } from "../src/rooms.ts";

const bytes = (hex: string) => Buffer.from(hex, "hex");
const create = "4100bedecaf70000101873030a0005020000000000000600000000";

test("2012 player and room list encodings match fixed CP936 vectors", () => {
  const player = { characterId: 42, username: "测试" };
  expect(encodePlayers([]).toString("hex")).toBe("99000000");
  expect(encodePlayers([player]).toString("hex")).toBe("990001002a0000000002000000b2e2cad400");
  expect(encodeArrival(player).toString("hex")).toBe("99012a0000000002000000b2e2cad400");
  expect(encodeDeparture(42).toString("hex")).toBe("99022a000000");
  const room = { roomId: 7, name: "Test", capacity: 16, members: [{ characterId: 42, ready: false, column: 1 }],
    modeId: 24, mapId: 115, difficulty: 3 } as const;
  const view = { ...room, members: [...room.members] };
  expect(encodeRooms([]).toString("hex")).toBe("97000000");
  expect(encodeRooms([view]).toString("hex")).toBe("970001000700f180000054657374001873011003");
  expect(encodeRoomAdded(view).toString("hex")).toBe("97010700f180000054657374001873011003");
  expect(encodeRoomCount(7, 2).toString("hex")).toBe("970307004000000002");
  expect(encodeRoomRemoved(7).toString("hex")).toBe("97020700");
  expect(encodeChat({ ...player, username: "A", text: "你好", scope: "room" }).toString("hex"))
    .toBe("43024100c4e3bac300");
});

test("only public rooms and canonical, terminated 2012 chat requests are accepted", () => {
  expect(parseRoomRequest(bytes(create))).toEqual({ type: "create", name: "巨树", modeId: 24, mapId: 115, capacity: 16,
    limits: { winLimit: 3, killLimit: 10, timeLimit: 5, roundTime: 2 } });
  expect(parseRoomRequest(bytes("4101341200"))).toEqual({ type: "join", roomId: 4660 });
  expect(parseRoomRequest(bytes("410302"))).toEqual({ type: "ready", ready: true });
  expect(parseRoomRequest(bytes("410300"))).toEqual({ type: "ready", ready: false });
  expect(parseRoomRequest(bytes("4302c4e3bac300"))).toEqual({ type: "chat", text: "你好" });
  for (const malformed of ["", "4100", "41013412", "410134124100", "410201", "410301", "410400",
    "4105", "9700", "4300", "43020100", "430200", "43028100", "4302c4e3", "430241004200", create + "00",
    "4105000000000400000008010100", "4105000000000400000003010102", "4105000000000500000003010100",
    "41050002000000000000", "4105000400000000000001", "410500080000000000000100",
    "4105001000000000000000", "410500100000000000003d", "41050006000000000000010200",
    create.replace("030a000502", "030a000500"), create.replace("030a000502", "030a00053d"),
    create.slice(0, -2), create.slice(0, 34) + "41" + create.slice(36), "4301" + "41".repeat(129) + "00"]) {
    expect(() => parseRoomRequest(bytes(malformed))).toThrow();
  }
});

test("signed-in 2012 requests use live rooms, roster, chat and actor privileges", async () => {
  const rooms = new Rooms();
  const unused = () => { throw new Error("Unexpected database operation"); };
  const lobby = new Lobby({
    rooms, economy: { profile: unused, purchase: unused, selectGroup: unused, equip: unused, openBox: unused },
    accounts: { async authenticate({ username }) { return { username, characterId: username === "Test1" ? 1 : 2 }; } },
  });
  const lines: Chat[] = [];
  const a = await lobby.login({ username: "Test1", password: "localtest" }, () => {});
  const b = await lobby.login({ username: "Test2", password: "localtest" }, line => lines.push(line));
  const owner = (hex: string) => apply2012(a, bytes(hex));
  const guest = (hex: string) => apply2012(b, bytes(hex));
  await expect(owner(create)).rejects.toThrow("no_channel");
  await expect(owner("070201")).rejects.toThrow();
  await owner("070101");
  await guest("070102");
  await owner("4301c4e3bac300");
  expect(lines).toEqual([]);
  await expect(owner(create.replace("00101873", "00111873"))).rejects.toThrow("invalid_capacity");
  expect(rooms.list()).toHaveLength(0);
  expect((await owner(create)).rooms.toString("hex")).toBe("970001000100f1800000bedecaf7001873011000");
  await expect(guest("4101010000")).rejects.toThrow("room_missing");
  const visible = await guest("070101");
  expect(visible.players?.readUInt16LE(2)).toBe(1);
  expect(visible.rooms.readUInt16LE(2)).toBe(1);
  await guest("4101010000");
  await guest("410302");
  await expect(guest("4105000200000000000009")).rejects.toThrow("not_owner");
  await owner("4105000200000000000003");
  expect(rooms.view(1).members[1]?.ready).toBe(true);
  await owner("4105000200000000000009");
  expect(rooms.view(1).members[1]?.ready).toBe(false);
  await owner("410500040000000000002c01");
  await owner("410500080000000000000f");
  await owner("4105001000000000000003");
  expect(rooms.view(1).limits).toEqual({ winLimit: 9, killLimit: 300, timeLimit: 15, roundTime: 3 });
  await owner("4302c4e3bac300");
  expect(lines).toEqual([{ characterId: 1, username: "Test1", scope: "room", text: "你好" }]);
  const bots = "43022f626f74203900";
  await expect(guest(bots)).rejects.toThrow("not_owner");
  await owner(bots);
  expect(rooms.view(1).botCount).toBe(9);
  expect(lines).toHaveLength(1);
  await expect(guest("410501000000000000004100")).rejects.toThrow("not_owner");
  await owner("41050100000000000000b2e2cad400");
  expect(rooms.view(1).name).toBe("测试");
  await expect(owner("410500010000000000000a")).rejects.toThrow("room_full");
  expect(rooms.view(1).capacity).toBe(16);
  await owner("410500010000000000000b");
  expect(rooms.view(1).capacity).toBe(11);
  expect(rooms.view(1).limits).toEqual({ winLimit: 9, killLimit: 300, timeLimit: 15, roundTime: 3 });
  await guest("410302");
  const difficulty = "4105000000000400000003010100";
  await expect(guest(difficulty)).rejects.toThrow("not_owner");
  await expect(owner("4105000000000400000003040501")).rejects.toThrow("unsupported_bot_teams");
  await owner(difficulty);
  expect(rooms.view(1)).toMatchObject({ botCount: 9, difficulty: 3 });
  expect(rooms.view(1).members[1]?.ready).toBe(false);
  await guest("410302");
  await owner(difficulty);
  expect(rooms.view(1).members[1]?.ready).toBe(true);
  await guest("410300");
  await expect(owner("4104")).rejects.toThrow("not_ready");
  await guest("410302");
  await expect(owner("4104")).rejects.toThrow("host_unavailable");
  await owner("410200");
  expect(rooms.view(1).ownerId).toBe(2);
  await guest("410200");
  expect(rooms.list()).toHaveLength(0);
  await owner(create.replace("00101873", "00091873"));
  await expect(owner(bots)).rejects.toThrow("room_full");
  await owner("410200");
  await owner(create.replace("00101873", "00200305"));
  await owner("4105000000000400000003040501");
  expect(rooms.view(3)).toMatchObject({ botCount: 9, difficulty: 3,
    teams: { friendly: 4, enemy: 5, autoBalance: true } });
  await expect(owner("4105000000000400000003101001")).rejects.toThrow("room_full");
  await owner(bots);
  expect(rooms.view(3).teams).toBeUndefined();
  await a.disconnect();
  await b.disconnect();
  expect(rooms.list()).toHaveLength(0);
  await expect(owner("4104")).rejects.toThrow("signed_out");
});
