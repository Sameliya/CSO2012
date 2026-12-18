import { join } from "node:path";
import assert from "node:assert/strict";
import { type DedicatedHost, type HostLoad, RoomError, type Rooms } from "../master-server/src/rooms.ts";
import { prepareArgument } from "../master-server/src/native-preparation.ts";
import { pairCheckpoint, pairReport } from "./pair-report.ts";

export function assertPairLoad(load: HostLoad, owner: number, guest: number) {
  assert(load.sequence===1 && !load.teams);
  assert.equal(prepareArgument(load),"game-room-24-115-12-2-1-7-13-0-30-2");
  assert.deepEqual(load.members,[owner,guest]);
  assert.deepEqual(load.loadouts,[owner,guest].map(characterId =>
    ({characterId,character:49,weapons:[36,6,161,31]})));
}

// This path is installed only on the dedicated two-account preflight lobby.
// The native process receives no usernames, passwords, IPs or database details.
async function runPair(owner: number, guest: number, leave: () => Promise<void>, signal: AbortSignal) {
  const root = join(import.meta.dir,"../..");
  const env = Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    /^(SystemRoot|Windir|Temp|Tmp|Path|OS|UserProfile|LocalAppData|AppData)$/i.test(key)));
  const child = Bun.spawn([join(root,".local/host/build/host-check.exe"),"game-pair-room"], {
    cwd: root, windowsHide: true, env, stdin:"pipe", stdout:"pipe", stderr:"pipe",
  });
  async function send(stage: 1 | 2) {
    signal.throwIfAborted();
    const frame = Buffer.alloc(9);
    frame[0] = stage;
    frame.writeUInt32LE(owner,1);
    frame.writeUInt32LE(guest,5);
    assert.equal(await child.stdin.write(frame),frame.length);
    await child.stdin.flush();
  }
  const errors = new Response(child.stderr).text();
  let log = "", pending = "", step = 0;
  try {
    for await (const chunk of child.stdout) {
      signal.throwIfAborted();
      const part = Buffer.from(chunk).toString("latin1");
      assert(log.length + pending.length + part.length <= 256*1024);
      const lines = (pending + part).split("\n");
      pending = lines.pop()!;
      for (const raw of lines) {
        const line = raw.endsWith("\r") ? raw.slice(0,-1) : raw;
        log += line + "\n";
        if (line === "Pair: identities") {
          assert.equal(step++,0);
          assert(log.startsWith("Sandbox: AppContainer, zero capabilities, read-only Bin, x86\n"));
          await send(1);
        } else if (line === "Pair: departure requested") {
          assert.equal(step++,1);
          pairCheckpoint(log,owner,guest);
          await leave();
          await send(2);
        } else if (line === "Pair: owner removed") {
          assert.equal(step++,2);
          await child.stdin.end();
        }
      }
    }
    const [code, err] = await Promise.all([child.exited,errors]);
    if (code || err.trim()) {
      console.error("Pair host stopped",code, log.split("\n").filter(row =>
        /^(?:Host error|World: unsupported|Sandbox: exit)/.test(row)).slice(-3));
      throw new Error("Pair host failed");
    }
    assert(!pending && step===3);
    return pairReport(log,owner,guest);
  } finally {
    if (child.exitCode===null) {
      try { await child.stdin.end(); } catch {}
      await child.exited;
    }
    await errors;
  }
}

// Like the offline solo adapter, this never advertises a game listener.
// Rooms holds the instance until the native world has finished releasing.
export async function pairRoomCheck(rooms: Rooms, roomId: number, owner: number, guest: number,
                                    leave: () => Promise<void>) {
  const initial = rooms.view(roomId);
  assert.equal(initial.ownerId,owner);
  assert.deepEqual(initial.members,[
    {characterId:owner,column:1,ready:false}, {characterId:guest,column:2,ready:true},
  ]);
  let match: string | undefined, active: ReturnType<typeof runPair> | undefined;
  let released = false, retired = false, completed = false;
  const instanceId = "pair-room-check";
  const host: DedicatedHost = {
    instanceId,address:"127.0.0.1",port:27015,native2012:false,modes:[24],
    async load(load,signal) {
      assert(!match && !retired && load.instanceId === instanceId);
      assertPairLoad(load,owner,guest);
      match=load.matchId;
      const before=rooms.view(roomId);
      assert(before.phase==="loading" && before.matchId===match && before.instanceId===instanceId);
      signal.throwIfAborted();
      active = runPair(owner,guest,async () => {
        assert.deepEqual(rooms.view(roomId),before);
        await leave();
        signal.throwIfAborted();
        assert.deepEqual(rooms.view(roomId),{ ...before,ownerId:guest,members:[before.members[1]!] });
        assert.throws(() => rooms.target(roomId,guest,load.matchId),/not_joinable/);
      },signal);
      const outcome = await active.catch(error => {
        console.error("Private pair check failed",error);
        throw error;
      });
      signal.throwIfAborted();
      assert.deepEqual(rooms.view(roomId),{ ...before,ownerId:guest,members:[before.members[1]!] });
      assert.equal(outcome.ct+outcome.t,13);
      completed=true;
      console.log("Pair native: same instance, two scripted seats, first departed, 13 rounds, 12 restarts,",outcome);
      throw new RoomError("pair_check_done");
    },
    async release(command) {
      assert(match && command.matchId===match && command.instanceId===instanceId && !released && !retired);
      await active?.catch(() => {});
      released=true;
      return {type:"released",sequence:3,instanceId,matchId:match};
    },
    retire() { retired=true; },
  };
  const events=rooms.attach(host);
  try {
    await assert.rejects(rooms.start(roomId,owner,initial.round),error =>
      error instanceof RoomError && error.message==="pair_check_done");
    assert(completed && released && !retired && match);
    assert.equal(rooms.view(roomId).phase,"waiting");
  } finally {
    await events.disconnected();
    await active?.catch(() => {});
  }
}
