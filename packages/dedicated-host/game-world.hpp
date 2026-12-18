#pragma once
#include "game-messages.hpp"
// Included inside Game2012, after the verified game and engine tables.
// One local map. No commands or filenames are taken from players.
struct DeagleKit {
    static constexpr int item=4, battle=26, buySeconds=10;
    const unsigned mask;
    const BuyEntry *purchase=nullptr;
    const WeaponData *weapon=nullptr;
    unsigned inventoryMask=0;
    int buyer=0;
    unsigned eligibilityChecks=0, priceChecks=0;
    DeagleKit(unsigned mask,Client2012::ClientItems &items);
    bool eligible(int classId) const;
    bool authorized(int seat) const { return seat>=1 && seat<=2 && (mask&(1u<<(seat-1))); }
};
struct MapSession;
inline MapSession *scene = nullptr;
template<size_t N> [[noreturn]] void __cdecl unboundEngine() {
    std::printf("World: unsupported engine slot=%zu\n", N);
    ExitProcess(64);
}
template<size_t... N> inline void checkEngine(Engine &engine, std::index_sequence<N...>) {
    auto methods = std::array<void *,sizeof...(N)>{reinterpret_cast<void *>(&unboundEngine<N>)...};
    for (size_t i = 0; i < methods.size(); ++i) {
        auto *dest = reinterpret_cast<unsigned char *>(&engine) + i * 4;
        void *p = nullptr;
        std::memcpy(&p, dest, 4);
        if (!p) std::memcpy(dest, &methods[i], 4);
    }
}

// The 2012 rules hold these engine-owned managers for the whole map.
template<int Slot> struct WorldManager {
    template<size_t N> [[noreturn]] static void __fastcall missing(void *,void *) {
        std::printf("World: unsupported manager=%d method=%zu\n", Slot, N);
        ExitProcess(64);
    }
    template<size_t... N> static auto table(std::index_sequence<N...>) {
        return std::array<void *,sizeof...(N)>{reinterpret_cast<void *>(&missing<N>)...};
    }
    void **api;
    std::array<void *,128> methods = table(std::make_index_sequence<128>{});
    WorldManager() : api(methods.data()) {}
    static WorldManager * __cdecl get() {
        static WorldManager instance;
        return &instance;
    }
};
struct ClassSelection { void *owner = nullptr, *first = nullptr, *end = nullptr, *limit = nullptr; };
struct MapSession {
    const Library &module;
    const Game &game;
    const Extra &extra;
    ClassSelection classes;
    MessageRegistry messages;
    int stage = 0, secondary = 0;
    bool enterPlayer = false, timedRound = false, pair = false, pairRoom = false;
    DuoMode duo{};
    HudTransfer *hud = nullptr;
    std::optional<Client2012::ClientItems> items;
    std::optional<DeagleKit> kit;
    int botLimit = 0, spawnedBots = 0;
    unsigned preferences = 0;
    unsigned reads = 0, commands = 0, alerts = 0, constructed = 0, retired = 0;
    std::map<std::string, void (__cdecl *)()> registered;
    std::vector<std::string> pending;
    std::map<int, std::string> lighting;
    std::map<std::string, int> decals;
    unsigned decalRequests = 0, decalHits = 0;
    std::set<std::string> required;
    std::set<int> temporary;
    std::mt19937 rng{2012};
    MapSession(const Library &dll, const Game &api, const Extra &ext) : module(dll), game(api), extra(ext) {}
    void connect(Engine &engine);
};
inline ClassSelection *__fastcall classList(void *, void *) { return &scene->classes; }
inline int __cdecl hostStage() { ++scene->reads; return scene->stage; }
inline int __cdecl secondaryStage() { return scene->secondary; }
inline int __cdecl randomInteger(int a, int b) {
    return a >= b ? a : std::uniform_int_distribution<int>(a,b)(scene->rng);
}
inline float __cdecl randomFloat(float a, float b) {
    if (!std::isfinite(a) || !std::isfinite(b)) throw "Invalid random range";
    return a >= b ? a : std::uniform_real_distribution<float>(a,b)(scene->rng);
}
inline void __cdecl setNumber(const char *name, float value) {
    if (!std::isfinite(value)) throw "Invalid rule value";
    char text[48]{};
    sprintf_s(text, "%.9g", static_cast<double>(value));
    setCvar(name, text);
}
inline const char *__cdecl cvarString(const char *name) {
    auto *item = findVariable(name);
    return item ? item->text : "";
}
inline void __cdecl addCommand(const char *name, void (__cdecl *fn)()) {
    if (!name || !fn || scene->registered.size() >= 256 || std::strlen(name) >= 64) throw "Invalid command";
    scene->registered.emplace(name, fn);
}
inline void __cdecl enqueue(const char *text) {
    if (!text || scene->pending.size() >= 64 || std::strlen(text) > 160) throw "Invalid local rule request";
    scene->pending.emplace_back(text);
}
inline void __cdecl drainCommands() {
    // Only the verified, fixed map initialization operations are supported.
    // No console, shell, or external configuration files are involved.
    for (const auto &cmd : scene->pending) {
        if (cmd == "exec game.cfg\n") {
            const auto *cfg = assets->find("game.cfg");
            if (cfg && !cfg->empty()) throw "Unreviewed game.cfg";
            std::puts("World: game.cfg absent or empty, using local CVar defaults");
        } else if (cmd == "bot_quota_match 1\n") setCvar("bot_quota_match", "1");
        else if (cmd == "bot_quota 0\n") setCvar("bot_quota","0");
        else if (cmd == "bot_auto_vacate 0\n") setCvar("bot_auto_vacate", "0");
        else {
            std::printf("World: unhandled local command %.60s\n",cmd.c_str());
            throw "Unsupported game rule command";
        }
        ++scene->commands;
    }
    scene->pending.clear();
}
inline void __cdecl gameAlert(int kind, const char *format, ...) {
    ++scene->alerts;
    if (format && scene->alerts <= 8) std::printf("World log: level=%d\n",kind);
    if (kind == 5) throw "Game module error during world startup";
}
inline void __cdecl style(int id, const char *pattern) {
    if (!pattern || id < 0 || id >= 64 || std::strlen(pattern) >= 64) throw "Invalid light pattern";
    scene->lighting[id] = pattern;
}
inline void readDecals() {
    const auto *wad = assets->find("decals.wad");
    if (!wad || wad->size() < 12 || std::memcmp(wad->data(),"WAD3",4)) throw "Invalid decal WAD";
    auto number = [&](size_t offset) {
        unsigned n;
        std::memcpy(&n,wad->data()+offset,4);
        return n;
    };
    const unsigned count = number(4), directory = number(8);
    if (!count || count > 512 || directory < 12 || directory > wad->size() ||
        count > (wad->size()-directory)/32) throw "Invalid decal directory";
    for (unsigned i=0; i<count; ++i) {
        const unsigned offset = directory + 32*i;
        const unsigned start = number(offset), size = number(offset+4);
        if (start < 12 || start > wad->size() || size > wad->size()-start) throw "Invalid decal entry";
        const auto *name = reinterpret_cast<const char *>(wad->data() + offset + 16);
        std::string key(name,strnlen_s(name,15));
        for (auto &ch : key) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        scene->decals.emplace(key,static_cast<int>(i));
    }
}
inline int __cdecl decal(const char *name) {
    ++scene->decalRequests;
    if (!name) return -1;
    std::string key(name);
    for (auto &ch : key) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    const auto it = scene->decals.find(key);
    if (it == scene->decals.end()) return -1;
    ++scene->decalHits;
    return it->second;
}
inline void __cdecl recordConsistency(int type, const float *, const float *, const char *file) {
    // Collect the server's requirements only. No client is checked here.
    if (type < 0 || type > 3 || !file) throw "Unknown consistency requirement";
    scene->required.insert(Precache::canonical(file));
}
inline int __cdecl tutorState(int id) { return id >= 0 && id < 256 ? 0 : -1; } // no saved tutorial history
inline Entity *__cdecl allocateSound() {
    if (world->constructing || world->extent != world->globals.maxClients + 1)
        throw "Unexpected dynamic world entity";
    auto &e = world->nextEntity();
    world->expected = 0x910;
    world->constructing = &e;
    std::puts("World: rules installed, sound entity requested");
    return &e;
}
inline Entity *__cdecl createPrecacheEntity(int key) {
    if (world->constructing && !world->constructing->data) throw "Incomplete sound entity";
    // Engine string handles use 32-bit displacements. Some constants live
    // in the loaded module's read-only data instead of our map pool.
    const auto raw = reinterpret_cast<uintptr_t>(world->globals.strings) + static_cast<unsigned>(key);
    auto *text = reinterpret_cast<const char *>(raw);
    if (key >= 0 && static_cast<unsigned>(key) < world->used) text = world->get(key);
    else if (!scene->kit || text!=scene->kit->weapon->entity) {
        MEMORY_BASIC_INFORMATION block{};
        if (!VirtualQuery(text, &block, sizeof(block)) || block.AllocationBase != scene->module.handle ||
            block.State != MEM_COMMIT || block.Protect != PAGE_READONLY ||
            block.RegionSize - (raw - reinterpret_cast<uintptr_t>(block.BaseAddress)) < 64)
            throw "Unrecognized game string source";
    }
    const auto length = strnlen_s(text,64);
    if (!length || length == 64) throw "Invalid precache entity name";
    const auto it = precacheClasses.find(std::string(text,length));
    if (it == precacheClasses.end()) {
        std::printf("World: unknown type=%.64s\n", text);
        throw "Unsupported precache entity";
    }
    const auto &name = it->first;
    const auto construct = scene->module.exported<CreateEntity>(name.c_str());
    auto &e = world->nextEntity();
    e.vars.className = world->add(name.c_str());
    world->expected = it->second;
    world->constructing = &e;
    construct(&e.vars);
    world->constructing = nullptr;
    if (!e.data || e.vars.owner != &e) throw "Native temporary entity missing";
    if (scene->stage == 6) {
        if ((name.rfind("weapon_",0) && (!scene->kit || name!="weaponbox")) || !scene->enterPlayer)
            throw "Unexpected live item";
        world->pickupNames.emplace(&e,name);
    } else {
        scene->temporary.insert(indexOf(&e));
        ++scene->constructed;
    }
    return &e;
}
inline void __cdecl freeWorldEntity(Entity *e) {
    const int id = indexOf(e);
    if (!scene->temporary.erase(id)) return removeEntity(e);
    if (e->free || !e->data || id != world->extent-1) throw "Unexpected temporary entity lifetime";
    scene->extra.release(e);
    world->storage.at(id).clear();
    const auto next = e->serial + 1;
    *e = Entity{};
    e->serial = next;
    e->free = 1;
    e->vars.owner = e;
    --world->extent;
    ++scene->retired;
}

#include "game-player.hpp"
inline void __cdecl registerEncoder(const char *name, MessageRegistry::Encoder fn) {
    if (!name || !*name || !fn || !scene->messages.encoders.emplace(name,fn).second)
        throw "Invalid map encoder";
}
inline int __cdecl registerUserMessage(const char *name, int size) {
    return scene->messages.add(name,size);
}
inline void __cdecl beginMessage(int dest, int id, const float *origin, Entity *target) {
    if (client) return client->begin(dest,id,target);
    auto &m = scene->messages;
    if (m.current || !m.body.empty() || id != m.definitions.at("WeaponList").id || dest != 10 ||
        origin || target) {
        std::printf("World: unhandled message dest=%d id=%d\n", dest,id);
        throw "Unexpected sign-on message";
    }
    m.current = id;
}
inline void __cdecl writeByte(int value) {
    if (client) return client->append(value);
    auto &m = scene->messages;
    if (!m.current || m.body.size() >= 4) throw "Invalid message write";
    m.body.push_back(static_cast<unsigned char>(value));
}
inline void __cdecl writeShort(int value) {
    writeByte(value);
    writeByte(static_cast<unsigned>(value) >> 8);
}
inline void __cdecl endMessage() {
    if (client) client->finish();
    else scene->messages.finish();
}

inline void MapSession::connect(Engine &engine) {
    auto bind = [&](size_t slot, auto fn) {
        static_assert(sizeof(fn) == 4);
        if (slot >= 192) throw "Unknown world service";
        std::memcpy(reinterpret_cast<unsigned char *>(&engine) + slot * 4, &fn, 4);
    };
    Precache::bind(engine);
    bind(21, &allocateSound);
    bind(22, &freeWorldEntity);
    bind(23, &createPrecacheEntity);
    bind(39, &enqueue); bind(40, &drainCommands);
    bind(43, &style); bind(44, &decal);
    bind(46, &beginMessage); bind(47, &endMessage);
    bind(48, &writeByte); bind(50, &writeShort);
    if (enterPlayer) {
        bindPlayerManagers();
        if (items) bind(167,+[]() -> void * {
            return &*scene->items;
        });
        bind(125,&playback);
        bind(36,&materialAt);
        bind(143,&canHear); bind(144,&setHearing);
        bind(9,&yawFor); bind(20,&angleVectors);
        bind(106,&runBotCommand);
        bind(104,&createBotSlot); bind(66,&freeSlotData);
        bind(133,&canSkipPlayer);
        bind(29,&weaponSound); bind(30,&worldSound);
        bind(170,&eventInactive); bind(171,&eventInactive);
        bind(180,&localId);
        // The fixed timeout fixture uses nine bots. Every playable seat
        // also needs the native round callbacks, regardless of bot quota.
        if (pair || timedRound || (hud && hud->view)) {
            bind(186,&playerRoundNotice);
            if (pair || (hud && hud->view)) {
                bind(182,&encounterNotice);
                bind(184,&localSummary);
                bind(187,&playerPointNotice);
            }
            bind(188,&teamRoundNotice);
        }
        bind(145,&logIdentity);
        bind(10,&vectorAngles);
        bind(31,&traceLine); bind(34,&traceHull); bind(45,&pointContents);
        bind(49,&writeByte); bind(51,&writeLong); bind(52,&writeLong);
        bind(54,&writeCoord); bind(55,&writeString); bind(56,&writeEntity);
        bind(83,&arguments); bind(84,&argument); bind(85,&argumentCount); bind(189,&assignTeam);
        bind(75,&modelData); bind(111,&setInfo); bind(183,&spawnReport);
        bind(93,&setView); bind(103,&setPlayerSpeed); bind(108,&infoBuffer); bind(109,&infoValue);
        bind(115,&gameUserId); bind(122,&physicsInfo);
    }
    bind(76, &registerUserMessage); bind(131, &registerEncoder);
    bind(59, &cvarString); bind(60, &setNumber); bind(62, &gameAlert);
    bind(91, &randomInteger); bind(92, &randomFloat);
    bind(140, &recordConsistency);
    bind(142, &addCommand);
    bind(153, &tutorState);
    WorldManager<159>::get()->methods[35] = reinterpret_cast<void *>(&classList);
    bind(159, &WorldManager<159>::get);
    bind(160, &WorldManager<160>::get);
    bind(162, &WorldManager<162>::get);
    bind(163, &WorldManager<163>::get);
    bind(169, &WorldManager<169>::get);
    bind(173, &hostStage);
    bind(175, &secondaryStage);
    checkEngine(engine, std::make_index_sequence<192>{});
}

inline void __cdecl spawnWorld(Spawn spawn) {
    if (!scene || !scene->game.activate || !scene->game.deactivate ||
        !scene->game.frame || scene->stage || scene->secondary) throw "Invalid world lifecycle";
    auto &e = world->entities[0];
    if (!e.data || e.free || e.vars.speed != 25000 || world->globals.time != 1 ||
        world->globals.deathmatch != 1 || world->globals.coop != 0) throw "Invalid world setup";
    readDecals();
    std::puts("World: starting 2012 worldspawn on bzm_bigtree");
    const int result = Precache::spawnWorld(spawn,&e);
    world->constructing = nullptr;
    std::printf("World: decals=%u/%u\n", scene->decalHits,scene->decalRequests);
    std::printf("World: result=%d temporary=%u released=%u styles=%u required=%u stageReads=%u\n",
        result, scene->constructed, scene->retired, static_cast<unsigned>(scene->lighting.size()),
        static_cast<unsigned>(scene->required.size()), scene->reads);
    if (scene->decalRequests != 42 || scene->decalHits != 42) throw "World decals incomplete";
    if (result || e.free || !scene->reads || cvarFloat("sv_zmax") != 25000 || scene->constructed != 245 ||
        scene->lighting.size() != 14 || scene->required.size() != 257 ||
        scene->constructed != scene->retired || !scene->temporary.empty() ||
        !assets->chatterReads || !assets->profileReads || assets->navReads)
        throw "Incomplete world spawn";
    drainCommands();
    std::puts("World: native worldspawn returned");
}
inline void __cdecl activateMap() {
    if (!scene || scene->stage || scene->secondary || assets->navReads) throw "Invalid world activation";
    std::printf("World: ServerActivate extent=%d maxClients=%d\n", world->extent, world->globals.maxClients);
    const unsigned before = services->wavRequests;
    scene->game.activate(world->entities.data(),world->extent,world->globals.maxClients);
    std::printf("World: weapons=%u ammo=%u activationWaves=%u registered=%u\n",
        static_cast<unsigned>(scene->messages.weapons.size()),static_cast<unsigned>(scene->messages.ammunition.size()),
        services->wavRequests-before, static_cast<unsigned>(scene->registered.size()));
    if (assets->navReads != 1 || !assets->sizeQueries || !assets->outstanding.empty())
        throw "Original activation navigation incomplete";
    scene->stage = 6;
    std::puts("World: native ServerActivate returned and navigation released");
    if (scene->messages.current || scene->messages.weapons.size() != 185 ||
        scene->messages.byIndex.size() != 43 || services->wavRequests - before != 130 ||
        scene->registered.size() != 46) throw "Incomplete activation messages or resources";
    // Fixed inputs for a rules-only test. These 16 StartFrame calls do
    // not advance the host's entity physics or simulate a connected player.
    const unsigned reads = scene->reads;
    for (int i = 0; i < 16; ++i) {
        world->globals.time = 1.0f + 0.01f * i;
        world->globals.delta = 0.01f;
        scene->game.frame();
        drainCommands();
    }
    std::printf("World: StartFrame=16 teamplay=%.0f stage=%d reads=%u\n",
        world->globals.teamplay,scene->stage,scene->reads);
    if (!assets->outstanding.empty() || !scene->pending.empty() || scene->messages.current ||
        world->globals.teamplay != 1 || scene->stage != 6 || scene->reads <= reads)
        throw "Incomplete rule callbacks";
    for (int i=1; i <= world->globals.maxClients; ++i)
        if (!world->entities[i].free || world->entities[i].data) throw "Unexpected player creation";
    Precache::active->report();
    scene->preferences = services->weapons.hits;
    if (scene->enterPlayer) {
        GameClient actor;
        actor.verify(scene->game);
    }
    scene->game.deactivate();
    std::puts("World: ServerDeactivate returned");
}
