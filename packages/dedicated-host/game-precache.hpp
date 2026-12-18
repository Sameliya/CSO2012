#pragma once

#include "game-entities.hpp"

// Include outside namespace Game2012 next to game-services.hpp.
// StudioModel must also have a default constructor for sprite metadata.
// In the game-world branch only, scope Game2012::Precache::Session cache(fs)
// across query(). Call Precache::bind(engine) from MapSession::connect(),
// then Precache::active->finishWorld() on successful worldspawn and
// Precache::active->report() at the end of the map check.

// Engine callbacks used while loading the verified local world. The four
// resource tables have independent, case-insensitive indices. Only event
// scripts retain their original bytes. Other files are read through the
// mounted VFileSystem009, reduced to server metadata and closed immediately.
namespace Game2012::Precache {
using Bytes = std::vector<unsigned char>;
struct Session;
inline Session *active = nullptr;

inline std::string canonical(const char *input) {
    if (!input) throw "Missing precache name";
    size_t n = 0;
    while (n < 192 && input[n]) ++n;
    if (!n || n == 192) throw "Unexpected precache name length";
    std::string path(input, n);
    for (auto &c : path) {
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (path.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./ -") != std::string::npos ||
        path.front() == '/' || path.front() == '.' || path.find("..") != std::string::npos ||
        path.find("/.") != std::string::npos || path.find("//") != std::string::npos)
        throw "Invalid archive resource name";
    return path;
}
inline bool ends(const std::string &path, const char *suffix) {
    const auto n = std::strlen(suffix);
    return path.size() > n && path.compare(path.size() - n, n, suffix) == 0;
}

// hw.dll uses dedicated server geometry for these model classes. Preserve
// the requested model name as the public index key, even for shared geometry.
inline std::string serverModel(const std::string &path) {
    if (path.rfind("models/monster/", 0) == 0) return "models/monster/dedi-" + path.substr(15);
    if (path.rfind("models/player/player", 0) == 0) return path;
    const auto zombie = path.find("zombi_");
    if (zombie != std::string::npos) {
        const auto end = path.find('/', zombie);
        if (end != std::string::npos) return path.substr(0, end) + "-dedi.mdl";
    }
    for (const char *female : {"/choijiyoon", "/criss", "/jennifer", "/natasha", "/ritsuka", "/yuri"})
        if (path.find(female) != std::string::npos) return "models/player/woman_dedi.mdl";
    if (path.rfind("models/player", 0) == 0) return "models/player.mdl";
    if (path.find("/v_") != std::string::npos) return "models/v_mp5.mdl";
    if (path.find("/w_") != std::string::npos) return "models/w_mp5.mdl";
    if (path.find("/p_") != std::string::npos) return "models/p_mp5.mdl";
    return path;
}

inline StudioModel sprite(const std::string &name, const Bytes &b) {
    // Same IDSP v2 header as the HUD. Only the outer frame count is queried
    // by the game. No frame pixels or animation internals are passed to it.
    int header[10]{};
    if (b.size() < 830 || std::memcmp(b.data(), "IDSP", 4)) throw "Invalid world sprite header";
    std::memcpy(header, b.data(), sizeof(header));
    if (header[1] != 2 || header[3] < 0 || header[3] > 3 || header[5] < 1 || header[5] > 4096 ||
        header[6] < 1 || header[6] > 4096 || header[7] < 1 || header[7] > 4096 ||
        b[40] != 0 || b[41] != 1 || static_cast<size_t>(header[7]) > (b.size() - 810) / 21)
        throw "Unexpected world sprite format";
    StudioModel out{};
    out.name = name;
    out.frames = header[7];
    for (unsigned k = 0; k < 3; ++k) {
        out.maxs[k] = static_cast<float>(header[k == 2 ? 6 : 5]) * 0.5f;
        out.mins[k] = -out.maxs[k];
    }
    return out;
}

struct Session {
    std::function<bool(const std::string &, Bytes &)> read;
    std::map<std::string, StudioModel> geometry;
    std::map<std::string, int> sounds, generic, events;
    std::map<int, Bytes> scripts;
    std::set<std::string> unavailable, missingModels, missingEvents;
    unsigned originalModels = 0;
    unsigned models = 0, sprites = 0, sharedModels = 0, soundRequests = 0, scriptBytes = 0;
    bool mapEntities = false;

    template<class FS> explicit Session(FS *fs) {
        if (!fs || active) throw "Invalid precache session";
        read = [fs](const std::string &path, Bytes &out) {
            if (assets) if (const auto *existing = assets->find(path.c_str())) {
                out = *existing;
                return true;
            }
            auto *file = fs->open(path.c_str(), "rb", nullptr);
            if (!file) return false;
            struct Close { FS *fs; void *file; ~Close() { fs->close(file); } } close{fs, file};
            const unsigned size = fs->sizeByHandle(file);
            if (size > 16u * 1024 * 1024) throw "Oversized world resource";
            out.resize(size);
            const int length = static_cast<int>(size);
            if (size && fs->read(out.data(), length, file) != length) throw "Short world resource read";
            return true;
        };
        active = this;
    }
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
    ~Session() { active = nullptr; }

    void note(const std::string &name) {
        if (unavailable.emplace(name).second && unavailable.size() <= 20)
            std::printf("World precache: unavailable %s\n", name.c_str());
    }
    void finishWorld() { mapEntities = true; }
    void report() const {
        std::printf("World precache: models=%u sprites=%u shared=%u original=%u geometry=%u modelMiss=%u\n",
            models, sprites, sharedModels, originalModels, static_cast<unsigned>(geometry.size()),
            static_cast<unsigned>(missingModels.size()));
        std::printf("World precache: sounds=%u requests=%u generic=%u events=%u bytes=%u eventMiss=%u unavailable=%u\n",
            static_cast<unsigned>(sounds.size()), soundRequests, static_cast<unsigned>(generic.size()),
            static_cast<unsigned>(events.size()), scriptBytes, static_cast<unsigned>(missingEvents.size()),
            static_cast<unsigned>(unavailable.size()));
    }
};

inline int __cdecl modelIndex(const char *name) {
    if (!world) throw "No model table";
    if (!name || !*name) return 0;
    if (*name == '*') return static_cast<int>(world->brushNumber(name)) + 1;
    const auto path = canonical(name);
    if (path == "maps/bzm_bigtree.bsp" && path == world->brushes[0].name) return 1;
    return world->studioIndex(path.c_str());
}
inline int __cdecl model(const char *name) {
    if (!active || !world || !name) throw "No world precache";
    if (*name == '!') ++name;
    if (const int found = modelIndex(name)) {
        if (static_cast<size_t>(found) > world->brushes.size()) ++world->studioModel(found).registrations;
        return found;
    }
    const auto path = canonical(name);
    const bool isSprite = ends(path, ".spr") && (path.rfind("sprites/", 0) == 0 || path.rfind("sprite/", 0) == 0);
    if (!isSprite && (!ends(path, ".mdl") || path.rfind("models/", 0) != 0)) throw "Unknown world model type";
    if (world->brushes.size() + world->studio.size() + 1 >= 0x52c) throw "World model table full";
    auto &cache = *active;
    auto source = isSprite ? path : serverModel(path);
    if (cache.missingModels.count(source)) return 0;
    auto it = cache.geometry.find(source);
    if (it == cache.geometry.end()) {
        Bytes bytes;
        // The retail package may omit the dedicated geometry variant.
        // Keep that distinction visible, and resolve the exact, same-build
        // model originally requested by the game when it is present.
        bool found = cache.read(source, bytes) && !bytes.empty();
        if (!found && source != path) {
            source = path;
            found = cache.read(path, bytes) && !bytes.empty();
            if (found) ++cache.originalModels;
        }
        if (!found) {
            cache.note(source);
            cache.missingModels.insert(source);
            return 0;
        }
        const auto expected = cyclerAssets.find(source);
        if (expected != cyclerAssets.end() && bytes.size() != expected->second.bytes)
            throw "Unexpected map Studio resource size";
        try {
            it = cache.geometry.emplace(source, isSprite ? sprite(source, bytes) :
                StudioModel(source, bytes, expected == cyclerAssets.end())).first;
        } catch (const char *) {
            std::printf("World precache: invalid model %s size=%u\n", source.c_str(), static_cast<unsigned>(bytes.size()));
            if (bytes.size() >= 244) {
                unsigned diagnostic[61]{};
                std::memcpy(diagnostic, bytes.data(), sizeof(diagnostic));
                std::printf("Studio: id=%08x version=%u declared=%u groups=%u offset=%u\n",
                    diagnostic[0],diagnostic[1],diagnostic[18],diagnostic[51],diagnostic[52]);
            }
            throw;
        }
    }
    auto &entry = world->studio.emplace_back(it->second);
    entry.name = path;
    ++entry.registrations;
    if (source != path) ++cache.sharedModels;
    if (isSprite) ++cache.sprites;
    else ++cache.models;
    return static_cast<int>(world->brushes.size() + world->studio.size());
}
inline int __cdecl frames(int index) {
    if (!world || index <= 0) throw "Invalid world frame query";
    if (static_cast<size_t>(index) <= world->brushes.size()) return 1;
    return modelFrames(index);
}

inline int __cdecl sound(const char *name) {
    if (!active) throw "No sound table";
    auto &cache = *active;
    const auto sample = canonical(name);
    if (!ends(sample, ".wav") || sample.rfind("sound/", 0) == 0) throw "Unknown sound type";
    ++cache.soundRequests;
    const auto [it, inserted] = cache.sounds.emplace(sample, static_cast<int>(cache.sounds.size()) + 1);
    const int id = it->second;
    const auto path = "sound/" + sample;
    if (inserted) {
        if (id >= 0x400) throw "World sound table full";
        Bytes bytes;
        if (!cache.read(path, bytes)) cache.note(path);
        else if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) ||
                 std::memcmp(bytes.data() + 8, "WAVE", 4)) throw "Invalid world WAV";
    }
    // Keep the fixed BSP audit independent of the earlier game sounds, but
    // give its events the same global indices as all other sound requests.
    if (cache.mapEntities && sample.rfind("ambience/", 0) == 0) {
        ++ambience.precaches;
        ambience.samples.emplace(ambientName(sample.c_str()), id);
        if (cache.unavailable.count(path)) ambience.unavailable.insert(id);
    }
    return id;
}
inline int __cdecl generic(const char *name) {
    if (!active) throw "No generic resource table";
    auto &cache = *active;
    const auto path = canonical(name);
    if (!(path.rfind("sprites/", 0) == 0 && ends(path, ".tga")) &&
        path != "maps/bzm_bigtree.txt" && path != "maps/default.txt") throw "Unknown generic world resource";
    const auto [it, inserted] = cache.generic.emplace(path, static_cast<int>(cache.generic.size()) + 1);
    if (inserted) {
        if (it->second >= 0x52c) throw "Generic resource table full";
        Bytes bytes;
        if (!cache.read(path, bytes) || bytes.empty()) cache.note(path);
    }
    return it->second;
}
inline unsigned short __cdecl event(int type, const char *name) {
    if (!active || type != 1) throw "Unsupported world event type";
    auto &cache = *active;
    const auto path = canonical(name);
    if (path.rfind("events/", 0) != 0 || !ends(path, ".sc")) throw "Unknown world event path";
    const auto found = cache.events.find(path);
    if (found != cache.events.end()) return static_cast<unsigned short>(found->second);
    if (cache.missingEvents.count(path)) return 0;
    if (cache.events.size() >= 255) throw "World event table full";
    Bytes bytes;
    if (!cache.read(path, bytes)) {
        cache.note(path);
        cache.missingEvents.insert(path);
        return 0;
    }
    if (bytes.size() > 16u * 1024 * 1024 - cache.scriptBytes) throw "World event buffers full";
    cache.scriptBytes += static_cast<unsigned>(bytes.size());
    const int id = static_cast<int>(cache.events.size()) + 1;
    cache.events.emplace(path, id);
    cache.scripts.emplace(id, std::move(bytes));
    return static_cast<unsigned short>(id);
}

inline int spawnWorld(Spawn spawn, Entity *e) {
    if (!active || !spawn || !e || indexOf(e) != 0 || active->mapEntities) throw "Invalid world precache phase";
    const int result = spawn(e);
    if (!result) active->finishWorld();
    return result;
}
template<class Engine> inline void bind(Engine &engine) {
    static_assert(sizeof(Engine) == 192 * sizeof(void *));
    if (!active) throw "No precache session to bind";
    auto install = [&](size_t slot, auto fn) {
        static_assert(sizeof(fn) == sizeof(void *));
        std::memcpy(reinterpret_cast<unsigned char *>(&engine) + slot * sizeof(fn), &fn, sizeof(fn));
    };
    install(0, &model);
    install(1, &sound);
    install(3, &modelIndex);
    install(4, &frames);
    install(114, &generic);
    install(124, &event);
}
} // namespace Game2012::Precache
