#pragma once
#include "client-surface.hpp"

// Same-build x86 HUD services for an offline bzm_bigtree room. Unknown
// methods fail closed through Interface.
namespace Client2012 {
struct RoomUI {
    struct Options : Interface<Options,148> {
        static constexpr const char *name = "GameOptionManager";
        static constexpr unsigned mode = 24, map = 115;
        // Five rounds is the standalone HUD fixture only. The lobby sets
        // all four limits from its membership packet before opening a room.
        unsigned rounds = 5, kills = 0, minutes = 0, roundMinutes = 0;
        unsigned char capacity = 0;
        std::wstring roomName;
        static const wchar_t *__fastcall title(Options *s,void *) { return s->roomName.c_str(); }
        static int __fastcall limit(Options *s,void *) { return s->capacity; }
        unsigned modeReads = 0, mapReads = 0, subtypeReads = 0, roundReads = 0;
        unsigned killReads = 0, minuteReads = 0, roundMinuteReads = 0;
        std::vector<void *> panels;
        static void __fastcall watch(Options *s, void *, void *p) { s->panels.push_back(p); }
        static int __fastcall flag43(Options *,void *) { return 0; } // No +43 flag in this public room.
        Options() {
            bind(109,&flag43);
            bind(126, &watch);
            bind(21,&title); bind(27,&limit);
            bind(28, &roundLimit);
            bind(29, &killLimit);
            bind(30, &timeLimit);
            bind(31, &roundTime);
            bind(33, &clanMatch);
            bind(35, &optionE); bind(37, &optionF);
            bind(80,&getBots);
            bind(87, &getMode);
            bind(88, &getMap);
            bind(134, &flagA8);
            bind(141, &subtype);
        }
        struct Bots { int difficulty = 0, friendly = 1, enemy = 1, balance = 0; } bots;
        static Bots *__fastcall getBots(Options *s,void *) { return &s->bots; }
        unsigned char optionA8 = 0, flagE = 0, flagF = 0;
        static unsigned __fastcall optionE(Options *s,void *) { return s->flagE; }
        static unsigned __fastcall optionF(Options *s,void *) { return s->flagF; }
        static unsigned char __fastcall flagA8(Options *s, void *) { return s->optionA8; }
        static int __fastcall getMode(Options *s, void *) { ++s->modeReads; return mode; }
        static unsigned char __fastcall getMap(Options *s, void *) { ++s->mapReads; return map; }
        static int __fastcall subtype(Options *s, void *) {
            ++s->subtypeReads;
            return 0; // Empty column 58 for map 115.
        }
        static int __fastcall roundLimit(Options *s, void *) { ++s->roundReads; return s->rounds; }
        static int __fastcall killLimit(Options *s, void *) { ++s->killReads; return s->kills; }
        static int __fastcall timeLimit(Options *s, void *) { ++s->minuteReads; return s->minutes; }
        static int __fastcall roundTime(Options *s, void *) { ++s->roundMinuteReads; return s->roundMinutes; }
        static bool __fastcall clanMatch(Options *, void *) { return false; }
    } options;

    struct Shared : Interface<Shared,137> {
        static constexpr const char *name = "SharedDataMgr";
        float scale = 0;
        unsigned writes = 0, viewQueries = 0;
        unsigned char status = 0, pending = 0;
        static unsigned char __fastcall hasPending(Shared *s, void *) { return s->pending; }
        static void __fastcall setStatus(Shared *s, void *, unsigned char state) { s->status = state; s->pending = 0; }
        static unsigned char __fastcall getStatus(Shared *s, void *) { return s->status; }
        unsigned char screen = 0;
        static void __fastcall setScreen(Shared *s, void *, unsigned char n) { s->screen = n; }
        unsigned char flag17 = 0;
        int value18 = 0;
        static void __fastcall setFlag(Shared *s,void *,unsigned char flag,int value) {
            s->flag17 = flag; s->value18 = value;
        }
        static unsigned char __fastcall getFlag(Shared *s,void *,int *value) {
            *value = s->value18;
            return s->flag17;
        }
        // The isolated menu has no saved-ID setting or user profile.
        static int __fastcall getSetting(Shared *,void *,const char *key,int fallback) {
            if (!key || std::strcmp(key,"saveID")) throw "Unknown GameUI startup preference";
            return fallback;
        }
        // No private item names have been assigned. Let the control
        // request the original localized name from the item table.
        static void *__fastcall customName(Shared *,void *,int,void *,void *) { return nullptr; }
        unsigned selection = 0;
        static void __fastcall setSelection(Shared *s,void *,unsigned n) { s->selection=n; }
        static unsigned __fastcall getSelection(Shared *s,void *) { return s->selection; }
        int menuValues[2] = {};
        template<int N> static int __fastcall getMenuValue(Shared *s,void *) { return s->menuValues[N]; }
        template<int N> static void __fastcall setMenuValue(Shared *s,void *,int value) { s->menuValues[N]=value; }
        Shared() {
            bind(125,&getMenuValue<0>); bind(126,&getMenuValue<1>);
            bind(127,&setMenuValue<0>); bind(128,&setMenuValue<1>);
            bind(134,&customName);
            bind(22,&getSetting);
            bind(16,&setFlag); bind(17,&getFlag);
            bind(3, &setScreen);
            bind(7, &setStatus);
            bind(8, &getStatus);
            bind(9, &setScale);
            bind(27, &observing);
            bind(35, &sky);
            bind(36,&setSelection); bind(37,&getSelection);
            bind(40, &hasPending);
        }
        static void __fastcall setScale(Shared *s, void *, float value) {
            ++s->writes;
            s->scale = value;
        }
        static bool __fastcall observing(Shared *s, void *) {
            ++s->viewQueries;
            return false; // First person.
        }
        static const char *__fastcall sky(Shared *, void *) { return "tdm"; }
    } shared;

    struct Player : Interface<Player,81> {
        static constexpr const char *name = "CGamePlayer";
        unsigned countQueries = 0;
        unsigned id = 1, room = 0, column = 0;
        bool host = false, ready = false;
        std::wstring display;
        using Allocate = void *(__cdecl *)(size_t);
        Allocate allocate = nullptr;
        struct WideResult { wchar_t *data, *end, *limit; };
        // The caller owns this returned string. A capacity over 128 bytes
        // uses the original module's standard heap instead of its small pool.
        static WideResult *__fastcall titled(Player *s,void *,WideResult *result) {
            if (!s->allocate || s->display.size() >= 65) throw "Invalid owned menu name";
            auto *data = static_cast<wchar_t *>(s->allocate(65*sizeof(wchar_t)));
            if (!data) throw "Cannot allocate GameUI name";
            std::copy(s->display.c_str(),s->display.c_str()+s->display.size()+1,data);
            *result = {data,data+s->display.size(),data+65};
            return result;
        }
        unsigned long long points = 0;
        static unsigned long long __fastcall getPoints(Player *s,void *) { return s->points; }
        static unsigned __fastcall identity(Player *s, void *) { return s->id; }
        static const wchar_t *__fastcall nick(Player *s, void *) { return s->display.c_str(); }
        static int __fastcall value(Player *, void *) { return 0; } // no rank sent
        static bool __fastcall inRoom(Player *s, void *) { return !!s->room; }
        static bool __fastcall isOwner(Player *s, void *) { return s->host; }
        static bool __fastcall isReady(Player *s, void *) { return s->ready; }
        static int __fastcall status(Player *s, void *) { return s->ready ? 2 : 0; }
        static unsigned __fastcall team(Player *s, void *) { return s->column; }
        static unsigned *__fastcall nameColor(Player *,void *,unsigned *out) {
            // First tier of the native name palette (new account, no score).
            *out = 0xffa7e3ffu;
            return out;
        }
        static const wchar_t *__fastcall clanName(Player *,void *) { return L""; }
        Player() {
            // New accounts in the current member subset carry no clan,
            // regional IDs, role flags or custom rank.
            bind(19,&getPoints); bind(28,&value);
            bind(37,&value); bind(38,&value); bind(39,&value);
            bind(30,&value); bind(31,&value); bind(32,&clanName);
            bind(64,&nameColor);
            bind(0,&identity); bind(2,&nick); bind(3,&value); bind(4,&inRoom); bind(5,&isReady);
            bind(8,&isOwner); bind(46,&value); bind(47,&value); bind(48,&value);
            bind(53,&status); bind(55,&team); bind(67,&titled); bind(71,&effectCount);
        }
        static int __fastcall effectCount(Player *s, void *) {
            ++s->countQueries;
            return 0; // No active effects, independent of definitions in the CSV.
        }
    };

    struct EffectTable : Interface<EffectTable,16> {
        static constexpr const char *name = "BuffTable";
        ReadFileBytes reader;
        std::vector<unsigned char> bytes;
        unsigned requests = 0;
        void request() {
            if (++requests != 1) return;
            if (reader) bytes = reader("Resource/Buff/buff.csv");
            std::printf("UI: effect definitions requested reader=%d bytes=%zu\n", reader ? 1 : 0, bytes.size());
            // A table object still exists when the file is missing. A row
            // lookup would require a non-empty player list and is unsupported.
        }
    };

    struct Facade : Interface<Facade,48> {
        static constexpr const char *name = "CSOFacade";
        Player player;
        EffectTable definitions;
        std::vector<void *> hud, effects, panels;
        unsigned hudRequests = 0, effectRequests = 0;
        int selected = -1;
        static int __fastcall selection(Facade *s, void *) { return s->selected; }
        std::vector<void *> watchers;
        static void __fastcall watch(Facade *s, void *, void *p) { s->watchers.push_back(p); }
        std::wstring serverName, channelName;
        static const wchar_t *__fastcall server(Facade *s,void *) { return s->serverName.c_str(); }
        static const wchar_t *__fastcall channel(Facade *s,void *) { return s->channelName.c_str(); }
        static bool __fastcall hasPlayer(Facade *s, void *) { return s->player.id != 0; }
        std::wstring roomStatus;
        static const wchar_t *__fastcall roomState(Facade *s,void *) { return s->roomStatus.c_str(); }
        unsigned serverCategory = 0;
        static unsigned __fastcall category(Facade *s,void *) { return s->serverCategory; }
        template<unsigned N> static bool __fastcall isCategory(Facade *s,void *) { return s->serverCategory == N; }
        Facade() {
            bind(9,&roomState); bind(6,&category); bind(19,&isCategory<4>); bind(20,&isCategory<11>); bind(21,&isCategory<9>);
            bind(0, &hasPlayer); bind(2,&server); bind(3,&channel);
            bind(10, &watch);
            bind(42, &selection);
            bind(1, &local);
            bind(24, &addHud);
            bind(25, &removeHud);
            bind(30, &tableForPlayer);
            bind(31, &addEffects);
            bind(40, &addPanel);
        }
        static Player *__fastcall local(Facade *s, void *) { return &s->player; }
        static EffectTable *__fastcall tableForPlayer(Facade *s, void *) {
            s->definitions.request();
            return &s->definitions;
        }
        static void add(std::vector<void *> &list, void *listener) {
            if (!listener) throw "Invalid HUD listener";
            if (std::find(list.begin(), list.end(), listener) == list.end()) list.push_back(listener);
        }
        static void __fastcall addHud(Facade *s, void *, void *listener) {
            ++s->hudRequests; add(s->hud, listener);
        }
        static void __fastcall removeHud(Facade *s, void *, void *listener) {
            auto it = std::find(s->hud.begin(), s->hud.end(), listener);
            if (it != s->hud.end()) s->hud.erase(it);
        }
        static void __fastcall addPanel(Facade *s, void *, void *p) { add(s->panels,p); }
        static void __fastcall addEffects(Facade *s, void *, void *listener) {
            ++s->effectRequests; add(s->effects, listener);
        }
    } facade;

    explicit RoomUI(ReadFileBytes reader = {}) { facade.definitions.reader = std::move(reader); }
    ~RoomUI() { if (current == this) current = nullptr; }
    void install(std::array<void *,180> &engine) {
        if (current && current != this) throw "Room UI already active";
        if (!options.rounds) throw "Invalid room round count";
        current = this;
        engine[144] = reinterpret_cast<void *>(&getOptions);
        engine[150] = reinterpret_cast<void *>(&getShared);
        engine[160] = reinterpret_cast<void *>(&getFacade);
    }
    bool initialized() const {
        return options.modeReads && options.mapReads && options.subtypeReads &&
            shared.writes && shared.scale == 1.f && !facade.hud.empty() && !facade.effects.empty() &&
            facade.definitions.requests && facade.player.countQueries;
    }
    void report() const {
        std::printf("UI: room mode=%u map=%u rounds=%u reads=%u/%u/%u/%u shared=%g writes=%u view=%u "
                    "hud=%zu/%u effects=%zu/%u table=%u counts=%u\n",
            Options::mode, Options::map, static_cast<unsigned>(options.rounds),
            options.modeReads, options.mapReads, options.subtypeReads, options.roundReads,
            static_cast<double>(shared.scale), shared.writes, shared.viewQueries,
            facade.hud.size(), facade.hudRequests, facade.effects.size(), facade.effectRequests,
            facade.definitions.requests, facade.player.countQueries);
    }
private:
    inline static thread_local RoomUI *current = nullptr;
    static RoomUI &session() {
        if (!current) throw "No active Room UI";
        return *current;
    }
    static Options *__cdecl getOptions() { return &session().options; }
    static Shared *__cdecl getShared() { return &session().shared; }
    static Facade *__cdecl getFacade() { return &session().facade; }
};
} // namespace Client2012
