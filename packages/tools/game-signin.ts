import { join } from "node:path";
import { imageRows } from "./native-directory.ts";
import { isRegistration, type Registration } from "../master-server/src/accounts.ts";

const root = join(import.meta.dir, "../..");
function gameEnvironment() {
  return Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));
}

// Keep the native renderer and local authentication in disjoint processes.
// The zero-capability renderer exits before the user can enter anything.
export function loginPixels(output: string) {
  const lines = output.split(/\r?\n/);
  let last = -1;
  for (const marker of [
    "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
    "GameUI: activated state=1 visible=1",
    ...[0, 1, 2, 3].map(n => "GameUI: login frame=" + n + " visible=" + Number(n === 3)),
    "GameUI: original LoginPopup centered, both fields empty, labels verified",
    "GameUI: native base panel initialized and released", "Host: clean exit",
    "Sandbox: exit=0x00000000, timeout=no",
  ]) {
    const i = lines.indexOf(marker);
    if (i <= last || i !== lines.lastIndexOf(marker)) throw new Error("Original login startup failed");
    last = i;
  }
  const controls = [
    ["ID",450,340,211,23], ["Password",450,370,211,23], ["LoginBtn",447,431,108,32],
    ["CloseBtn",558,431,108,32], ["JoinBtn",450,403,100,23], ["IDPWSearchBtn",561,403,100,23],
    ["CheckBtn",561,314,100,19],
  ] as const;
  const layout = Buffer.alloc(8 * controls.length);
  for (const [index,[name,x,y,w,h]] of controls.entries()) {
    const rows = lines.filter(line => line.startsWith("UI panel depth=1 name=" + name + " "));
    if (rows.length !== 1 || !rows[0]!.includes(" size=" + w + "x" + h + " abs=" + x + "," + y +
        " clip=" + [x,y,x+w,y+h].join(",") + " visible=1 ancestors=1 popup=0 "))
      throw new Error("Original login layout did not match this build");
    [x,y,w,h].forEach((v,i) => layout.writeUInt16LE(v, index * 8 + i * 2));
  }
  const pixels = Buffer.alloc(1024 * 768 * 4);
  imageRows(lines, "Menu", pixels);
  if (lines.some(l => /^(Host error:|UI: unsupported|UI: unexpected|Room row |Channel row |Member row )/.test(l)))
    throw new Error("Unexpected login event");
  return Buffer.concat([Buffer.from("LOCAL12\0"), layout, pixels]);
}

export async function renderLogin() {
  const child = Bun.spawn([join(root, ".local/host/build/host-check.exe"), "game-login"], {
    cwd: root, windowsHide: true, stdin: "ignore", stdout: "pipe", stderr: "pipe", env: gameEnvironment(),
  });
  const [code, log, err] = await Promise.all([child.exited, new Response(child.stdout).text(),
    new Response(child.stderr).text()]);
  if (code !== 0 || err.trim() || log.length > 6 * 1024 * 1024) throw new Error("Login renderer failed");
  return loginPixels(log);
}

// This is a private, bounded message to this installation's master. No
// submitted value goes into a command line, log, viewer or native module.
export type LoginStatus = 0 | 1 | 2 | 3 | 4;
export type LoginChoice = "cancel" | "guest" | "accepted";
export function localInput(packet: Uint8Array): Registration {
  const name = packet[1]!, password = packet[2]!;
  if (packet.length !== 51 || packet[0] !== 1 || name < 4 || name > 16 || password < 8 || password > 32 ||
      packet.subarray(3+name,19).some(n => n !== 0) || packet.subarray(19+password).some(n => n !== 0))
    throw new Error("Invalid local account frame");
  const bytes = Buffer.from(packet.buffer, packet.byteOffset, packet.byteLength);
  const result = { username: bytes.toString("latin1",3,3+name), password: bytes.toString("latin1",19,19+password) };
  if (!isRegistration(result)) throw new Error("Invalid local account fields");
  return result;
}

function fixture(input: Registration) {
  if (!isRegistration(input) || !/^game_[a-f0-9]{8}$/i.test(input.username)) throw new Error("Invalid test identity");
  const frame = Buffer.alloc(51);
  frame.set([1,input.username.length,input.password.length]);
  frame.write(input.username,3,"ascii");
  frame.write(input.password,19,"ascii");
  return frame;
}

export type SignInCheck = { test: "login" | "taken"; input: Registration } | { test: "cancel" | "guest" };

export async function gameSignIn(verify: (input: Registration) => Promise<LoginStatus>,
                                 check?: SignInCheck): Promise<LoginChoice> {
  const frame = await renderLogin();
  const game = Bun.spawn([join(root, ".local/launcher/ReunionGame.exe"), check ? "--check-" + check.test : "--local"], {
    cwd: root, windowsHide: !!check, stdin: "pipe", stdout: "pipe", stderr: "ignore", env: gameEnvironment(),
  });
  const reader = game.stdout.getReader();
  const timeout = setTimeout(() => { if (game.exitCode === null) game.kill(); }, check ? 20_000 : 300_000);
  let finished = false;
  const send = async (bytes: Buffer) => {
    if (await game.stdin.write(bytes) !== bytes.length) throw new Error("Local window closed");
    await game.stdin.flush();
  };
  try {
    await send(frame);
    if (check && "input" in check) {
      const value = fixture(check.input);
      try { await send(value); } finally { value.fill(0); }
    }
    let choice: LoginChoice | undefined;
    let attempts = 0;
    while (!choice) {
      const packet = Buffer.alloc(51);
      try {
        let used = 0;
        while (used < packet.length) {
          const {value,done} = await reader.read();
          if (done || !value || !value.length) throw new Error("Local game sign-in interrupted");
          try {
            if (used + value.length > packet.length) throw new Error("Invalid local sign-in length");
            packet.set(value,used);
            used += value.length;
          } finally { value.fill(0); }
        }
        if (packet[0] === 0 || packet[0] === 2) {
          if (packet.subarray(1).some(n => n)) throw new Error("Unexpected cancellation data");
          choice = packet[0] === 0 ? "cancel" : "guest";
          break;
        }
        if (++attempts > 12) throw new Error("Too many sign-in attempts");
        const input = localInput(packet);
        packet.fill(0);
        let status: LoginStatus;
        try { status = await verify(input); }
        finally { input.password = ""; }
        await send(Buffer.of(status));
        if (status === 0) choice = "accepted";
      } finally { packet.fill(0); }
    }
    await game.stdin.end();
    if (!(await reader.read()).done || await game.exited !== 0) throw new Error("Unexpected game sign-in completion");
    finished = true;
    return choice;
  } finally {
    clearTimeout(timeout);
    if (!finished && game.exitCode === null) game.kill();
    await game.exited;
  }
}
