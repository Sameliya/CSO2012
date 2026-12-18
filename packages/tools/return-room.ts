import { join } from "node:path";
import { encodeMembership } from "../master-server/src/members2012.ts";
import { imageRows } from "./native-directory.ts";
import { ownerWindow, type OwnerBalance, type RoomWindowMode } from "./original-window.ts";

const root = join(import.meta.dir, "../..");
const checker = join(root, ".local/host/build/host-check.exe");
type Action = "start" | "leave" | "shop" | "stock";
type SetBots = (count: number) => Promise<void>;

export class RoomCommands {
  private text = "";
  private pending?: number;
  private confirmed?: number;
  private gesture?: "click" | "close" | "key" | "shop" | "stock";
  private editing = false;
  constructor(public bots: number, private readonly registered = false) {
    if (!Number.isInteger(bots) || bots < (registered ? 0 : 1) || bots > 11) throw new Error("Invalid initial BOT count");
  }
  key(frame: Buffer, editing: boolean) {
    if (this.gesture === "close" || this.pending !== undefined || this.confirmed !== undefined)
      throw new Error("Owner input out of order");
    this.editing = editing;
    if (frame[3] === 2) this.gesture = "close";
    else if (frame[3] === 0) {
      const x = frame.readUInt16LE(4), y = frame.readUInt16LE(6);
      this.gesture = x >= 528 && x < 652 && y < 64 ? (x < 590 ? "shop" : "stock") : "click";
    }
    else {
      if (!editing || frame[3] !== 3) throw new Error("No active room chat");
      this.gesture = "key";
      const c = frame[4]!;
      if (c === 8) this.text = this.text.slice(0, -1);
      else if (c === 13) {
        if (/^\/bot ([0-9]|1[01])$/.test(this.text)) this.pending = Number(this.text.slice(5));
      } else {
        if (this.text.length >= 7) throw new Error("Owner command too long");
        this.text += String.fromCharCode(c);
      }
    }
  }
  async change(count: number, setBots: SetBots) {
    if (!this.editing || this.pending !== count || this.gesture !== "key")
      throw new Error("Unexpected native BOT command");
    await setBots(count);
    this.pending = undefined;
    this.confirmed = count;
  }
  confirm(count: number) {
    if (this.confirmed !== count) throw new Error("Unmatched server BOT reply");
    this.bots = count;
    this.confirmed = undefined;
    this.text = "";
  }
  ready() { return this.pending === undefined && this.confirmed === undefined && this.gesture !== "close"; }
  action(line: string): Action {
    if (line === "GameUI: owner leave" && this.gesture === "close") return "leave";
    if (this.registered && this.ready() && !this.text && (this.gesture === "shop" || this.gesture === "stock") &&
        line === "GameUI: owner " + this.gesture) return this.gesture;
    if (line === "GameUI: owner start" && this.gesture === "click" && this.ready() && !this.text && this.bots > 0)
      return "start";
    throw new Error("Unmatched owner callback");
  }
}

// Only a current, single, unready owner may reopen this panel. Do not
// rejoin the room, replay the departed player or command the game directly.
export function ownerFrame(packet: Buffer, character: number, column: 1 | 2 = 2) {
  if (packet.length < 64 || packet.length > 94 || !Number.isInteger(character) ||
      character < 1 || character > 0x7fffffff || (column !== 1 && column !== 2) || !packet.readUInt16LE(6))
    throw new Error("Bad room-owner snapshot");
  const name = new TextDecoder("gbk", { fatal: true }).decode(packet.subarray(62, -1));
  const expected = encodeMembership({
    roomId: packet.readUInt16LE(6), ownerId: character,
    settings: { name: "巨树", modeId: 24, mapId: 115, capacity: 12, difficulty: 7,
      limits: { winLimit: 13, killLimit: 0, timeLimit: 30, roundTime: 2 } },
    members: [{ characterId: character, username: name, column, ready: false }],
  });
  if (!packet.equals(expected)) throw new Error("Unexpected room-owner snapshot");
  const frame = Buffer.alloc(6);
  frame.writeUInt16LE(4 + packet.length);
  frame.writeUInt32LE(character, 2);
  return Buffer.concat([frame, packet]);
}

async function exchange(child: Bun.Subprocess<"pipe", "pipe", "pipe">,
                        gui: ReturnType<typeof ownerWindow>, member: Buffer, column: 1 | 2,
                        commands: RoomCommands, setBots: SetBots): Promise<Action> {
  const roomId = member.readUInt16LE(12), character = member.readUInt32LE(2);
  const stages = [
    "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
    "GameUI: activated state=1 visible=1", "GameUI: original server list painted",
    "GameUI: requesting owner room", "GameUI: membership received members=1",
    "GameUI: room limits read win=13 kill=0 time=30 round=2", "GameUI: room controls activated",
    "GameUI: owner room=" + roomId + " character=" + character + " column=" + column,
  ];
  const closing = ["GameUI: native base panel initialized and released", "Host: clean exit",
    "Sandbox: exit=0x00000000, timeout=no"];
  async function send(bytes: Buffer) {
    if (child.exitCode !== null || (await child.stdin.write(bytes)) !== bytes.length)
      throw new Error("Original owner pipe closed");
    await child.stdin.flush();
  }
  let step = 0, pages = 0, size = 0, pending = "";
  let action: Action | undefined, page: { editing: boolean; retry: boolean } | undefined;
  const rows: string[] = [];
  const pixels = Buffer.alloc(1024 * 768 * 4);
  for await (const chunk of child.stdout) {
    size += chunk.length;
    if (size > 204 * 1024 * 1024) throw new Error("Oversized owner report");
    const lines = (pending + Buffer.from(chunk).toString("latin1")).split("\n");
    pending = lines.pop()!;
    if (pending.length > 8192) throw new Error("Oversized owner fragment");
    for (const raw of lines) {
      const line = raw.endsWith("\r") ? raw.slice(0, -1) : raw;
      if (line.length > 8192 || step === stages.length + closing.length)
        throw new Error("Invalid owner report");
      if (stages.includes(line)) {
        if (line !== stages[step++]) throw new Error("Out-of-order room snapshot");
        if (line === "GameUI: requesting owner room") await send(member);
      } else if (line.startsWith("GameUI: owner state ")) {
        const state = /^GameUI: owner state editing=([01]) retry=([01])$/.exec(line);
        if (!state || action || page || step !== stages.length || !commands.ready())
          throw new Error("Unexpected owner frame state");
        page = { editing: state[1] === "1", retry: state[2] === "1" };
      } else if (line.startsWith("GameUI: owner bots=")) {
        const count = /^GameUI: owner bots=([0-9]|1[01])$/.exec(line);
        if (!count || page || action) throw new Error("Unexpected original BOT request");
        const n = Number(count[1]);
        await commands.change(n, setBots);
        await send(Buffer.of(2, 0, 4, n));
      } else if (line.startsWith("GameUI: owner confirmed=")) {
        const count = /^GameUI: owner confirmed=([0-9]|1[01])$/.exec(line);
        if (!count || page || action) throw new Error("Unexpected BOT notice");
        commands.confirm(Number(count[1]));
        console.log("Original room chat and master confirmed", commands.bots, "BOTs.");
      } else if (line.startsWith("Member row ")) {
        if (step !== stages.length || action || !page || rows.length >= 768)
          throw new Error("Unexpected owner image");
        rows.push(line);
      } else if (line.startsWith("GameUI: manual page=")) {
        if (line !== "GameUI: manual page=4" || rows.length !== 768 || !page || ++pages > 49)
          throw new Error("Unexpected owner page");
        imageRows(rows, "Member", pixels);
        rows.length = 0;
        const gesture = await gui.present(pixels, commands.bots, page.editing, page.retry);
        commands.key(gesture, page.editing);
        page = undefined;
        await send(gesture);
      } else if (line === "GameUI: owner start" || line === "GameUI: owner leave" ||
                 line === "GameUI: owner shop" || line === "GameUI: owner stock") {
        if (page || action || rows.length) throw new Error("Unexpected owner response");
        action = commands.action(line);
        await child.stdin.end();
      } else if (closing.includes(line)) {
        if (!action || line !== closing[step++ - stages.length]) throw new Error("Incomplete owner shutdown");
      } else if (/^(Host error:|UI: unsupported|GameUI: (owner |request |selected |confirmed |membership |room limits)|(?:Menu|Channel|Room) row )/.test(line)) {
        throw new Error("Unexpected owner event " + line.slice(0, 90));
      }
    }
  }
  if (!action || pending || rows.length || step !== stages.length + closing.length)
    throw new Error("Incomplete original owner lifecycle");
  return action;
}

export async function returnToOwnerRoom(directory: Buffer, membership: Buffer, character: number,
                                        mode: RoomWindowMode, bots: number, setBots: SetBots,
                                        column: 1 | 2 = 2, balance?: OwnerBalance): Promise<Action> {
  if (balance && balance.character !== character) throw new Error("Owner summary mismatch");
  if ((mode === "shop" || mode === "stock") && !balance) throw new Error("Missing registered owner");
  const commands = new RoomCommands(bots, !!balance);
  const member = ownerFrame(membership, character, column);
  if (directory.length < 6 || directory.length > 128 || directory[0] !== 5 || directory[1] !== 1)
    throw new Error("Missing private lobby directory");
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));
  const flags = balance ? (bots === 0 ? "account-zero-" : "account-") : "";
  const child = Bun.spawn([checker, "game-return-" + flags + directory.toString("hex")], {
    cwd: root, windowsHide: true, stdin: "pipe", stdout: "pipe", stderr: "pipe", env,
  });
  let gui: ReturnType<typeof ownerWindow> | undefined;
  let confirmed = false;
  const timer = setTimeout(() => gui?.stop(), 40_000);
  try {
    gui = ownerWindow(root, mode, env, balance);
    // An unanswered page is not authorization to start another match.
    // Close its waiting WinForms reader when the supervisor deadline passes.
    const exit = child.exited.then(code => {
      if (code !== 0) gui?.stop();
      return code;
    });
    const [code, action, errors] = await Promise.all([exit, exchange(child, gui, member, column, commands, setBots),
      new Response(child.stderr).text()]);
    if (code || errors.trim()) throw new Error("Owner room supervisor failed");
    if ((mode === "shop" || mode === "stock") && action !== mode) throw new Error("Unexpected owner tab");
    await gui.finish();
    confirmed = true;
    console.log("Original GameRoomDlg confirmed", action, "for room", membership.readUInt16LE(6), "owner", character);
    return action;
  } catch (error) {
    if (mode === "live" && child.exitCode === 124) {
      console.log("Original room timed out. Leaving without a start request.");
      return "leave";
    }
    throw error;
  } finally {
    clearTimeout(timer);
    if (!confirmed) gui?.stop();
    if (child.exitCode === null) {
      try { await child.stdin.end(); } catch {}
      await child.exited;
    }
  }
}
