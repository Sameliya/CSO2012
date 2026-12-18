import { join } from "node:path";

export function readOwnerGesture(input: Buffer) {
  if (input.length === 6 && input[0] === 4 && input[1] === 3 && input.subarray(3).every(x => !x) &&
      [47, 98, 111, 116, 32, 8, 13, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57].includes(input[2]!))
    return Buffer.concat([Buffer.of(6, 0), input]);
  if (input.equals(Buffer.of(4, 2, 0, 0, 0, 0))) return Buffer.concat([Buffer.of(6, 0), input]);
  return readGesture(4, input, 5)!;
}

const modes = {
  manual: { argument: "--original-lobby", hidden: false, finalPage: 6 },
  check: { argument: "--check-original-lobby", hidden: true, finalPage: 6 },
  solo: { argument: "--solo-lobby", hidden: false, finalPage: 5 },
  "check-solo": { argument: "--check-solo-lobby", hidden: true, finalPage: 5 },
} as const;
export type WindowMode = keyof typeof modes;

export function readGesture(page: number, input: Buffer, finalPage: 5 | 6 = 6) {
  if ((finalPage !== 5 && finalPage !== 6) || !Number.isInteger(page) || page < 1 || page > finalPage ||
      input.length !== (page === finalPage ? 1 : 6) || input[0] !== page ||
      (page < finalPage && (input[1] !== Number(page < 4) ||
        input.readUInt16LE(2) >= 1024 || input.readUInt16LE(4) >= 768)))
    throw new Error("Unexpected original window input");
  return page < finalPage ? Buffer.concat([Buffer.of(6, 0), input]) : undefined;
}

// The WinForms process has two private streams: one for raw GameUI pixels,
// one for a bounded click response. It receives no lobby connection details.
const roomOptions = {
  first: "--check-room-first", live: "--room-return", start: "--check-room-start", close: "--check-room-close",
  shop: "--check-room-shop", stock: "--check-room-stock",
};
export type RoomWindowMode = keyof typeof roomOptions;

export function pixelWindow(root: string, argument: string, hidden: boolean, env: Record<string, string | undefined>) {
  const gui = Bun.spawn([join(root, ".local/launcher/Reunion.exe"), argument], {
    cwd: root, windowsHide: hidden, stdin: "pipe", stdout: "pipe", stderr: "ignore", env,
  });
  const reader = gui.stdout.getReader();
  async function send(header: Buffer, frame: Buffer, size: number) {
    if (frame.length !== 1024 * 768 * 4 || gui.exitCode !== null)
      throw new Error("Unexpected original window frame");
    const bytes = Buffer.concat([header, frame]);
    if (await gui.stdin.write(bytes) !== bytes.length) throw new Error("Window input closed");
    await gui.stdin.flush();
    const response = Buffer.alloc(size);
    let used = 0;
    while (used < response.length) {
      const { done, value } = await reader.read();
      if (done || !value?.length || used + value.length > response.length)
        throw new Error("Original lobby window closed or sent invalid input");
      response.set(value, used);
      used += value.length;
    }
    return response;
  }
  async function finish(wait: boolean) {
    await gui.stdin.end();
    if (wait && (await gui.exited !== 0 || !(await reader.read()).done))
      throw new Error("Original window check failed");
  }
  function stop() {
    if (gui.exitCode === null) gui.kill();
  }
  return { send, finish, stop };
}

export type OwnerBalance = {
  character: number; points: number; experience: bigint; boxes: number; chips: number;
  last: "login" | "left" | "paid"; ct: number; t: number;
};

// Kept on the trusted viewer's input pipe. The old modules receive no balances.
export function ownerBalancePacket(data: OwnerBalance) {
  const { character, points, experience, boxes, chips, last, ct, t } = data;
  if (![character, points, boxes, chips, ct, t].every(n => Number.isInteger(n) && n >= 0 && n <= 0x7fffffff) ||
      !character || typeof experience !== "bigint" || experience < 0n || experience > 0x7fffffffffffffffn ||
      (last !== "login" && last !== "left" && last !== "paid") || ct + t !== (last === "paid" ? 13 : 0))
    throw new Error("Invalid confirmed account summary");
  const packet = Buffer.alloc(29);
  packet[0] = 0x54;
  packet.writeUInt32LE(character,1);
  packet.writeUInt32LE(points,5);
  packet.writeBigUInt64LE(experience,9);
  packet.writeUInt32LE(boxes,17);
  packet.writeUInt32LE(chips,21);
  packet.set([last === "paid" ? 2 : last === "left" ? 1 : 0,ct,t],25);
  return packet;
}

export function ownerWindow(root: string, mode: RoomWindowMode, env: Record<string, string | undefined>, balance?: OwnerBalance) {
  if (!Object.hasOwn(roomOptions, mode)) throw new Error("Unexpected owner window mode");
  if ((mode === "shop" || mode === "stock") && !balance) throw new Error("Missing registered owner");
  let prefix = balance && ownerBalancePacket(balance);
  const gui = pixelWindow(root, roomOptions[mode], mode !== "live", env);
  return {
    async present(pixels: Buffer, bots: number, editing: boolean, retry: boolean) {
      const header = Buffer.of(4, bots, +editing, +retry);
      const start = prefix ? Buffer.concat([prefix, header]) : header;
      prefix = undefined;
      return readOwnerGesture(await gui.send(start, pixels, 6));
    },
    finish: () => gui.finish(true),
    stop: gui.stop,
  };
}

export function originalWindow(root: string, mode: WindowMode, env: Record<string, string | undefined>) {
  if (!Object.hasOwn(modes, mode)) throw new Error("Unexpected original window mode");
  const { argument, hidden, finalPage } = modes[mode];
  const gui = pixelWindow(root, argument, hidden, env);
  let previous = 0, retries = 0;
  async function present(page: number, frame: Buffer) {
    if (page < 1 || previous === finalPage || (page !== previous + 1 && page !== previous) ||
        (page === previous && ++retries > 8)) throw new Error("Unexpected original window frame");
    const response = await gui.send(Buffer.of(page), frame, page === finalPage ? 1 : 6);
    const gesture = readGesture(page, response, finalPage);
    previous = page;
    return gesture;
  }
  async function finish() {
    if (previous !== finalPage) throw new Error("Original window confirmation missing");
    // Only the ordinary manual lobby leaves its final frame open.
    await gui.finish(hidden || finalPage === 5);
  }
  return { present, finish, stop: gui.stop, finalPage };
}

export type OriginalWindow = ReturnType<typeof originalWindow>;
