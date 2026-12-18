import { expect, test } from "bun:test";
import { runBattleClient } from "../../tools/battle-client.ts";
import { joinBattle, listenBattle, type BattleLink } from "../../tools/battle-link.ts";
import { verifySeatKit } from "../../tools/battle-player-check.ts";
import { bounded, readStartPacket, RemoteSeat, startPacket, viewState, type SessionMode } from "../../tools/battle-session.ts";
import type { Seat } from "../../tools/duo-play.ts";

test("start packets preserve the guest version and require exact account seat, mode and kit bytes", () => {
  const old = Buffer.from("CSO2012-1/1/network");
  expect(startPacket(1, "network")).toEqual(old);
  expect(readStartPacket(old, 1, "network", false)).toBe(0);
  expect(readStartPacket(old, 1, "network", true)).toBe(0);
  for (const kit of [1, 2, 3] as const) {
    const next = Buffer.from(`CSO2012-2/2/check/${kit}`);
    expect(startPacket(2, "check", kit)).toEqual(next);
    expect(readStartPacket(next, 2, "check", true)).toBe(kit);
    expect(() => readStartPacket(next, 2, "check", false)).toThrow("version or mode");
    expect(() => readStartPacket(next, 1, "check", true)).toThrow("version or mode");
    expect(() => readStartPacket(next, 2, "network", true)).toThrow("version or mode");
  }
  for (const invalid of ["CSO2012-2/2/check/0", "CSO2012-2/2/check/4", "CSO2012-2/2/check/02",
    "CSO2012-2/2/check/2\n", "CSO2012-1/2/check/2", "CSO2012-2/2/Check/2", "CSO2012-2/2/check"]) {
    expect(() => readStartPacket(Buffer.from(invalid), 2, "check", true)).toThrow("version or mode");
  }
  const nonAscii = startPacket(2, "check", 2);
  nonAscii[nonAscii.length - 1]! |= 0x80;
  expect(() => readStartPacket(nonAscii, 2, "check", true)).toThrow("version or mode");
});

test("a native reload can complete after the 200-frame icon sample", () => {
  const records = [
    "Seat kit: seat=2 mask=1 frame=1 weapon=16 clip=12 reserve=24",
    "Seat kit: seat=2 mask=1 frame=44 weapon=16 clip=11 reserve=24",
    "Seat kit: seat=2 mask=1 frame=219 weapon=16 clip=12 reserve=23",
    "Seat kit: seat=2 mask=1 weapon=16 ammo=3 icons=200 hands=44 remoteModels=44 shots=1 reload=1 " +
      "localAudio=1 remoteAudio=1 reloadAudio=3",
  ];
  expect(verifySeatKit(records, 2, 1)).toEqual(records);
  expect(() => verifySeatKit(records, 1, 1)).toThrow("Incorrect original pistol");
  expect(() => verifySeatKit(records, 2, 3)).toThrow("Incorrect original pistol");
});

const host = "127.0.0.1";
const seats = [1, 2] as const;

type Pose = {
  x?: number; y?: number; pitch?: number; yaw?: number; health?: number; fixAngle?: number; dead?: number;
};
type Snapshot = Pose & { tick?: number; round?: number; flags?: number; mask?: number };

// Mirrors DuoState::pack with zero HUD, shot and sound records. Give the
// actors different poses so checking the wrong slot cannot pass accidentally.
function state(seat: Seat, serial: number, snapshot: Snapshot = {}) {
  const { tick = [1, 350, 940][serial - 1] ?? 940 + 2 * (serial - 3), round = 1, flags = 0, mask = 7 } = snapshot;
  const actors = [1, 2, 3].filter(slot => mask & (1 << (slot - 1)));
  const data = Buffer.alloc(36 + actors.length * 74 + 69 + 12);
  const header = [0x32564c44, seat, serial, tick, round, flags, mask];
  header.forEach((word, i) => data.writeUInt32LE(word, i * 4));
  data.writeFloatLE(tick * 0.01, 28);
  data.writeFloatLE(0.01, 32);
  let at = 36;
  for (const slot of actors) {
    const { x = slot * 28, y = -slot * 43, pitch = slot - 10, yaw = slot * -30 } = slot === seat ? snapshot : {};
    data.writeUInt32LE(10 + slot, at);
    data.writeFloatLE(x, at + 4);
    data.writeFloatLE(y, at + 8);
    data.writeFloatLE(slot * 16, at + 12);
    data.writeFloatLE(pitch + 2, at + 16);
    data.writeFloatLE(yaw + 3, at + 20);
    data.writeFloatLE(pitch, at + 28);
    data.writeFloatLE(yaw, at + 32);
    if (slot === seat) {
      data.writeFloatLE(snapshot.health ?? 100, at + 110);
      data.writeUInt32LE(snapshot.fixAngle ?? 0, at + 118);
      data.writeUInt32LE(snapshot.dead ?? 0, at + 130);
      at += 69;
    }
    at += 74;
  }
  return data;
}

type Input = { close?: number; buttons?: number; yaw?: number; pitch?: number; forward?: number; side?: number };
function command(seat: Seat, serial: number, input: Input = {}) {
  const { close = 0, buttons = 0, yaw = 0, pitch = 0, forward = 0, side = 0 } = input;
  const data = Buffer.alloc(32);
  data.writeUInt32LE(0x32434c44);
  data.writeUInt32LE(seat, 4);
  data.writeUInt32LE(serial, 8);
  data.writeUInt16LE(close, 12);
  data.writeUInt16LE(buttons, 14);
  data.writeFloatLE(pitch, 16);
  data.writeFloatLE(yaw, 20);
  data.writeFloatLE(forward, 24);
  data.writeFloatLE(side, 28);
  return data;
}

function peer(seat: Seat, server: BattleLink, wire: BattleLink, mode: SessionMode, failFinalWrite: boolean) {
  let received = Promise.withResolvers<void>();
  let finalWrite: ReturnType<typeof Promise.withResolvers<void>> | undefined;
  const remote = new RemoteSeat(seat, {
    async read() {
      try {
        const packet = await server.read();
        // Deliver the frame even when the pending write reports an error first.
        finalWrite?.reject(new Error("Battle final write lost"));
        return packet;
      } finally {
        const next = received;
        received = Promise.withResolvers<void>();
        queueMicrotask(() => next.resolve());
      }
    },
    send(bytes) {
      const sending = server.send(bytes);
      if (!failFinalWrite || bytes.length < 36 || !(bytes.readUInt32LE(20) & 8)) return sending;
      finalWrite = Promise.withResolvers<void>();
      void sending.catch(finalWrite.reject);
      return finalWrite.promise;
    },
    close: () => server.close(),
  }, mode);
  return {
    remote, wire,
    async answer(serial: number, input: Input = {}) {
      const receipt = received.promise;
      await wire.send(command(seat, serial, input));
      await bounded(receipt, 2000, "test reply");
    },
    async disconnect() {
      const receipt = received.promise;
      wire.close();
      await bounded(receipt, 2000, "test disconnect");
    },
  };
}

type Peer = ReturnType<typeof peer>;

async function paired(mode: SessionMode, run: (one: Peer, two: Peer) => Promise<void>, failFinalWrite = false) {
  const listener = await listenBattle(host, 0, 5000);
  const cleanup: Peer[] = [];
  try {
    const [owner, guest] = await Promise.all(listener.invites.map(token => joinBattle(token, 2000)));
    const [first, second] = await listener.connected;
    const one = peer(1, first, owner!.link, mode, failFinalWrite);
    const two = peer(2, second, guest!.link, mode, false);
    cleanup.push(one, two);
    for (const player of cleanup) {
      const { remote, wire } = player;
      await remote.ready;
      const start = await bounded(wire.read(), 2000, "test start");
      expect(start.toString("ascii")).toBe(`CSO2012-1/${remote.seat}/${mode}`);
    }
    await run(one, two);
  } finally {
    listener.close();
    for (const player of cleanup) player.wire.close();
    await Promise.all(cleanup.map(player => player.remote.end()));
  }
}

async function draw(player: Peer, serial: number, options?: Snapshot) {
  const { remote, wire } = player;
  const packet = state(remote.seat, serial, options);
  const controls = remote.controls(packet, remote.seat, serial);
  void controls.catch(() => {});
  expect(await bounded(wire.read(), 2000, "test snapshot")).toEqual(packet);
  return { controls };
}

async function warmup(player: Peer, through = 3) {
  for (let serial = 1; serial <= through; serial++) {
    const { controls } = await draw(player, serial);
    await player.answer(serial);
    expect((await controls).bytes).toEqual(command(player.remote.seat, serial));
  }
}

test("actor layout selects the local view with a full or departed roster", () => {
  for (const seat of seats) for (const mask of [7, seat === 1 ? 5 : 6]) {
    const data = state(seat, 4, { mask, x: 220, y: -410, pitch: -23, yaw: 128, fixAngle: 2 });
    expect(data.length).toBe(mask === 7 ? 339 : 265);
    expect(viewState(data, seat, 4)).toEqual({ serial: 4, tick: 942, round: 1, mask, ended: false,
      alive: true, fixAngle: 2, x: 220, y: -410, pitch: -23, yaw: 128 });
    expect(() => viewState(data.subarray(0, -1), seat, 4)).toThrow("Incomplete battle state");
    expect(viewState(state(seat, 4, { mask, dead: 1 }), seat, 4).alive).toBe(false);
    expect(viewState(state(seat, 4, { mask, health: 0 }), seat, 4).alive).toBe(false);
  }
  for (const bad of [{ health: NaN }, { dead: 5 }, { x: 65537 }, { yaw: Infinity }, { fixAngle: 3 }])
    expect(() => viewState(state(1, 4, bad), 1, 4)).toThrow("Invalid battle player state");
});

test("state progression rejects invalid warm-up, time, re-entry and finish records", () => {
  expect(() => viewState(state(1, 1), 2, 1)).toThrow("Wrong battle state");
  expect(() => viewState(state(1, 2), 1, 1)).toThrow("Wrong battle state");
  expect(() => viewState(state(1, 1, { flags: 1 }), 1, 1)).toThrow("Battle time out of order");
  expect(() => viewState(state(1, 2, { round: 2 }), 1, 2)).toThrow("Battle time out of order");
  expect(() => viewState(state(1, 3, { tick: 941 }), 1, 3)).toThrow("Battle time out of order");
  expect(() => viewState(state(2, 4, { mask: 5 }), 2, 4)).toThrow("Invalid battle roster or time");
  expect(() => viewState(state(1, 4, { flags: 8 }), 1, 4)).toThrow("Invalid battle roster or time");
  const last = viewState(state(1, 4, { mask: 5, round: 2 }), 1, 4);
  for (const bad of [{ tick: 942 }, { round: 1 }, { round: 4 }])
    expect(() => viewState(state(1, 5, { mask: 5, round: 2, ...bad }), 1, 5, last)).toThrow("Battle time out of order");
  expect(() => viewState(state(1, 5, { round: 2 }), 1, 5, last)).toThrow("Unexpected battle state");
  const ended = viewState(state(1, 20, { flags: 8, round: 13 }), 1, 20);
  expect(ended.ended).toBe(true);
  expect(() => viewState(state(1, 21, { round: 13 }), 1, 21, ended)).toThrow("Unexpected battle state");
});

test("TLS seats process late input independently and survive an explicit departure and round change", async () => {
  await paired("network", async (one, two) => {
    await Promise.all([warmup(one), warmup(two)]);
    const draws = await Promise.all([draw(one, 4), draw(two, 4)]);
    for (const { controls } of draws) expect((await controls).close).toBe(0);
    await Promise.all([one.answer(4, { buttons: 1, forward: 60, yaw: 25 }),
      two.answer(4, { side: 50, forward: -120, yaw: -40 })]);
    const first = await draw(one, 5, { x: 60 });
    const second = await draw(two, 5, { x: 90 });
    expect((await first.controls).bytes).toEqual(command(1, 5, { buttons: 1, forward: 60, yaw: 25 }));
    expect((await second.controls).bytes).toEqual(command(2, 5, { side: 50, forward: -120, yaw: -40 }));

    await Promise.all([one.answer(5, { close: 1 }), two.answer(5, { forward: -130, yaw: -41 })]);
    const leave = await one.remote.controls(state(1, 6), 1, 6);
    expect(leave.bytes).toEqual(command(1, 6, { close: 1 }));
    expect(one.remote.stats.loss).toBe(false);
    await one.remote.end();

    const survivor = await draw(two, 6, { mask: 6, x: 100 });
    expect((await survivor.controls).bytes).toEqual(command(2, 6, { forward: -130, yaw: -41 }));
    const nextRound = await draw(two, 7, { mask: 6, round: 2, x: 118, pitch: 8, yaw: 51 });
    expect((await nextRound.controls).bytes).toEqual(command(2, 7, { pitch: 8, yaw: 51 }));
    await two.answer(6, { buttons: 1, forward: 250, yaw: -99 });
    const afterReset = await draw(two, 8, { mask: 6, round: 2, x: 132 });
    expect((await afterReset.controls).bytes).toEqual(command(2, 8, { pitch: 8, yaw: 51 }));
    await two.answer(7, { forward: 220, yaw: 28 });
    const active = await draw(two, 9, { mask: 6, round: 2, x: 142 });
    expect((await active.controls).bytes).toEqual(command(2, 9, { forward: 220, yaw: 28 }));
    expect(one.remote.stats.shots).toBe(1);
    expect(two.remote.stats).toMatchObject({ frames: 9, tick: 952, shots: 0, loss: false, distance: 86,
      afterLeave: 4, continued: 2, movedAfter: 42 });
    expect(two.remote.stats.highestLag).toBeGreaterThan(0);
  });
});

test("transport loss before spawn acknowledgement fails and live loss only removes that seat", async () => {
  await paired("network", async (one, two) => {
    await Promise.all([warmup(one, 2), warmup(two)]);
    const awaitingSpawn = await draw(one, 3);
    await one.disconnect();
    await expect(awaitingSpawn.controls).rejects.toThrow("Battle");
    expect(one.remote.stats).toMatchObject({ frames: 2, loss: false, ended: false });

    await draw(two, 4);
    await two.disconnect();
    const dropped = await two.remote.controls(state(2, 5), 2, 5);
    expect(dropped.bytes).toEqual(command(2, 5, { close: 1 }));
    expect(two.remote.stats).toMatchObject({ frames: 5, loss: true, ended: false });
  });
});

test("a late complete finish survives a write failure while missing and false finishes fail", async () => {
  for (const final of ["received", "departed", "missing"] as const) {
    await paired("network", async one => {
      await warmup(one);
      for (let serial = 4; serial <= 14; serial++) {
        const { controls } = await draw(one, serial, { round: serial - 2 });
        expect((await controls).close).toBe(0);
        await one.answer(serial);
      }
      const { controls } = await draw(one, 15, { round: 13, flags: 8 });
      if (final === "received") {
        await one.answer(15, { close: 2 });
        expect((await controls).bytes).toEqual(command(1, 15, { close: 2 }));
        expect(one.remote.stats).toMatchObject({ frames: 15, loss: false, ended: true });
      } else {
        if (final === "departed") await one.answer(15, { close: 1 });
        else await one.disconnect();
        await expect(controls).rejects.toThrow(final === "departed" ? "Unexpected end acknowledgement" : "Battle");
        expect(one.remote.stats).toMatchObject({ frames: 14, loss: false, ended: false });
      }
    }, final === "received");
  }
});

test("check mode requires a reply deadline and rejects a premature terminal reply", async () => {
  await paired("check", async (one, two) => {
    await Promise.all([warmup(one), warmup(two)]);
    const { controls } = await draw(one, 4);
    await one.answer(4, { close: 2 });
    await expect(controls).rejects.toThrow("Unexpected end acknowledgement");
    const schedule = globalThis.setTimeout;
    globalThis.setTimeout = ((callback: () => void, ms: number) => schedule(callback, ms === 6000 ? 20 : ms)) as typeof schedule;
    try {
      const stalled = two.remote.controls(state(2, 4), 2, 4);
      await expect(stalled).rejects.toThrow("Battle timeout at frame reply");
      expect(two.remote.stats).toMatchObject({ frames: 3, loss: false, ended: false });
    } finally { globalThis.setTimeout = schedule; }
  });
});

test("a stalled start write releases the connection before any frame is sent", async () => {
  const schedule = globalThis.setTimeout;
  const sending = Promise.withResolvers<void>();
  let closed = false;
  globalThis.setTimeout = ((callback: () => void, ms: number) => schedule(callback, ms === 30_000 ? 0 : ms)) as typeof schedule;
  try {
    const seat = new RemoteSeat(1, {
      send: () => sending.promise,
      async read() { throw new Error("Read before start write"); },
      close() {
        closed = true;
        sending.reject(new Error("Battle closed"));
      },
    }, "network");
    await expect(seat.ready).rejects.toThrow("Battle timeout at start");
    await seat.end();
    expect(closed).toBe(true);
    expect(seat.stats.frames).toBe(0);
  } finally { globalThis.setTimeout = schedule; }
});

test("a desktop forwards only its state bodies to the supervisor and releases it on server shutdown", async () => {
  const listener = await listenBattle(host, 0, 4000);
  const realSpawn = Bun.spawn;
  let output!: ReadableStreamDefaultController<Uint8Array>;
  const exited = Promise.withResolvers<number>();
  const rendered: Buffer[] = [];
  let launches = 0, closes = 0;
  const writeLine = (line: string) => output.enqueue(Buffer.from(line + "\r\n"));
  const child = {
    stdout: new ReadableStream<Uint8Array>({ start(controller) { output = controller; } }),
    stderr: new ReadableStream<Uint8Array>({ start(controller) { controller.close(); } }),
    exited: exited.promise,
    exitCode: null as number | null,
    stdin: {
      write(bytes: Buffer) {
        expect(bytes.readUInt32LE()).toBe(bytes.length - 4);
        rendered.push(Buffer.from(bytes.subarray(4)));
        return bytes.length;
      },
      flush() {
        const serial = rendered.length;
        writeLine(`Duo: command 2 ${serial} ${command(2, serial).toString("base64")}`);
      },
      end() {
        closes++;
        output.close();
        child.exitCode = 1;
        exited.resolve(1);
      },
    },
  };
  Bun.spawn = ((args: string[], config: { env: object }) => {
    launches++;
    expect(args).toHaveLength(2);
    expect(args[0]).toEndWith("host-check.exe");
    expect(args[1]).toBe("game-net-seat2");
    for (const key of Object.keys(config.env))
      expect(key).toMatch(/^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i);
    writeLine("Sandbox: AppContainer, zero capabilities, read-only Bin, x86");
    return child;
  }) as unknown as typeof Bun.spawn;
  const desktop = runBattleClient("network", listener.invites[1], false);
  void desktop.catch(() => {});
  try {
    const owner = await joinBattle(listener.invites[0], 2000);
    const [, server] = await listener.connected;
    await server.send(startPacket(2, "network"));
    const states = [1, 2, 3].map(serial => state(2, serial));
    for (const [i, packet] of states.entries()) {
      await server.send(packet);
      expect(await bounded(server.read(), 2000, "test desktop response")).toEqual(command(2, i + 1));
    }
    listener.close();
    owner.link.close();
    await expect(desktop).rejects.toThrow(/^Battle (?:EOF|connection closed|connection failed)$/);
    expect(launches).toBe(1);
    expect(closes).toBe(1);
    expect(rendered).toEqual(states);
  } finally {
    listener.close();
    await desktop.catch(() => {});
    Bun.spawn = realSpawn;
  }
});
