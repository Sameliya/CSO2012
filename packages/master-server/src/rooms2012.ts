import iconv from "iconv-lite";
import type { Chat, LobbySession } from "./lobby.ts";
import { encodeName, encodePlayers, selectChannel2012 } from "./protocol2012.ts";
import { checkRoomLimits, RoomError, type BotTeams, type RoomEdit, type RoomLimits, type RoomView } from "./rooms.ts";

type Listing = Pick<RoomView, "name" | "roomId" | "modeId" | "mapId" | "capacity" | "difficulty" | "members">;
type RoomRequest =
  | { type: "create"; name: string; modeId: number; mapId: number; capacity: number; limits: RoomLimits }
  | { type: "join"; roomId: number }
  | { type: "leave" | "start" }
  | { type: "ready"; ready: boolean }
  | { type: "edit"; changes: RoomEdit }
  | { type: "bot_options"; difficulty: number; teams: BotTeams }
  | { type: "channel_chat" | "chat"; text: string };

function valid(value: unknown): asserts value {
  if (!value) throw new RoomError("invalid");
}

// Only canonical CP936, one terminator at the very end and no embedded control characters.
function decodeText(bytes: Buffer, max: number) {
  valid(bytes.length >= 2 && bytes.length <= max + 1 && bytes.at(-1) === 0);
  const text = iconv.decode(bytes.subarray(0, -1), "cp936");
  valid(!/[\x00-\x1f\x7f]/.test(text) && text.trim() && encodeName(text, max).equals(bytes));
  return text;
}

export function parseRoomRequest(payload: Uint8Array): RoomRequest {
  const bytes = Buffer.from(payload.buffer, payload.byteOffset, payload.byteLength);
  if (bytes[0] === 0x43) {
    valid(bytes[1] === 1 || bytes[1] === 2);
    const text = decodeText(bytes.subarray(2), 256);
    valid(text.length <= 128);
    return { type: bytes[1] === 1 ? "channel_chat" : "chat", text };
  }
  valid(bytes[0] === 0x41);
  switch (bytes[1]) {
    case 0: {
      const end = bytes.indexOf(0, 2);
      valid(end >= 3 && bytes.length === end + 21);
      const name = decodeText(bytes.subarray(2, end + 1), 31);
      const settings = bytes.subarray(end + 1);
      // Only the public, unrestricted lobby preset documented in room-actions.md.
      // A private room must never silently become a public one.
      valid(settings[0] === 0 && settings.subarray(9).equals(Buffer.from("0000000000000600000000", "hex")));
      const limits = { winLimit: settings[4]!, killLimit: settings.readUInt16LE(5),
        timeLimit: settings[7]!, roundTime: settings[8]! };
      checkRoomLimits(limits);
      return { type: "create", name, capacity: settings[1]!, modeId: settings[2]!, mapId: settings[3]!, limits };
    }
    case 1:
      valid(bytes.length === 5 && bytes[4] === 0 && bytes.readUInt16LE(2) > 0);
      return { type: "join", roomId: bytes.readUInt16LE(2) };
    case 2:
      valid(bytes.length === 3 && bytes[2] === 0);
      return { type: "leave" };
    case 3:
      valid(bytes.length === 3 && (bytes[2] === 0 || bytes[2] === 2));
      return { type: "ready", ready: bytes[2] === 2 };
    case 4:
      valid(bytes.length === 2);
      return { type: "start" };
    case 5: {
      valid(bytes.length >= 10);
      const mask = bytes.readBigUInt64LE(2);
      if (mask === 1n) return { type: "edit", changes: { name: decodeText(bytes.subarray(10), 31) } };
      if (mask === 0x100n && bytes.length === 11) return { type: "edit", changes: { capacity: bytes[10]! } };
      if (mask === 0x200n && bytes.length === 11) return { type: "edit", changes: { limits: { winLimit: bytes[10]! } } };
      if (mask === 0x400n && bytes.length === 12) return { type: "edit", changes: { limits: { killLimit: bytes.readUInt16LE(10) } } };
      if (mask === 0x800n && bytes.length === 11) return { type: "edit", changes: { limits: { timeLimit: bytes[10]! } } };
      if (mask === 0x1000n && bytes.length === 11) {
        valid(bytes[10]! > 0 && bytes[10]! <= 60);
        return { type: "edit", changes: { limits: { roundTime: bytes[10]! } } };
      }
      valid(bytes.length === 14 && mask === (1n << 34n) && bytes[10]! <= 7 && bytes[13]! <= 1);
      return { type: "bot_options", difficulty: bytes[10]!,
        teams: { friendly: bytes[11]!, enemy: bytes[12]!, autoBalance: bytes[13] === 1 } };
    }
    default: throw new RoomError("invalid");
  }
}

function roomHeader(roomId: number, mask: number) {
  valid(Number.isInteger(roomId) && roomId > 0 && roomId <= 0xffff);
  const head = Buffer.alloc(6);
  head.writeUInt16LE(roomId);
  head.writeUInt32LE(mask, 2);
  return head;
}

function entry(room: Listing) {
  // Bits 0, 4, 5, 6, 7 and 15. Occupancy is the human count, BOTs still reserve seats.
  valid(room.members.length <= room.capacity && Number.isInteger(room.difficulty)
    && room.difficulty >= 0 && room.difficulty <= 7);
  return Buffer.concat([roomHeader(room.roomId, 0x80f1), encodeName(room.name),
    Buffer.of(room.modeId, room.mapId, room.members.length, room.capacity, room.difficulty)]);
}

export function encodeRooms(rooms: readonly Listing[]) {
  const head = Buffer.of(0x97, 0, 0, 0);
  head.writeUInt16LE(rooms.length, 2);
  return Buffer.concat([head, ...rooms.map(entry)]);
}

export function encodeRoomAdded(room: Listing) {
  return Buffer.concat([Buffer.of(0x97, 1), entry(room)]);
}

export function encodeRoomRemoved(roomId: number) {
  return Buffer.concat([Buffer.of(0x97, 2), roomHeader(roomId, 0).subarray(0, 2)]);
}

export function encodeRoomCount(roomId: number, count: number) {
  valid(Number.isInteger(count) && count >= 0 && count <= 32);
  return Buffer.concat([Buffer.of(0x97, 3), roomHeader(roomId, 0x40), Buffer.of(count)]);
}

export function encodeChat(line: Chat) {
  return Buffer.concat([Buffer.of(0x43, line.scope === "room" ? 2 : 1),
    encodeName(line.username), encodeName(line.text, 256)]);
}

// Both transports dispatch through the same verified session and room rules.
export async function dispatch2012(session: LobbySession, payload: Uint8Array) {
  if (payload[0] === 7) {
    selectChannel2012(session, payload);
  } else {
    const command = parseRoomRequest(payload);
    switch (command.type) {
      case "create": session.create(command.modeId, command.mapId, command); break;
      case "join": session.join(command.roomId); break;
      case "leave": session.seat(); await session.leave(); break;
      case "ready": session.ready(session.seat(), command.ready); break;
      case "edit": session.edit(session.seat(), command.changes); break;
      case "bot_options": session.botOptions(session.seat(), command.difficulty, command.teams); break;
      case "start": await session.start(session.seat()); break;
      case "channel_chat": session.channelChat(command.text); break;
      case "chat": return session.chat(session.seat(), command.text);
    }
  }
}

// Snapshot used by the separate local diagnostic transport.
export async function apply2012(session: LobbySession, payload: Uint8Array) {
  await dispatch2012(session, payload);
  return {
    rooms: encodeRooms(session.list()),
    players: session.roomId ? undefined : encodePlayers(session.players()),
  };
}
