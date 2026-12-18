#pragma once

#include "game-entities.hpp"
#include "game-hulls.hpp"
#include "game-textures.hpp"
#include <cctype>
#include <memory>
#include <random>
#include <sstream>

// Isolated PM interface for the verified 32-bit game DLL. The engine runs one
// movement request at a time. No data from an unauthenticated socket is used.
namespace Game2012 {
struct MoveTrace {
    int allSolid, startSolid, inOpen, inWater;
    float fraction, end[3], normal[3], distance;
    int entity;
    float delta[3];
    int hitGroup;
};
static_assert(sizeof(MoveTrace) == 68 && offsetof(MoveTrace, entity) == 48);

struct MoveCommand {
    short interpolation;
    unsigned char ms, pad;
    float angles[3], forward, side, up;
    unsigned char light, spare;
    unsigned short buttons;
    unsigned char rest[20];
};
static_assert(sizeof(MoveCommand) == 52 && offsetof(MoveCommand, buttons) == 0x1e);
struct MoveParameters {
    float gravity = 800, stop = 100, maximum = 320, spectator = 500;
    float accelerate = 10, air = 10, water = 10, friction = 4, edge = 2, waterFriction = 1;
    float entGravity = 1, bounce = 1, step = 18, maximumVelocity = 2000, farPlane = 25000, wave = 0;
    int footsteps = 1;
    char sky[32] = "tdm";
    float roll = 2, rollSpeed = 200, skyValues[6]{};
};
static_assert(sizeof(MoveParameters) == 0x84);
using PositionCheck = int (__cdecl *)(float *, MoveTrace *);
using PlayerSweep = MoveTrace (__cdecl *)(float *, float *, int, int);
using MovementPrint = void (__cdecl *)(const char *, ...);

// Entity indices in PM traces address this compact list, not the edict pool.
struct PhysicalEntity {
    char name[32];
    int player;
    float origin[3];
    void *model, *studio;
    float mins[3],maxs[3];
    int info;
    float angles[3];
    int solid,skin,render;
    float frame;
    int sequence;
    unsigned char controller[4],blending[2],padding[2];
    int moveType,takeDamage,bloodDecal,team,character;
    int user[4];
    float number[4],vectors[4][3];
};
static_assert(sizeof(PhysicalEntity)==224 && offsetof(PhysicalEntity,info)==80);
struct Movement {
    int player, server, multiplayer;
    float time, dt;
    float forward[3], right[3], up[3], origin[3], angles[3], oldAngles[3];
    float velocity[3], direction[3], base[3], view[3];
    float duckTime;
    int ducking, stepTime, left;
    float fall, recoil[3], swimTime, nextAttack;
    int effects, flags, hull;
    float gravity, friction;
    int oldButtons;
    float waterJump;
    int dead, deadFlag, spectator, type, ground, waterLevel, waterType, wasInWater;
    char texture[256], material;
    unsigned char reserved[3];
    float maxSpeed, clientMax;
    unsigned char user[0x24c - 0x1fc];
    int physicsCount;
    PhysicalEntity physics[600];
    int ladders;
    unsigned char ladderInfo[64 * 224];
    int visible;
    unsigned char visibleInfo[600 * 224];
    MoveCommand command;
    int touchCount;
    MoveTrace touches[600];
    char info[256];
    MoveParameters *params;
    float mins[4][3], maxs[4][3];
    const char *(__cdecl *lookup)(const char *, const char *);
    void *particle;
    PositionCheck check;
    void *numbered;
    MovementPrint diagnostic, print;
    double (__cdecl *clock)();
    void (__cdecl *stuck)(int, MoveTrace *);
    int (__cdecl *contents)(float *, int *);
    int (__cdecl *trueContents)(float *);
    void *hullContents;
    PlayerSweep trace;
    void *traceLine;
    int (__cdecl *random)(int, int);
    float (__cdecl *randomFloat)(float, float);
    void *modelFunctions[4];
    decltype(&assetSize) size;
    unsigned char *(__cdecl *load)(const char *, int, int *);
    decltype(&freeAsset) release;
    char *(__cdecl *line)(unsigned char *, int, int *, char *, int);
    int run;
    void (__cdecl *sound)(int, const char *, float, float, int, int);
    const char *(__cdecl *traceTexture)(int, float *, float *);
    void *extended[4];
};
static_assert(sizeof(Movement) == 0x4f5cc && offsetof(Movement, hull) == 0xbc &&
    offsetof(Movement, origin) == 0x38 && offsetof(Movement, velocity) == 0x5c &&
    offsetof(Movement, ground) == 0xe0 && offsetof(Movement, maxSpeed) == 0x1f4 &&
    offsetof(Movement, physicsCount) == 0x24c && offsetof(Movement, command) == 0x45458 &&
    offsetof(Movement, touchCount) == 0x4548c && offsetof(Movement, params) == 0x4f4f0 &&
    offsetof(Movement, lookup) == 0x4f554 && offsetof(Movement, check) == 0x4f55c &&
    offsetof(Movement, trace) == 0x4f580 && offsetof(Movement, size) == 0x4f5a0 &&
    offsetof(Movement, traceTexture) == 0x4f5b8);

using MovePlayer = void (__cdecl *)(Movement *, int);
using MoveInit = void (__cdecl *)(Movement *);
using MaterialType = char (__cdecl *)(char *);
struct Physics;
inline Physics *physics = nullptr;
struct Physics {
    std::unique_ptr<Movement> move = std::make_unique<Movement>();
    MoveParameters params;
    void (*onSound)(int,const char *,float,float,int,int)=nullptr;
    void (*players)(const float *,const float *,int,int,MoveTrace &)=nullptr;
    std::unique_ptr<MapHulls> map;
    std::unique_ptr<MapTextures> surfaces;
    std::mt19937 generator{20121217};
    void prepareMap(const std::vector<unsigned char> &bsp) {
        map = std::make_unique<MapHulls>(bsp);
        surfaces = std::make_unique<MapTextures>(bsp);
    }
    unsigned fileReads = 0, lines = 0, traces = 0, contents = 0, checks = 0;
    unsigned sounds = 0, errors = 0, textures = 0, stuck = 0;
    Physics() { physics = this; }
    ~Physics() { physics = nullptr; }

    static unsigned char *__cdecl load(const char *name, int group, int *size) {
        if (name && group == 5 && !_stricmp(name, "sound/materials.txt")) ++physics->fileReads;
        return loadAsset(name, size);
    }
    static char *__cdecl read(unsigned char *bytes, int size, int *at, char *out, int capacity) {
        if (!bytes || !at || *at < 0 || *at >= size || !out || capacity < 2) return nullptr;
        int used = 0;
        while (*at < size && used < capacity - 1) {
            char c = static_cast<char>(bytes[(*at)++]);
            out[used++] = c;
            if (c == '\n') break;
        }
        out[used] = 0;
        ++physics->lines;
        return out;
    }
    static MoveTrace __cdecl sweep(float *from, float *to, int flags, int skip) {
        ++physics->traces;
        const auto contact = physics->map->trace(from, to, physics->move->hull);
        MoveTrace result{};
        result.fraction = contact.fraction;
        result.allSolid = contact.allSolid;
        result.startSolid = contact.startSolid;
        result.inOpen = !result.allSolid;
        result.entity = contact.entity;
        result.distance = contact.distance;
        std::memcpy(result.normal, contact.normal, sizeof(result.normal));
        std::memcpy(result.end, contact.end, sizeof(result.end));
        if (physics->players && !result.startSolid && !(flags&9))
            physics->players(from,to,physics->move->hull,skip,result);
        return result;
    }
    static int __cdecl check(float *point, MoveTrace *trace) {
        ++physics->checks;
        auto result = sweep(point, point, 0, -1);
        if (trace) *trace = result;
        return result.startSolid ? result.entity : -1;
    }
    static int __cdecl point(float *position, int *actual) {
        ++physics->contents;
        const int value = physics->map->contents(position);
        if (actual) *actual = value;
        return value;
    }
    static void __cdecl diagnostic(const char *, ...) { ++physics->errors; }
    static const char *__cdecl info(const char *, const char *) { return ""; } // no modifiers in the empty test world
    static void __cdecl sound(int channel,const char *name,float volume,float attenuation,int flags,int pitch) {
        ++physics->sounds;
        if (physics->onSound) physics->onSound(channel,name,volume,attenuation,flags,pitch);
    }
    static const char *__cdecl material(int, float *start, float *end) {
        const auto name = physics->surfaces->trace(start, end);
        if (name) ++physics->textures;
        return name;
    }
    void configure() {
        auto &m = *move;
        m.size = assetSize;
        m.load = load;
        m.release = freeAsset;
        m.line = read;
        m.params = &params;
        m.lookup = info;
        m.check = check;
        m.trace = sweep;
        m.contents = point;
        m.trueContents = [](float *at) { return point(at, nullptr); };
        m.diagnostic = m.print = diagnostic;
        m.clock = []() -> double { return physics->move->time; };
        m.stuck = [](int, MoveTrace *) { ++physics->stuck; };
        m.random = [](int a, int b) { return std::uniform_int_distribution<int>(a,b)(physics->generator); };
        m.randomFloat = [](float a, float b) { return std::uniform_real_distribution<float>(a,b)(physics->generator); };
        m.sound = sound;
        m.traceTexture = material;
        m.run = 1;
        const float sizes[4][3] = {{16,16,36}, {16,16,18}, {0,0,0}, {32,32,32}};
        for (int hull = 0; hull < 4; ++hull) for (int axis = 0; axis < 3; ++axis) {
            m.mins[hull][axis] = -sizes[hull][axis];
            m.maxs[hull][axis] = sizes[hull][axis];
        }
    }
    void initialize(MoveInit init, MaterialType type) {
        const auto *source = assets->find("sound/materials.txt");
        if (!source || !init || !type) throw "Missing movement resources";
        configure();
        const auto previous = assets->returns;
        init(move.get());
        if (!lines || !fileReads || previous + 1 != assets->returns || !assets->outstanding.empty())
            throw "Material file lifecycle incomplete";
        std::istringstream input(std::string(source->begin(), source->end()));
        std::string line;
        unsigned matched = 0;
        std::set<char> types;
        while (std::getline(input, line)) {
            std::istringstream fields(line);
            std::string code, texture;
            if (!(fields >> code >> texture) || code.size() != 1 || !std::isalpha(static_cast<unsigned char>(code[0])) ||
                texture.size() > 16 || code[0] == 'C') continue;
            if (type(texture.data()) == std::toupper(static_cast<unsigned char>(code[0]))) {
                ++matched;
                types.insert(code[0]);
            }
        }
        char absent[] = "NO_SURFACE_79318";
        if (matched < 5 || types.size() < 2 || type(absent) != 'C') throw "Insufficient native material matches";
        std::printf("PM: native material lines=%u matched=%u categories=%u\n", lines, matched, static_cast<unsigned>(types.size()));
    }

    void verify(MovePlayer simulate, const std::vector<unsigned char> &bsp) {
        if (!simulate) throw "Missing PM_Move";
        prepareMap(bsp);
        traces = contents = checks = sounds = textures = errors = stuck = 0;
        auto &m = *move;
        const auto &first = world->initialStart;
        if (!first.className || std::strcmp(world->get(first.className),"info_player_start"))
            throw "Missing player start";
        auto reset = [&]() {
            std::memset(&m, 0, sizeof(m));
            configure();
            std::memcpy(m.origin, first.origin, sizeof(m.origin));
            m.server = m.multiplayer = 1;
            m.dt = 0.010f;
            m.type = 3;
            m.ground = -1;
            m.waterType = -1;
            m.maxSpeed = params.maximum;
            m.friction = m.gravity = 1;
            m.view[2] = 17;
            m.physicsCount = 1;
            m.command.ms = 10;
        };
        unsigned ticks = 0;
        auto step = [&](float forward = 0, unsigned short buttons = 0) {
            m.command.forward = forward;
            m.command.buttons = buttons;
            m.time += 0.010f;
            simulate(&m, 1);
            ++ticks;
            if (!std::isfinite(m.origin[0]) || !std::isfinite(m.origin[1]) || !std::isfinite(m.origin[2]) ||
                m.server != 1 || m.touchCount < 0 || m.touchCount > 600 || std::abs(m.dt - 0.01f) > 0.0001f)
                throw "Invalid native movement result";
        };
        reset();
        step();
        std::printf("PM: free fall z=%.3f vz=%.3f\n", m.origin[2], m.velocity[2]);
        if (std::abs(m.origin[2] - 255.96f) > 0.001f || std::abs(m.velocity[2] + 8) > 0.001f ||
            m.ground != -1 || m.touchCount) throw "Free fall mismatch";
        reset();
        step(100);
        std::printf("PM: forward dx=%.3f vx=%.3f\n", m.origin[0] - first.origin[0], m.velocity[0]);
        if (std::abs(m.origin[0] - first.origin[0] - 0.1f) > 0.001f ||
            std::abs(m.velocity[0] - 10) > 0.001f) throw "Air acceleration mismatch";
        reset();
        m.command.angles[1] = first.angles[1];
        for (int k = 0; k < 100; ++k) step();
        const float floor = m.origin[2];
        std::printf("PM: floor center=%.3f entity=%d flags=%d\n", floor, m.ground, m.flags);
        if (m.ground != 0 || !(m.flags & 0x200) || std::abs(floor - 228) > 2) throw "No landing";
        float highest = floor;
        for (int k = 0; k < 110; ++k) {
            step(0, k == 0 ? 2 : 0);
            highest = (std::max)(highest, m.origin[2]);
        }
        std::printf("PM: jump height=%.3f landing=%.3f\n", highest - floor, m.origin[2]);
        if (highest < floor + 30 || highest > floor + 90 || m.ground != 0 ||
            std::abs(m.origin[2] - floor) > 2) throw "Jump verification failed";
        for (int k = 0; k < 110; ++k) step(215);
        const float stop = m.origin[1];
        for (int k = 0; k < 50; ++k) step(215);
        std::printf("PM: wall y=%.3f final=%.3f textures=%u sound events=%u diagnostics=%u\n",
                    stop, m.origin[1], textures, sounds, errors);
        if (stop < 1231 || stop > 1236 || std::abs(stop - m.origin[1]) > 0.1f ||
            !traces || !contents || !checks || stuck || errors) throw "Wall collision verification failed";
        std::printf("PM: native movement verified steps=%u traces=%u positions=%u contents=%u\n",
                    ticks, traces, checks, contents);
    }
};
} // namespace Game2012
