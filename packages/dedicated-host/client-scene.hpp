#pragma once

#include <array>
#include <cstddef>
#include <cstring>
#include <cmath>

// Per-view HUD scene. Remote players are listed by their real game slots.
// The public 2012 x86 client interface differs from stock Half-Life here.
namespace Client2012 {
struct Scene {
    struct PlayerInfo {
        int id;
        char *name;
        short ping;
        unsigned char local, spectator, loss, reserved[3];
        char *model;
        short top, bottom;
    };
    struct State {
        int type, number;
        float timestamp;
        int sequence;
        float origin[3], angles[3];
        unsigned char other[0xa4 - 0x28];
        int team, playerClass, health, spectator, weaponModel;
        unsigned char tail[0x154 - 0xb8];
    };
    struct Entity {
        int index, player;
        State baseline, previous, current;
        unsigned char history[0xb48 - 0x404];
        float origin[3], angles[3];
        unsigned char attachments[0xd28 - 0xb60];
        void *model;
        unsigned char tail[0xd4c - 0xd2c];
    };
    // HUD_UpdateClientData's input/output block, independent of cl_entity_t.
    struct ClientData {
        float origin[3]{}, angles[3]{};
        unsigned char weapons[8] = {1};
        float fov = 90.f;
    };
    static_assert(sizeof(void *) == 4 && sizeof(PlayerInfo) == 24);
    static_assert(offsetof(PlayerInfo, name) == 4 && offsetof(PlayerInfo, local) == 10);
    static_assert(offsetof(PlayerInfo, model) == 16 && offsetof(PlayerInfo, top) == 20);
    static_assert(sizeof(State) == 0x154 && offsetof(State, health) == 0xac);
    static_assert(sizeof(Entity) == 0xd4c && offsetof(Entity, current) == 0x2b0);
    static_assert(offsetof(Entity, origin) == 0xb48 && offsetof(Entity, model) == 0xd28);
    static_assert(sizeof(ClientData) == 0x24 && offsetof(ClientData, weapons) == 0x18 &&
                  offsetof(ClientData, fov) == 0x20);

    ClientData data{};
    Entity player{}, viewModel{};
    float time = 0.f, oldTime = 0.f;
    int maxClients = 1;
    float maxSpeed = 250.f, gravity = 800.f;
    unsigned infoReads = 0, localReads = 0, entityReads = 0, viewReads = 0, clockReads = 0;
    Scene() {
        setSeat(1);
        player.player = 1;
        player.current.health = 100;
        player.baseline = player.previous = player.current;
    }
    // Set before client initialization. The entity's player flag is separate
    // from its one-based slot, including when the first player has left.
    void setSeat(int seat) {
        if (seat<1 || seat>rosterSize) throw "Invalid HUD seat";
        player.index=player.baseline.number=player.previous.number=player.current.number=seat;
        if (maxClients<seat) maxClients=seat;
    }
    // A departing peer leaves a hole in the roster. The remaining human
    // and BOT keep their original indices and the same client limit.
    void setPresent(int index,bool present) {
        if (index<1 || index>rosterSize) throw "Invalid HUD roster index";
        absent[index-1]=!present;
    }
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;
    ~Scene() { if (activeScene == this) activeScene = nullptr; }

    // Also deliver native Health messages through the registered callback.
    // Updating the scene state alone deliberately does not drive the HUD.
    void frame(float seconds, int health) {
        if (!std::isfinite(seconds) || seconds < 0) throw "Invalid scene time";
        oldTime = seconds < time ? seconds : time;
        time = seconds;
        player.previous = player.current;
        player.current.timestamp = time;
        player.current.health = health;
        std::memcpy(player.current.origin, data.origin, sizeof(data.origin));
        std::memcpy(player.origin, data.origin, sizeof(data.origin));
        std::memcpy(player.current.angles, data.angles, sizeof(data.angles));
        std::memcpy(player.angles, data.angles, sizeof(data.angles));
    }

    void install(std::array<void *,180> &slots) {
        if (activeScene && activeScene != this) throw "Scene already installed on this thread";
        activeScene = this;
        auto bind = [&slots](size_t slot, auto fn) { slots.at(slot) = reinterpret_cast<void *>(fn); };
        bind(21, getPlayerInfo);
        bind(34, getAngles);
        bind(35, setAngles);
        bind(36, clientLimit);
        bind(46, clientSpeed);
        bind(50, isNoClip);
        bind(51, getLocalPlayer);
        bind(52, getViewModel);
        bind(53, getEntity);
        bind(54, clientTime);
        bind(57, pointContents);
        bind(58, waterEntity);
        bind(88, spectateOnly);
        bind(105, previousTime);
        bind(106, worldGravity);
    }

private:
    inline static thread_local Scene *activeScene = nullptr;
    static constexpr int rosterSize=12;
    char localName[16] = "Local";
    char roster[rosterSize][16] = {"Player01","Player02","Player03","Player04","Player05","Player06",
                                   "Player07","Player08","Player09","Player10","Player11","Player12"};
    bool absent[rosterSize]{};
    char modelName[64]{};
    static Scene &scene() {
        if (!activeScene) throw "HUD scene is unavailable";
        return *activeScene;
    }
    static void __cdecl getPlayerInfo(int index, PlayerInfo *out) {
        auto &s = scene();
        ++s.infoReads;
        if (!out) return;
        *out = {};
        if (index < 1 || index > s.maxClients || index > rosterSize || s.absent[index-1]) return;
        out->id = index;
        out->local = index == s.player.index;
        out->name = out->local ? s.localName : s.roster[index-1];
        out->model = s.modelName;
    }
    static void __cdecl getAngles(float *out) {
        if (out) std::memmove(out, scene().data.angles, sizeof(scene().data.angles));
    }
    static void __cdecl setAngles(const float *angles) {
        if (angles) std::memmove(scene().data.angles, angles, sizeof(scene().data.angles));
    }
    static int __cdecl clientLimit() { return scene().maxClients; }
    static float __cdecl clientSpeed() { return scene().maxSpeed; }
    static int __cdecl isNoClip() { return 0; }
    static Entity *__cdecl getLocalPlayer() {
        auto &s = scene();
        ++s.localReads;
        return &s.player;
    }
    static Entity *__cdecl getViewModel() {
        auto &s = scene();
        ++s.viewReads;
        return &s.viewModel;
    }
    static Entity *__cdecl getEntity(int index) {
        auto &s = scene();
        ++s.entityReads;
        return index == s.player.index ? &s.player : nullptr;
    }
    static float __cdecl clientTime() {
        auto &s = scene();
        ++s.clockReads;
        return s.time;
    }
    static int __cdecl pointContents(const float *, int *contents) {
        if (contents) *contents = -1; // CONTENTS_EMPTY
        return -1;
    }
    static int __cdecl waterEntity(const float *) { return -1; }
    static int __cdecl spectateOnly() { return 0; }
    static float __cdecl previousTime() { return scene().oldTime; }
    static float __cdecl worldGravity() { return scene().gravity; }
};
} // namespace Client2012
