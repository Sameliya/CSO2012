import { randomBytes } from "node:crypto";
import { closeSync, lstatSync, mkdirSync, openSync, realpathSync, renameSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { originalWindow, type OriginalWindow, type WindowMode } from "./original-window.ts";

const root = realpathSync(join(import.meta.dir, "../.."));
const host = join(root, ".local", "host");
const checker = join(host, "build", "host-check.exe");

type Selection = { server: number; channel: number };
type Join = (choice: Selection) => Promise<Buffer>;
type ChangeReady = (state: 0 | 2) => Promise<Buffer>;
export type JoinRoom = (roomId: number) => Promise<{ playerId: number; packet: Buffer; changeReady: ChangeReady }>;
const directoryReady = "GameUI: directory verified servers=1 channels=2";
const roomPainted = "GameUI: original room list painted";
const membersReceived = "GameUI: membership received members=2";

function selection(lines: string[]): Selection {
  for (const marker of [
    "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
    "GameUI: activated state=1 visible=1",
    "GameUI: original server list painted",
    "GameUI: channel state=2 visible=1",
    directoryReady,
  ]) {
    if (lines.filter(line => line === marker).length !== 1) throw new Error("Missing or duplicate marker " + marker);
  }
  const selections = lines.filter(line => /^GameUI: selected (server|channel)=/.test(line));
  const pick = /^GameUI: selected channel=([1-9][0-9]{0,2})\/([1-9][0-9]{0,2})$/.exec(selections[1] ?? "");
  if (!pick || selections.length !== 2 || selections[0] !== "GameUI: selected server=" + pick[1] ||
      Number(pick[1]) > 255 || Number(pick[2]) > 255 ||
      lines.filter(line => /^GameUI: VGUI input verified frames=[1-9]\d* sounds muted=\d+$/.test(line)).length !== 1)
    throw new Error("No verified VGUI server and channel choice");
  return { server: Number(pick[1]), channel: Number(pick[2]) };
}

// This two-byte size belongs to the private pipe. It is not a TCP frame
// header. Accept only the empty roster and the tested public room listing.
function lobbyReply(packets: Buffer) {
  const empty = packets.equals(Buffer.from("9900000097000000", "hex"));
  const roomId = !empty && packets.length >= 10 ? packets.readUInt16LE(8) : 0;
  if (!empty && (!roomId || !packets.subarray(0, 8).equals(Buffer.from("9900000097000100", "hex")) ||
      !packets.subarray(10).equals(Buffer.from("f1800000bedecaf7001873010800", "hex"))))
    throw new Error("Unexpected lobby roster or room list");
  const size = Buffer.alloc(2);
  size.writeUInt16LE(packets.length);
  return { frame: Buffer.concat([size, packets]), roomId };
}

// The test connection compares the entire 41 00 response with its two known
// members. Include the visitor's character id so the renderer can identify
// the local row without receiving any login traffic.
function membershipReply(roomId: number, { playerId, packet }: Awaited<ReturnType<JoinRoom>>) {
  // This fixture's room settings end at byte 33. Each record has 27 fixed
  // bytes followed by a 1..31 byte display name and a single terminator.
  const memberStart = 35;
  if (!Number.isInteger(playerId) || playerId < 1 || playerId > 0xffffffff ||
      packet.length < memberStart + 2 * 29 || packet.length > memberStart + 2 * 59 ||
      packet.readUInt16BE(0) !== 0x4100 || packet.readUInt16LE(6) !== roomId || packet[memberStart - 1] !== 2 ||
      !packet.subarray(8, 25).equals(Buffer.from("00c11f000004000000bedecaf700187308", "hex")) ||
      !packet.subarray(30, 34).equals(Buffer.of(0, 1, 1, 0)) ||
      !packet.readUInt32LE(2) || packet.readUInt32LE(2) === playerId)
    throw new Error("Unexpected native room membership");
  const header = Buffer.alloc(6);
  header.writeUInt16LE(4 + packet.length);
  header.writeUInt32LE(playerId, 2);
  const marker = `GameUI: room limits read win=${packet[25]} kill=${packet.readUInt16LE(26)} time=${packet[28]} round=${packet[29]}`;
  return { frame: Buffer.concat([header, packet]), marker };
}

// Only the validated native pixel rows are saved. Neither supervisor output
// nor other module diagnostics belong in a console or an artifact.
export function menuRows(report: string | string[]) {
  const lines = typeof report === "string" ? report.split(/\r?\n/) : report;
  const choice = selection(lines);
  for (const marker of [
    roomPainted, "GameUI: native base panel initialized and released",
    "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no",
  ]) {
    if (lines.filter(line => line === marker).length !== 1) throw new Error("Missing or duplicate marker " + marker);
  }
  const servers = imageRows(lines, "Menu");
  const channels = imageRows(lines, "Channel");
  const rooms = imageRows(lines, "Room");
  if (servers.every((line, y) => line === channels[y]) || servers.every((line, y) => line === rooms[y]) ||
      channels.every((line, y) => line === rooms[y])) throw new Error("Identical native menu pages");
  return { servers, channels, rooms, choice };
}

export function imageRows(lines: string[], prefix: "Menu" | "Channel" | "Room" | "Member", pixels?: Buffer) {
  const rows = lines.filter(line => line.startsWith(prefix + " row "))
    .map(line => "Menu" + line.slice(prefix.length));
  if (rows.length !== 768) throw new Error("Incomplete native " + prefix + " image");
  for (const [y, line] of rows.entries()) {
    const match = /^Menu row ([0-9]{1,3}) ([A-Za-z0-9+/]{5462}==)$/.exec(line);
    if (!match || match[1] !== String(y)) throw new Error("Invalid native " + prefix + " row " + y);
    const bytes = Buffer.from(match[2]!, "base64");
    if (bytes.length !== 4096 || bytes.toString("base64") !== match[2]) throw new Error("Bad BGRA data at row " + y);
    if (pixels) bytes.copy(pixels, y * 4096);
  }
  return rows;
}

export function saveRows(rows: string[], page: "server-list" | "channel-list" | "room-list" | "members" |
                  "shop" | "stock" | "shop-detail" | "shop-confirm" | "shop-result" | "stock-rentals" |
                  "stock-box-cancel" | "stock-box-confirm" | "stock-box-result" | "stock-box-after" |
                  "kit-shop" | "kit-shop-detail" | "kit-shop-confirm" | "kit-shop-result" |
                  "kit-stock-deagle" | "kit-stock-usp" | "kit-stock-expired" | "kit-stock-expiry-reply") {
  const folder = join(host, "client-ui");
  for (const path of [join(root, ".local"), host, folder]) {
    if (path === folder && !lstatSync(path, { throwIfNoEntry: false })) mkdirSync(path);
    if (!lstatSync(path).isDirectory() || realpathSync(path) !== path) throw new Error("Invalid GameUI output folder");
  }
  const path = join(folder, page + ".rows");
  const existing = lstatSync(path, { throwIfNoEntry: false });
  if (existing && !existing.isFile()) throw new Error("Invalid server list output file");
  const temp = join(folder, randomBytes(16).toString("hex") + ".tmp");
  const file = openSync(temp, "wx");
  try {
    try { writeFileSync(file, rows.join("\n") + "\n", "ascii"); }
    finally { closeSync(file); }
    renameSync(temp, path);
  } catch (error) {
    unlinkSync(temp);
    throw error;
  }
}

// The same process receives the lists after selecting a channel, then waits
// for its membership if it selects the advertised public room.
async function exchange(child: Bun.Subprocess<"pipe", "pipe", "pipe">, joinChannel: Join, joinRoom?: JoinRoom,
                        window?: OriginalWindow) {
  const started = performance.now();
  const capture: string[] = [];
  const prefixes = ["Menu", "Channel", "Room", "Member", "Member", "Member"] as const;
  let page = 0;
  let previous: Buffer | undefined;
  const lines: string[] = [];
  let pending = "", replied = false, bytes = 0, roomId = 0;
  let painted = false, joined = false, acknowledged = false;
  let limitsMarker: string | undefined, limitsRead = false;
  let update: ChangeReady | undefined;
  let guestId = 0, readyStep = 0;
  const finalPage = window?.finalPage ?? 6;
  const steps = finalPage === 5 ? [2] as const : [2, 0] as const;
  let outstanding: 2 | 0 | undefined;
  async function send(frame: Buffer, last: boolean) {
    if (child.exitCode !== null || (await child.stdin.write(frame)) !== frame.length)
      throw new Error("Native response pipe closed early");
    await child.stdin.flush();
    if (last) await child.stdin.end();
  }
  for await (const chunk of child.stdout) {
    bytes += chunk.byteLength;
    if (bytes > (window ? 62 : 20) * 1024 * 1024) throw new Error("Oversized GameUI report");
    const batch = (pending + Buffer.from(chunk).toString("latin1")).split("\n");
    pending = batch.pop()!;
    if (pending.length > 8192) throw new Error("Oversized GameUI line");
    for (const raw of batch) {
      const line = raw.endsWith("\r") ? raw.slice(0, -1) : raw;
      if (line.length > 8192 || lines.length >= 8192) throw new Error("Malformed GameUI report");
      if (!replied && (line === roomPainted || line.startsWith("Room row ") || line.startsWith("GameUI: selected room=")))
        throw new Error("Room list appeared before channel selection");
      if (!limitsRead && line.startsWith("Member row ")) throw new Error("Premature roster");
      if (window && /^(Menu|Channel|Room|Member) row /.test(line)) {
        if (capture.length === 768) throw new Error("Extra native image row");
        capture.push(line);
        continue;
      }
      if (line.startsWith("GameUI: manual page=")) {
        const next = Number(/^GameUI: manual page=([1-6])$/.exec(line)?.[1]);
        const prefix = prefixes[next - 1];
        if (!window || !prefix || page === finalPage || next > finalPage || capture.length !== 768 ||
            (next !== page && next !== page + 1) || (next >= 3) !== replied || (next >= 4) !== limitsRead ||
            outstanding !== undefined || readyStep !== Math.max(0, next - 4))
          throw new Error("Out-of-order original window page");
        const pixels = Buffer.allocUnsafe(1024 * 768 * 4);
        imageRows(capture, prefix, pixels);
        if (page !== next && previous?.equals(pixels)) throw new Error("Unchanged native page");
        if (page !== next && next <= 4) lines.push(...capture);
        page = next;
        previous = pixels;
        capture.length = 0;
        console.log(`GameUI window page ${page} received after ${Math.round(performance.now() - started)} ms`);
        const response = await window.present(page, pixels);
        if (response) await send(response, false);
        continue;
      }
      lines.push(line);
      if (line === directoryReady) {
        if (replied || (window && page !== 2) || child.exitCode !== null)
          throw new Error("Unexpected native channel selection");
        const reply = lobbyReply(await joinChannel(selection(lines)));
        roomId = reply.roomId;
        if (!!roomId !== !!joinRoom) throw new Error("Unexpected number of public rooms");
        await send(reply.frame, !roomId);
        replied = true;
      } else if (line === roomPainted) {
        if (painted || (window && page !== 2)) throw new Error("Unexpected room list");
        painted = true;
      } else if (line.startsWith("GameUI: selected room=")) {
        if (!painted || !joinRoom || joined || (window && page !== 3) || child.exitCode !== null ||
            line !== "GameUI: selected room=" + roomId)
          throw new Error("Unexpected native room selection");
        const reply = await joinRoom(roomId);
        update = reply.changeReady;
        guestId = reply.playerId;
        const membership = membershipReply(roomId, reply);
        limitsMarker = membership.marker;
        await send(membership.frame, false);
        joined = true;
      } else if (line.startsWith("GameUI: membership received")) {
        if (!joined || acknowledged || line !== membersReceived)
          throw new Error("Unexpected native membership confirmation");
        acknowledged = true;
      } else if (line.startsWith("GameUI: room limits read")) {
        if (!acknowledged || limitsRead || line !== limitsMarker) throw new Error("Unexpected room limits");
        limitsRead = true;
      } else if (line.startsWith("GameUI: request ready=")) {
        const state = steps[readyStep];
        if (!limitsRead || !update || state === undefined || outstanding !== undefined ||
            (window && page !== readyStep + 4) ||
            line !== "GameUI: request ready=" + state) throw new Error("Unexpected native ready request");
        const packet = await update(state);
        if (packet.length !== 7 || packet.readUInt16BE(0) !== 0x4103 ||
            packet.readUInt32LE(2) !== guestId || packet[6] !== state) throw new Error("Wrong ready response");
        outstanding = state;
        await send(Buffer.concat([Buffer.of(7, 0), packet]), readyStep + 1 === steps.length);
      } else if (line.startsWith("GameUI: confirmed ready=")) {
        if (outstanding === undefined || line !== "GameUI: confirmed ready=" + outstanding)
          throw new Error("Unexpected readiness confirmation");
        outstanding = undefined;
        readyStep++;
      } else if (line === "GameUI: native base panel initialized and released" &&
                 ((window && page !== finalPage) || (roomId && (!acknowledged || readyStep !== steps.length)))) {
        throw new Error("Native menu shut down before completing room actions");
      }
    }
  }
  if (window && (page !== finalPage || capture.length)) throw new Error("Incomplete original window exchange");
  if (!replied || !painted || !!roomId !== acknowledged || limitsRead !== acknowledged || pending.length ||
      readyStep !== (roomId ? steps.length : 0) || outstanding !== undefined)
    throw new Error("Incomplete native directory exchange");
  return { lines, roomId };
}

// Only the validated directory and public lobby/room data reach the AppContainer.
export async function checkNativeDirectory(directory: Buffer, joinChannel: Join, joinRoom?: JoinRoom, display?: WindowMode) {
  if (directory[0] !== 5 || directory[1] !== 1) throw new Error("Expected one server in the lobby directory");
  if (display && !joinRoom) throw new Error("Original window requires a guest and a room");
  const env = Object.fromEntries(Object.entries(process.env).filter(([name]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(name)));
  const solo = display === "solo" || display === "check-solo";
  const mode = solo ? "game-solo-" : display ? "game-manual-" : "game-lobby-";
  const child = Bun.spawn([checker, mode + directory.toString("hex")], {
    cwd: root, windowsHide: true, stdin: "pipe", stdout: "pipe", stderr: "pipe", env,
  });
  let window: OriginalWindow | undefined;
  let complete = false;
  const timer = setTimeout(() => {
    window?.stop();
    if (child.exitCode === null) child.kill();
  }, 45_000);
  try {
    if (display) window = originalWindow(root, display, env);
    const [code, { lines, roomId }, errors] = await Promise.all([child.exited, exchange(child, joinChannel, joinRoom, window),
      new Response(child.stderr).text()]);
    if (code !== 0 || errors.trim()) throw new Error("Native directory supervisor failed, exit " + code);
    const pages = menuRows(lines);
    if (!display) {
      saveRows(pages.servers, "server-list");
      saveRows(pages.channels, "channel-list");
      saveRows(pages.rooms, "room-list");
    }
    if (roomId) {
      const members = imageRows(lines, "Member");
      if (members.every((row, i) => row === pages.rooms[i]) ||
          lines.filter(line => line === "GameUI: room controls activated").length !== 1)
        throw new Error("Original GameUI did not show the membership page");
      if (!display) saveRows(members, "members");
      console.log(`Native GameUI read all four room limits, painted two TCP players and confirmed ${solo ? "ready" : "ready and cancel"} through the local lobby.`);
    }
    console.log("Native GameUI rendered the server, channel and room lists at 1024x768 in one process.");
    if (window) {
      await window.finish();
      console.log(solo ? "Original GameUI and WinForms completed five frames and four VGUI actions."
        : "Original GameUI and WinForms completed six frames and five VGUI actions.");
    }
    complete = true;
    return roomId || undefined;
  } finally {
    if (!complete) window?.stop();
    // Closing the input lets the supervisor tear down the AppContainer
    // and undo its temporary grants even if a user closes the window.
    if (child.exitCode === null) {
      try { await child.stdin.end(); } catch {}
    }
    await child.exited;
    clearTimeout(timer);
  }
}
