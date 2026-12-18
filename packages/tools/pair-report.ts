const sandbox = "Sandbox: AppContainer, zero capabilities, read-only Bin, x86";
const departure = "Pair: departure requested";
const stopped = "Sandbox: exit=0x00000000, timeout=no";
const room = "GameRoom: mode=24 map=115 capacity=12 humans=2 bot_request=1 difficulty=7 spawned=1 joinable=0";

// Retain the lifecycle records in their original order. Ordinary resource,
// position and rendering diagnostics can occur between native callbacks.
const lifecycle = /^(?:Sandbox[: ]|Host[: ]|Game DLL: (?:verified |native initialization)|World: (?:unsupported|ServerActivate |native (?:worldspawn|ServerActivate) |ServerDeactivate |released=)|World limits:|GameRoom:|Spawn:|Pair:)/;

function readPair(log: string, owner: number, guest: number, last: typeof departure | typeof stopped) {
  if (owner === guest || ![owner, guest].every(id => Number.isInteger(id) && id > 0 && id <= 0x7fffffff))
    throw new Error("Invalid pair identities");
  if (log.length > 256 * 1024) throw new Error("Oversized pair report");
  const lines = log.replaceAll("\r\n", "\n").split("\n");
  if (lines.at(-1) === "") lines.pop();
  if (lines[0] !== sandbox || lines.at(-1) !== last ||
      lines.some(line => !line || line.length > 4096 || /[\r\0]/.test(line) || line.trim() !== line))
    throw new Error("Invalid pair report boundaries");
  const records = lines.filter(line => lifecycle.test(line));
  let cursor = 0;
  function expect(line: string) {
    if (records[cursor++] !== line) throw new Error("Expected pair record " + line);
  }
  function fields(pattern: RegExp) {
    const match = pattern.exec(records[cursor++] ?? "");
    if (!match) throw new Error("Invalid pair record " + cursor);
    return match.slice(1).map(field => {
      const value = Number(field);
      if (value > 0xffffffff || String(value) !== field)
        throw new Error("Invalid pair counter");
      return value;
    });
  }
  function distance(prefix: string, minimum: number) {
    const line = records[cursor++] ?? "";
    const value = line.slice(prefix.length);
    if (!line.startsWith(prefix) || !/^(?:0|[1-9]\d{0,8})\.\d{3}$/.test(value) || Number(value) < minimum)
      throw new Error("Missing pair movement");
  }
  expect(sandbox);
  expect("Game DLL: verified 2012 x86 image");
  expect("Game DLL: native initialization verified");
  expect("World: native worldspawn returned");
  expect("World: ServerActivate extent=137 maxClients=12");
  expect("World: native ServerActivate returned and navigation released");
  expect("Pair: identities");
  expect("Pair: entered slot=1 id=" + owner + " pending=1");
  expect("Pair: entered slot=2 id=" + guest + " pending=0");
  const steps = ["state=3 team=0 class=0", "state=4 team=2 class=0", "state=0 team=2 class=49"];
  for (const [step, state] of steps.entries()) {
    for (const slot of [1, 2]) expect("Pair: step=" + step + " slot=" + slot + " " + state);
  }
  for (const slot of [1, 2])
    expect("Spawn: slot=" + slot + " bot=0 team=2 zombie=0 knife=1 usp=1 hp=1000 armor=100");
  expect("Spawn: slot=3 bot=1 team=1 zombie=1 knife=1 usp=0 hp=1000 armor=100");
  for (const slot of [1, 2]) distance("Pair: slot=" + slot + " steps=1200 horizontal=", 1);
  expect("Pair: shots slot1=1 slot2=1");

  let ct = 0, t = 0, frame = 1200, limit = 15000;
  function round(index: number) {
    const row = index === 1
      ? fields(/^Pair: first mother=(\d+) selected=(\d+) CT=(\d+) T=(\d+) score=(\d+) reset=(\d+) restart=(\d+) summaries=(\d+)$/)
      : fields(/^Pair: round=(\d+) mother=(\d+) selected=(\d+) CT=(\d+) T=(\d+) score=(\d+) reset=(\d+) restart=(\d+) end=(\d+)$/);
    if (index > 1 && row.shift() !== index) throw new Error("Unexpected pair round number");
    const [mother, pick, humans, zombies, score, reset, restart, end] = row as
      [number, number, number, number, number, number, number, number];
    if (index > 1) limit = frame + 15500;
    // Slot 3 is selected first. Only slot 2 and the BOT remain after departure.
    const validMother = mother === 3 || (index > 1 && mother === 2);
    if (!validMother || pick <= frame || score <= pick || score >= limit ||
        humans < ct || zombies < t || humans + zombies !== index)
      throw new Error("Inconsistent pair score or selection");
    if (index === 13 ? (end !== 1 || reset || restart)
      : (end || reset <= score || restart <= reset || restart > limit))
      throw new Error("Invalid pair restart or final summary");
    ct = humans;
    t = zombies;
    frame = restart || score;
  }
  round(1);
  expect(departure);
  if (last === departure) {
    if (cursor !== records.length) throw new Error("Repeated pair departure request");
    return { ct, t };
  }

  expect("Pair: owner removed");
  const leftAt = frame;
  frame += 600;
  distance("Pair: stayed slot=2 id=" + guest + " steps=" + frame + " extra=", 1.001);
  for (let i = 2; i <= 13; i++) round(i);
  const [remaining, ai] = fields(/^Pair: after exit remaining=(\d+) ai=(\d+) contacts=(\d+) bodyHits=(\d+) points=(\d+)$/);
  // Only the guest gets one command every tick. The final summary arrives
  // after the last score, so the guest's steps must extend past that tick.
  if (!remaining || !ai || leftAt + remaining <= frame || leftAt + remaining > limit)
    throw new Error("Missing continuation after pair departure");
  expect("Pair: finished id=" + guest + " rounds=13 restarts=12 CT=" + ct + " T=" + t + " end=1");
  expect("Pair: native disconnect complete");
  expect("World: ServerDeactivate returned");
  const [released] = fields(/^World: released=(\d+) BSP=124$/);
  if (!released || released < 125 || released > 2048 - 12) throw new Error("Invalid pair world release");
  expect("Game DLL: verified 124 entities and nine point spawns");
  expect("World limits: rounds=13 kills=0 time=30 roundTime=2");
  expect(room);
  expect("Host: clean exit");
  expect(stopped);
  if (cursor !== records.length || lines.at(-3) !== room || lines.at(-2) !== "Host: clean exit")
    throw new Error("Unexpected pair trailer");
  return { ct, t };
}

// Read up to the blocking handoff marker before the controller leaves the
// TCP room. The full report rechecks exactly the same prefix after shutdown.
export function pairCheckpoint(log: string, owner: number, guest: number): void {
  readPair(log, owner, guest, departure);
}

export function pairReport(log: string, owner: number, guest: number) {
  return readPair(log, owner, guest, stopped);
}
