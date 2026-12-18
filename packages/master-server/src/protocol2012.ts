import iconv from "iconv-lite";
import type { Identity, Lobby, LobbySession } from "./lobby.ts";
import { playerId } from "./player-id2012.ts";

export { playerId } from "./player-id2012.ts";

export type Directory = ReturnType<Lobby["directory"]>;
export type Request2012 =
  | { type: "version"; family: number; build: number; fieldA: number; fieldB: number }
  | { type: "refresh" }
  | { type: "select"; serverId: number; channelId: number };

// Only ordinary business messages observed in the supplied 2012 build.
// No credentials, connection keys or fallback to the separate JSON protocol.
export function parse2012(payload: Uint8Array): Request2012 {
  const data = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  if (payload[0] === 0 && payload.length === 12) {
    return {
      type: "version", family: data.getUint8(1), build: data.getUint16(2, true),
      fieldA: data.getUint32(4, true), fieldB: data.getUint32(8, true),
    };
  }
  if (payload[0] === 0x0a && payload.length === 1) return { type: "refresh" };
  if (payload[0] === 0x07 && payload.length === 3) {
    return { type: "select", serverId: payload[1]!, channelId: payload[2]! };
  }
  throw new Error("Unsupported 2012 request");
}

export function encodeName(name: string, maxBytes = 31) {
  const bytes = iconv.encode(name, "cp936");
  if (!bytes.length || bytes.length > maxBytes || /[\x00-\x1f\x7f]/.test(name)
    || iconv.decode(bytes, "cp936") !== name) throw new Error("Invalid CP936 name");
  return Buffer.concat([bytes, Buffer.of(0)]);
}

function byte(value: number) {
  if (!Number.isInteger(value) || value < 1 || value > 255) throw new RangeError("Invalid directory id or count");
  return value;
}

// Category 0 is the unrestricted CHN label. Channel status is the number of
// connected players. Only the display thresholds have been confirmed client-side.
export function encodeDirectory(server: Directory) {
  const parts = [Buffer.of(0x05, 1, byte(server.id), 1, 0), encodeName(server.name),
    Buffer.of(byte(server.channels.length))];
  for (const channel of server.channels) {
    const status = Buffer.alloc(2);
    status.writeUInt16LE(channel.online);
    parts.push(Buffer.of(byte(channel.id)), encodeName(channel.name), status);
  }
  return Buffer.concat(parts);
}

function playerEntry(player: Identity) {
  // Empty narrow string, then mask 2 (only the display name follows).
  return Buffer.concat([playerId(player.characterId), Buffer.of(0, 2, 0, 0, 0), encodeName(player.username)]);
}

export function encodePlayers(players: readonly Identity[]) {
  const header = Buffer.of(0x99, 0, 0, 0);
  header.writeUInt16LE(players.length, 2);
  return Buffer.concat([header, ...players.map(playerEntry)]);
}

export function encodeArrival(player: Identity) {
  return Buffer.concat([Buffer.of(0x99, 1), playerEntry(player)]);
}

export function encodeDeparture(id: number) {
  return Buffer.concat([Buffer.of(0x99, 2), playerId(id)]);
}

// Internal business adapter. Only a session issued by Lobby.login may enter a
// channel. The exact packet sequence between selection and roster is unresolved.
export function selectChannel2012(session: LobbySession, payload: Uint8Array) {
  const message = parse2012(payload);
  if (message.type !== "select" || message.serverId !== 1) throw new Error("Unknown server selection");
  session.enter(message.channelId);
}

// The first two fields are constants in this build. A and B have no verified
// semantics, so they are neither persisted nor used as a player identity.
export class Connection2012 {
  private versionSeen = false;
  get versionAccepted() { return this.versionSeen; }
  constructor(private readonly lobby: Pick<Lobby, "directory">) {}

  receive(payload: Uint8Array): Uint8Array {
    const message = parse2012(payload);
    if (message.type === "version") {
      if (this.versionSeen || message.family !== 0x43 || message.build !== 0x001a) {
        throw new Error("Unexpected 2012 version");
      }
      this.versionSeen = true;
      return Uint8Array.of(0, 0);
    }
    if (!this.versionSeen) throw new Error("Version required");
    if (message.type === "refresh") return encodeDirectory(this.lobby.directory());
    // A version match is not a login. Never pick a player from another socket.
    throw new Error("Channel selection requires a signed-in player");
  }
}
