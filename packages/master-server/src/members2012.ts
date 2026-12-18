import type { Identity } from "./lobby.ts";
import { encodeName, playerId } from "./protocol2012.ts";
import { checkRoomLimits, type RoomView } from "./rooms.ts";

export type Member2012 = Identity & { ready: boolean; column?: 1 | 2 };
type Settings = Pick<RoomView, "name" | "modeId" | "mapId" | "capacity" | "limits" | "teams" | "difficulty">;
export interface Membership2012 {
  roomId: number;
  ownerId: number;
  members: Member2012[];
  settings?: Settings;
}

function member(player: Member2012) {
  // Offset 4 selects a GameUI roster column. Only unassigned samples use 0.
  const fields = Buffer.alloc(23);
  fields[0] = player.column ?? 0;
  fields[1] = player.ready ? 2 : 0;
  fields.writeUInt32LE(2, 19); // name only
  return Buffer.concat([playerId(player.characterId), fields, encodeName(player.username)]);
}

function settingsBody(settings?: Settings) {
  const mask = Buffer.alloc(8);
  if (!settings) return mask;
  const { name, modeId, mapId, capacity, limits, teams, difficulty } = settings;
  // Bits 0, 6..8, optional 9..12, and the four-field BOT group at bit 34.
  mask.writeBigUInt64LE(0x1c1n | (limits ? 0x1e00n : 0n) | (teams || modeId === 24 ? 1n << 34n : 0n));
  const fields = [mask, encodeName(name), Buffer.of(modeId, mapId, capacity)];
  if (limits) {
    checkRoomLimits(limits);
    const data = Buffer.of(limits.winLimit, 0, 0, limits.timeLimit, limits.roundTime);
    data.writeUInt16LE(limits.killLimit, 1);
    fields.push(data);
  }
  if (modeId === 24) fields.push(Buffer.of(difficulty, 1, 1, 0));
  else if (teams) fields.push(Buffer.of(difficulty, teams.friendly, teams.enemy, Number(teams.autoBalance)));
  return Buffer.concat(fields);
}

export function encodeSettings(settings: Settings) {
  return Buffer.concat([Buffer.of(0x41, 4), settingsBody(settings)]);
}

export function encodeMembership(room: Membership2012) {
  const head = Buffer.alloc(9);
  head[0] = 0x41;
  playerId(room.ownerId).copy(head, 2);
  head.writeUInt16LE(room.roomId, 6);
  // Byte 8 is an unconfirmed flag, currently zero in local fixtures.
  return Buffer.concat([head, settingsBody(room.settings), Buffer.of(room.members.length), ...room.members.map(member)]);
}

export function encodeOwner(roomId: number, characterId: number, count?: number) {
  const head = Buffer.of(0x97, 3, 0, 0, count === undefined ? 0 : 0x40, 2, 0, 0);
  head.writeUInt16LE(roomId, 2);
  if (count !== undefined && (!Number.isInteger(count) || count < 1 || count > 32)) {
    throw new RangeError("Invalid room size");
  }
  // The trailing boolean has no confirmed meaning yet.
  return Buffer.concat([head, count === undefined ? Buffer.alloc(0) : Buffer.of(count), playerId(characterId), Buffer.of(0)]);
}

export function memberChanges(before: Membership2012 | undefined, after: Membership2012): Buffer[] {
  if (!after.members.some(m => m.characterId === after.ownerId)) throw new Error("Missing owner");
  if (before?.roomId !== after.roomId) return [encodeMembership(after)];
  const updates: Buffer[] = [];
  if (after.settings && !settingsBody(before.settings).equals(settingsBody(after.settings))) {
    updates.push(encodeSettings(after.settings));
  }
  for (const previous of before.members) {
    if (!after.members.some(m => m.characterId === previous.characterId)) {
      updates.push(Buffer.concat([Buffer.of(0x41, 2), playerId(previous.characterId)]));
    }
  }
  for (const m of after.members) {
    const previous = before.members.find(p => p.characterId === m.characterId);
    if (!previous) {
      updates.push(Buffer.concat([Buffer.of(0x41, 1), member(m)]));
    } else if (previous.ready !== m.ready) {
      updates.push(Buffer.concat([Buffer.of(0x41, 3), playerId(m.characterId), Buffer.of(m.ready ? 2 : 0)]));
    }
  }
  if (before.ownerId !== after.ownerId) {
    updates.push(encodeOwner(after.roomId, after.ownerId,
      after.members.length === before.members.length ? undefined : after.members.length));
  }
  return updates;
}

// One observer per connection. Never deliver another room's member records.
export class MemberFeed2012 {
  private previous?: Membership2012;
  update(room: RoomView | undefined, players: readonly Identity[]) {
    return this.frames(room, players).map(packet => packet.toString("hex"));
  }
  frames(room: RoomView | undefined, players: readonly Identity[]) {
    if (!room) { this.previous = undefined; return []; }
    const current: Membership2012 = {
      roomId: room.roomId, ownerId: room.ownerId, settings: room,
      members: room.members.map(m => {
        const player = players.find(p => p.characterId === m.characterId);
        if (!player) throw new Error("Player outside room");
        return { ...m, username: player.username };
      }),
    };
    const result = memberChanges(this.previous, current);
    this.previous = current;
    return result;
  }
}
