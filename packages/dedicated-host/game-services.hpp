#pragma once

#include "game-entities.hpp"
#include <sstream>
#include <limits>

// The supplied x86 game DLL calls a few methods on engine-owned services.
// Each object and each member function belongs to this program. MSVC uses
// __thiscall and one-word member pointers for these single, non-virtual classes.
namespace Game2012 {
struct RoomMethods;
struct Room {
    const RoomMethods *methods;
    int mode = 24, map = 115;
    bool get6e() { return false; }
    bool clanMatch = false;
    int optionF = 0, mapSubtype = 0;
    bool isClanMatch() { return clanMatch; }
    int flagF() { return optionF; }
    bool flag32 = false;
    bool getFlag32() { return flag32; }
    int weaponRestriction = 0;
    int getRestriction() { return weaponRestriction; }
    int option2c = 0;
    int get2c() { return option2c; }
    int shared3e = 0;
    int word3e() { return shared3e; }
    bool optionA8 = false;
    bool flagA8() { return optionA8; }
    int subtype() { return mapSubtype; }
    int currentMode() { return mode; }
    int currentMap() { return map; }
    const char *mapName() { return world->get(world->globals.mapName); }
};
struct RoomMethods {
    void *before25[25]{};
    decltype(&Room::get6e) flag6e = &Room::get6e;
    void *before33[7]{};
    decltype(&Room::isClanMatch) option33 = &Room::isClanMatch;
    void *before37[3]{};
    decltype(&Room::flagF) option37 = &Room::flagF;
    void *beforeFlag32[5]{};
    decltype(&Room::getFlag32) opt32 = &Room::getFlag32;
    void *beforeLimit[22]{};
    decltype(&Room::getRestriction) restriction = &Room::getRestriction;
    void *before2c[5]{};
    decltype(&Room::get2c) option2c = &Room::get2c;
    void *beforeMode[14]{};
    decltype(&Room::currentMode) mode = &Room::currentMode;
    decltype(&Room::currentMap) map = &Room::currentMap;
    decltype(&Room::mapName) mapName = &Room::mapName;
    void *beforeWord3e[6]{};
    decltype(&Room::word3e) shared3e = &Room::word3e;
    void *beforeA8[37]{};
    decltype(&Room::flagA8) optA8 = &Room::flagA8;
    void *beforeSubtype[6]{};
    decltype(&Room::subtype) subtype = &Room::subtype;
};
static_assert(sizeof(RoomMethods) == 142 * 4 && offsetof(RoomMethods, flag6e) == 25 * 4 &&
              offsetof(RoomMethods, mode) == 87 * 4 &&
              offsetof(RoomMethods, subtype) == 141 * 4);

struct TableMethods;
struct ProfileTable {
    const TableMethods *methods;
    unsigned requests = 0, integers = 0, decimals = 0;
    std::vector<std::array<std::string, 24>> rows;
    // Only parse the known numeric CSV layout. Never reinterpret binary
    // data as game settings, or manufacture rows if the table isn't readable.
    bool parse(const std::vector<unsigned char> &bytes) {
        rows.clear();
        if (bytes.empty() || bytes.size() > 65536) return false;
        std::istringstream lines(std::string(bytes.begin(), bytes.end()));
        std::vector<std::array<std::string, 24>> read;
        std::string line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::array<std::string, 24> row{};
            size_t start = 0;
            for (unsigned col = 0; col < row.size(); ++col) {
                const auto comma = line.find(',', start);
                if ((comma == std::string::npos) != (col == row.size() - 1)) return false;
                row[col] = line.substr(start, comma - start);
                if (!read.empty() && col && row[col].find_first_not_of("0123456789.+-eE") != std::string::npos)
                    return false;
                start = comma + 1;
            }
            read.push_back(std::move(row));
        }
        if (read.size() != 10) return false;
        rows.swap(read);
        return true;
    }
    bool open(const char *path) {
        ++requests;
        rows.clear();
        if (!path || !assets) return false;
        if (!_stricmp(path, "maps/MOSQ_EVENT_bzm_bigtree.cso")) {
            std::printf("World: optional map event table available=%d\n", assets->find(path) ? 1 : 0);
            if (assets->find(path)) throw "Unreviewed map events";
            return false;
        }
        if (_stricmp(path, "resource/BotZombieProfile.cso")) throw "Unknown game table";
        auto *file = assets->find("resource/BotZombieProfile.csv");
        return file && parse(*file);
    }
    int count() { return static_cast<int>(rows.size()); }
    const char *cell(int col, int row) const {
        if (row <= 0 || static_cast<size_t>(row) >= rows.size() || col < 1 || col > 23) return nullptr;
        const auto &value = rows[row][col];
        return value.empty() ? nullptr : value.c_str();
    }
    bool integer(int col, int row, int *out) {
        ++integers;
        auto *value = cell(col, row);
        if (!value || !out) return false;
        char *end = nullptr;
        errno = 0;
        const auto parsed = std::strtol(value, &end, 10);
        if (errno || *end) return false;
        *out = static_cast<int>(parsed);
        return true;
    }
    bool decimal(int col, int row, float *out) {
        ++decimals;
        auto *value = cell(col, row);
        if (!value || !out) return false;
        char *end = nullptr;
        errno = 0;
        const auto parsed = std::strtof(value, &end);
        if (errno || *end || !std::isfinite(parsed)) return false;
        *out = parsed;
        return true;
    }
};
struct TableMethods {
    void *reserved{};
    decltype(&ProfileTable::open) open = &ProfileTable::open;
    void *beforeInteger[2]{};
    decltype(&ProfileTable::integer) integer = &ProfileTable::integer;
    decltype(&ProfileTable::decimal) decimal = &ProfileTable::decimal;
    void *beforeCount[6]{};
    decltype(&ProfileTable::count) count = &ProfileTable::count;
};
static_assert(sizeof(TableMethods) == 13 * 4);

struct DataMethods;
struct Shared {
    const DataMethods *methods;
    ProfileTable *profile;
    std::string sky, brightness, d3d;
    const char *light() { return brightness.c_str(); }
    const char *lightD3D() { return d3d.c_str(); }
    unsigned requests = 0;
    void *currentPlayer = nullptr;
    int playerId = 0, referencedId = 0;
    void *secondPlayer = nullptr;
    int secondId = 0, secondClass = 0, secondActive = 0;
    int playerSeat(int id) const {
        if (id && id==playerId && currentPlayer) return 1;
        if (id && id==secondId && secondPlayer) return 2;
        return 0;
    }
    void *player(int id) {
        const auto seat=playerSeat(id);
        return seat==1 ? currentPlayer : seat==2 ? secondPlayer : nullptr;
    }
    int chosenClass = 0, activeClass = 0;
    struct LoadoutReport { int secondary=0; unsigned deagle=0; };
    std::array<LoadoutReport,2> loadouts{};
    unsigned loadoutMask=0;
    void noteLoadout(int id,int,int secondary,int,int) {
        if (!loadoutMask || !id) return;
        const auto seat=playerSeat(id);
        if (!seat) throw "Unexpected local loadout report";
        auto &report=loadouts.at(seat-1);
        report.secondary=static_cast<unsigned short>(secondary);
        if (report.secondary==4) {
            if (!(loadoutMask&(1u<<(seat-1)))) throw "Unauthorized Deagle loadout report";
            ++report.deagle;
        }
    }
    bool localBattle = false;
    bool observerClient() { return false; } // local game, no spectator relay
    void selectClass(int id,int item,int selection) {
        if (!player(id) || (selection!=0 && selection!=1)) throw "Invalid local class selection";
        // An infection clears the active human class (item 0) while
        // the local participant keeps their chosen starter for the next spawn.
        const int value=static_cast<unsigned short>(item);
        int &chosen=id==secondId ? secondClass : chosenClass;
        if (selection==1) chosen=value;
        else if (value!=chosen && !(localBattle && !value)) throw "Unexpected class change";
        (id==secondId ? secondActive : activeClass)=value;
    }
    void notePlayer(int id) { referencedId = id; }
    // First 0xA4 entry from the 2012 standard knife table. The alternate
    // attack and movement data belongs to the game for this starter item.
    struct KnifeStats {
        int id = 0;
        float attacks[13]{20,15,48,0.35f,0.5f,0.4f,0.5f,65,32,1,1,1.1f,1.1f};
        int maxspeed = 250;
        unsigned reserved[26]{};
    } ordinary;
    static_assert(sizeof(KnifeStats) == 0xa4);
    const KnifeStats *knifeStats(int index) {
        static const KnifeStats zombie{18,{70,70,30,0.35f,0.5f,0.4f,0.5f,200,42,1,1,1.1f,1.1f},-1,{}};
        if (index == zombie.id) return &zombie;
        if (index != ordinary.id) throw "Unknown knife index";
        return &ordinary;
    }
    // Mode 24 has exactly two rows in the original 102-row shared table.
    // This table is separate from the optional BOT decision profile.
    struct ZombieStats {
        int mode, type, variant, speed;
        float scale;
        int values[3];
        float tuning[11];
        int tail[2];
    };
    static_assert(sizeof(ZombieStats)==84 && offsetof(ZombieStats,speed)==12);
    const ZombieStats *zombieStats(int mode,int type,int variant) {
        static const ZombieStats standard[] = {
            {24,0,0,290,0.8f,{0,0,100},{0.8f,1,1,200,1,1,1,1,1,1,1},{}},
            {24,0,1,290,0.8f,{0,0,100},{0.8f,1.5f,0.9f,500,0.75f,0.75f,0.7f,0.7f,1,1,1},{}}
        };
        if (mode!=24 || type!=0 || (variant!=0 && variant!=1)) return nullptr;
        return &standard[variant];
    }
    bool pendingOption = false;
    bool consumeOption() { return std::exchange(pendingOption,false); }
    bool customLighting = false;
    bool hasLightOverride() { return customLighting; }
    void select(int id) {
        sky.clear();
        ++requests;
        if (id != 115 || !assets) return;
        auto *file = assets->find("resource/MapList.csv");
        if (!file) return;
        std::istringstream stream(std::string(file->begin(), file->end()));
        std::string line;
        while (std::getline(stream, line)) {
            if (line.rfind("115,", 0) != 0) continue;
            // This particular verified row has no escaped commas or quotes.
            std::istringstream columns(line);
            std::string text;
            for (unsigned col = 0; col <= 29; ++col) {
                if (!std::getline(columns, text, ',')) return;
                if (col == 2 && text != "bzm_bigtree") return;
                if (col == 21) brightness = text;
                if (col == 22 && text == "tdm") sky = text;
                if (col == 29) d3d = text;
            }
            return;
        }
    }
    const char *skyName() { return sky.c_str(); }
    ProfileTable events{profile->methods};
    unsigned tables = 0;
    ProfileTable *newTable() {
        if (++tables == 1) return profile;
        if (tables == 2) return &events;
        throw "Unexpected additional rules table";
    }
};
struct DataMethods {
    void *beforeObserver[27]{};
    decltype(&Shared::observerClient) observer=&Shared::observerClient;
    void *beforeMap[3]{};
    decltype(&Shared::select) select = &Shared::select;
    decltype(&Shared::lightD3D) lightD3D = &Shared::lightD3D;
    decltype(&Shared::light) light = &Shared::light;
    void *beforeSky{};
    decltype(&Shared::skyName) sky = &Shared::skyName;
    void *beforeOverride[4]{};
    decltype(&Shared::hasLightOverride) lightOverride = &Shared::hasLightOverride;
    void *beforeLoadout[21]{};
    decltype(&Shared::noteLoadout) loadout = &Shared::noteLoadout;
    decltype(&Shared::selectClass) choose = &Shared::selectClass;
    void *beforeNotePlayer[2]{};
    decltype(&Shared::notePlayer) notePlayer = &Shared::notePlayer;
    void *beforePlayer[12]{};
    decltype(&Shared::player) player = &Shared::player;
    void *beforeConsume{};
    decltype(&Shared::consumeOption) consume = &Shared::consumeOption;
    void *beforeKnife[13]{};
    decltype(&Shared::knifeStats) knife = &Shared::knifeStats;
    decltype(&Shared::zombieStats) zombies = &Shared::zombieStats;
    void *beforeNewTable[3]{};
    decltype(&Shared::newTable) table = &Shared::newTable;
};
static_assert(sizeof(DataMethods) == 101 * 4 && offsetof(DataMethods, sky) == 0x8c &&
              offsetof(DataMethods, loadout) == 62 * 4);

struct AmmoData {
    int id, cost, amount, capacity;
    const char *name, *entity;
};
struct WeaponData {
    int id;
    const char *label, *name, *entity, *model;
    const AmmoData *primary, *secondary;
    int clip, weight, slot, position;
    unsigned misc[13];
    int flags;
};
static_assert(sizeof(AmmoData) == 24 && offsetof(AmmoData,name) == 16);
static_assert(sizeof(WeaponData) == 100 && offsetof(WeaponData,primary) == 0x14 &&
              offsetof(WeaponData,flags) == 0x60);
struct BuyEntry {
    int id;
    const char *command, *resource, *model, *label;
    int category, cost, group, teams, flags;
    unsigned classMask[2];
};
static_assert(sizeof(BuyEntry) == 48);
#include "game-data.inc"

struct WeaponMethods;
struct Weapons {
    const WeaponMethods *methods;
    unsigned hits = 0, misses = 0, entityRequests = 0;
    const WeaponData *byId(int id) {
        for (const auto &row : gameWeapons) if (row.id == id) return &row;
        return nullptr;
    }
    const WeaponData *byClass(const char *name) {
        ++entityRequests;
        if (name) for (const auto &row : gameWeapons) if (!std::strcmp(row.entity,name)) return &row;
        ++misses;
        return nullptr;
    }
    const WeaponData *lookup(const char *name) {
        if (name) for (const auto &row : gameWeapons) if (!std::strcmp(row.name,name)) {
            ++hits;
            return &row;
        }
        ++misses;
        return nullptr;
    }
};
struct WeaponMethods {
    void *reserved{};
    decltype(&Weapons::byId) identify = &Weapons::byId;
    decltype(&Weapons::byClass) entity = &Weapons::byClass;
    decltype(&Weapons::lookup) lookup = &Weapons::lookup;
};
static_assert(sizeof(WeaponMethods) == 4 * 4);

struct Services {
    const TableMethods tableAPI{};
    const WeaponMethods weaponAPI{};
    const RoomMethods roomAPI{};
    const DataMethods dataAPI{};
    ProfileTable table{&tableAPI};
    Weapons weapons{&weaponAPI};
    Room room{&roomAPI};
    Shared data{&dataAPI, &table};
    unsigned wavRequests = 0, wavFound = 0;
};
inline Services *services = nullptr;
inline Room *__cdecl getRoom() { return &services->room; }
inline Shared *__cdecl getShared() { return &services->data; }
inline Weapons *__cdecl getWeapons() { return &services->weapons; }
inline int __cdecl isCareer() { return 0; }
inline unsigned __cdecl duration(const char *path) {
    ++services->wavRequests;
    if (!assets || !assets->wave || !path) return 0;
    std::string name(path);
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.size() < 11 || name.size() > 180 || _strnicmp(name.c_str(), "sound/", 6) ||
        _stricmp(name.c_str() + name.size() - 4, ".wav") || name.find("..") != std::string::npos ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./ ") != std::string::npos)
        return 0;
    const auto value = assets->wave(name.c_str());
    if (value) ++services->wavFound;
    return value;
}
} // namespace Game2012
