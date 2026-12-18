#pragma once
// Included in the Game2012 namespace after the common entity callbacks.
// Only the local map is accepted. The module passes a temporary position,
// so an event owns its copy rather than retaining any game pointers.
struct AmbientEvent {
    int entity, sample, flags, pitch;
    float volume, attenuation;
    std::array<float, 3> position;
};

struct AmbientRegistry {
    std::map<std::string, int> samples;
    std::set<int> unavailable;
    std::vector<AmbientEvent> events;
    unsigned precaches = 0, spawns = 0, parameters = 0, deferred = 0;
};
inline AmbientRegistry ambience;

inline std::string ambientName(const char *name) {
    if (!name) throw "Missing ambient sample";
    std::string sample(name);
    for (auto &c : sample) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '\\') c = '/';
    }
    if (sample.size() < 14 || sample.size() > 128 || sample.compare(0, 9, "ambience/") ||
        sample.compare(sample.size() - 4, 4, ".wav") ||
        sample.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_", 9) != sample.size() - 4)
        throw "Unexpected giant tree sound name";
    return sample;
}

inline int __cdecl precacheSound(const char *name) {
    const auto sample = ambientName(name);
    ++ambience.precaches;
    const auto found = ambience.samples.find(sample);
    if (found != ambience.samples.end()) return found->second;
    const auto *data = assets ? assets->find(("sound/" + sample).c_str()) : nullptr;
    if (data && (data->size() < 12 || std::memcmp(data->data(), "RIFF", 4) ||
        std::memcmp(data->data() + 8, "WAVE", 4))) throw "Invalid giant tree WAV";
    const auto id = static_cast<int>(ambience.samples.size()) + 1;
    // An event name can be indexed even when the client NAR does not
    // contain the recording. Count and exclude missing audio from playback.
    if (!data) ambience.unavailable.insert(id);
    ambience.samples.emplace(sample, id);
    return id;
}

inline void __cdecl emitAmbient(Entity *e, const float *position, const char *sample, float volume,
                                float attenuation, int flags, int pitch) {
    if (!world || !e || !position) throw "Invalid ambient source";
    const auto number = indexOf(e);
    const auto sound = ambience.samples.find(ambientName(sample));
    if (e->free || !e->data || e->vars.owner != e || sound == ambience.samples.end() ||
        !std::isfinite(volume) || volume < 0 || volume > 1 || !std::isfinite(attenuation) ||
        pitch < 0 || pitch > 255) throw "Invalid ambient sound event";
    AmbientEvent event{number, sound->second, flags, pitch, volume, attenuation, {}};
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(position[i])) throw "Invalid ambient position";
        event.position[i] = position[i];
    }
    ambience.events.push_back(event);
}

inline void spawnAmbient(Entity &e, Record &row, Key key, Spawn spawn, unsigned &keys) {
    const std::string *sample = nullptr;
    bool fadeIn = false;
    int flags = 0;
    float health = 0;
    for (auto &[name, value] : row.fields) {
        if (name == "message") sample = &value;
        if (name == "spawnflags") flags = std::atoi(value.c_str());
        if (name == "health") health = std::strtof(value.c_str(), nullptr);
        if (name != "pitch" && name != "pitchstart" && name != "fadein" && name != "fadeout") continue;
        if (name == "fadein") fadeIn = true;
        applyKey(key, e, row.name, name, value);
        ++keys;
        ++ambience.parameters;
    }
    if (!sample || (flags != 2 && flags != 4 && flags != 36)) throw "Invalid giant tree ambient record";
    const auto previous = ambience.events.size();
    const auto registrations = ambience.precaches;
    if (spawn(&e) != 0 || e.vars.solid || e.vars.moveType || ambience.precaches != registrations + 1)
        throw "Native ambient spawn failed";
    const auto found = ambience.samples.find(ambientName(sample->c_str()));
    if (found == ambience.samples.end()) throw "Missing ambient precache";
    ++ambience.spawns;
    if (flags & 0x20) {
        if (ambience.events.size() != previous) throw "Deferred ambient sound started early";
        ++ambience.deferred;
        return;
    }
    if (ambience.events.size() != previous + 1) throw "Missing initial ambient event";
    const auto &event = ambience.events.back();
    if (event.entity != indexOf(&e) || event.sample != found->second || event.flags != 0x100 ||
        event.attenuation != (flags == 2 ? 2.0f : 1.25f) || event.pitch != 100 ||
        std::abs(event.volume - (fadeIn ? 0.0f : health * 0.1f)) > 0.001f ||
        !std::equal(event.position.begin(), event.position.end(), e.vars.origin))
        throw "Native ambient event disagrees with its BSP record";
}

inline void verifyAmbient() {
    if (ambience.spawns != 35 || ambience.parameters != 86 || ambience.precaches != 35 ||
        ambience.samples.size() != 21 || ambience.events.size() != 28 || ambience.deferred != 7)
        throw "Incomplete giant tree ambient callbacks";
    std::printf("Game DLL: ambient=%u keys=%u precaches=%u unique=%u initial=%u deferred=%u\n",
                ambience.spawns, ambience.parameters, ambience.precaches,
                static_cast<unsigned>(ambience.samples.size()), static_cast<unsigned>(ambience.events.size()),
                ambience.deferred);
    std::printf("Game DLL: ambient recordings available=%u missing=%u\n",
                static_cast<unsigned>(ambience.samples.size() - ambience.unavailable.size()),
                static_cast<unsigned>(ambience.unavailable.size()));
    ambience = AmbientRegistry{};
}
