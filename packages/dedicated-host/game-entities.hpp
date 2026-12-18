#pragma once
#include <array>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <utility>
#include <cstring>
#include <cstdlib>
#include <cstddef>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <functional>
#include "game-studio.hpp"

namespace Game2012 {
struct Entity;
struct Variables {
    int className, globalName;
    float origin[3];
    float oldOrigin[3], velocity[3], baseVelocity[3], clientBase[3], moveDir[3];
    float angles[3], angleVelocity[3], punch[3], viewAngles[3];
    unsigned char beforeFixAngle[0xa0 - 0x80];
    int fixAngle;
    unsigned char beforeModel[0xb4 - 0xa4];
    short modelIndex;
    unsigned char modelPadding[2];
    int model;
    unsigned char beforeBounds[8];
    float lower[3], upper[3];
    float mins[3], maxs[3], size[3];
    unsigned char beforeThink[0x104 - 0x100];
    float nextThink;
    int moveType, solid;
    int skin, body;
    int effects;
    float gravity, friction;
    int light, sequence, gait;
    float frame, animTime, frameRate;
    unsigned char controller[4], blending[4];
    float scale;
    int renderMode;
    float renderAmount;
    unsigned char beforeHealth[0x160 - 0x150];
    float health, frags;
    unsigned char weapons[8];
    float takeDamage;
    int dead;
    float viewOffset[3];
    int buttons, impulse;
    Entity *chain, *inflictor, *enemy, *follow, *itemOwner, *ground;
    int spawnFlags;
    unsigned flags;
    int entityNumber;
    int team;
    float maxHealth, teleport, armorType, armor;
    int waterLevel, waterType;
    int target, targetName, netname;
    unsigned char beforeDamage[0x1e4 - 0x1d8];
    float damage;
    unsigned char beforeSpeed[0x1fc - 0x1e8];
    float speed;
    unsigned char beforeOwner[0x20c - 0x200];
    Entity *owner;
    unsigned char beforeMaxspeed[4];
    float maxspeed;
    float fov;
    int animation, pushMs, ducking, stepTime, swimTime, duckTime, left;
    float fallVelocity;
    int gameState, oldButtons;
    unsigned char beforeUser[0x2a8 - 0x244];
    int userId;
    unsigned char tail[4];
};
struct Entity {
    int free, serial;
    unsigned char metadata[0x7c - 8];
    void *data;
    Variables vars;
};
static_assert(offsetof(Variables,velocity) == 0x20 && offsetof(Variables,viewAngles) == 0x74 &&
              offsetof(Variables,buttons) == 0x184 && offsetof(Variables,ground) == 0x1a0 &&
              offsetof(Variables,armor) == 0x1c0 && offsetof(Variables,oldButtons) == 0x240);
static_assert(offsetof(Variables, health) == 0x160 && offsetof(Variables, dead) == 0x174 &&
              offsetof(Variables, flags) == 0x1a8 && offsetof(Variables, netname) == 0x1d4 &&
              offsetof(Variables, maxspeed) == 0x214 && offsetof(Variables,userId) == 0x2a8);
static_assert(sizeof(Entity) == 816 && offsetof(Entity, vars) == 128 && offsetof(Entity, data) == 124);
static_assert(offsetof(Variables, nextThink) == 0x104 && offsetof(Variables, takeDamage) == 0x170);
static_assert(offsetof(Variables, origin) == 8 && offsetof(Variables, owner) == 0x20c &&
              offsetof(Variables, angles) == 0x50 && offsetof(Variables, lower) == 0xc4);
static_assert(offsetof(Variables, modelIndex) == 0xb4 && offsetof(Variables, model) == 0xb8 &&
              offsetof(Variables, mins) == 0xdc && offsetof(Variables, maxs) == 0xe8 &&
              offsetof(Variables, size) == 0xf4 && offsetof(Variables, moveType) == 0x108 &&
              offsetof(Variables, solid) == 0x10c);
static_assert(offsetof(Variables, sequence)==0x128 && offsetof(Variables, frame)==0x130 &&
              offsetof(Variables, blending)==0x140);
static_assert(offsetof(Variables, effects) == 0x118 && offsetof(Variables, renderMode) == 0x148 &&
              offsetof(Variables, renderAmount) == 0x14c && offsetof(Variables, target) == 0x1cc &&
              offsetof(Variables, targetName) == 0x1d0 && offsetof(Variables, damage) == 0x1e4);
struct KeyValue {
    char *className, *key, *text;
    int handled;
};
static_assert(sizeof(KeyValue) == 16);
struct Globals {
    float time, delta, forceRetouch;
    int mapName, startSpot;
    float deathmatch, coop, teamplay;
    unsigned char beforeLimits[0x90 - 0x20];
    int maxClients, maxEntities;
    const char *strings;
    unsigned char reserved[1024 - 0x9c];
};
static_assert(offsetof(Globals, strings) == 0x98 && sizeof(Globals) == 1024);
using Fields = std::vector<std::pair<std::string, std::string>>;

struct Record {
    std::string name;
    Fields fields;
};

// Only BSP 30 and quoted key/value records from the verified local map.
inline std::vector<Record> parseEntities(const std::vector<unsigned char> &bsp) {
    if (bsp.size() < 124) throw "Missing BSP header";
    unsigned header[3]{};
    std::memcpy(header, bsp.data(), sizeof(header));
    if (header[0] != 30 || header[1] < 124 || header[1] >= bsp.size() ||
        !header[2] || header[2] > bsp.size() - header[1] || header[2] > 1024*1024) throw "Invalid entity lump";
    const char *p = reinterpret_cast<const char *>(bsp.data()) + header[1];
    const char *end = p + header[2] - 1;
    if (*end) throw "Missing entity terminator";
    auto spaces = [&]() {
        while (p < end && (*p == '\n' || *p == '\r' || *p == ' ' || *p == '\t')) ++p;
    };
    auto text = [&]() {
        spaces();
        if (p == end || *p++ != '"') throw "Expected a quoted entity field";
        auto first = p;
        while (p < end && *p != '"') {
            if (*p < 32 || *p > 126 || p - first >= 1024) throw "Unsupported entity text";
            ++p;
        }
        if (p == end) throw "Truncated entity field";
        std::string field(first, p);
        ++p;
        return field;
    };
    std::vector<Record> rows;
    for (;;) {
        spaces();
        if (p == end) return rows;
        if (*p++ != '{' || rows.size() >= 1024) throw "Invalid BSP entity";
        Record row;
        for (;;) {
            spaces();
            if (p == end || row.fields.size() >= 128) throw "Invalid entity record";
            if (*p == '}') { ++p; break; }
            auto key = text();
            auto value = text();
            if (key == "classname") {
                // bzm_bigtree lists the same worldspawn classname twice.
                if (!row.name.empty() && row.name != value) throw "Conflicting entity classes";
                row.name = value;
            } else row.fields.emplace_back(std::move(key), std::move(value));
        }
        if (row.name.empty()) throw "Missing entity class";
        rows.push_back(std::move(row));
    }
}

// Whitelist only reviewed, named game entity exports, with the private size
// requested by each constructor in this build. No names from network input.
inline const std::map<std::string, unsigned> entitySizes{
    {"worldspawn", 0x108}, {"info_player_start", 0x100}, {"info_player_deathmatch", 0x100},
    {"func_wall", 0x100}, {"func_illusionary", 0x19c}, {"light_environment", 0x10c},
    {"cycler_sprite", 0x124}, {"light", 0x10c}, {"func_zombie_safetyzone", 0x19c},
    {"trigger_camera", 0x144}, {"info_target", 0x100}, {"ambient_generic", 0x170},
    {"path_corner", 0x104}, {"trigger_multiple", 0x19c}, {"multi_manager", 0x228},
    {"func_train", 0x1c4}, {"trigger_hurt", 0x19c},
};
inline const std::set<std::string> commonKeys{
    "origin", "angles", "model", "renderamt", "rendercolor", "rendermode", "skin", "framerate",
    "sequence", "target", "targetname", "health", "message", "spawnflags", "speed", "scale", "dmg",
};

struct Brush {
    float mins[3], maxs[3];
    std::string name;
};

struct World {
    void (__cdecl *setAbsBox)(Entity *) = nullptr;
    bool canReadCVar = false;
    std::array<Brush, 38> brushes{};
    unsigned assignedBrushes = 0;
    std::vector<StudioModel> studio;
    int studioIndex(const char *name) const {
        if (name) for (size_t i = 0; i < studio.size(); ++i)
            if (!_stricmp(name, studio[i].name.c_str())) return static_cast<int>(brushes.size() + i + 1);
        return 0;
    }
    StudioModel &studioModel(int index) {
        const int first = static_cast<int>(brushes.size()) + 1;
        if (index < first || static_cast<size_t>(index - first) >= studio.size()) throw "Missing Studio model";
        return studio[index - first];
    }
    std::map<Entity *, std::string> pickupNames;
    std::set<int> pendingRelinks;
    void loadBrushes(const std::vector<unsigned char> &bsp) {
        unsigned lump[2]{};
        if (bsp.size() < 124) throw "Missing brush header";
        std::memcpy(lump, bsp.data() + 116, sizeof(lump));
        if (lump[0] < 124 || lump[0] > bsp.size() || lump[1] != 64 * brushes.size() ||
            lump[1] > bsp.size() - lump[0]) throw "Invalid brush lump";
        for (unsigned i = 0; i < brushes.size(); ++i) {
            float raw[6];
            std::memcpy(raw, bsp.data() + lump[0] + i * 64, sizeof(raw));
            auto &brush = brushes[i];
            brush.name = i ? "*" + std::to_string(i) : "maps/bzm_bigtree.bsp";
            for (unsigned k = 0; k < 3; ++k) {
                if (!std::isfinite(raw[k]) || !std::isfinite(raw[k+3]) || raw[k] > raw[k+3])
                    throw "Invalid model bounds";
                // First expansion belongs to the BSP reader, the second to the game callback.
                brush.mins[k] = raw[k] - 1;
                brush.maxs[k] = raw[k+3] + 1;
            }
        }
    }
    unsigned brushNumber(const char *name) const {
        if (name && *name == '*')
            for (unsigned i = 1; i < brushes.size(); ++i) if (brushes[i].name == name) return i;
        throw "Missing inline brush model";
    }
    std::vector<char> pool = std::vector<char>(65536);
    unsigned used = 1;
    Globals globals{};
    // AI placement can move a live spawn marker to its selected NAV area.
    // The independent movement regression needs the original BSP marker.
    Variables initialStart{};
    std::vector<Entity> entities = std::vector<Entity>(2048);
    std::vector<std::vector<unsigned>> storage = std::vector<std::vector<unsigned>>(entities.size());
    // Reserve client slots. Native rule creation can also allocate here
    // while the first BSP row is still being dispatched.
    int extent = 0;
    Entity &nextEntity() {
        if (extent <= globals.maxClients || extent >= globals.maxEntities) throw "Entity pool exhausted";
        auto &e = entities.at(extent++);
        if (!e.free || e.data || e.vars.owner != &e) throw "Occupied entity slot";
        e.free = 0;
        if (!e.serial) e.serial = 1;
        return e;
    }
    Entity *constructing = nullptr;
    unsigned expected = 0;
    World() {
        globals.strings = pool.data();
        globals.maxClients = 16;
        globals.maxEntities = static_cast<int>(entities.size());
        globals.deathmatch = 1;
        for (auto &e : entities) { e.free = 1; e.vars.owner = &e; }
    }
    const char *get(int key) const {
        if (key < 0 || static_cast<unsigned>(key) >= used) throw "Invalid map string";
        return pool.data() + key;
    }
    int add(const char *s) {
        const auto length = std::strlen(s) + 1;
        if (length > pool.size() - used) throw "Map string pool exceeded";
        const unsigned id = used;
        std::memcpy(pool.data() + used, s, length);
        used += length;
        return static_cast<int>(id);
    }
};
inline World *world = nullptr;
inline int __cdecl modelFrames(int index) {
    if (!world) throw "Model registry unavailable";
    auto &entry = world->studioModel(index);
    ++entry.queries;
    return entry.frames;
}
inline void __cdecl setModel(Entity *e, const char *name) {
    if (!world || !e || !e->data || !world->setAbsBox || !name)
        throw "Unexpected model assignment";
    const bool player = e > world->entities.data() &&
                        e <= world->entities.data() + world->globals.maxClients;
    if (player) {
        if (!world->studioIndex(name) || (std::strcmp(name,"models/player.mdl") && std::strncmp(name,"models/player/",14)))
            throw "Unexpected player model";
        e->vars.model = world->add(name);
    } else if (world->pickupNames.count(e)) {
        if (!world->studioIndex(name) || std::strncmp(name, "models/w_", 9))
            throw "Unknown weapon model";
        e->vars.model = world->add(name);
    } else if (name != world->get(e->vars.model)) {
        if (std::strcmp(world->get(e->vars.className), "func_train") || std::strcmp(name, "models/bat_witch.mdl"))
            throw "Unexpected alternate model";
        e->vars.model = world->add(name);
    }
    if (*name != '*') {
        const auto index = world->studioIndex(name);
        auto &entry = world->studioModel(index);
        auto &v = e->vars;
        v.modelIndex = static_cast<short>(index);
        for (unsigned k = 0; k < 3; ++k) {
            v.mins[k] = entry.mins[k];
            v.maxs[k] = entry.maxs[k];
            v.size[k] = v.maxs[k] - v.mins[k];
        }
        world->setAbsBox(e);
        ++entry.assignments;
        return;
    }
    const auto index = world->brushNumber(name);
    const auto &brush = world->brushes[index];
    auto &v = e->vars;
    v.modelIndex = static_cast<short>(index + 1);
    v.model = static_cast<int>(name - world->globals.strings);
    for (unsigned k = 0; k < 3; ++k) {
        v.mins[k] = brush.mins[k];
        v.maxs[k] = brush.maxs[k];
        v.size[k] = v.maxs[k] - v.mins[k];
    }
    world->setAbsBox(e);
    ++world->assignedBrushes;
}
inline void *__cdecl allocatePrivate(Entity *e, int bytes) {
    if (!world || !e || e != world->constructing || e->data ||
        bytes <= 0 || static_cast<unsigned>(bytes) != world->expected)
        throw "Unexpected game entity allocation";
    auto &memory = world->storage.at(e - world->entities.data());
    memory.assign(bytes / 4, 0);
    e->data = memory.data();
    return e->data;
}
inline int __cdecl allocateString(const char *s) { return world->add(s); }
inline int __cdecl indexOf(const Entity *e) {
    if (!e) return 0;
    const auto base = reinterpret_cast<uintptr_t>(world->entities.data());
    const auto addr = reinterpret_cast<uintptr_t>(e);
    if (addr < base || (addr - base) % sizeof(Entity) ||
        (addr - base) / sizeof(Entity) >= world->entities.size()) throw "Invalid entity index";
    return static_cast<int>((addr - base) / sizeof(Entity));
}
inline void __cdecl setOrigin(Entity *e, const float *position) {
    if (!world || !world->setAbsBox || !e || !position) throw "Missing entity origin";
    const int id = indexOf(e);
    if (e->free || !e->data || e->vars.owner != e) throw "Invalid entity for SetOrigin";
    // The game can pass the entity's current origin as the source.
    const float saved[3] = {position[0], position[1], position[2]};
    for (float component : saved) if (!std::isfinite(component)) throw "Invalid entity position";
    std::copy_n(saved, 3, e->vars.origin);
    world->setAbsBox(e);
    world->pendingRelinks.insert(id);
}
using CreateEntity = void (__cdecl *)(Variables *);
using Spawn = int (__cdecl *)(Entity *);
using Key = void (__cdecl *)(Entity *, KeyValue *);
using DisposeEntity = void (__cdecl *)(Entity *);
using LoadNavigation = int (__cdecl *)();

struct Assets {
    std::function<unsigned(const char *)> wave;
    std::map<std::string, std::vector<unsigned char>> files;
    std::map<void *, std::vector<unsigned char>> outstanding;
    unsigned navReads = 0, sizeQueries = 0, returns = 0, chatterReads = 0, profileReads = 0;
    std::vector<unsigned char> *find(const char *name) {
        if (!name) return nullptr;
        std::string key(name);
        std::replace(key.begin(), key.end(), '\\', '/');
        for (auto &[path, content] : files)
            if (!_stricmp(path.c_str(), key.c_str())) return &content;
        return nullptr;
    }
};
inline Assets *assets = nullptr;
inline int __cdecl precacheModel(const char *name) {
    if (!world || !assets || !name) throw "Missing Studio resource registry";
    int index = world->studioIndex(name);
    if (!index) {
        const auto expected = cyclerAssets.find(name);
        if (expected == cyclerAssets.end() && std::strcmp(name, "models/bat_witch.mdl"))
            throw "Unreviewed Studio model";
        const auto *bytes = assets->find(name);
        if (!bytes || (expected != cyclerAssets.end() && bytes->size() != expected->second.bytes))
            throw "Missing or truncated Studio model";
        world->studio.emplace_back(name, *bytes);
        index = world->studioIndex(name);
    }
    ++world->studioModel(index).registrations;
    return index;
}
inline unsigned char *__cdecl loadAsset(const char *name, int *length) {
    if (length) *length = 0;
    auto *source = assets ? assets->find(name) : nullptr;
    if (!source) return nullptr;
    if (source == assets->find("maps/bzm_bigtree.nav")) ++assets->navReads;
    if (source == assets->find("BotChatter.db")) ++assets->chatterReads;
    if (source == assets->find("TestBotProfile.db") || source == assets->find("BotProfile.db")) ++assets->profileReads;
    auto copy = *source;
    if (length) *length = static_cast<int>(copy.size());
    copy.push_back(0);
    auto *start = copy.data();
    assets->outstanding.emplace(start, std::move(copy));
    return start;
}
inline void __cdecl freeAsset(void *buffer) {
    if (!buffer) return;
    if (!assets || assets->outstanding.erase(buffer) != 1) throw "Unexpected released resource";
    ++assets->returns;
}
inline int __cdecl assetSize(const char *name) {
    auto *source = assets ? assets->find(name) : nullptr;
    if (!source) return -1;
    if (source == assets->find("maps/bzm_bigtree.bsp")) ++assets->sizeQueries;
    return static_cast<int>(source->size());
}
inline Entity *__cdecl entityAt(int index) {
    if (!world || index < 0 || static_cast<unsigned>(index) >= world->entities.size()) return nullptr;
    return &world->entities[index];
}

inline Entity *__cdecl findNamed(Entity *previous, const char *field, const char *value) {
    if (!field || !value || !*value) return nullptr;
    const int start = previous ? indexOf(previous) + 1 : 1;
    for (int index = start; index < world->globals.maxEntities; ++index) {
        auto &e = world->entities[index];
        if (e.free || !e.data) continue;
        const int name = !std::strcmp(field, "targetname") ? e.vars.targetName :
                         !std::strcmp(field, "classname") ? e.vars.className : 0;
        if (name && !std::strcmp(value, world->get(name))) return &e;
    }
    return nullptr;
}
inline void __cdecl setSize(Entity *e, const float *mins, const float *maxs) {
    if (!world || !world->setAbsBox || !e || !mins || !maxs) throw "Missing size parameters";
    auto &v = e->vars;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(mins[k]) || !std::isfinite(maxs[k]) || maxs[k] < mins[k]) throw "Invalid model size";
        v.mins[k] = mins[k];
        v.maxs[k] = maxs[k];
        v.size[k] = maxs[k] - mins[k];
    }
    world->setAbsBox(e);
    world->pendingRelinks.insert(indexOf(e));
}

inline void verifyNavigation(LoadNavigation load) {
    if (!assets || !load) throw "Missing native navigation service";
    auto *nav = assets->find("maps/bzm_bigtree.nav");
    if (!nav || nav->size() != 186453) throw "Missing navigation data";
    unsigned header[3]{}, areas = 0;
    unsigned short places = 0;
    std::memcpy(header, nav->data(), sizeof(header));
    std::memcpy(&places, nav->data() + 12, sizeof(places));
    std::memcpy(&areas, nav->data() + 14, sizeof(areas));
    if (header[0] != 0xfeedface || header[1] != 5 || places != 0 || areas != 362)
        throw "Unexpected map navigation layout";
    std::printf("Navigation: areas=%u file BSP=%u actual BSP=%u\n", areas, header[2],
                static_cast<unsigned>(assets->files.at("maps/bzm_bigtree.bsp").size()));
    const auto result = load();
    std::printf("Navigation: native result=%d loads=%u size checks=%u releases=%u\n",
                result, assets->navReads, assets->sizeQueries, assets->returns);
    if (result || assets->navReads != 1 || !assets->sizeQueries || !assets->outstanding.empty())
        throw "Native navigation did not complete";
    std::puts("Game DLL: original navigation load verified");
}

inline void applyKey(Key key, Entity &e, std::string &name, std::string &field, std::string &text) {
    KeyValue input{field == "classname" ? nullptr : name.data(), field.data(), text.data(), 0};
    key(&e, &input);
    if (input.handled != 1) throw "Native entity key not handled";
}

// Additional keys in the verified bzm_bigtree records. Keep BSP order when
// dispatching, including manager outputs with the same scheduled time.
inline bool triggerKey(const std::string &type, const std::string &name) {
    if (type == "trigger_camera") return name == "wait" || name == "acceleration" || name == "deceleration";
    if (type == "trigger_multiple") return name == "wait";
    if (type == "trigger_hurt") return name == "damagetype";
    if (type == "multi_manager") {
        static const std::set<std::string> outputs{
            "bat1", "bat2", "bat_snd1", "bat_snd2", "bat_snd3", "bat_snd4", "bat_snd5"
        };
        return outputs.count(name) != 0;
    }
    return false;
}

template<class T> inline T privateField(const Entity &e, size_t offset) {
    const auto &block = world->storage.at(indexOf(&e));
    const auto bytes = block.size() * sizeof(unsigned);
    if (!e.data || e.data != block.data() || offset > bytes || sizeof(T) > bytes - offset)
        throw "Unexpected entity private field";
    T result{};
    std::memcpy(&result, static_cast<const unsigned char *>(e.data) + offset, sizeof(T));
    return result;
}

inline void verifyManager(const Entity &e) {
    if (e.vars.solid || std::strcmp(world->get(e.vars.targetName), "mm_bat") || privateField<int>(e, 0x19c) != 7)
        throw "Native manager output count mismatch";
    const char *names[] = {"bat1", "bat_snd1", "bat2", "bat_snd2", "bat_snd3", "bat_snd4", "bat_snd5"};
    const float times[] = {0, 0, 0.25f, 0.25f, 0.5f, 0.75f, 1};
    for (size_t i = 0; i < 7; ++i) {
        const auto *target = world->get(privateField<int>(e, 0x1a8 + 4 * i));
        if (std::strcmp(target, names[i]) || privateField<float>(e, 0x1e8 + 4 * i) != times[i])
            throw "Native manager output order mismatch";
    }
}

#include "game-ambient.hpp"
#include "game-lights.hpp"

template<class Module>
inline void createMapEntities(const Module &module, const std::vector<unsigned char> &bsp,
                              Spawn spawn, Key key, DisposeEntity release, LoadNavigation load,
                              void (__cdecl *initBots)(), void (__cdecl *startWorld)(Spawn) = nullptr,
                              void (__cdecl *activateWorld)() = nullptr) {
    auto rows = parseEntities(bsp);
    if (!spawn || !key || !release || rows.size() != 124 || rows.front().name != "worldspawn")
        throw "Unexpected entity contract";
    world->globals.mapName = world->add("bzm_bigtree");
    world->loadBrushes(bsp);
    world->extent = world->globals.maxClients + 1;
    if (startWorld) {
        if (!activateWorld || initBots) throw "Conflicting world lifecycle";
        auto &v = world->entities[0].vars;
        v.model = world->add(world->brushes[0].name.c_str());
        v.modelIndex = 1;
        v.moveType = 7;
        v.solid = 4;
        world->globals.time = 1.0f;
    }
    std::set<unsigned> inlineModels;
    unsigned walls = 0, decorations = 0, zones = 0;
    unsigned cyclers = 0, trains = 0;
    unsigned cameras = 0, managers = 0, multiples = 0, hurts = 0, triggerKeys = 0;
    unsigned constructed = 0, started = 0, spawns = 0, keys = 0;
    std::set<std::string> classes;
    for (auto &row : rows) {
        const auto found = entitySizes.find(row.name);
        if (found == entitySizes.end()) throw "Unreviewed entity class";
        classes.insert(row.name);
        auto &e = constructed ? world->nextEntity() : world->entities[0];
        if (!constructed) { e.free = 0; e.serial = 1; }
        std::string classKey = "classname";
        applyKey(key, e, row.name, classKey, row.name);
        if (row.name != world->get(e.vars.className)) throw "Class name did not round trip";
        ++keys;
        world->constructing = &e;
        world->expected = found->second;
        module.template exported<CreateEntity>(row.name.c_str())(&e.vars);
        world->constructing = nullptr;
        if (!e.data || e.vars.owner != &e) throw "Missing original entity";
        Variables *attached = nullptr;
        std::memcpy(&attached, static_cast<char *>(e.data) + 4, sizeof(attached));
        if (attached != &e.vars) throw "Entity back reference missing";
        ++constructed;
        if (row.name == "light" || row.name == "light_environment") {
            spawnLight(e, row, key, spawn, keys);
            continue;
        }
        for (auto &[name, value] : row.fields) {
            const bool extra = triggerKey(row.name, name);
            const bool trainKey = row.name == "func_train" && (name == "model_ex" || name == "volume");
            if (!extra && !trainKey && !commonKeys.count(name) &&
                !(row.name == "worldspawn" && (name == "MaxRange" || name == "skyname"))) continue;
            applyKey(key, e, row.name, name, value);
            if (extra) ++triggerKeys;
            ++keys;
        }
        if (row.name == "worldspawn") {
            if (startWorld) startWorld(spawn);
            continue;
        }
        if (row.name == "ambient_generic") {
            spawnAmbient(e, row, key, spawn, keys);
            continue;
        }
        const auto model = world->get(e.vars.model);
        if (*model == '*' && !inlineModels.insert(world->brushNumber(model)).second)
            throw "Repeated inline model";
        if (row.name == "func_train") {
            const auto alternate = world->get(privateField<int>(e, 0x1c0));
            if (std::strcmp(alternate, "models/bat_witch.mdl") || e.vars.speed != 650 ||
                std::abs(privateField<float>(e, 0x1a0) - 0.85f) > 0.00001f)
                throw "Invalid train parameters";
            auto *start = findNamed(nullptr, "targetname", "bat1");
            if (!start || std::strcmp(world->get(start->vars.className), "path_corner") ||
                spawn(&e) != 0 || privateField<Variables *>(e, 0x1b0) != &start->vars ||
                e.vars.solid != 0 || e.vars.moveType != 7 || !world->pendingRelinks.count(indexOf(&e)) ||
                std::strcmp(world->get(e.vars.model), alternate) || e.vars.modelIndex != world->studioIndex(alternate))
                throw "Native train spawn mismatch";
            for (const float extent : e.vars.size) if (extent != 0) throw "Unexpected train width";
            ++trains;
            continue;
        }
        if (row.name == "cycler_sprite") {
            const auto previous = world->studioIndex(model);
            const auto requests = previous ? world->studioModel(previous).registrations : 0u;
            if (spawn(&e) != 0) throw "Native Studio spawn failed";
            const auto &v = e.vars;
            const auto &entry = world->studioModel(v.modelIndex);
            if (entry.name != model || world->get(v.model) != model || (previous && previous != v.modelIndex) ||
                entry.registrations != requests + 1 || entry.assignments != entry.registrations ||
                entry.queries != entry.registrations || entry.frames != 1 ||
                v.moveType != 0 || v.solid != 3 || v.takeDamage != 1 ||
                std::abs(v.nextThink - (world->globals.time + 0.1f)) > 0.00001f ||
                privateField<float>(e, 0x108) != 0) throw "Native Studio state mismatch";
            for (unsigned k = 0; k < 3; ++k)
                if (v.lower[k] != v.origin[k] + entry.mins[k] - 1 ||
                    v.upper[k] != v.origin[k] + entry.maxs[k] + 1) throw "Native Studio bounds mismatch";
            ++cyclers;
            continue;
        }
        const bool wall = row.name == "func_wall";
        const bool safety = row.name == "func_zombie_safetyzone";
        const bool multiple = row.name == "trigger_multiple";
        const bool hurt = row.name == "trigger_hurt";
        const bool trigger = safety || multiple || hurt;
        if (wall || row.name == "func_illusionary" || (trigger && world->canReadCVar)) {
            const auto index = world->brushNumber(model);
            const auto &brush = world->brushes[index];
            const auto &v = e.vars;
            const auto assigned = world->assignedBrushes;
            if (spawn(&e) != 0 || world->assignedBrushes != assigned + 1 ||
                v.modelIndex != static_cast<short>(index + 1) || world->get(v.model) != model ||
                v.moveType != (wall ? 7 : 0) || v.solid != (wall ? 4 : trigger ? 1 : 0))
                throw "Native brush spawn mismatch";
            for (unsigned k = 0; k < 3; ++k) {
                if (v.angles[k] != 0 || v.mins[k] != brush.mins[k] || v.maxs[k] != brush.maxs[k] ||
                    v.size[k] != brush.maxs[k] - brush.mins[k] ||
                    v.lower[k] != v.origin[k] + brush.mins[k] - 1 ||
                    v.upper[k] != v.origin[k] + brush.maxs[k] + 1) throw "Native brush bounds mismatch";
            }
            if (multiple) {
                if (index != 33 || !(v.effects & 0x80) || privateField<float>(e, 0x128) != 30 ||
                    std::strcmp(world->get(v.target), "mm_bat")) throw "Native repeating trigger mismatch";
                ++multiples;
            } else if (hurt) {
                if (index != 36 || v.damage != 32000 || privateField<int>(e, 0x194) != 4 ||
                    !world->pendingRelinks.count(indexOf(&e))) throw "Native damage trigger mismatch";
                ++hurts;
            } else if (wall) ++walls;
            else if (safety) ++zones;
            else ++decorations;
            continue;
        }
        if (row.name == "trigger_camera") {
            if (privateField<float>(e, 0x120) != 60 || privateField<float>(e, 0x138) != 500 ||
                privateField<float>(e, 0x13c) != 500) throw "Native camera settings mismatch";
            if (spawn(&e) != 0 || e.vars.moveType != 8 || e.vars.solid ||
                e.vars.renderMode != 2 || e.vars.renderAmount != 0) throw "Native camera spawn mismatch";
            ++cameras;
            continue;
        }
        if (row.name == "multi_manager") {
            if (spawn(&e) != 0) throw "Native manager spawn failed";
            verifyManager(e);
            ++managers;
            continue;
        }
        const bool point = row.name == "info_player_start" || row.name == "info_player_deathmatch";
        if (!point && row.name != "info_target" && row.name != "path_corner") continue;
        if (spawn(&e) != 0 || e.vars.solid) throw "Native point did not spawn";
        for (unsigned k = 0; k < 3; ++k) {
            if (e.vars.lower[k] != e.vars.origin[k] - 1 || e.vars.upper[k] != e.vars.origin[k] + 1)
                throw "Unexpected native point bounds";
        }
        ++started;
        if (!point) continue;
        ++spawns;
        const bool first = row.name == "info_player_start";
        if (first) world->initialStart = e.vars;
        if (e.vars.origin[0] != (first ? -384 : 304) || e.vars.origin[1] != (first ? 1344 : 1056) ||
            e.vars.origin[2] != 256 || e.vars.angles[1] != 270) throw "Unexpected spawn coordinates";
        std::printf("Game DLL: %s origin=%.0f %.0f %.0f yaw=%.0f\n", row.name.c_str(),
            e.vars.origin[0], e.vars.origin[1], e.vars.origin[2], e.vars.angles[1]);
    }
    std::printf("Game DLL: classes=%u constructed=%u keys=%u native point spawns=%u\n",
        static_cast<unsigned>(classes.size()), constructed, keys, started);
    if (constructed != 124 || spawns != 2 || started != 9 || classes.size() != entitySizes.size())
        throw "Incomplete entity pass";
    if (inlineModels.size() != world->brushes.size() - 1 || walls != 3 || decorations != 28 ||
        zones != (world->canReadCVar ? 2u : 0u)) throw "Incomplete native brush pass";
    std::printf("Game DLL: inline models=%u walls=%u illusionary=%u safety zones=%u bounds verified\n",
                static_cast<unsigned>(inlineModels.size()), walls, decorations, zones);
    if (cameras != 1 || managers != 1 || triggerKeys != 12 ||
        multiples != (world->canReadCVar ? 1u : 0u) || hurts != (world->canReadCVar ? 1u : 0u))
        throw "Incomplete trigger pass";
    std::printf("Game DLL: camera=%u manager=%u multiple=%u hurt=%u trigger keys=%u\n",
                cameras, managers, multiples, hurts, triggerKeys);
    if (cyclers != 37) throw "Incomplete Studio pass";
    unsigned cyclerModels = 0;
    for (const auto &[name, expected] : cyclerAssets) {
        const auto &entry = world->studioModel(world->studioIndex(name.c_str()));
        if (entry.registrations != expected.references || entry.assignments != expected.references ||
            entry.queries != expected.references) throw "Studio model reference count mismatch";
        ++cyclerModels;
    }
    std::printf("Game DLL: cycler_sprite=%u Studio models=%u frame queries verified\n",
                cyclers, cyclerModels);
    if (world->entities[0].vars.speed != 25000) throw "Native MaxRange not set";
    verifyLights();
    verifyAmbient();
    const auto &bat = world->studioModel(world->studioIndex("models/bat_witch.mdl"));
    if (trains != 2 || bat.registrations != 2 || bat.assignments != 2 || keys != 783)
        throw "Native train counts or map keys incomplete";
    std::printf("Game DLL: non-world spawns=123 trains=2 world_spawn=%d\n", startWorld ? 1 : 0);
    if (initBots) {
        std::puts("Game DLL: starting native BOT manager");
        initBots();
        if (!assets || !assets->chatterReads || !assets->profileReads || !assets->outstanding.empty())
            throw "Incomplete BOT configuration lifecycle";
        std::puts("Game DLL: native BOT manager returned and released configuration");
    }
    if (activateWorld) activateWorld();
    else verifyNavigation(load);
    unsigned released = 0;
    for (auto &e : world->entities) if (e.data) {
        release(&e);
        world->pendingRelinks.erase(indexOf(&e));
        e.data = nullptr;
        e.free = 1;
        ++released;
    }
    if (released != static_cast<unsigned>(world->extent - world->globals.maxClients))
        throw "Entity cleanup mismatch";
    if (startWorld) std::printf("World: released=%u BSP=%u\n", released, constructed);
    std::puts("Game DLL: verified 124 entities and nine point spawns");
}
} // namespace Game2012
