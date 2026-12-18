#pragma once

// Included by game-entities.hpp inside namespace Game2012, after applyKey.
// These two callbacks take byte offsets. indexOf and entityAt use ordinals.
inline Entity *__cdecl fromOffset(int offset) {
    constexpr int stride = static_cast<int>(sizeof(Entity));
    if (!world || offset < 0 || offset % stride) throw "Invalid entity byte offset";
    auto *e = entityAt(offset / stride);
    if (!e) throw "Entity offset outside map";
    return e;
}
inline int __cdecl entityOffset(const Entity *e) {
    if (!world || !e) throw "Missing offset entity";
    return indexOf(e) * static_cast<int>(sizeof(Entity));
}

inline void __cdecl makeVectors(const float *angles) {
    if (!world || !angles) throw "Missing map orientation";
    constexpr double radians = 0.017453292519943295;
    float a[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(angles[i])) throw "Invalid map orientation";
        a[i] = static_cast<float>(angles[i] * radians);
    }
    const float cp = std::cos(a[0]), sp = std::sin(a[0]);
    const float cy = std::cos(a[1]), sy = std::sin(a[1]);
    const float cr = std::cos(a[2]), sr = std::sin(a[2]);
    // The global block stores forward, up, right in that order.
    const float directions[9] = {
        cp * cy, cp * sy, -sp,
        cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp,
        cr * sy - sr * sp * cy, -cr * cy - sr * sp * sy, -sr * cp
    };
    static_assert(offsetof(Globals, beforeLimits) == 0x20);
    std::memcpy(world->globals.beforeLimits + 8, directions, sizeof(directions));
}

inline void __cdecl removeEntity(Entity *e) {
    if (!world || !e || indexOf(e) <= world->globals.maxClients ||
        e->free || !e->data || e->vars.owner != e || e->vars.targetName)
        throw "Unexpected map entity removal";
    const char *name = world->get(e->vars.className);
    if (std::strcmp(name, "light") && std::strcmp(name, "light_environment"))
        throw "Unreviewed removal request";
    // There is no slot reuse in this fixed map pass. Keep the object and its
    // classname valid until the single OnFreeEntPrivateData pass at teardown.
    world->pendingRelinks.erase(indexOf(e));
    e->free = 1;
    ++e->serial;
}

inline void spawnLight(Entity &e, Record &row, Key key, Spawn spawn, unsigned &keys) {
    const bool sky = row.name == "light_environment";
    if ((!sky && row.name != "light") || !key || !spawn || e.free || !e.data || e.vars.targetName ||
        fromOffset(entityOffset(&e)) != &e) throw "Invalid light entity";
    const auto before = keys;
    bool skipped = false, pitch = false;
    for (auto &[name, value] : row.fields) {
        if (!sky && name == "_light") {
            KeyValue field{row.name.data(), name.data(), value.data(), 0};
            key(&e, &field);
            if (field.handled || skipped) throw "Unexpected light brightness handler";
            skipped = true;
            continue;
        }
        applyKey(key, e, row.name, name, value);
        ++keys;
        if (sky && name == "pitch") {
            if (e.vars.angles[0] != -60) throw "Environment pitch mismatch";
            pitch = true;
        }
    }
    if (sky) {
        if (keys - before != 4 || !pitch || e.vars.angles[0] != 0 ||
            e.vars.angles[1] != 180 || e.vars.angles[2] != 0) throw "Environment angles mismatch";
    } else if (keys - before != 1 || !skipped) throw "Point light field mismatch";
    const auto serial = e.serial;
    if (spawn(&e) != 0 || !e.free || e.serial != serial + 1 || !e.data)
        throw "Native light did not request removal";
    if (sky) {
        float axes[9]{};
        std::memcpy(axes, world->globals.beforeLimits + 8, sizeof(axes));
        const float expected[9] = {-1,0,0, 0,0,1, 0,1,0};
        for (unsigned i = 0; i < 9; ++i)
            if (!std::isfinite(axes[i]) || std::abs(axes[i] - expected[i]) > 0.00001f)
                throw "Native light direction mismatch";
    }
}

inline void verifyLights() {
    unsigned pointCount = 0, skyCount = 0;
    for (auto &e : world->entities) {
        if (!e.vars.className) continue;
        const char *name = world->get(e.vars.className);
        if (!std::strcmp(name, "light")) ++pointCount;
        else if (!std::strcmp(name, "light_environment")) ++skyCount;
        else continue;
        if (!e.free || e.serial != 2 || !e.data) throw "Light lifecycle mismatch";
    }
    if (pointCount != 2 || skyCount != 1) throw "Incomplete native light pass";
    std::puts("Game DLL: point lights=2 environment=1 ignored brightness=2 pending release=3");
}
