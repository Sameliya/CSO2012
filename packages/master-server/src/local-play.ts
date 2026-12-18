import type { SQL } from "bun";
import type { Registration } from "./accounts.ts";
import { BinaryLobbyPeer, userStart } from "./binary-lobby.ts";
import { matchesDisplayedLoadout } from "./commerce-packet.ts";
import { Economy, EconomyError } from "./economy.ts";
import { activeSecondaryFromFavorites, itemFailure } from "./items2012.ts";
import type { Lobby, LobbySession } from "./lobby.ts";
import { LocalCommerce, type BoxResult, type EquipResult, type ShopResult, type ShopSnapshot } from "./local-commerce.ts";
import { encodeMembership } from "./members2012.ts";
import { isDecoderSlot } from "./profile2012.ts";
import { encodeDirectory } from "./protocol2012.ts";
import { RoomError, Rooms } from "./rooms.ts";
import { encodeChat } from "./rooms2012.ts";
import { deagle, isSoloSecondary, starter, type SoloSecondary } from "./rules.ts";
import { soloHost, supportedSoloEquipment } from "./solo-round.ts";
import { gameSignIn, type LoginStatus, type SignInCheck } from "../../tools/game-signin.ts";
import { playOwnerRounds, type SoloSession } from "../../tools/solo-room.ts";

function verify(value: unknown): asserts value {
  if (!value) throw new Error("Unexpected local game state");
}

// The private connection runs the same ordered binary lobby handler as TCP.
// Only the master can create it. Network commands cannot open desktop windows,
// select this host, reach its room or provide a match report.
export class LocalPeer {
  private readonly messages: Buffer[] = [];
  private readonly handler: BinaryLobbyPeer;
  private busy: Promise<void> = Promise.resolve();
  private session?: LobbySession;
  private commerce?: LocalCommerce;
  private ownerRoom?: number;
  private shopping = false;
  private commerceRequest = false;

  constructor(private readonly lobby: Lobby, rooms: Rooms, private readonly allowDeagle = false) {
    this.handler = new BinaryLobbyPeer({
      directory: () => lobby.directory(),
      login: async input => {
        try {
          this.session = await lobby.loginLocal(input, rooms);
          return this.session;
        } finally { input.password = ""; }
      },
    }, payload => {
      verify(this.messages.length < 16);
      this.messages.push(Buffer.from(payload));
    });
  }

  get player() {
    verify(this.session && this.handler.online);
    return this.session.player;
  }

  send(...requests: (Buffer | string)[]) {
    for (const value of requests) {
      const packet = typeof value === "string" ? Buffer.from(value,"hex") : value;
      verify(!this.shopping && packet[0] !== 0x4d && packet[0] !== 0x48 && packet[0] !== 0x4e);
      this.busy = this.busy.then(async () => { await this.handler.receive(packet); });
    }
  }

  async read(prefix: string) {
    verify(!this.shopping);
    await this.busy;
    const packet = this.messages.shift();
    verify(packet && packet.subarray(0,prefix.length / 2).toString("hex") === prefix);
    return packet;
  }

  async exact(hex: string) {
    const packet = await this.read(hex);
    verify(packet.length * 2 === hex.length);
    return packet;
  }

  async notice(text: string) {
    verify((await this.read("4302")).equals(encodeChat({ characterId: 0, username: "系统", text, scope: "room" })));
  }

  async begin() {
    this.send("00431a000000000000000000");
    await this.exact("0000");
  }

  async authenticate(input: Registration): Promise<LoginStatus> {
    verify(!this.handler.online && !this.messages.length);
    const n = input.username.length, p = input.password.length;
    const packet = Buffer.alloc(n + p + 29);
    packet[0] = 3;
    packet.write(input.username, 1, "ascii");
    packet.writeUInt16LE(p + 1, n + 2);
    packet.write(input.password, n + 4, "ascii");
    let answer: Buffer;
    try {
      this.send(packet);
      answer = await this.read("01");
    } finally { packet.fill(0); }
    verify(answer.length === 4 && answer.readUInt16LE(2) === 0);
    if (answer[1] !== 0) {
      verify(!this.handler.online && !this.messages.length);
      this.session = undefined;
      return answer[1] === 7 ? 1 : answer[1] === 4 ? 2 : 3;
    }
    const player = this.player;
    verify((await this.read("95")).equals(userStart(player)));
    const progress = await this.read("9d");
    verify(progress.length === 28 && progress.readUInt32LE(1) === player.characterId);
    const defaults = await this.read("98"), bag = await this.read("9a");
    const loadout = await this.read("4d02");
    verify(loadout.length === 31);
    this.commerce = new LocalCommerce(defaults, bag, await this.read("4800"));
    verify((await this.read("05")).equals(encodeDirectory(this.lobby.directory())));
    verify(!this.messages.length);
    return 0;
  }

  async supportedEquipment() {
    verify(this.handler.online && this.session);
    return supportedSoloEquipment(await this.session.profile(), this.allowDeagle);
  }

  async create(rooms: Rooms) {
    const {characterId,username} = this.player;
    this.send("070102");
    await this.exact("99000000");
    await this.exact("97000000");
    this.send("4100bedecaf700000c18730d00001e020000000000000600000000");
    const packet = await this.read("4100");
    const roomId = packet.readUInt16LE(6);
    const room = rooms.view(roomId);
    verify(room.ownerId === characterId && room.channelId === 2 && room.members.length === 1 &&
      packet.equals(encodeMembership({ roomId, ownerId: characterId, settings: room,
        members: [{ characterId, username, ready: false, column: 1 }] })));
    this.ownerRoom = roomId;
    return roomId;
  }

  private shopSession() {
    const session = this.session, commerce = this.commerce;
    verify(session && commerce && this.handler.online && !this.messages.length &&
      session.channelId === 2 && this.ownerRoom && session.roomId === this.ownerRoom);
    const room = session.list().find(row => row.roomId === this.ownerRoom);
    verify(room && room.phase === "waiting" && room.ownerId === session.player.characterId &&
      room.members.length === 1 && room.members[0]?.characterId === room.ownerId);
    return { session, commerce };
  }

  private async refreshShop() {
    const { session, commerce } = this.shopSession();
    const { data: profile, packets } = await this.handler.refreshLocalProfile(session);
    let snapshot: ShopSnapshot;
    try {
      snapshot = commerce.refresh(session, profile, packets);
    } catch (error) {
      this.commerce = undefined;
      throw error;
    }
    verify(this.shopSession().session === session);
    return { session, commerce, profile, snapshot };
  }

  private async withShop<T>(action: (current: Awaited<ReturnType<LocalPeer["refreshShop"]>>) => T | Promise<T>) {
    verify(!this.shopping);
    this.shopping = true;
    try {
      await this.busy;
      return await action(await this.refreshShop());
    } catch (error) {
      // A refresh can fail after the transaction commits. Discard the
      // partial commerce reply and its state so the request is never retried.
      if (this.commerceRequest) {
        this.messages.length = 0;
        this.commerce = undefined;
      }
      throw error;
    } finally {
      this.commerceRequest = false;
      this.shopping = false;
    }
  }

  private async sendShopRequest(session: LobbySession, request: Buffer) {
    verify(this.shopSession().session === session);
    this.commerceRequest = true;
    let after: Awaited<ReturnType<LobbySession["profile"]>> | undefined;
    this.busy = this.busy.then(async () => {
      await this.handler.receive(request, {
        beforeSpend: current => verify(current === session && this.shopSession().session === session),
        onProfile: data => { after = data; },
      });
    });
    await this.busy;
    const packets = this.messages.splice(0);
    if (packets[0]?.[2] === 0) after = (await this.refreshShop()).profile;
    verify(after && this.shopSession().session === session);
    return { after, packets };
  }

  shopSnapshot(): Promise<ShopSnapshot> {
    return this.withShop(({ snapshot }) => snapshot);
  }

  buyOffer(item: number, offer: number): Promise<ShopResult> {
    return this.withShop(async ({ session, commerce, profile: before }) => {
      const { after, packets } = await this.sendShopRequest(session, commerce.request(item, offer));
      return commerce.settle(session, item, before, after, packets);
    });
  }

  openBox(slot: number): Promise<BoxResult> {
    return this.withShop(async ({ session, commerce, profile: before, snapshot }) => {
      if (!isDecoderSlot(slot)) return { ok: false, receipt: itemFailure(0x4e, "stale_item"), snapshot };
      const request = Buffer.of(0x4e, 4, 0, 0);
      request.writeInt16LE(slot, 2);
      const { after, packets } = await this.sendShopRequest(session, request);
      return commerce.settleBox(session, slot, before, after, packets);
    });
  }

  equipSecondary(secondary: SoloSecondary, shown: ShopSnapshot): Promise<EquipResult> {
    verify(isSoloSecondary(secondary));
    return this.withShop(async ({ session, profile, snapshot }) => {
      const denied = { ok: false, secondary, snapshot };
      const group = profile.loadout.active;
      if (!this.allowDeagle || !supportedSoloEquipment(profile, true) ||
          !matchesDisplayedLoadout(shown, snapshot, profile.items, secondary) ||
          !profile.items.some(item => item.itemId === secondary && item.quantity > 0 &&
            (secondary === deagle ? item.expiresAt !== null : item.expiresAt === null))) return denied;
      const request = Buffer.of(0x4d, 2, 11 + group * 10, secondary, 0);
      verify(this.shopSession().session === session);
      this.commerceRequest = true;
      let saved = false;
      try {
        await this.handler.saveLocalFavorite(session, profile, request);
        saved = true;
      } catch (error) {
        if (!(error instanceof EconomyError && error.message === "cannot_equip")) throw error;
      }
      const current = await this.refreshShop();
      verify(current.profile.points === profile.points && current.profile.experience === profile.experience);
      return { ok: saved && current.profile.loadout.active === group &&
        activeSecondaryFromFavorites(current.snapshot.loadout) === secondary, secondary, snapshot: current.snapshot };
    });
  }

  async close() {
    this.commerce = undefined;
    this.ownerRoom = undefined;
    await this.busy.catch(() => {});
    await this.handler.close();
    this.session = undefined;
  }
}

export type PlayStatus = 0 | 1 | 2 | 3;

// Automated match tests run against a fresh, disposable preflight cluster.
// The persistent launcher never accepts a test identity or a speed switch.
async function runAccount(db: SQL, lobby: Lobby, check?: SignInCheck,
                          equipmentCheck?: SoloSession["equipmentCheck"]): Promise<PlayStatus> {
  const economy = new Economy(db);
  const deadline = check ? 105_000 : 1_860_000;
  const rooms = new Rooms({
    economy: {
      registerMatch: economy.registerMatch.bind(economy), settle: economy.settle.bind(economy),
      async profile(character) {
        const profile = await economy.profile(character);
        if (!supportedSoloEquipment(profile, true)) throw new RoomError("invalid_native_settings");
        return profile;
      },
    },
    loadTimeoutMs: deadline, releaseTimeoutMs: deadline,
  });
  const peer = new LocalPeer(lobby, rooms, true);
  try {
    await peer.begin();
    const outcome = await gameSignIn(input => peer.authenticate(input), check);
    if (outcome === "guest") return 3;
    if (outcome === "cancel") return 0;
    if (!await peer.supportedEquipment()) return 2;
    const { characterId: character, username } = peer.player;
    const roomId = await peer.create(rooms);
    const reports: SoloSession["reports"] = [];
    let verified: { id: string; round: number; bots: number; ct: number; t: number } | undefined;
    const transport = soloHost(() => character, !!check, result => {
      const room = rooms.view(roomId);
      const member = room.members[0];
      verify(!reports.length && !verified && room.phase === "loading" && room.matchId &&
        room.instanceId === "solo-2012" && room.modeId === 24 && room.mapId === 115 &&
        room.ownerId === character && result.character === character && room.members.length === 1 &&
        member?.column === 1 && member.characterId === character && member.ready);
      if (result.completed) {
        verify(result.restarted && result.rounds === 13 && result.restarts === 12 && result.ct + result.t === 13);
        verified = { id: room.matchId, round: room.round, bots: room.botCount, ct: result.ct, t: result.t };
      }
      reports.push({ matchId: room.matchId, result });
    }, 1, true);
    const events = rooms.attach(transport);
    try {
      await playOwnerRounds({ db, economy, lobby, rooms, peer, character, username, column: 1, roomId,
        checking: !!check, equipmentCheck, replyTimeoutMs: deadline + 10_000, reports,
        registered: {
          shop: peer,
          async finish(event) {
            const after = rooms.view(roomId);
            verify(verified && verified.id === event.matchId && verified.bots === event.bots &&
              verified.ct === event.ct && verified.t === event.t && event.characterId === character &&
              peer.player.characterId === character && after.ownerId === character &&
              after.phase === "waiting" && after.round === verified.round + 1 && !after.matchId);
            verified = undefined;
            return economy.completeSolo(event);
          },
        },
      });
      verify(!verified && !reports.length);
    } finally { await events.disconnected(); }
    return 0;
  } finally { await peer.close(); }
}

export async function playRegistered(db: SQL, lobby: Lobby): Promise<PlayStatus> {
  try { return await runAccount(db,lobby); }
  catch (error) {
    if (error instanceof RoomError && error.message === "invalid_native_settings") return 2;
    console.error("Local game stopped before the expected handoff.");
    return 1;
  }
}

export async function checkRegistered(db: SQL, lobby: Lobby, test: SignInCheck, equipmentCheck?: SoloSession["equipmentCheck"]) {
  const [context] = await db`SELECT current_user AS role, inet_server_addr()::text AS host, inet_server_port() AS port,
    current_setting('data_directory') AS directory`;
  verify(context.role === "preflight" && context.host === "127.0.0.1/32" &&
    context.port === Number(Bun.env.CSO_CHECK_PORT) && /[\\/]cso2012-check-[a-f0-9]{32}[\\/]data$/i.test(context.directory));
  return runAccount(db,lobby,test,equipmentCheck);
}
