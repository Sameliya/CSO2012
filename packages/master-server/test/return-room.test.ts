import { expect, test } from "bun:test";
import { ownerFrame, returnToOwnerRoom, RoomCommands } from "../../tools/return-room.ts";
import { readOwnerGesture, readGesture } from "../../tools/original-window.ts";
import { encodeMembership } from "../src/members2012.ts";

const character = 17;
const member = { characterId: character, username: "房主", column: 2 as const, ready: false };
const settings = { name: "巨树", modeId: 24 as const, mapId: 115 as const, capacity: 12, difficulty: 7,
  limits: { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 } };
const room = { roomId: 260, ownerId: character, settings, members: [member] };

test("owner return is bound to one full waiting-room roster and the admitted seat", () => {
  const bytes = encodeMembership(room);
  const frame = ownerFrame(bytes, character);
  expect(frame.readUInt32LE(2)).toBe(character);
  expect(frame.readUInt16LE(12)).toBe(room.roomId);
  expect(frame.readUInt16LE(0)).toBe(bytes.length+4);
  expect(frame.subarray(6)).toEqual(bytes);
  for (const bad of [
    { roomId: 0 }, { ownerId: 2 }, { settings: { ...settings, capacity: 8 } },
    { members: [{ ...member, ready: true }] }, { members: [{ ...member, column: 1 as const }] },
    { members: [{ ...member, characterId: 2 }] }, { members: [member, member] },
  ]) expect(() => ownerFrame(encodeMembership({ ...room, ...bad }), character)).toThrow();
  for (const id of [0, 18, NaN, 2 ** 31]) expect(() => ownerFrame(bytes, id)).toThrow();
  expect(() => ownerFrame(Buffer.concat([bytes, Buffer.alloc(1)]), character)).toThrow();
  expect(() => ownerFrame(bytes.subarray(0, -1), character)).toThrow();
});

test("a solo creator keeps column 1 and cannot be substituted for a promoted owner", () => {
  const creator = encodeMembership({ ...room, members: [{ ...member, column: 1 }] });
  expect(ownerFrame(creator, character, 1).subarray(6)).toEqual(creator);
  expect(() => ownerFrame(creator, character, 2)).toThrow();
  expect(() => ownerFrame(encodeMembership(room), character, 1)).toThrow();
  for (const column of [0, 3, 257, NaN])
    expect(() => ownerFrame(creator, character, column as 1)).toThrow();
});

test("too many keys cannot submit a valid BOT command prefix", () => {
  for (const text of ["/bot 100", "/bot 110", "/bot 11 "]) {
    const commands = new RoomCommands(9);
    expect(() => type(commands, text + "\r")).toThrow("Owner command too long");
    expect(commands.bots).toBe(9);
  }
});

test("rejected room changes keep the seat closed and never produce an acknowledgement", async () => {
  const room = new RoomCommands(9);
  type(room, "/bot 4\r");
  await expect(room.change(4, async () => { throw new Error("stale room"); })).rejects.toThrow("stale room");
  expect(room.ready()).toBe(false);
  expect(room.bots).toBe(9);
  expect(() => room.confirm(4)).toThrow();
  expect(() => room.key(click, false)).toThrow();
});

const click = readOwnerGesture(Buffer.of(4,0,162,3,23,2));
const leave = readOwnerGesture(Buffer.of(4,2,0,0,0,0));
const key = (n: number) => readOwnerGesture(Buffer.of(4,3,n,0,0,0));
const start = "GameUI: owner start";
const exit = "GameUI: owner leave";
function type(cmd: RoomCommands, text: string) {
  for (const c of text) cmd.key(key(c.charCodeAt(0)), true);
}

test("only the owner panel accepts its bounded chat keyboard and exit gestures", () => {
  for (const n of [0, 1, 10, 27, 46, 99, 255]) expect(() => key(n)).toThrow();
  for (const n of [8, 13, 32, 47, 48, 57, 98, 111, 116]) expect(key(n).length).toBe(8);
  for (const input of [Buffer.of(4,2,0,0,0,1), Buffer.of(4,3,47,0,1,0),
      Buffer.of(5,3,32,0,0,0), Buffer.of(4,1,0,0,0,0)]) expect(() => readOwnerGesture(input)).toThrow();
  expect(() => readGesture(4, leave.subarray(2))).toThrow();
  expect(() => readGesture(4, key(47).subarray(2))).toThrow();
});

test("update only after Enter, matching native request, TCP confirmation and redraw", async () => {
  const commands = new RoomCommands(9);
  const sent: number[] = [];
  const change = async (n: number) => { sent.push(n); };
  expect(() => commands.key(key(47), false)).toThrow();
  expect(() => commands.action(start)).toThrow();
  for (const n of [0, 11, 1, 10, 4, 9]) {
    type(commands, "/bot 3\b" + n + "\r");
    expect(commands.ready()).toBe(false);
    await expect(commands.change(n+1, change)).rejects.toThrow();
    await commands.change(n, change);
    expect(commands.ready()).toBe(false);
    expect(() => commands.confirm(n+1)).toThrow();
    commands.confirm(n);
    expect(commands.bots).toBe(n);
    expect(commands.ready()).toBe(true);
    commands.key(click, false);
    if (n === 0) expect(() => commands.action(start)).toThrow();
    else expect(commands.action(start)).toBe("start");
  }
  expect(sent).toEqual([0,11,1,10,4,9]);
  commands.key(leave, false);
  expect(() => commands.action(start)).toThrow();
  expect(commands.action(exit)).toBe("leave");
});

test("invalid or unfinished room commands never authorize a change or a restart", async () => {
  for (const draft of ["/bot 12", "/bot 01", "/bot 99", "bot 0", "/bot", "/bot 1 "]) {
    const commands = new RoomCommands(9);
    type(commands, draft + "\r");
    let called = false;
    await expect(commands.change(1, async () => { called = true; })).rejects.toThrow();
    expect(called).toBe(false);
    expect(commands.bots).toBe(9);
    commands.key(click, true);
    expect(() => commands.action(start)).toThrow();
  }
});

const tabClick = (x: number, y: number) => readOwnerGesture(Buffer.of(4, 0, x & 255, x >> 8, y & 255, y >> 8));
test("only a registered owner can open the clicked native tab, including after returning with zero BOTs", () => {
  for (const [x, y, tab] of [[528,0,"shop"], [559,32,"shop"], [589,63,"shop"],
      [590,0,"stock"], [621,32,"stock"], [651,63,"stock"]] as const) {
    const gesture = tabClick(x, y);
    const guest = new RoomCommands(9);
    guest.key(gesture, false);
    expect(() => guest.action("GameUI: owner " + tab)).toThrow();
    for (const bots of [0, 9]) {
      const owner = new RoomCommands(bots, true);
      owner.key(gesture, false);
      for (const wrong of ["leave", "start", "buy", tab === "shop" ? "stock" : "shop"])
        expect(() => owner.action("GameUI: owner " + wrong)).toThrow();
      expect(owner.action("GameUI: owner " + tab)).toBe(tab);
      owner.key(click, false);
      expect(() => owner.action("GameUI: owner " + tab)).toThrow();
      if (!bots) expect(() => owner.action(start)).toThrow();
      else expect(owner.action(start)).toBe("start");
    }
  }
});

test("room tabs reject missed clicks, unfinished chat and checks without a matching account", async () => {
  for (const [x,y] of [[527,32], [652,32], [559,64], [621,64]] as const) {
    const owner = new RoomCommands(9, true);
    owner.key(tabClick(x,y), false);
    for (const tab of ["shop", "stock"]) expect(() => owner.action("GameUI: owner " + tab)).toThrow();
  }
  for (const tab of ["shop", "stock"] as const) {
    const owner = new RoomCommands(0, true);
    type(owner, "/bot ");
    owner.key(tabClick(tab === "shop" ? 559 : 621,32), true);
    expect(() => owner.action("GameUI: owner " + tab)).toThrow();
    await expect(returnToOwnerRoom(Buffer.alloc(0), Buffer.alloc(0), character, tab, 0, async () => {}))
      .rejects.toThrow("Missing registered owner");
  }
});
