#pragma once

// The offline host loads the staged 2012 game module inside the
// supervisor's zero-capability AppContainer.
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "pair-flow.hpp"
#include "duo-flow.hpp"
#include <chrono>
#include <thread>
#include <wincrypt.h>
#pragma comment(lib,"crypt32.lib")
#include "game-services.hpp"
#include "game-precache.hpp"
#include <random>
#include "game-movement.hpp"
#include "scene-hitboxes.hpp"
#include "arguments.hpp"
#include "hud-transfer.hpp"
#include "client-items.hpp"
#include <optional>
#pragma comment(lib, "bcrypt.lib")

namespace Game2012 {
static_assert(sizeof(void *) == 4);
struct File {
    HANDLE value;
    explicit File(const std::wstring &path) : value(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    ~File() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
};

inline void verifyDigest(std::vector<unsigned char> &bytes, const unsigned char (&expected)[32]) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw "SHA256 unavailable";
    unsigned char digest[32]{};
    const auto status = BCryptHash(algorithm, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0 || std::memcmp(digest, expected, sizeof(digest))) throw "Unknown 2012 module or map";
}

inline void verify(File &file) {
    constexpr DWORD size = 3588661;
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.value, &info) ||
        info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow != size ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        throw "2012 game file unavailable";
    std::vector<unsigned char> bytes(size);
    DWORD read = 0;
    if (!ReadFile(file.value, bytes.data(), size, &read, nullptr) || read != size) throw "2012 module read failed";
    const unsigned char expected[32] = {
        0x94,0x91,0x3e,0x09,0x50,0x5e,0xd2,0x34,0xd0,0x64,0x4f,0x63,0xb8,0x7b,0x3a,0xb2,
        0x31,0xb6,0x65,0xf2,0xc9,0x04,0x8f,0x2c,0x0a,0xeb,0xa7,0x75,0x81,0x38,0x0d,0xf3
    };
    verifyDigest(bytes, expected);
}

struct Library {
    HMODULE handle;
    explicit Library(const std::wstring &path)
        : handle(LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!handle) {
            std::printf("Game DLL load failed: %lu\n", GetLastError());
            throw "Cannot load the verified game module";
        }
    }
    ~Library() { FreeLibrary(handle); }
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    template<class T> T exported(const char *name) const {
        auto symbol = GetProcAddress(handle, name);
        if (!symbol) throw "Public game export missing";
        T fn;
        static_assert(sizeof(fn) == sizeof(symbol));
        std::memcpy(&fn, &symbol, sizeof(fn));
        return fn;
    }
};

struct CVar {
    const char *name;
    const char *text;
    int flags;
    float number;
    CVar *next;
};
static_assert(sizeof(CVar) == 20 && offsetof(CVar, number) == 12);

struct Registry {
    CVar defaults[25] = {
        { "sv_gravity", "800", 0, 800, nullptr }, { "sv_aim", "0", 0, 0, nullptr },
        { "mp_footsteps", "1", 0, 1, nullptr }, { "sv_accelerate", "10", 0, 10, nullptr },
        { "sv_friction", "4", 0, 4, nullptr }, { "sv_stopspeed", "75", 0, 75, nullptr },
        { "showtriggers", "0", 0, 0, nullptr }, { "sv_skyname", "", 0, 0, nullptr },
        { "skill", "1", 0, 1, nullptr }, { "sv_stepsize", "18", 0, 18, nullptr },
        { "sv_skycolor_r", "0", 0, 0, nullptr }, { "sv_skycolor_g", "0", 0, 0, nullptr },
        { "sv_skycolor_b", "0", 0, 0, nullptr }, { "sv_skyvec_x", "0", 0, 0, nullptr },
        { "sv_skyvec_y", "0", 0, 0, nullptr }, { "sv_skyvec_z", "0", 0, 0, nullptr },
        { "sv_maxspeed", "320", 4, 320, nullptr }, { "room_type", "0", 0, 0, nullptr },
        { "cl_himodels", "0", 1, 0, nullptr }, { "pausable", "1", 4, 1, nullptr },
        { "sv_clienttrace", "1", 4, 1, nullptr }, { "sv_language", "0", 0, 0, nullptr },
        { "sv_zmax", "4096", 64, 4096, nullptr }, { "v_dark", "0", 0, 0, nullptr },
        { "sv_cheats", "0", 4, 0, nullptr },
    };
    std::array<CVar *, 256> entries{};
    unsigned count = 0, requested = 0, missing = 0, rejected = 0, directories = 0;
    std::map<std::string, std::string> text;
    unsigned skyChanges = 0;
    CVar *find(const char *name) {
        if (!name) return nullptr;
        for (auto &item : defaults) if (!_stricmp(name, item.name)) return &item;
        for (unsigned i = 0; i < count; ++i) if (!_stricmp(name, entries[i]->name)) return entries[i];
        return nullptr;
    }
    void add(CVar *var) {
        if (!var || !var->name || !var->text || !var->name[0] ||
            count == entries.size() || find(var->name)) { ++rejected; return; }
        var->number = std::strtof(var->text, nullptr);
        entries[count++] = var;
    }
};
inline Registry *active = nullptr;
inline void __cdecl registerVariable(CVar *var) { active->add(var); }
inline CVar *__cdecl findVariable(const char *name) {
    ++active->requested;
    auto *var = active->find(name);
    if (!var) ++active->missing;
    return var;
}
inline int __cdecl dedicated() { return 1; }
inline float __cdecl cvarFloat(const char *name) {
    auto *item = findVariable(name);
    return item ? item->number : 0;
}
inline void __cdecl setCvar(const char *name, const char *value) {
    auto *item = active->find(name);
    if (!item || !value) {
        if (name) std::printf("World: undefined variable %.48s\n", name);
        throw "Unknown map setting";
    }
    auto &updated = active->text[item->name];
    updated = value;
    item->text = updated.c_str();
    item->number = std::strtof(item->text, nullptr);
    if (!_stricmp(name, "sv_skyname")) ++active->skyChanges;
}
inline void __cdecl gameDirectory(char *out) {
    ++active->directories;
    std::memcpy(out, "cstrike", sizeof("cstrike"));
}

// Only verified callback slots are present. The remainder belong to later
// engine phases and have no callable implementation in this experiment.
struct Engine {
    decltype(&precacheModel) precache = precacheModel;
    decltype(&precacheSound) sample = precacheSound;
    decltype(&setModel) model = setModel;
    void *modelIndex{};
    decltype(&modelFrames) frames = modelFrames;
    decltype(&setSize) bounds = setSize;
    void *beforeFind[8]{};
    decltype(&findNamed) find = findNamed;
    void *beforeVectors[4]{};
    decltype(&makeVectors) vectors = makeVectors;
    void *beforeRemove[2]{};
    decltype(&removeEntity) remove = removeEntity;
    void *beforeOrigin[5]{};
    decltype(&setOrigin) origin = setOrigin;
    void *sound{};
    decltype(&emitAmbient) ambient = emitAmbient;
    void *beforeRegister[26]{};
    decltype(&registerVariable) add = registerVariable;
    decltype(&cvarFloat) getFloat = cvarFloat;
    void *beforeSet[2]{};
    decltype(&setCvar) set = setCvar;
    void *beforeData[2]{};
    decltype(&allocatePrivate) allocate = allocatePrivate;
    void *beforeString[3]{};
    decltype(&allocateString) intern = allocateString;
    void *beforeOffset{};
    decltype(&fromOffset) from = fromOffset;
    decltype(&entityOffset) offset = entityOffset;
    decltype(&indexOf) index = indexOf;
    decltype(&entityAt) at = entityAt;
    void *beforeLoad[22]{};
    decltype(&loadAsset) load = loadAsset;
    decltype(&freeAsset) release = freeAsset;
    void *beforeDirectory[2]{};
    decltype(&gameDirectory) directory = gameDirectory;
    void *beforeDedicated[16]{};
    decltype(&dedicated) isDedicated = dedicated;
    decltype(&findVariable) lookup = findVariable;
    void *beforeFileSize[29]{};
    decltype(&assetSize) size = assetSize;
    decltype(&duration) wave = duration;
    decltype(&isCareer) career = isCareer;
    void *beforeRoom[10]{};
    decltype(&getRoom) room = getRoom;
    void *beforeShared[3]{};
    decltype(&getShared) shared = getShared;
    void *beforeWeapons[6]{};
    decltype(&getWeapons) weapons = getWeapons;
    void *tail[19]{};
};
static_assert(sizeof(Engine) == 768 && offsetof(Engine, add) == 57 * 4 &&
    offsetof(Engine, frames) == 4 * 4 && offsetof(Engine, vectors) == 19 * 4 &&
    offsetof(Engine, remove) == 22 * 4 && offsetof(Engine, ambient) == 30 * 4 &&
    offsetof(Engine, from) == 70 * 4 && offsetof(Engine, offset) == 71 * 4 &&
    offsetof(Engine, set) == 61 * 4 && offsetof(Engine, room) == 161 * 4 &&
    offsetof(Engine, shared) == 165 * 4 && offsetof(Engine, weapons) == 172 * 4 &&
    offsetof(Engine, at) == 73 * 4 && offsetof(Engine, load) == 96 * 4 && offsetof(Engine, size) == 148 * 4 &&
    offsetof(Engine, allocate) == 64 * 4 && offsetof(Engine, intern) == 68 * 4 &&
    offsetof(Engine, index) == 72 * 4 && offsetof(Engine, directory) == 100 * 4 && offsetof(Engine, isDedicated) == 117 * 4 &&
    offsetof(Engine, lookup) == 118 * 4);

struct Game {
    void (__cdecl *init)();
    Spawn spawn;
    void *beforeKeys[4];
    Key key;
    void *beforeBounds[2];
    void (__cdecl *bounds)(Entity *);
    void *beforeConnect[5];
    int (__cdecl *connect)(Entity *, const char *, const char *, char *);
    void (__cdecl *disconnect)(Entity *);
    void (__cdecl *killClient)(Entity *);
    void (__cdecl *putInServer)(Entity *);
    void (__cdecl *clientCommand)(Entity *);
    void (__cdecl *userinfoChanged)(Entity *, char *);
    void (__cdecl *activate)(Entity *, int, int);
    void (__cdecl *deactivate)();
    void (__cdecl *beforeThink)(Entity *);
    void (__cdecl *afterThink)(Entity *);
    void (__cdecl *frame)();
    void *beforeDescription[2];
    const char *(__cdecl *description)();
    void *beforeMove[5];
    MovePlayer move;
    MoveInit initializeMovement;
    MaterialType material;
    void *beforeEncoders[4];
    void (__cdecl *encoders)();
    void *beforeCmdStart;
    void (__cdecl *cmdStart)(Entity *, const MoveCommand *,unsigned);
    void (__cdecl *cmdEnd)(Entity *);
    void *beforeMessages[6];
    void (__cdecl *messages)();
    int (__cdecl *updateInventory)(int,int,int,unsigned short *,unsigned short *,unsigned *);
    void *beforeBots[1];
    void (__cdecl *bots)();
    LoadNavigation navigation;
    void *remaining[9];
};
struct Extra { DisposeEntity release; void *entries[4]; };
static_assert(sizeof(Game) == 260 && sizeof(Extra) == 20 && offsetof(Game, bounds) == 9 * 4);
static_assert(offsetof(Game, move) == 34 * 4 && offsetof(Game, bots) == 54 * 4);
static_assert(offsetof(Game, encoders) == 41 * 4 && offsetof(Game, messages) == 51 * 4);
static_assert(offsetof(Game, cmdStart) == 43 * 4 && offsetof(Game, cmdEnd)==44 * 4);
static_assert(offsetof(Game, connect) == 15 * 4 && offsetof(Game, putInServer) == 18 * 4 &&
              offsetof(Game, clientCommand) == 19 * 4 && offsetof(Game, beforeThink) == 23 * 4);
static_assert(offsetof(Game, activate) == 21 * 4 && offsetof(Game, frame) == 25 * 4);
static_assert(offsetof(Game, updateInventory) == 52 * 4);
#include "game-world.hpp"
using Attach = void (__stdcall *)(Engine *, void *);
using EntityAPI = int (__cdecl *)(Game *, int);
using NewAPI = int (__cdecl *)(Extra *, int *);

inline void query(const std::wstring &bin, Assets *resources = nullptr, bool bots = false, GameRoom room = {},
                  bool launchWorld = false, bool enterPlayer = false, HudTransfer *hud = nullptr, bool pairRoom = false, DuoMode duo={}) {
    const auto path = bin + L"\\mp.dll";
    File file(path);
    verify(file);
    std::puts("Game DLL: verified 2012 x86 image");
    Engine engine;
    World map;
    world = &map;
    Registry registry;
    Services local;
    Physics physicsState;
    local.room.mode = room.mode;
    local.room.map = room.map;
    map.globals.maxClients = room.capacity;
    services = &local;
    active = &registry;
    assets = resources;
    struct Clear { ~Clear() { active = nullptr; world = nullptr; assets = nullptr; services = nullptr; } } clear;
    Library game(path);
    const auto attach = game.exported<Attach>("GiveFnptrsToDll");
    const auto api = game.exported<EntityAPI>("GetEntityAPI");
    const auto extra = game.exported<NewAPI>("GetNewDLLFunctions");
    Game functions{};
    Extra additional{};
    int version = 1;
    MapSession session{game, functions, additional};
    struct EndSession { ~EndSession() { scene = nullptr; } } endSession;
    if (launchWorld) {
        if (!resources || bots || room.mode != 24 || room.map != 115) throw "Invalid world request";
        scene = &session;
        session.enterPlayer = enterPlayer;
        session.botLimit = room.bots;
        session.pair = enterPlayer && room.humans==2 && room.bots==1 && (!hud || duo.seat);
        if (duo && (!session.pair || pairRoom || bool(hud)!=bool(duo.seat))) throw "Unexpected duo room";
        session.duo=duo;
        if (pairRoom && !session.pair) throw "Missing two-seat room";
        session.pairRoom=pairRoom;
        session.hud = hud;
        if ((hud && hud->view) || (duo.world && duo.kitMask)) {
            session.items.emplace();
            session.items->load([&](const char *name) {
                const auto *data=resources->find(name);
                if (!data) throw "Missing original match catalog";
                return *data;
            });
        }
        if (hud && hud->localSecondary!=6) {
            if (hud->localSecondary!=DeagleKit::item || hud->localCharacter<1 || hud->localColumn!=1 ||
                !hud->view || !enterPlayer || pairRoom || duo || room.humans!=1 ||
                room.capacity!=12 || room.bots<1 || room.bots>11 || room.difficulty!=7 || room.rounds!=13 ||
                room.kills || room.timeLimit!=30 || room.roundTime!=2)
                throw "Invalid local Deagle loadout";
            session.kit.emplace(1,*session.items);
        }
        if (duo.world && duo.kitMask) {
            if (room.capacity!=12 || room.difficulty!=7 || room.rounds!=13 || room.kills ||
                room.timeLimit!=30 || room.roundTime!=2)
                throw "Invalid duo Deagle room";
            session.kit.emplace(duo.kitMask,*session.items);
        }
        if (session.kit) {
            local.data.loadoutMask=session.kit->mask;
            local.room.option2c = DeagleKit::buySeconds;
        }
        session.timedRound = enterPlayer && room.capacity==12 && room.bots==9 && room.difficulty==7 &&
            room.rounds==13 && !room.kills && room.timeLimit==30 && room.roundTime==2;
        if (hud) hud->room = room;
        session.connect(engine);
    }
    attach(&engine, &map.globals);
    if (api(&functions, 140) != 1 || extra(&additional, &version) != 1 || version != 1 ||
        !functions.init || !functions.description || (session.kit && !functions.updateInventory))
        throw "Native callbacks unavailable";
    std::puts("Game DLL: engine services accepted, API 140 and extension 1 returned");
    functions.init();
    const char *description = functions.description();
    if (!description || std::strcmp(description, "Counter-Strike")) throw "Unexpected game description";
    std::printf("Game DLL: description=Counter-Strike registrations=%u lookups=%u missing=%u invalid=%u\n",
        registry.count, registry.requested, registry.missing, registry.rejected);
    if (registry.count != 130 || registry.requested != 6 || registry.missing || registry.rejected ||
        !registry.directories) throw "Incomplete game registration";
    for (const char *name : {"mp_gamemode", "mp_roundtime", "bot_quota", "bot_difficulty",
                              "bot_zombie", "bot_join_after_player"}) {
        const auto item = registry.find(name);
        if (!item) throw "Missing game setting";
        std::printf("Game DLL: %s default=%.0f\n", name, static_cast<double>(item->number));
    }
    std::puts("Game DLL: native initialization verified");
    if (resources) {
        auto *bsp = resources->find("maps/bzm_bigtree.bsp");
        auto *nav = resources->find("maps/bzm_bigtree.nav");
        if (!bsp || !nav) throw "Missing map or navigation file";
        const unsigned char expected[32] = {
            0x8f,0xbd,0xea,0x79,0x3d,0x27,0x25,0xc2,0x96,0xb4,0x25,0x6f,0xd4,0xd1,0xfb,0x22,
            0x79,0x9e,0x69,0x0a,0x29,0x4e,0x14,0x95,0x52,0x03,0xdf,0xf7,0xed,0xc5,0xc6,0xf3
        };
        verifyDigest(*bsp, expected);
        const unsigned char navDigest[32] = {
            0x9e,0xea,0x20,0x24,0xfc,0xe5,0x96,0xe7,0xaa,0x47,0x55,0xab,0x02,0x1a,0xa3,0x16,
            0xc2,0x44,0x5b,0x0b,0xe9,0x17,0x8a,0xa7,0x26,0xd9,0xd9,0x9c,0xa8,0x40,0x77,0x48
        };
        verifyDigest(*nav, navDigest);
        auto *maps = resources->find("resource/MapList.csv");
        if (!maps) throw "Missing 2012 map table";
        const unsigned char mapsDigest[32] = {
            0xe8,0xd4,0x29,0x45,0xc5,0xa0,0xd5,0x7b,0x39,0xc9,0x83,0x2b,0x14,0x2a,0xa7,0x95,
            0x9e,0x1f,0xa2,0xcc,0x4c,0x95,0x09,0x4c,0xfa,0xd5,0xfd,0x0f,0x9c,0xa2,0x48,0xa9
        };
        verifyDigest(*maps, mapsDigest);
        physicsState.initialize(functions.initializeMovement, functions.material);
        if (launchWorld) {
            if (!functions.encoders || !functions.messages) throw "Missing map registration APIs";
            functions.encoders();
            functions.messages();
            session.messages.verify();
        }
        map.setAbsBox = functions.bounds;
        map.canReadCVar = true;
        setCvar("mp_gamemode", std::to_string(room.mode).c_str());
        if (session.pair || (hud && hud->view)) setCvar("mp_autokick","0");
        setCvar("bot_difficulty", std::to_string(room.difficulty).c_str());
        setCvar("bot_quota", std::to_string(room.bots).c_str());
        if (room.roundTime) {
            setCvar("mp_maxrounds", std::to_string(room.rounds).c_str());
            setCvar("mp_winlimit", "0");
            setCvar("mp_endfrags", std::to_string(room.kills).c_str());
            setCvar("mp_timelimit", std::to_string(room.timeLimit).c_str());
            setCvar("mp_roundtime", std::to_string(room.roundTime).c_str());
        }
        if (cvarFloat("bot_quota") != room.bots) throw "Initial quota did not round trip";
        if (bots && !functions.bots) throw "Missing BOT service";
        createMapEntities(game, *bsp, functions.spawn, functions.key, additional.release, functions.navigation,
                          bots ? functions.bots : nullptr, launchWorld ? spawnWorld : nullptr,
                          launchWorld ? activateMap : nullptr);
        physicsState.verify(functions.move, *bsp);
        if (registry.skyChanges != 2 || local.data.sky != "tdm" || registry.text["sv_skyname"] != "tdm")
            throw "Native sky parameters did not match the map";
        std::puts("Game DLL: world keys verified, sky=tdm range=25000 mode=24 map=115");
        for (const char *name : {"sv_skycolor_r", "sv_skycolor_g", "sv_skycolor_b",
                                 "sv_skyvec_x", "sv_skyvec_y", "sv_skyvec_z"}) {
            if (!registry.text.count(name)) throw "Missing sky setting";
            std::printf("Game DLL: %s=%.3f\n", name, cvarFloat(name));
        }
        if (cvarFloat("sv_skycolor_r") != 306 || cvarFloat("sv_skycolor_g") != 299 ||
            cvarFloat("sv_skycolor_b") != 279 || std::abs(cvarFloat("sv_skyvec_x") + 1) > 0.00001f ||
            std::abs(cvarFloat("sv_skyvec_y")) > 0.00001f || std::abs(cvarFloat("sv_skyvec_z")) > 0.00001f)
            throw "Unexpected original sky lighting";
        if (room.roundTime) {
            if (cvarFloat("mp_maxrounds") != room.rounds || cvarFloat("mp_winlimit") != 0 ||
                cvarFloat("mp_endfrags") != room.kills || cvarFloat("mp_timelimit") != room.timeLimit ||
                cvarFloat("mp_roundtime") != room.roundTime) throw "Game limits did not round trip";
            std::printf("World limits: rounds=%d kills=%d time=%d roundTime=%d\n", room.rounds,room.kills,
                room.timeLimit,room.roundTime);
        }
        if (bots || launchWorld) {
            std::printf("World audit: signon=%zu misses=%u hits=%u chatter=%u profiles=%u wav=%u/%u open=%zu\n",
                session.messages.weapons.size(),local.weapons.misses,local.weapons.hits,resources->chatterReads,
                resources->profileReads,local.wavFound,local.wavRequests,resources->outstanding.size());
            if (launchWorld && (!session.messages.weapons.size() || local.weapons.misses ||
                session.preferences != 42 || resources->chatterReads != 1 || resources->profileReads != 1 ||
                local.wavRequests != 676 || local.wavFound != 676 || !resources->outstanding.empty()))
                throw "Incomplete world BOT resources";
            std::printf("BOT: chatter=%u profiles=%u wave=%u/%u weapons=%u unmatched=%u table requests=%u rows=%d\n",
                resources->chatterReads, resources->profileReads, local.wavFound, local.wavRequests,
                launchWorld ? session.preferences : local.weapons.hits, local.weapons.misses, local.table.requests, local.table.count());
            if (!local.table.requests || !local.weapons.hits) throw "Incomplete BOT profile callbacks";
            if (!local.table.count()) std::puts("BOT: special zombie profile table not available.");
            if (cvarFloat("mp_gamemode") != room.mode || cvarFloat("bot_difficulty") != room.difficulty ||
                (!enterPlayer && cvarFloat("bot_quota") != room.bots)) throw "Room setting readback mismatch";
            std::printf("GameRoom: mode=%d map=%d capacity=%d humans=%d bot_request=%d difficulty=%d spawned=%d joinable=0\n",
                static_cast<int>(cvarFloat("mp_gamemode")), local.room.map, map.globals.maxClients, room.humans,
                room.bots, static_cast<int>(cvarFloat("bot_difficulty")),session.spawnedBots);
        }
    }
}
} // namespace Game2012
