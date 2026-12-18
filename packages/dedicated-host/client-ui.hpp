#pragma once

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <map>
#include <set>
#include <array>
#include <vector>
#include <cstdlib>
#include <random>
#include <chrono>
#include <thread>
#include "client-surface.hpp"
#include "client-sprites.hpp"
#include "client-room-ui.hpp"
#include "client-scene.hpp"
#include "client-drawing.hpp"
#include "client-menu.hpp"
#include "client-marks.hpp"
#include "client-panel.hpp"
#include "client-items.hpp"
#include "client-shop.hpp"
#include "client-stock.hpp"
#include "commerce-flow.hpp"
#include <memory>
#include "client-locations.hpp"
#include "client-glyphs.hpp"
#include "client-login.hpp"
#include "hud-transfer.hpp"
#include "scene-actors.hpp"
#include "scene-input.hpp"
#include "scene-hands.hpp"
#include "scene-sound.hpp"

// Offline x86 interface test. No input devices, remote addresses, login data,
// arbitrary commands or third-party modules are supplied by this host.
namespace Client2012 {
struct Variable {
    const char *name;
    const char *text;
    int flags;
    float number;
    Variable *next;
};
struct Setting { std::string name, text; Variable value{}; };
using WeaponEvent = void (__cdecl *)(void *);
struct TextService : Interface<TextService,43> {
    static constexpr const char *name = "text";
    void *local = nullptr;
    unsigned conversions = 0;
    std::array<std::wstring,8> labels;
    static const wchar_t *__fastcall difficulty(TextService *s, void *, unsigned n) {
        n &= 255;
        if (n >= s->labels.size()) return nullptr;
        auto key = "#CSO_Bot_Difficulty_" + std::to_string(n);
        s->labels[n] = find(s,nullptr,key.c_str());
        return s->labels[n].c_str();
    }
    ReadFileBytes reader;
    std::map<int,std::uint64_t> levels;
    std::map<std::string, std::wstring> strings;
    static void __fastcall setup(TextService *s, void *) {
        if (!s->levels.empty()) return;
        const auto bytes=s->reader("resource/level.csv");
        std::istringstream stream(std::string(bytes.begin(),bytes.end()));
        for (int i=1; i<=72; ++i) {
            int level = 0; char comma = 0; std::uint64_t required = 0;
            if (!(stream>>level>>comma>>required) || comma!=',' || level!=i) throw "Invalid level table";
            s->levels.emplace(level,required);
            const auto key="#CSO_L"+std::to_string(i);
            s->strings.emplace(key,find(s,nullptr,key.c_str()));
        }
        for (auto *key : {
            "#CSO_Year",
            "#CSO_Month",
            "#CSO_Day",
            "#CSO_Clan_Online",
            "#CSO_Clan_Today",
            "#CSO_Clan_LastYear",
            "#CSO_Clan_LastMonth",
            "#CSO_Clan_LastWeek",
            "#CSO_Clan_LastDay",
            "#CSO_Hour",
            "#CSO_Minute",
            "#CSO_AM",
            "#CSO_PM",
            "#CSO_Clan_MemFee",
            "#CSO_Clan_MemFeeNot",
            "#CSO_Clan_MemCount2",
            "#CSO_Clan_LevelLimit",
            "#CSO_Rank",
            "#CSO_NONE",
            "#CSO_Clan_AllArea",
            "#CSO_Clan_BatRecord",
            "#CSO_Result_Round",
            "#CSO_Result_Clan_PCBonus",
            "#CSO_Clan",
            "#CSO_GameMode_Fun",
            "#CSO_GameMode_Original",
            "#CSO_GameMode_DeathMatch",
            "#CSO_GameMode_TeamDeathMatch",
            "#CSO_GameMode_Bot",
            "#CSO_GameMode_BotDM",
            "#CSO_GameMode_BotTDM",
            "#CSO_GameMode_Official",
            "#CSO_GameMode_Official_TieBreak",
            "#CSO_GameMode_Zombi",
            "#CSO_GameMode_Zombi_Expand",
            "#CSO_GameMode_Zombi_Team",
            "#CSO_GameMode_Challenge",
            "#CSO_GameMode_Zombi_Team_ANN",
            "#CSO_GameMode_Zombi_3",
            "#CSO_GameMode_Scenario",
            "#CSO_GameMode_Soccer",
            "#CSO_GameMode_Human_Scenario",
            "#CSO_GameMode_PVPVE",
            "#CSO_GameMode_TDM_Item",
            "#CSO_GameMode_Hidden",
            "#CSO_GameMode_Zombi_Escape",
            "#CSO_GameMode_Bazooka",
            "#CSO_GameMode_GunDeath",
            "#CSO_GameMode_LightOri",
            "#CSO_GameMode_BotZombie",
            "#CSO_GameMode_BattleRush",
            "#CSO_WeaponRestrictType_None2",
            "#CSO_WeaponRestrictType_NoAWP",
            "#CSO_WeaponRestrictType_Classic",
            "#CSO_WeaponRestrictType_Sniper",
            "#CSO_WeaponRestrictType_Pistol",
            "#CSO_WeaponRestrictType_Knife",
            "#CSO_WeaponRestrictType_NoFlashBang",
            "#CSO_WeaponRestrictType_AWP",
            "#CSO_WeaponRestrictType_Frag",
            "#CSO_Clan_OnGoingBattle",
            "#CSO_Clan_Normal",
            "#CSO_Clan_WaitEnterOppClan",
            "#CSO_WinLimit_Lable",
            "#CSO_KillLimit_Lable",
            "#CSO_MaxRound",
            "#CSO_Sc_GoalLimit",
            "#CSO_Order",
            "#CSO_Clan_BatRes",
            "#CSO_Clan_BatCafe",
            "#CSO_Clan_BatOfficial",
            "#CSO_Head",
            "#CSO_Chest",
            "#CSO_Stomach",
            "#CSO_Arm",
            "#CSO_Leg",
            "#CSO_ZBS_WallUpgradeMsg",
        }) s->strings.emplace(key,find(s,nullptr,key));
        std::printf("GameUI: localized text cache=%zu levels=%zu\n",s->strings.size(),s->levels.size());
    }
    std::wstring formatted;
    static const wchar_t *__fastcall rounds(TextService *s, void *, int n) {
        s->formatted = std::to_wstring(n) + s->strings.at("#CSO_Result_Round");
        return s->formatted.c_str();
    }
    static const wchar_t *__fastcall bonus(TextService *s, void *, int n) {
        s->formatted = L"(" + s->strings.at("#CSO_Result_Clan_PCBonus") + L" + " + std::to_wstring(n) + L"%)";
        return s->formatted.c_str();
    }
    static const wchar_t *__fastcall joinMethod(TextService *s, void *, int i) {
        const auto key = "#CSO_Clan_JoinMethod" + std::to_string(i);
        return s->strings.try_emplace(key,find(s,nullptr,key.c_str())).first->second.c_str();
    }
    static const wchar_t *__fastcall limit(TextService *s, void *, int value) {
        s->formatted = s->strings.at("#CSO_Clan_LevelLimit");
        const auto pos = s->formatted.find(L"%d");
        if (pos != std::wstring::npos) s->formatted.replace(pos,2,std::to_wstring(value));
        return s->formatted.c_str();
    }
    static const wchar_t *__fastcall grade(TextService *s, void *, int i) {
        const auto key = "#CSO_Clan_Grade" + std::to_string(i);
        return s->strings.try_emplace(key,find(s,nullptr,key.c_str())).first->second.c_str();
    }
    static int __fastcall wide(TextService *s, void *,const char *input, wchar_t *dest, int size) {
        if (!input || !dest || size < 2) return 0;
        using Fn = int (__thiscall *)(void *,const char *,wchar_t *,int);
        return method<Fn>(s->local,4)(s->local,input,dest,size);
    }
    static const wchar_t *__fastcall gameMode(TextService *s,void *,int id) {
        if (id != 24) throw "Unexpected room game mode";
        return s->strings.at("#CSO_GameMode_BotZombie").c_str();
    }
    TextService() { bind(31,&gameMode); bind(3,&wide); bind(6,&grade); bind(18,&limit); bind(17, &joinMethod); bind(29, &rounds); bind(30, &bonus); bind(0, &setup); bind(1, &find); bind(2, &utf8); bind(39, &difficulty); }
    static const wchar_t *__fastcall find(TextService *s, void *, const char *token) {
        using Fn = const wchar_t *(__thiscall *)(void *, const char *);
        return method<Fn>(s->local, 3)(s->local, token);
    }
    static int __fastcall utf8(TextService *s, void *, const wchar_t *src, char *dest, int size) {
        if (!src || !dest || size <= 0) return 0;
        using Fn = int (__thiscall *)(void *, const wchar_t *, char *, int);
        int result = method<Fn>(s->local, 5)(s->local, src, dest, size);
        if (result > 1 && dest[0] != '#') ++s->conversions;
        return result;
    }
};
struct Inventory : Interface<Inventory,96> {
    static constexpr const char *name = "inventory";
    std::vector<void *> listeners;
    std::vector<void *> panels;
    static void __fastcall addPanel(Inventory *s, void *, void *observer) {
        if (!observer) throw "Invalid inventory panel";
        s->panels.push_back(observer);
    }
    static void __fastcall dropPanel(Inventory *s, void *, void *observer) {
        for (auto it = s->panels.begin(); it != s->panels.end(); ++it)
            if (*it == observer) { s->panels.erase(it); break; }
    }
    std::vector<void *> watchers;
    static void __fastcall watch(Inventory *s, void *, void *p) { s->watchers.push_back(p); }
    // Keep previous snapshots alive until all the original panels have closed.
    std::vector<std::unique_ptr<Stock>> versions;
    Stock *current() { return versions.empty() ? nullptr : versions.back().get(); }
    template<int Slot> static void *__fastcall lookup(Inventory *s,void *,int id) {
        if (!s->current()) return nullptr;
        if constexpr (Slot==8) return s->current()->byKey(id);
        else {
            auto *p=static_cast<Stock::Item *>(s->current()->byItem(id));
            return Slot!=10 || (p && p->active) ? p : nullptr;
        }
    }
    template<bool Subset> static void *__fastcall each(Inventory *s,void *,
            bool (__cdecl *visit)(void *,void *),void *context) {
        return s->current() ? s->current()->each(visit,context,Subset) : nullptr;
    }
    void load(ClientItems &items,const CommercePacket &packet) {
        auto next=std::make_unique<Stock>();
        next->load(items,packet.basic,packet.basicSize,packet.bag,packet.bagSize);
        versions.push_back(std::move(next));
        amounts.clear();
        amounts[166]=packet.word(packet.progress+26);
    }
    static int __fastcall noEquipped(Inventory *, void *) { return 0; }
    static void __fastcall appearance(Inventory *, void *, int *slots) { std::fill_n(slots,4,0); }
    std::vector<void *> extra;
    static void __fastcall addExtra(Inventory *s, void *, void *p) { s->extra.push_back(p); }
    static void __fastcall removeExtra(Inventory *s, void *, void *p) {
        const auto it = std::find(s->extra.begin(),s->extra.end(),p);
        if (it != s->extra.end()) s->extra.erase(it);
    }
    std::map<int,int> amounts;
    unsigned requestedBox=0;
    static int __fastcall quantity(Inventory *s,void *,int id) {
        if (auto *p=static_cast<Stock::Item *>(lookup<9>(s,nullptr,id))) return p->amount;
        const auto it=s->amounts.find(id);
        return it == s->amounts.end() ? 0 : it->second;
    }
    static int __fastcall boxCount(Inventory *s,void *) { return quantity(s,nullptr,166); }
    unsigned refreshes=0;
    static void __fastcall refresh(Inventory *s,void *) {
        ++s->refreshes;
        using Refresh=void (__thiscall *)(void *);
        for (size_t i=0;i<s->panels.size();++i) {
            auto *panel=s->panels[i];
            method<Refresh>(panel,6)(panel);
        }
    }
    static void __fastcall draw(Inventory *s,void *,int key) {
        auto *chip=static_cast<Stock::Item *>(lookup<8>(s,nullptr,key));
        if (!CommercePacket::decoderSlot(static_cast<unsigned>(key)) || !chip || chip->definition->fields[0]!=165 ||
            !boxCount(s,nullptr) || s->requestedBox)
            throw "Unexpected native decoder selection";
        s->requestedBox=static_cast<unsigned>(key);
    }
    struct BoxReply {
        bool success;
        const char *begin, *end, *limit;
        unsigned short period, quantity;
        unsigned product, grade;
    };
    static_assert(offsetof(BoxReply,begin)==4 && offsetof(BoxReply,period)==0x10 &&
                  offsetof(BoxReply,product)==0x14 && sizeof(BoxReply)==0x1c);
    void boxReceipt(const CommercePacket &packet,ClientItems::Record *spent) {
        if (listeners.empty()) throw "Missing original password box listener";
        if (packet.result==CommercePacket::boxSuccess) {
            // The old instance key was removed even if a stack remains. The
            // removal notification makes LuckyItemDlg rebuild its decoder list.
            using Removed = void (__thiscall *)(void *,ClientItems::Record *);
            using Refresh = void (__thiscall *)(void *);
            for (size_t i=0;i<panels.size();++i) {
                auto *observer=panels[i];
                method<Removed>(observer,7)(observer,spent);
                method<Refresh>(observer,6)(observer);
            }
            using Count = void (__thiscall *)(void *,int);
            for (size_t i=0;i<listeners.size();++i) {
                auto *observer=listeners[i];
                method<Count>(observer,0)(observer,boxCount(this,nullptr));
            }
        }
        const bool success=packet.result==CommercePacket::boxSuccess;
        const char *end=success ? nullptr : packet.hint.data()+packet.hint.size();
        const BoxReply reply{success,packet.hint.data(),end,end?end+1:nullptr,0xffff,0,packet.product,packet.grade};
        using Notify = void (__thiscall *)(void *,const BoxReply *);
        for (size_t i=0;i<listeners.size();++i) {
            auto *observer=listeners[i];
            method<Notify>(observer,2)(observer,&reply);
        }
    }
    Inventory() { bind(2,&quantity); bind(47,&watch); bind(38,&addExtra); bind(39,&removeExtra);
        bind(1,&noEquipped); bind(57,&appearance);
        bind(18,&noEquipped);
        bind(19,&each<false>); bind(20,&each<true>);
        bind(8,&lookup<8>); bind(9,&lookup<9>); bind(10,&lookup<10>);
        for (auto slot : {11,12,13,14,15,16,17}) bind(slot, &item);
        bind(21, &addPanel); bind(22, &dropPanel);
        bind(25, &draw); bind(29,&refresh); bind(32, &boxCount);
        bind(30, &subscribe); bind(31, &unsubscribe);
    }
    static void *__fastcall item(Inventory *, void *, int) { return nullptr; } // empty offline inventory
    static void __fastcall subscribe(Inventory *s, void *, void *observer) {
        if (!observer) throw "Invalid inventory listener";
        s->listeners.push_back(observer);
    }
    static void __fastcall unsubscribe(Inventory *s, void *, void *observer) {
        for (auto it = s->listeners.begin(); it != s->listeners.end(); ++it)
            if (*it == observer) { s->listeners.erase(it); break; }
    }
};
using Command = void (__cdecl *)();
using Message = int (__cdecl *)(const char *, int, void *);
struct Clan : Interface<Clan,128> {
    static constexpr const char *name = "clan";
    struct Membership { unsigned clanId = 0; } current;
    MenuIcons assets;
    std::vector<void *> observers[2];
    template<int N> static void __fastcall append(Clan *s, void *, void *p) { s->observers[N].push_back(p); }
    std::map<unsigned,void *> indexed;
    static void __fastcall select(Clan *s, void *, unsigned i, void *panel) { s->indexed[i] = panel; }
    ReadFileBytes reader;
    std::vector<std::array<int,3>> colors;
    void palette() {
        if (!colors.empty()) return;
        auto csv = reader("resource/clan/mark/ClanMarkColor.csv");
        std::istringstream data(std::string(csv.begin(),csv.end()));
        std::string row;
        while (std::getline(data,row)) {
            int r=0,g=0,b=0;
            auto comma = row.find(',');
            if (comma == row.npos || sscanf_s(row.c_str()+comma+1,"%d,%d,%d",&r,&g,&b)!=3)
                colors.push_back({0,0,0});
            else colors.push_back({r,g,b});
        }
        std::printf("GameUI: clan mark palette rows=%zu\n",colors.size());
        if (colors.size() < 322) throw "Incomplete clan mark palette";
    }
    template<unsigned N> static int __fastcall colorCount(Clan *s, void *) { s->palette(); return N; }
    template<unsigned N> static void __fastcall color(Clan *s, void *, unsigned i, int *r,int *g,int *b) {
        s->palette();
        if (i>=N) throw "Clan mark tint out of bounds";
        const auto &c = s->colors.at(i+(N==72 ? 1:72));
        *r=c[0]; *g=c[1]; *b=c[2];
    }
    MenuMarks marks;
    static void *__fastcall mark(Clan *s,void *,int index,int variant) {
        return s->marks.get(s->assets.scheme,index,variant);
    }
    static int __fastcall maxMarks(Clan *,void *) { return MenuMarks::count; }
    Clan() {
        bind(7,&maxMarks); bind(4,&mark);
        bind(8,&color<72>); bind(9,&color<250>); bind(10,&colorCount<72>); bind(11,&colorCount<250>);
        bind(2, &select); bind(1, &append<0>); bind(3, &append<1>); bind(18, &icons); bind(27, &membership); }
    static IconList *__fastcall icons(Clan *s, void *) { return s->assets.load(); }
    static Membership *__fastcall membership(Clan *s, void *) { return &s->current; }
};
struct FriendList : Interface<FriendList,24> {
    static constexpr const char *name = "friends";
    static unsigned __fastcall count(FriendList *,void *) { return 0; } // disconnected
    FriendList() { bind(5,&count); }
};
struct Rankings : Interface<Rankings,96> {
    static constexpr const char *name = "rankings";
    struct Board {
        virtual int size() const { return 0; } // no ranking data received
        unsigned fields[4]{};
        const void *first = nullptr, *last = nullptr, *limit = nullptr;
    };
    static_assert(sizeof(Board) == 32);
    std::array<Board,13> boards;
    static Board *__fastcall board(Rankings *s,void *,unsigned i) {
        if (i>=s->boards.size()) throw "Ranking board index out of bounds";
        return &s->boards[i];
    }
    std::vector<void *> listeners;
    std::array<std::array<int,5>,8> filters{};
    unsigned requests = 0;
    static void __fastcall query(Rankings *s,void *,unsigned i,int a,int b,int c,int page,int,int d) {
        s->filters.at(i) = {a,b,c,d,page};
        ++s->requests; // no ranking server in the local directory test
    }
    Rankings() { bind(0, &add); bind(1, &remove); bind(4,&board); bind(11,&query); }
    static void __fastcall add(Rankings *s, void *, void *p) {
        if (!p) throw "Invalid listener";
        s->listeners.push_back(p);
    }
    static void __fastcall remove(Rankings *s, void *, void *p) {
        const auto it = std::find(s->listeners.begin(), s->listeners.end(), p);
        if (it != s->listeners.end()) s->listeners.erase(it);
    }
};
// Small offline services for the lifetime of one HUD. A getter can be
// cached by a panel long before any of the methods actually get called.
struct PlayerList : Interface<PlayerList,96> {
    static constexpr const char *name = "players";
    using Player = RoomUI::Player;
    Player *player = nullptr;
    Player other;
    unsigned owner = 0;
    std::vector<void *> watchers;
    std::vector<Player *> ordered;
    static void __fastcall watch(PlayerList *s, void *, void *p) { s->watchers.push_back(p); }
    static unsigned __fastcall host(PlayerList *s, void *) { return s->owner; }
    static unsigned __fastcall isHost(PlayerList *s, void *) { return s->player->host ? s->owner : 0; }
    static int __fastcall count(PlayerList *s, void *) { return static_cast<int>(s->ordered.size()); }
    static Player *__fastcall find(PlayerList *s, void *, unsigned id) {
        if (!id) return nullptr;
        if (s->player->id == id) return s->player;
        return s->other.id == id ? &s->other : nullptr;
    }
    static Player *__fastcall at(PlayerList *s, void *, unsigned i) {
        return i < s->ordered.size() ? s->ordered[i] : nullptr;
    }
    static Player *__fastcall local(PlayerList *s, void *) { return s->player; }
    static bool __fastcall ready(PlayerList *s, void *) { return s->player->ready; }
    int pending = -1;
    bool requestedStart=false;
    static void __fastcall requestStart(PlayerList *s, void *) {
        if (s->requestedStart || s->pending>=0 || !s->player->room || !s->player->host ||
            s->player->ready || s->owner!=s->player->id || s->ordered.size()!=1 || s->ordered.front()!=s->player)
            throw "Unexpected room start";
        s->requestedStart=true;
    }
    static void __fastcall request(PlayerList *s,void *,bool prepare) {
        if (!s->player->room || s->player->host || s->pending >= 0 || prepare == s->player->ready)
            throw "Unexpected room readiness request";
        s->pending = prepare ? 2 : 0;
        std::printf("GameUI: request ready=%d\n",s->pending);
    }
    void confirm(int state) {
        if (pending != state || (state != 0 && state != 2)) throw "Unexpected readiness reply";
        player->ready = state == 2;
        pending = -1;
        using Changed = void (__thiscall *)(void *,unsigned,int);
        using Refresh = void (__thiscall *)(void *);
        for (auto *p : watchers) method<Changed>(p,2)(p,player->id,state);
        for (auto *p : watchers) method<Refresh>(p,6)(p);
    }
    PlayerList() {
        other.id = 0;
        bind(1,&host); bind(2,&isHost); bind(7,&request); bind(11,&watch); bind(17,&count); bind(20,&find);
        bind(21,&at); bind(22,&local); bind(43,&ready);
    }
    void load(const LobbyMembers &members) {
        for (const auto &entry : members.players) {
            if (!entry.id) continue;
            auto *p = entry.id == members.local ? player : &other;
            p->id = entry.id;
            p->display = entry.name;
            p->room = members.room;
            p->host = entry.id == members.owner;
            p->ready = entry.ready;
            p->column = entry.column;
        }
        owner = members.owner;
    }
    void publish(const LobbyMembers &members) {
        using Notify = void (__thiscall *)(void *);
        using Insert = void (__thiscall *)(void *,unsigned,const wchar_t *,int);
        const auto listeners = watchers;
        if (listeners.empty()) throw "Missing GameUI player listeners";
        auto notify = [&](int slot) {
            for (auto *target : listeners) method<Notify>(target,slot)(target);
        };
        std::printf("GameUI: notifying %zu member listeners\n",listeners.size());
        notify(3);
        ordered.clear();
        owner = members.owner;
        notify(6);
        for (const auto &entry : members.players) {
            if (!entry.id) continue;
            auto *p = find(this,nullptr,entry.id);
            if (!p) throw "Missing room member";
            ordered.push_back(p);
            for (auto *target : listeners)
                method<Insert>(target,0)(target,p->id,p->display.c_str(),Player::value(p,nullptr));
        }
        notify(4);
    }
};
struct ClassMenu : Interface<ClassMenu,96> {
    static constexpr const char *name = "class menu";
    int choice = 0;
    ClassMenu() { bind(2, &select); bind(3, &current); }
    static void __fastcall select(ClassMenu *s, void *, int value) { s->choice = value; }
    static int __fastcall current(ClassMenu *s, void *) { return s->choice; }
};
struct BuyMenu : Interface<BuyMenu,128> {
    static constexpr const char *name = "buy menu";
    int choice = 0;
    struct Knife { int index, code, itemId, mode, flags; const char *icon; };
    struct Grenade { int index, code, itemId, mode, flags; const char *weapon, *icon; };
    static_assert(sizeof(Knife) == 24 && sizeof(Grenade) == 28);
    inline static const Knife blades[] = {
            {0, 4000, 161, -1, -1, "knife_Normal"},
            {1, 4001, 164, 0xea00, 0x1fb, "knife_StrongKnife"},
            {2, 4002, 176, 0xea00, 0x1fb, "knife_Hammer"},
            {3, 4003, 158, -1, 0x1fb, "knife_Hdagger"},
            {4, 4004, 211, -1, 0x1fb, "knife_jknife"},
            {5, 4005, 237, -1, 0x1fb, "knife_axe"},
            {6, 4006, 248, -1, 0x1fb, "knife_combat"},
            {7, 4007, 249, -1, 0x1fb, "knife_mastercombat"},
            {8, 4008, 281, -1, 0x1fb, "knife_dragon"},
            {9, 4009, 345, -1, 0x1fb, "knife_katana"},
            {10, 4010, 363, -1, 0x1fb, "knife_skullaxe"},
            {11, 4011, 405, -1, 0x1fb, "knife_dragontail"},
            {12, 4012, 420, 0x400, 0x1fb, "knife_joker"},
            {13, 4013, 436, -1, 0x1fb, "knife_tomahawk"},
            {14, 4014, 462, 0x6a00, 0x1fb, "knife_nataknifed"},
            {15, 4015, 480, -1, 0x1fb, "knife_katanad"},
            {16, 4016, 483, -1, 0x1fb, "knife_dragonsword"},
            {17, 4017, 504, -1, 0x1fb, "knife_balrog9"},
    };
    inline static const Grenade grenades[] = {
            {3, 2003, 31, -1, 0x47, "weapon_hegrenade", "d_grenade"},
            {7, 2007, 212, -1, 0x143, "weapon_m24grenade", "d_m24grenade"},
            {8, 2008, 214, 0x7, 0x100, "weapon_fgrenade2", "d_fgrenade2"},
            {9, 2009, 215, 0x6a00, 0x43, "weapon_firebomb", "d_firebomb"},
            {10, 2010, 174, -1, 0x47, "weapon_eventbomb", "d_eventbomb"},
            {11, 2011, 247, -1, 0x47, "weapon_mooncake", "d_mooncake"},
            {12, 2012, 251, -1, 0x47, "weapon_pumpkin", "d_pumpkin"},
            {13, 2013, 313, -1, 0x47, "weapon_cartfrag", "d_cartfrag"},
            {14, 2014, 394, 0x6a00, 0x47, "weapon_holybomb", "d_holybomb"},
    };
    static const Knife *__fastcall blade(BuyMenu *, void *, unsigned id) {
        return id < std::size(blades) ? &blades[id] : nullptr;
    }
    static const Grenade *__fastcall grenade(BuyMenu *, void *, unsigned id) {
        return id < std::size(grenades) ? &grenades[id] : nullptr;
    }
    static int __fastcall slots(BuyMenu *, void *) { return static_cast<int>(std::size(blades)); }
    static int __fastcall commands(BuyMenu *, void *) { return static_cast<int>(std::size(grenades)); }
    static const char *__fastcall nameById(BuyMenu *,void *,int id) {
        if (!Game2012::services) throw "No match weapon data";
        const auto *row=Game2012::services->weapons.byId(id);
        if (!row || !row->name) throw "Missing weapon row";
        return row->name;
    }
    BuyMenu() {
        if (Game2012::client) bind(9,&nameById);
        bind(24, &slots); bind(25, &blade); bind(30, &commands); bind(31, &grenade); bind(37, &select); bind(38, &current);
    }
    static void __fastcall select(BuyMenu *s, void *, int value) { s->choice = value; }
    static int __fastcall current(BuyMenu *s, void *) { return s->choice; }
};
struct MenuQueue : Interface<MenuQueue,64> {
    static constexpr const char *name = "menu queue";
    std::vector<void *> pending;
    float time = 0;
    struct Notice { bool dirty = false; std::wstring text; int value = 0; float until = 0; };
    std::array<Notice,2> notices{};
    MenuQueue() {
        bind(3, &front); bind(4, &current); bind(9, &count); bind(11, &advance);
        bind(15, &changed); bind(16, &take); bind(17, &value); bind(18, &expiry);
    }
    static bool __fastcall changed(MenuQueue *s, void *, unsigned i) { return s->notices.at(i).dirty; }
    static const wchar_t *__fastcall take(MenuQueue *s, void *, unsigned i) {
        auto &notice = s->notices.at(i); notice.dirty = false; return notice.text.c_str();
    }
    static int __fastcall current(MenuQueue *, void *) { return -1; } // no active menu
    static int __fastcall value(MenuQueue *s, void *, unsigned i) { return s->notices.at(i).value; }
    static float __fastcall expiry(MenuQueue *s, void *, unsigned i) { return s->notices.at(i).until; }
    static void __fastcall advance(MenuQueue *s, void *, float t) { s->time = t; }
    static int __fastcall count(MenuQueue *s, void *) { return static_cast<int>(s->pending.size()); }
    static void *__fastcall front(MenuQueue *s, void *) { return s->pending.empty() ? nullptr : s->pending.front(); }
};
struct Favorites : Interface<Favorites,48> {
    static constexpr const char *name = "loadouts";
    struct Preset : Interface<Preset,64> {
        static constexpr const char *name = "favorite weapon entry";
        std::wstring label;
        Preset() {
            bind(7, &title);
            for (auto i : {10,14,19,28,32,36,40,44,48,54}) bind(i, &unselected);
            for (auto i : {12,16,21,26,30,34,38,42,46,50,52,56}) bind(i, &noItem);
        }
        static const wchar_t *__fastcall title(Preset *s, void *) { return s->label.c_str(); }
        static int __fastcall unselected(Preset *, void *) { return 0; }
        static void *__fastcall noItem(Preset *, void *) { return nullptr; }
    };
    // The local quick-buy list has 5 entries, distinct from the server's equipment groups.
    std::array<Preset,5> groups{};
    std::vector<void *> watchers;
    static void __fastcall watch(Favorites *s, void *, void *p) { s->watchers.push_back(p); }
    struct Loadout : Interface<Loadout,11> {
        static constexpr const char *name = "current equipment";
        int selected=0, characterId=49;
        int equipment[3][4]={{36,6,161,31},{36,6,161,31},{36,6,161,31}};
        int armed=0;
        std::function<void(int)> submit;
        static int __fastcall current(Loadout *s,void *) { return s->selected; }
        static int __fastcall character(Loadout *s,void *) { return s->characterId; }
        static int __fastcall item(Loadout *s,void *,unsigned index,unsigned slot) {
            if (index>2 || slot>3) throw "Unexpected equipment index";
            return s->equipment[index][slot];
        }
        static void __fastcall equip(Loadout *s,void *,int index,int slot,int id) {
            if (index!=s->selected || slot!=1 || (id!=4 && id!=6) || id!=s->armed || !s->submit)
                throw "Unexpected native equipment selection";
            s->armed=0;
            s->submit(id);
        }
        Loadout() { bind(0,&equip); bind(1,&item); bind(7,&current); bind(9,&character); }
    } loadout;
    static Loadout *__fastcall equipment(Favorites *s,void *) { return &s->loadout; }
    Favorites() { bind(0,&equipment); bind(4,&watch); bind(1, &group); }
    static void *__fastcall group(Favorites *s, void *, unsigned i) {
        return i < s->groups.size() ? &s->groups[i] : nullptr;
    }
};
struct MainOptions : Interface<MainOptions,130> {
    static constexpr const char *name = "MainGameOptionManager";
    bool flag = false;
    static void __fastcall reset(MainOptions *s,void *) { s->flag = false; }
    RoomUI::Options *options = nullptr;
    static const wchar_t *__fastcall title(MainOptions *s,void *) { return s->options->roomName.c_str(); }
    static int __fastcall mode(MainOptions *,void *) { return RoomUI::Options::mode; }
    static unsigned char __fastcall map(MainOptions *,void *) { return RoomUI::Options::map; }
    unsigned char capacity = 0;
    static int __fastcall limit(MainOptions *s,void *) { return s->capacity; }
    unsigned char option6d = 0;
    static int __fastcall flag6d(MainOptions *s,void *) { return s->option6d; }
    std::array<unsigned char,128> values{};
    template<int N> static int __fastcall getByte(MainOptions *s,void *) { return s->values[N]; }
    template<int N> static int __fastcall option(MainOptions *s,void *) {
        return method<int (__thiscall *)(void *)>(s->options,N)(s->options);
    }
    static bool __fastcall clanMatch(MainOptions *s,void *) {
        return method<bool (__thiscall *)(void *)>(s->options,33)(s->options);
    }
    static RoomUI::Options::Bots *__fastcall bots(MainOptions *s,void *) { return &s->options->bots; }
    static const wchar_t *__fastcall empty(MainOptions *,void *) { return L""; }
    static bool __fastcall privateRoom(MainOptions *,void *) { return false; }
    std::string mapToken, mapFile;
    void loadMap(const ReadFileBytes &read,int id) {
        const auto bytes=read("resource/MapList.csv");
        std::istringstream input(std::string(bytes.begin(),bytes.end()));
        std::string row;
        const auto prefix=std::to_string(id)+",";
        while(std::getline(input,row)) {
            if (row.rfind(prefix,0)!=0) continue;
            std::istringstream cells(row.substr(prefix.size()));
            if (std::getline(cells,mapToken,',') && std::getline(cells,mapFile,',') &&
                mapFile=="bzm_bigtree" && !mapToken.empty()) return;
        }
        throw "Original room map row missing";
    }
    static const char * __fastcall filename(MainOptions *s,void *) { return s->mapFile.c_str(); }
    static const char * __fastcall token(MainOptions *s,void *) { return s->mapToken.c_str(); }
    unsigned short option3e = 0;
    static int __fastcall word3e(MainOptions *s,void *) { return s->option3e; }
    MainOptions() {
        bind(96,&word3e);
        bind(89,&filename); bind(91,&token);
        // Shared byte +24 belongs to a different object from the per-room
        // round timer queried by slot 31.
        bind(82,&getByte<0x24>); bind(86,&getByte<0x0c>);
        bind(84,&empty); bind(94,&privateRoom);
        bind(98,&getByte<0x40>); bind(100,&getByte<0x41>); bind(105,&getByte<0x6c>);
        bind(109,&getByte<0x43>); bind(111,&getByte<0x42>); bind(114,&getByte<0x6f>);
        bind(28,&option<28>); bind(29,&option<29>); bind(30,&option<30>); bind(31,&option<31>);
        bind(45,&getByte<0x31>); bind(47,&getByte<0x33>); bind(49,&getByte<0x34>);
        bind(56,&getByte<0x37>); bind(58,&getByte<0x38>); bind(76,&getByte<0x3b>);
        bind(23,&getByte<0x10>); bind(25,&getByte<0x6e>); bind(35,&option<35>); bind(37,&option<37>);
        bind(33,&clanMatch); bind(41,&getByte<0x3a>); bind(43,&getByte<0x32>); bind(51,&getByte<0x35>);
        bind(53,&getByte<0x11>); bind(54,&getByte<0x11>); bind(60,&getByte<0x39>); bind(62,&getByte<0x36>);
        bind(64,&getByte<0x3c>); bind(78,&getByte<0x3d>); bind(80,&bots);
        bind(66,&getByte<0x28>); bind(68,&getByte<0x29>); bind(70,&getByte<0x2a>); bind(74,&getByte<0x30>);
        bind(21,&title); bind(87,&mode); bind(88,&map); bind(118,&reset); bind(27,&limit); bind(107,&flag6d); }
};
struct GameRoom : Interface<GameRoom,64> {
    static constexpr const char *name = "room";
    int id = 0;
    std::vector<void *> watchers;
    static void __fastcall watch(GameRoom *s, void *, void *p) { s->watchers.push_back(p); }
    // The public 41 00 header and the non-clan preset have both flags clear.
    static unsigned char __fastcall flag(GameRoom *,void *) { return 0; }
    GameRoom() { bind(9,&watch); bind(10,&current); bind(11,&flag); bind(12,&flag); }
    static int __fastcall current(GameRoom *s, void *) { return s->id; }
};
struct Studio {
    using Matrix = float[3][4];
    Matrix bones[128]{}, lights[128]{}, alias{}, rotation{};
    int drawn = 0, models = 0;
    unsigned calls = 0, hardwareQueries = 0;
    static void *__cdecl chrome() { return nullptr; } // No reflective models.
    static int __cdecl hardware();
    static void __cdecl counters(int **, int **);
    template<int N> static void *__cdecl transforms();
};
// The live client uses all weapon definitions during prediction init.
// Offline HUD fixtures only read the original USP fields below.
struct FirearmDisplay : Interface<FirearmDisplay,8> {
    static constexpr const char *name = "weapon display";
    struct Fields {
        int weapon=16;
        unsigned char reserved[0x58-4]{};
        int style=7, flags=0x443, extra=0;
    } usp;
    static_assert(sizeof(Fields)==0x64 && offsetof(Fields,style)==0x58);
    static const void *__fastcall find(FirearmDisplay *s,void *,int id) {
        if (Game2012::client) return Game2012::services->weapons.byId(id);
        if (id==16) return &s->usp;
        if (id!=0 && id!=29) throw "Unreviewed weapon display";
        return nullptr;
    }
    FirearmDisplay() { bind(1,&find); }
};
// No equipped custom reticle. Use client.dll's standard dynamic crosshair.
struct CrossHairManager : Interface<CrossHairManager,8> {
    static constexpr const char *name="crosshair";
    static bool __fastcall custom(CrossHairManager *,void *) { return false; }
    CrossHairManager() { bind(4,&custom); }
};
struct Session {
    CrossHairManager crosshairs;
    FirearmDisplay firearms;
    Studio studio;
    PlayerList players;
    ClassMenu classes;
    BuyMenu buy;
    MenuQueue queue;
    Favorites weapons;
    MainOptions mainOptions;
    GameRoom gameRoom;
    Rankings rankings;
    FriendList friends;
    MenuQuests quests;
    MenuEvents menuEvents;
    Clan clan;
    std::string bin;
    CoreMenu core;
    PageService<3> chats;
    ItemShop shop;
    PageService<13> gifts;
    PageService<2> page;
    PageService<1> contacts;
    Survey survey;
    MenuItems items;
    ClientItems records;
    Locations locations;
    MenuVideo video;
    bool lobby = false;
    unsigned musicRequests = 0;
    Surface *surface = nullptr;
    Sprites *sprites = nullptr;
    TextService text;
    Inventory inventory;
    std::map<void *,std::vector<unsigned char>> blocks;
    std::map<std::string,Command> commands;
    std::map<std::string,Message> messages;
    unsigned offlineRequests = 0, hudCalls = 0, videoCalls = 0, redrawCalls = 0, keyCalls = 0;
    int font = 0;
    float textRgb[3]{};
    unsigned updates = 0, resets = 0, modelRequests = 0;
    std::mt19937 rng{2012};
    bool noMouse = false, noJoy = false;
    std::map<std::string, Setting> variables;
    std::map<std::string, WeaponEvent> events;
    std::set<std::string> modules;
    unsigned initCalls = 0, shutdownCalls = 0, releases = 0, hookCalls = 0, rejected = 0;
};
inline Session *active = nullptr;
inline int __cdecl Studio::hardware() { ++active->studio.hardwareQueries; return 0; } // software
inline void __cdecl Studio::counters(int **drawn, int **models) {
    *drawn = &active->studio.drawn;
    *models = &active->studio.models;
}
template<int N> void *__cdecl Studio::transforms() {
    auto &s = active->studio;
    if constexpr (N == 16) return s.bones;
    else if constexpr (N == 17) return s.lights;
    else if constexpr (N == 18) return s.alias;
    else return s.rotation;
}
inline void __cdecl onStudio(int *version, void ***target, void ***api) {
    if (!version || *version != 1 || !target || !*target || !api || !*api) throw "Invalid studio notification";
    ++active->studio.calls;
}
inline void __cdecl onInitialize(void **engine, int *version) {
    if (!engine || !*engine || !version || *version != 7) throw "Unexpected client interface";
    ++active->initCalls;
}
inline void __cdecl onShutdown() { ++active->shutdownCalls; }
inline void __cdecl onReleaseInput() { ++active->releases; }
inline Variable *__cdecl variable(const char *name, const char *text, int flags) {
    if (!name || !*name || !text) throw "Invalid client CVar";
    auto [pos, fresh] = active->variables.try_emplace(name);
    auto &item = pos->second;
    if (fresh) {
        item.name = name;
        item.text = text;
        item.value = {item.name.c_str(), item.text.c_str(), flags, std::strtof(text, nullptr), nullptr};
    }
    return &item.value;
}
inline int __cdecl option(const char *name, const char **next) {
    if (next) *next = nullptr;
    if (name && !_stricmp(name, "-nomouse")) { active->noMouse = true; return 1; }
    if (name && !_stricmp(name, "-nojoy")) { active->noJoy = true; return 2; }
    return 0;
}
inline void __cdecl bindEvent(const char *name, WeaponEvent callback) {
    if (!name || !*name || !callback || std::strlen(name) > 128) throw "Invalid client event";
    ++active->hookCalls;
    active->events[name] = callback;
}
inline int __cdecl expand(const char *name, char *dst, int size) {
    if (!name || !dst || size <= 0 || (std::strcmp(name, "GameUI.dll") && std::strcmp(name, "particleman.dll"))) {
        ++active->rejected;
        return 0;
    }
    auto file = active->bin + "\\" + name;
    if (file.size() >= static_cast<size_t>(size) || GetFileAttributesA(file.c_str()) == INVALID_FILE_ATTRIBUTES)
        return 0;
    std::memcpy(dst, file.c_str(), file.size() + 1);
    active->modules.insert(name);
    return 1;
}

// Ownership stays with the session even if a legacy caller loses the start
// pointer after parsing. Only the mounted game's data names may be requested.
inline unsigned char *__cdecl loadData(const char *name, int, int *length) {
    if (length) *length = 0;
    if (!name || !*name || std::strlen(name) > 192) return nullptr;
    std::string path(name);
    std::replace(path.begin(), path.end(), '\\', '/');
    auto bytes = active->surface->readFile(path.c_str());
    std::printf("UI: resource %.192s size=%zu\n", path.c_str(), bytes.size());
    if (bytes.empty()) return nullptr;
    if (length) *length = static_cast<int>(bytes.size());
    bytes.push_back(0);
    auto *start = bytes.data();
    active->blocks.emplace(start, std::move(bytes));
    return start;
}
inline void __cdecl freeData(void *block) {
    if (block) active->blocks.erase(block);
}
inline char *__cdecl parseData(char *cursor, char *token) {
    if (!token || !cursor) return nullptr;
    *token = '\0';
    auto split = [](char c) { return c && std::strchr("{}()':,", c); };
    while (*cursor) {
        if (static_cast<unsigned char>(*cursor) <= 32) { ++cursor; continue; }
        if (*cursor != '/' || cursor[1] != '/') break;
        while (*cursor && *cursor != '\n') ++cursor;
    }
    if (!*cursor) return nullptr;
    const bool quoted = *cursor == '"';
    if (quoted) ++cursor;
    char *start = cursor;
    if (!quoted && split(*cursor)) ++cursor;
    else while (*cursor && (quoted ? *cursor != '"' : static_cast<unsigned char>(*cursor) > 32 && !split(*cursor))) ++cursor;
    const auto n = static_cast<size_t>(cursor - start);
    if (n > 255) throw "Oversize UI token";
    std::memcpy(token, start, n); token[n] = '\0';
    return cursor + (quoted && *cursor == '"' ? 1 : 0);
}
inline Variable *__cdecl getVariable(const char *name) {
    if (!name) return nullptr;
    auto it = active->variables.find(name);
    if (it == active->variables.end()) return nullptr;
    return &it->second.value;
}
inline float __cdecl getFloat(const char *name) {
    const auto *var = getVariable(name);
    return var ? var->number : 0.f;
}
inline const char *__cdecl getText(const char *name) {
    const auto *var = getVariable(name);
    return var ? var->text : "";
}
inline int __cdecl bindCommand(const char *name, Command command) {
    if (!command || !name || !*name || std::strlen(name) > 128) throw "Invalid HUD command";
    active->commands[name] = command;
    return 1;
}
inline int __cdecl bindMessage(const char *name, Message dispatch) {
    if (!dispatch || !name || !*name || std::strlen(name) > 128) throw "Invalid HUD message";
    active->messages[name] = dispatch;
    if (!(active->messages.size() % 20) || !std::strcmp(name, "CurWeapon") || !std::strcmp(name, "Health"))
        std::printf("UI: registered %s (%zu)\n", name, active->messages.size());
    return 1;
}
inline void __cdecl setTextColor(float r, float g, float b) {
    active->textRgb[0] = r; active->textRgb[1] = g; active->textRgb[2] = b;
}
inline void __cdecl measure(const char *text, int *wide, int *tall) {
    if (wide) *wide = 0;
    if (tall) *tall = 0;
    if (!active->font || !text || !wide || !tall) return;
    wchar_t converted[1024]{};
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, converted, 1024)) return;
    using Metrics = void (__thiscall *)(void *, unsigned, const wchar_t *, int *, int *);
    method<Metrics>(active->surface, 98)(active->surface, active->font, converted, wide, tall);
}
inline int __cdecl drawString(int x, int y, const char *text, int r, int g, int b) {
    int w = 0, h = 0;
    measure(text, &w, &h);
    const auto &faces = active->surface->faces;
    auto font = faces.find(active->font);
    if (font == faces.end() || !active->sprites) throw "Missing game font";
    renderString(font->second, *active->sprites, text, x, y, w, h, r, g, b);
    if (!Game2012::client) std::printf("UI: text request (%d,%d) rgb=%d,%d,%d span=%dx%d text=%.50s\n",x,y,r,g,b,w,h,text);
    return w;
}
inline int __cdecl drawCharacter(int x, int y, int glyph, int r, int g, int b) {
    const char text[2] = {static_cast<char>(glyph), 0};
    return drawString(x, y, text, r, g, b);
}
inline int __cdecl offlineCommand(const char *) { ++active->offlineRequests; return 0; }
inline void *__cdecl entityByIndex(int) { return nullptr; } // no world loaded
inline const char *__cdecl level() { return ""; }
inline const char *__cdecl directory() { return "cstrike"; }
inline int __cdecl spectator() { return 0; }
inline TextService *__cdecl textService() { return &active->text; }
inline Inventory *__cdecl inventory() { return &active->inventory; }
inline void __cdecl onHud() { ++active->hudCalls; std::puts("UI: client HUD_Init entered"); }
inline void __cdecl onData(Scene::ClientData **, float *) { ++active->updates; }
inline void __cdecl onReset() { ++active->resets; }
inline void *__cdecl spriteModel(int) {
    ++active->modelRequests;
    return nullptr; // no 3D renderer for world particles in the HUD host
}
inline float __cdecl randomFloat(float lo, float hi) {
    return lo < hi ? std::uniform_real_distribution<float>(lo,hi)(active->rng) : lo;
}
inline void __cdecl onVideo() { ++active->videoCalls; }
inline void __cdecl onRedraw(float *,int *) { ++active->redrawCalls; }
inline void __cdecl onFindKey(const char **) { ++active->keyCalls; }

template<size_t N> [[noreturn]] void __cdecl unavailableService() {
    std::printf("UI: unsupported engine service=%zu\n", N);
    std::fflush(stdout);
    ExitProcess(65);
}
template<size_t... N> inline auto dispatchTable(std::index_sequence<N...>) {
    return std::array<void *,sizeof...(N)>{reinterpret_cast<void *>(&unavailableService<N>)...};
}
using ClientServices = std::array<void *,180>;
inline void prepare(ClientServices &table) {
    auto bind = [&](size_t n, auto fn) { table.at(n) = reinterpret_cast<void *>(fn); };
    bind(14, variable); bind(15, getFloat); bind(16, getText);
    bind(17, bindCommand); bind(18, bindMessage); bind(19, offlineCommand); bind(20, offlineCommand);
    bind(124, +[](const char *, int) { ++active->musicRequests; }); // sound disabled
    bind(26, drawCharacter); bind(114, drawString);
    bind(28, setTextColor); bind(29, measure);
    bind(47, option); bind(53, entityByIndex); bind(69, bindEvent); bind(71, directory);
    bind(72, getVariable); bind(74, level); bind(88, spectator); bind(91, expand);
    bind(62, spriteModel); bind(67, randomFloat);
    bind(79, loadData); bind(80, parseData); bind(81, freeData);
    bind(140, +[]() { return &active->classes; });
    bind(141, +[]() { return &active->buy; });
    bind(143, +[]() { return &active->players; });
    bind(147, +[]() { return &active->weapons; });
    bind(148, +[]() { return &active->queue; });
    if (Game2012::client) bind(149,+[]() { return &active->crosshairs; });
    bind(151, +[]() { return &active->gameRoom; });
    bind(152, +[]() { return &active->clan; });
    bind(156, +[]() { return &active->rankings; });
    bind(172, +[]() -> void * { return nullptr; }); // optional overlay service while disconnected
    if (active->lobby) {
        bind(142, +[]() { return &active->chats; });
        bind(146, +[]() { return &active->records; });
        bind(155, +[]() { return &active->locations; });
        bind(145, +[]() { return &active->items; });
        bind(153, +[]() { return &active->shop; });
        bind(158, +[]() { return &active->video; });
        bind(165, +[]() { return &active->mainOptions; });
        bind(166, +[]() { return &active->gifts; });
        bind(170, +[]() { return &active->page; });
        bind(171, +[]() { return &active->survey; });
        bind(172, +[]() { return &active->quests; });
        bind(175, +[]() { return &active->menuEvents; });
        bind(178, +[]() { return &active->friends; });
        bind(179, +[]() { return &active->contacts; });
    } else bind(170, +[]() -> void * { return nullptr; });
    bind(176, +[]() { return &active->firearms; });
    bind(139, inventory); bind(157, textService); bind(164, variable);
}
static_assert(sizeof(ClientServices) == 180 * 4);

struct Notifications {
    decltype(&onInitialize) init = onInitialize;
    decltype(&onHud) hud = onHud;
    decltype(&onVideo) video = onVideo;
    decltype(&onRedraw) redraw = onRedraw;
    decltype(&onData) data = onData;
    decltype(&onReset) reset = onReset;
    void *beforeRelease[4]{};
    decltype(&onReleaseInput) release = onReleaseInput;
    void *beforeKey[6]{};
    decltype(&onFindKey) find = onFindKey;
    void *beforeShutdown[8]{};
    decltype(&onShutdown) close = onShutdown;
    void *beforeStudio[12]{};
    decltype(&onStudio) studio = onStudio;
    void *other[7]{};
};
using Initialize = int (__cdecl *)(ClientServices *, int);
using Shutdown = void (__cdecl *)();
using ClientExport = void (__cdecl *)(void *);
static_assert(sizeof(Notifications) == 47 * 4 && sizeof(FARPROC) == 4);

template<class T> inline T resolve(HMODULE handle, const char *name) {
    const auto address = GetProcAddress(handle, name);
    if (!address) throw "Missing client export";
    T method;
    static_assert(sizeof(method) == sizeof(address));
    std::memcpy(&method, &address, sizeof(method));
    return method;
}

using UIFactory = void *(__cdecl *)(const char *, int *);
using SetupVGUI = bool (__thiscall *)(void *, UIFactory *, int);
using SetupKeys = void (__thiscall *)(void *, int);
using LoadText = bool (__thiscall *)(void *, void *, const char *);
using FindText = const wchar_t *(__thiscall *)(void *, const char *);
using Visible = bool (__thiscall *)(void *);
using State = int (__thiscall *)(void *);
using LoadScheme = unsigned (__thiscall *)(void *, const char *, const char *);
using FindScheme = unsigned (__thiscall *)(void *, const char *);
using InitClientUI = void (__thiscall *)(void *, UIFactory *, int);

inline void *__cdecl localFactory(const char *name, int *code) {
    if (name && active->lobby && !std::strcmp(name, CoreMenu::name)) {
        if (code) *code = 0;
        return &active->core;
    }
    if (name && !std::strcmp(name, "VGUI_Surface026")) {
        if (code) *code = 0;
        return active->surface;
    }
    if (name && (!std::strcmp(name, "BaseUI001") || !std::strcmp(name, "VENGINE_GAMEUIFUNCS_VERSION001")))
        std::printf("UI: engine service unavailable: %s\n", name);
    if (code) *code = 1;
    return nullptr;
}

#include "client-view.hpp"
#include "client-duo.hpp"
template<class Module, class FileSystem> inline void check(const std::string &bin, UIFactory filesystem, FileSystem *files,
                                                         bool lobby, const MenuDirectory *directory, HudTransfer *hud = nullptr,
                                                         bool login = false, int commerce = 0) {
    // Only this one-shot UI process reports unexpected startup faults.
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *fault) -> LONG {
        auto record = fault->ExceptionRecord;
        auto where = reinterpret_cast<const char *>(record->ExceptionAddress);
        MEMORY_BASIC_INFORMATION memory{};
        if (!where || !VirtualQuery(where, &memory, sizeof(memory)) || memory.Type != MEM_IMAGE) {
            // A missing callback has no instruction address. Log the caller's
            // module-relative return point for this offline ABI diagnostic.
            where = *reinterpret_cast<const char *const *>(fault->ContextRecord->Esp);
        }
        const char *label = "host";
        unsigned offset = 0;
        MEMORY_BASIC_INFORMATION range{};
        if (where && VirtualQuery(where, &range, sizeof(range))) {
            for (const char *name : {"client.dll","vgui2.dll","GameUI.dll","FileSystem_Nar.dll","mp.dll"})
                if (GetModuleHandleA(name) == range.AllocationBase) label = name;
            offset = static_cast<unsigned>(where - static_cast<const char *>(range.AllocationBase));
        }
        std::printf("UI: unexpected fault %08lx module=%s offset=%x\n",record->ExceptionCode,label,offset);
        std::fflush(stdout);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    Session session{};
    session.lobby = lobby;
    session.bin = bin;
    active = &session;
    struct Clear { ~Clear() { active = nullptr; } } clear;
    Surface surface([files](const char *file) -> std::vector<unsigned char> {
        if (!file || !*file || std::strlen(file) > 200 || std::strstr(file, "..") ||
            std::strpbrk(file, "\\:") || (_strnicmp(file, "resource/", 9) &&
            _strnicmp(file, "sprites/", 8) && _strnicmp(file, "gfx/vgui/", 9) && _strnicmp(file, "gfx/maps/", 9) &&
            _stricmp(file, "overviews/bzm_bigtree.txt") && _stricmp(file, "spectcammenu.txt") && _stricmp(file, "spectatormenu.txt") &&
            _stricmp(file, "commandmenu.txt") && _stricmp(file, "scripts/voicemodel.txt"))) return {};
        auto *f = files->open(file, "rb", nullptr);
        if (!f) return {};
        struct Closer { FileSystem *fs; void *f; ~Closer() { fs->close(f); } } close{files, f};
        const auto size = files->sizeByHandle(f);
        if (!size || size > 32 * 1024 * 1024) return {};
        std::vector<unsigned char> data(size);
        if (files->read(data.data(), static_cast<int>(size), f) != static_cast<int>(size))
            throw "Incomplete UI asset read";
        return data;
    });
    session.surface = &surface;
    if (lobby) {
        surface.windowWidth = session.video.current.w;
        surface.windowHeight = session.video.current.h;
        surface.buffer.resize(surface.windowWidth * surface.windowHeight);
    }
    GlyphPainter glyphs;
    auto engine = dispatchTable(std::make_index_sequence<180>{});
    prepare(engine);
    // 82..87 are pointers to API tables, never single-function services.
    for (int slot = 82; slot <= 87; ++slot) engine[slot] = nullptr;
    auto demo = dispatchTable(std::make_index_sequence<4>{});
    auto inactive = +[]() -> int { return 0; }; // neither playback nor recording
    demo[0] = demo[1] = demo[2] = reinterpret_cast<void *>(inactive);
    engine[85] = demo.data();
    Sprites sprites(surface.readFile, surface.windowWidth, surface.windowHeight);
    sprites.install(engine);
    session.sprites = &sprites;
    RoomUI room(surface.readFile);
    if (hud) {
        if (lobby || hud->room.mode!=24 || hud->room.map!=115 || hud->room.humans!=(hud->viewer?2:1) ||
            (hud->viewer ? (hud->viewer>2 || !hud->view || hud->room.bots!=1) : hud->view && hud->localCharacter ? hud->room.bots<1 || hud->room.bots>11 : hud->room.bots!=9) ||
            (!hud->view && (hud->signOn.size()!=2 || hud->frames.size()!=8))) throw "Incomplete match HUD input";
        room.options.capacity=static_cast<BYTE>(hud->room.capacity);
        room.options.rounds=hud->room.rounds;
        room.options.kills=hud->room.kills;
        room.options.minutes=hud->room.timeLimit;
        room.options.roundMinutes=hud->room.roundTime;
        room.options.bots.difficulty=hud->room.difficulty;
    }
    room.install(engine);
    if (lobby) room.facade.player.id = 0;
    session.players.player = &room.facade.player;
    session.mainOptions.options = &room.options;

    Scene scene;
    if (hud) scene.maxClients=hud->room.humans+hud->room.bots;
    if (hud && hud->viewer) scene.setSeat(hud->viewer);
    scene.install(engine);
    if (hud && hud->view) viewServices(engine);
    Notifications notifications;
    auto notices = dispatchTable(std::make_index_sequence<47>{});
    for (size_t n = 0; n < notices.size(); ++n) {
        void *entry = nullptr;
        std::memcpy(&entry, reinterpret_cast<unsigned char *>(&notifications) + n * sizeof(entry), sizeof(entry));
        if (entry) notices[n] = entry;
    }
    if (hud && hud->view) {
        notices[14]=reinterpret_cast<void *>(&notifyInput);
        notices[15]=reinterpret_cast<void *>(+[]() {}); // CL_IsThirdPerson
        notices[16]=reinterpret_cast<void *>(+[](float **) {}); // CL_CameraOffset
        notices[19]=reinterpret_cast<void *>(&notifyCamera);
        notices[25]=reinterpret_cast<void *>(+[](void **from,void **to,void **command,int *run,double *time,unsigned *seed) {
            if (!from || !*from || !to || !*to || !command || !*command || !run || !time || !seed)
                throw "Invalid local prediction inputs";
        });
    }
    std::array<void *,29> services{};
    std::array<void *,47> client{};
    client[0] = services.data();
    client[2] = notices.data();

    Module vgui(bin + "\\vgui2.dll");
    auto *local = vgui.request("VGUI_Localize003");
    session.text.local = local;
    session.text.reader = session.clan.reader = surface.readFile;
    auto *keys = vgui.request("KeyValues003");
    auto *system = vgui.request("VGUI_ivgui006");
    surface.original = vgui.request("VGUI_Surface026");
    auto *panel = vgui.request("VGUI_Panel007");
    surface.panelApi = panel;
    surface.view.x1 = surface.windowWidth;
    surface.view.y1 = surface.windowHeight;
    PanelTree tree(panel,system,surface);
    if (lobby) {
        glyphs.install(surface);
        session.records.local = session.locations.local = local;
        session.locations.reader = surface.readFile;
    }
    vgui.request("VGUI_System009");
    auto *schemes = vgui.request("VGUI_Scheme009");
    session.clan.assets.scheme = schemes;
    vgui.request("VGUI_Input004");
    auto *input = vgui.request("VGUI_InputInternal001");
    if (lobby) surface.useLocalPointer();
    UIFactory factories[] = { localFactory, vgui.factory, filesystem };
    if (!method<SetupVGUI>(system, 1)(system, factories, 3)) throw "VGUI setup failed";
    method<SetupKeys>(keys, 1)(keys, 24);
    std::puts("UI: VGUI services connected");
    for (auto *filename : {"Resource/valve_chn.txt", "Resource/cstrike_chn.txt", "Resource/cso_chn.txt",
            "Resource/vgui_chn.txt", "Resource/gameui_chn.txt", "Resource/platform_chn.txt"}) {
        const bool required = !std::strcmp(filename, "Resource/cso_chn.txt");
        if (!required && !lobby) continue;
        auto loaded = method<LoadText>(local, 1)(local, files, filename);
        std::printf("UI: %s loaded=%d\n", filename, loaded);
        if (!loaded && required) throw "VGUI localization file failed";
    }
    const auto find = method<FindText>(local, 3);
    auto matches = [&](const char *token, const wchar_t *expected) {
        const auto *result = find(local, token);
        return result && !std::wcscmp(result, expected);
    };
    if (lobby) {
        session.records.load(surface.readFile);
        const auto *preset = find(local, "CSO_BookMark");
        if (!preset || !*preset) throw "Missing original preset name";
        unsigned index = 0;
        for (auto &entry : session.weapons.groups)
            entry.label = std::wstring(preset) + L" " + std::to_wstring(++index);
    }
    // Type 2 is commented out in this release. VGUI must return its key.
    if (!matches("#CSO_ServerType_CHN_0", L"无限制") ||
        !matches("#CSO_ServerType_CHN_2", L"#CSO_ServerType_CHN_2") ||
        !matches("#CSO_ServerType_CHN_1", L"1级-14级") || !matches("#CSO_ServerType_CHN_4", L"战队服务器") ||
        !matches("#CSO_ServerType_CHN_5", L"15级-29级") || !matches("#CSO_ServerType_CHN_7", L"无限制"))
        throw "VGUI localized server labels did not match";
    std::puts("UI: original Chinese localization verified");
    Module ui(bin + "\\GameUI.dll");
    if (directory || commerce) {
        // This release exports the same malloc/free pair used to release
        // large string buffers. Query the allocator without changing it.
        using GetAllocator = int (__cdecl *)(void *,RoomUI::Player::Allocate *,void *,void *);
        auto &alloc = room.facade.player.allocate;
        if (resolve<GetAllocator>(ui.handle,"xmlMemGet")(nullptr,&alloc,nullptr,nullptr) || !alloc)
            throw "GameUI string allocator unavailable";
        session.players.other.allocate = alloc;
        session.records.allocate = alloc;
    }
    auto *menu = ui.request("GameUI007");
    if (method<Visible>(menu, 11)(menu) || method<State>(menu, 28)(menu) != 0)
        throw "Unexpected initial game UI state";
    std::puts("UI: GameUI007 state=0 visible=false");
    ui.request("RunGameEngine006");
    ui.request("GameConsole003");
    ui.request("MusicManager001");
    Module particle(bin + "\\particleman.dll");
    Module module(bin + "\\client.dll");
    auto *viewport = module.request("VClientVGUI001");
    module.request("GameClientExports001");
    const auto connect = resolve<ClientExport>(module.handle, "F");
    const auto initialize = resolve<Initialize>(module.handle, "Initialize");
    const auto shutdown = resolve<Shutdown>(module.handle, "HUD_Shutdown");
    connect(client.data());
    const char *names[] = {"Initialize","HUD_Init","HUD_VidInit","HUD_Redraw"};
    for (unsigned i = 0; i < 4; ++i)
        if (client[i] != reinterpret_cast<void *>(GetProcAddress(module.handle, names[i])))
            throw "Invalid native HUD interface table";
    if (client[26] != reinterpret_cast<void *>(shutdown)) throw "Invalid shutdown entry";
    std::puts("UI: native client callback table returned");
    auto result = initialize(&engine, 7);
    std::printf("UI: Initialize=%d version=7 events=%u distinct=%u modules=%u cvars=%u\n", result,
        session.hookCalls, static_cast<unsigned>(session.events.size()), static_cast<unsigned>(session.modules.size()),
        static_cast<unsigned>(session.variables.size()));
    if (result != 1 || session.initCalls != 1 || session.hookCalls != 185 || !session.events.count("events/glock1.sc") ||
        !session.variables.count("cl_pmanstats") || session.modules.size() != 2 || session.rejected)
        throw "Incomplete original client initialization";
    const auto load = method<LoadScheme>(schemes, 1);
    const auto lookup = method<FindScheme>(schemes, 4);
    const auto base = load(schemes, "Resource/TrackerScheme.res", "BaseUI");
    std::printf("UI: base scheme=%u\n", base);
    if (!base) throw "No BaseUI scheme";
    UIFactory providers[] = {localFactory, vgui.factory, filesystem, ui.factory, module.factory};
    if (lobby) {
        std::puts("GameUI: initializing GameUI007");
        method<InitClientUI>(menu, 1)(menu, providers, 5);
        std::printf("GameUI: initialized panels=%zu textures=%zu\n", surface.panels.size(), surface.textures.size());
        auto *basePanel = tree.find("BasePanel");
        if (!basePanel) throw "GameUI did not create its base panel";
        surface.desktop = basePanel;
        tree.report(basePanel,0);
    }
    method<InitClientUI>(viewport, 1)(viewport, providers, 5);
    std::set<unsigned> ids = {base};
    for (const char *tag : {"ClientScheme", "TutorScheme", "CareerClientScheme"}) {
        const auto id = lookup(schemes, tag);
        std::printf("UI: %s scheme=%u\n", tag, id);
        if (!id || !ids.insert(id).second) {
            if (std::strcmp(tag, "CareerClientScheme") || id != base ||
                !surface.readFile("Resource/CareerClientScheme.res").empty())
                throw "Missing client scheme or fallback returned";
            std::puts("UI: no CareerClientScheme.res in mounted archives, BaseUI fallback");
        }
    }
    std::printf("UI: fonts created=%u loaded=%u unavailable=%u\n", surface.created, surface.loaded, surface.failed);
    using Scheme = void *(__thiscall *)(void *, unsigned);
    using Font = unsigned (__thiscall *)(void *, const char *, bool);
    auto *scheme = method<Scheme>(schemes, 9)(schemes, lookup(schemes, "ClientScheme"));
    session.font = method<Font>(scheme, 3)(scheme, "InGame20", false);
    int wide = 0, tall = 0;
    measure("100", &wide, &tall);
    std::printf("UI: InGame20=%d sample=%dx%d\n", session.font, wide, tall);
    if (lobby) {
        for (const auto &tex : surface.textures)
            std::printf("GameUI: initial %s %dx%d\n", tex.second.path.c_str(), tex.second.w, tex.second.h);
        using Start = void (__thiscall *)(void *, ClientServices *, int, void *);
        std::puts("GameUI: creating original main panel");
        // The last parameter is an optional module system, unused by this build's UI.
        method<Start>(menu, 2)(menu, &engine, 7, nullptr);
        std::printf("GameUI: started panels=%zu textures=%zu state=%d visible=%d\n", surface.panels.size(),
            surface.textures.size(), method<State>(menu, 28)(menu), method<Visible>(menu,11)(menu));
        using Action = void (__thiscall *)(void *);
        using Resize = void (__thiscall *)(void *, void *, int, int);
        using Paint = void (__thiscall *)(void *, void *, bool, bool);
        auto *root = surface.desktop;
        auto *main = tree.find("CSOMainPanel","GameUI");
        if (!main || tree.root(main)!=root) throw "Original CSO main panel is missing";
        tree.report(root,0);
        tree.report(main,0);
        method<Resize>(panel,4)(panel, root, surface.windowWidth, surface.windowHeight);
        std::puts("GameUI: activating GameUI007");
        method<Action>(menu, 4)(menu);
        std::printf("GameUI: activated state=%d visible=%d\n",method<State>(menu,28)(menu),method<Visible>(menu,11)(menu));
        session.core.directory = directory;
        if (directory) DirectoryCommand::populate(menu,*directory);
        using Solve = void (__thiscall *)(void *,void *,bool);
        auto renderPage = [&]() {
            // The first pass creates and sizes the shared ListPanel cell.
            // On the next pass the first column has its final text metrics.
            for (int frame = 0; frame < 2; ++frame) {
                glyphs.beginFrame();
                surface.paints = surface.fills = surface.touched = 0;
                surface.activePanels = surface.presentations = 0;
                std::fill(surface.buffer.begin(),surface.buffer.end(),Surface::Pixel{});
                method<Solve>(&surface,110)(&surface,root,false);
                if (frame) tree.report(main,6);
                method<Paint>(panel,46)(panel,root,true,true);
                // Native PaintTraverse excludes popups. Draw the visible ones
                // in surface order after the embedded panel.
                const auto popups = surface.popups;
                for (void *p : popups) {
                    if (!surface.panels.count(p) || surface.panels.at(p).minimized) continue;
                    auto *v = p;
                    while (v && method<bool (__thiscall *)(void *,void *)>(panel,15)(panel,v)) {
                        if (v == root) break;
                        v = tree.parent(v);
                    }
                    if (v == root && p != root) method<Paint>(panel,46)(panel,p,true,true);
                }
            }
            std::printf("GameUI: panels=%u presentations=%u textures=%u fills=%u pixels=%u glyphs=%u/%u missing=%u\n",
                surface.activePanels,surface.presentations,surface.paints,surface.fills,
                surface.touched,glyphs.painted,glyphs.glyphs,glyphs.missing);
            if (glyphs.missing || !glyphs.painted || !surface.previous.empty()) throw "Incomplete native menu paint";
        };
        auto rendered = [&](const std::wstring &value) {
            return std::find(glyphs.strings.begin(),glyphs.strings.end(),value) != glyphs.strings.end();
        };
        auto pump = [&]() { method<Action>(system,6)(system); };
        auto dispatch = [&](POINT pos, bool twice) {
            using Move = void (__thiscall *)(void *,int,int);
            using Button = void (__thiscall *)(void *,int);
            Surface::setPointer(&surface,nullptr,pos.x,pos.y);
            method<Move>(input,43)(input,pos.x,pos.y);
            pump();
            for (unsigned slot : {44u,46u,45u,46u}) {
                if (!twice && slot == 45) break;
                method<Button>(input,slot)(input,0);
                pump();
            }
            pump();
        };
        void *servers = nullptr;
        if (login) {
            if (directory || room.facade.player.id) throw "Login requires an empty lobby";
            method<Action>(system,3)(system);
            startLogin(menu,system,tree);
            renderPage();
            checkLogin(tree,surface,glyphs);
            captureMenu(surface);
            method<Action>(system,4)(system);
        } else if (commerce) {
            const unsigned page=commerce==1 ? 13u : 14u;
            if (page==14) {
                session.records.loadPrizes(surface.readFile);
                session.shop.loadPrizes(session.records.prizes.decoder);
            }
            auto &player=room.facade.player;
            auto &inventory=session.inventory;
            auto &loadout=session.weapons.loadout;
            unsigned owner=0;
            std::vector<BYTE> snapshot;
            CommercePacket currentPacket;
            auto receive=[&](unsigned equipItem=0,std::time_t equipRequestedAt=0) {
                auto incoming=readLobbyFrame(CommercePacket::maxSize);
                CommercePacket packet;
                if (!packet.decode(incoming.data(),incoming.size(),owner,page) || packet.equipResult()!=bool(equipItem) ||
                    (equipItem && !packet.equipmentReceipt(currentPacket,equipItem,equipRequestedAt,std::time(nullptr))))
                    throw "Invalid local commerce snapshot";
                if (packet.dropExpiredDeagle(incoming,std::time(nullptr)) && !packet.decode(incoming.data(),incoming.size(),owner,page))
                    throw "Invalid local commerce snapshot";
                snapshot.swap(incoming);
                currentPacket=packet;
                owner=player.id=packet.character;
                player.display=L"P"+std::to_wstring(owner);
                player.points=packet.coins;
                inventory.load(session.records,packet);
                auto equipped=[&](unsigned offset) {
                    const auto id=packet.word(packet.loadout+offset);
                    if (!inventory.current()->byItem(id)) throw "Missing local equipment";
                    return static_cast<int>(id);
                };
                loadout.characterId=equipped(2);
                loadout.selected=packet.loadout[4];
                for (int index=0;index<3;++index)
                    for (int slot=0;slot<4;++slot)
                        loadout.equipment[index][slot]=equipped(7+index*8+slot*2);
                session.shop.load(session.records,packet.offers,143);
                return packet;
            };
            auto center=[&](const char *name) {
                auto *btn=tree.find(name,"GameUI");
                if (!btn) throw "Missing commerce button";
                const auto g=tree.geometry(btn);
                if (!g.visible || g.width<1 || g.height<1) throw "Inactive commerce button";
                return POINT{g.screenX+g.width/2,g.screenY+g.height/2};
            };
            surface.attachDialogs=true;
            std::puts("Commerce: profile");
            receive();
            renderPage();
            method<Action>(system,3)(system);
            dispatch(center(page==13?"ShopButton":"InventoryButton"),false);
            renderPage();
            if (page==13) {
                dispatch(center("AllItem"),false);
                renderPage();
            }
            auto popup=[&](const char *name)->void * {
                for (auto *p:surface.popups) {
                    if (!surface.panels.count(p) || surface.panels.at(p).minimized || tree.name(p)!=name) continue;
                    auto *v=p;
                    while (v && tree.geometry(v).visible && v!=root) v=tree.parent(v);
                    if (v==root) return p;
                }
                return nullptr;
            };
            auto buttonOn=[&](void *dialog,const char *name) -> void * {
                if (!dialog) return nullptr;
                for (int i=0;i<tree.count(dialog);++i) {
                    auto *b=tree.child(dialog,i);
                    if (tree.name(b)==name) return b;
                }
                return nullptr;
            };
            auto inside=[&](void *control,POINT pos) {
                if (!control) return false;
                const auto g=tree.geometry(control);
                return g.visible && pos.x>=g.left && pos.x<g.right && pos.y>=g.top && pos.y<g.bottom;
            };
            auto hit=[&](void *dialog,const char *button,POINT pos) { return inside(buttonOn(dialog,button),pos); };
            auto painted=[&](void *control,std::wstring_view text,bool substring) {
                if (!control) return false;
                const auto g=tree.geometry(control);
                if (!g.visible) return false;
                for (size_t i=0;i<glyphs.strings.size();++i) {
                    const auto pos=glyphs.origins.at(i);
                    if (pos.x>=g.left && pos.x<g.right && pos.y>=g.top && pos.y<g.bottom &&
                        (substring ? glyphs.strings[i].find(text)!=std::wstring::npos : glyphs.strings[i]==text)) return true;
                }
                return false;
            };
            auto labelAt=[&](void *container,const char *name,std::wstring_view text) {
                return painted(buttonOn(container,name),text,false);
            };
            auto visibleOffer=[&](void *detail) {
                for (auto *p:session.shop.display) {
                    const auto &option=p->data.options[0];
                    const auto *name=ClientItems::Record::localized<1>(p->definition(),nullptr);
                    if (labelAt(detail,"ItemName",name) && labelAt(detail,"Price",std::to_wstring(option.price)) &&
                        labelAt(detail,"CurrentMoney",std::to_wstring(player.points))) return option.offerId;
                }
                throw "Shop selection does not match painted item or price";
            };
            struct EquipmentReply { int target=0, before=0; unsigned code=0, refresh=0; } equipReply;
            auto pistol=[&](int id,std::time_t now=std::time(nullptr))->Stock::Item * {
                auto *item=static_cast<Stock::Item *>(inventory.current()->byItem(id));
                return item && item->equipPistol(now) && currentPacket.allowsEquip(id,now) ? item : nullptr;
            };
            if (page==14) loadout.submit=[&](int item) {
                const auto requestedAt=std::time(nullptr);
                if (!pistol(item,requestedAt)) return;
                equipReply={item,loadout.equipment[loadout.selected][1],0,inventory.refreshes};
                std::printf("Commerce: equip %d\n",item);
                if (std::fflush(stdout)) throw "Cannot flush equipment request";
                // Original GameUI refreshes its registered inventory panels
                // when the selection callback returns. Install the reply first.
                equipReply.code=receive(item,requestedAt).result;
            };
            unsigned approved=0;
            bool receiptShown=false, success=false;
            const wchar_t *boxMessage=nullptr;
            bool boxWon=false, boxReplyPending=false;
            for (unsigned frame=1;;++frame) {
                if (frame>CommercePacket::maxPages || method<State>(menu,28)(menu)!=static_cast<int>(page))
                    throw "Unexpected commerce page";
                void *detail=popup("ItemBuyingDlg"), *confirm=popup("BuyConfirmDlg");
                if (confirm && (!detail || !approved)) throw "Unexpected purchase confirmation";
                if (detail && !confirm && !receiptShown) {
                    // Allow the native weapon gauges to finish animating.
                    Sleep(350);
                    pump();
                    renderPage();
                }
                auto *decoder=page==14 ? popup("LuckyItemDlg") : nullptr;
                auto *boxResult=boxMessage ? popup(boxWon?"LuckyItemResultDlg":"") : nullptr;
                const unsigned state=boxResult ? 5u : decoder ? 4u : receiptShown ? 3u : confirm ? 2u : detail ? 1u : 0u;
                if (decoder) {
                    const auto count=Inventory::boxCount(&inventory,nullptr);
                    const auto *format=find(local,"CSO_BoxNumberFormat");
                    if (!format || !labelAt(decoder,"BoxNumber",Stock::Item::numbers(format,{count})))
                        throw "Original password box count does not match local inventory";
                }
                if (boxReplyPending) {
                    auto *label=boxWon ? buttonOn(boxResult,"ItemName") : boxResult;
                    if (!painted(label,boxMessage,true))
                        throw "Original password box result text not displayed";
                    boxReplyPending=false;
                }
                if (!boxResult) boxMessage=nullptr;
                auto *manager=tree.find("ItemManagerDlg","GameUI");
                if (!labelAt(manager,"PointAmount",std::to_wstring(player.points)))
                    throw "Original points display does not match local balance";
                if (receiptShown && (!popup("") || (success && !rendered(L"道具购买成功。"))))
                    throw "Original purchase message not displayed";

                CommercePacket::EquipTarget target;
                void *gridView=nullptr;
                std::vector<void *> itemButtons;
                if (page==14 && state==0) {
                    const int secondary=loadout.equipment[loadout.selected][1];
                    auto *candidate=pistol(secondary==6 ? 4 : 6);
                    if (candidate || equipReply.target) {
                        auto *selected=static_cast<Stock::Item *>(inventory.current()->byItem(secondary));
                        auto *slot=buttonOn(buttonOn(manager,"StudioModelViewDlg"),"SecondaryWeaponGridView");
                        if (!selected || !painted(slot,Stock::Item::localized<1>(selected,nullptr),false))
                            throw "Original secondary weapon display does not match equipment snapshot";
                    }
                    if (equipReply.target) {
                        if (inventory.refreshes<=equipReply.refresh) throw "Missing original equipment refresh";
                        std::printf("GameUI: stock equip group=%d slot=1 before=%d target=%d after=%d code=%u\n",
                                    loadout.selected,equipReply.before,equipReply.target,secondary,equipReply.code);
                        equipReply={};
                    }
                    auto *warehouse=buttonOn(buttonOn(manager,"InventoryMainDlg"),"InventoryDlg");
                    gridView=buttonOn(warehouse,"InventoryGridView");
                    auto *cards=buttonOn(gridView,"CellPanelRoot");
                    const auto *equipText=find(local,"CSO_Equip_Btn");
                    if (!cards || !equipText || !*equipText) throw "Missing original inventory controls";
                    for (int i=0;i<tree.count(cards);++i) {
                        auto *card=tree.child(cards,i);
                        if (tree.name(card)!="CellPanel" || !tree.geometry(card).visible) continue;
                        auto *fields=buttonOn(card,"FieldsRoot");
                        if (!fields || !tree.geometry(fields).visible) continue;
                        const bool candidateCard=candidate && labelAt(fields,"VALT_TEXT_WITH_UNDER_LINE",
                            Stock::Item::localized<1>(candidate,nullptr));
                        for (int field=0;field<tree.count(fields);++field) {
                            auto *button=tree.child(fields,field);
                            if (tree.name(button)!="VALT_BUTTON") continue;
                            const auto g=tree.geometry(button);
                            if (!g.visible || g.left>=g.right || g.top>=g.bottom) continue;
                            itemButtons.push_back(button);
                            if (!candidateCard || !painted(button,equipText,false)) continue;
                            const CommercePacket::EquipTarget bounds{static_cast<unsigned>(candidate->definition->fields[0]),
                                static_cast<unsigned>(g.left),static_cast<unsigned>(g.top),
                                static_cast<unsigned>(g.right),static_cast<unsigned>(g.bottom)};
                            if (target.item || !bounds.valid()) throw "Ambiguous original equipment control";
                            target=bounds;
                        }
                    }
                }
                if (equipReply.target) throw "Original equipment result left the inventory page";
                captureMenu(surface);
                if (target.item) std::printf("Commerce: equip-target %u %u %u %u %u\n",target.item,
                    target.left,target.top,target.right,target.bottom);
                std::printf("Commerce: page=%u state=%u\n",page,state);
                const auto gesture=readLobbyFrame(6);
                if (!CommercePacket::gesture(gesture.data(),gesture.size(),page)) throw "Invalid commerce gesture";
                if (gesture[1]==2) break;
                POINT pos{static_cast<LONG>(CommercePacket::word(gesture.data()+2)),
                          static_cast<LONG>(CommercePacket::word(gesture.data()+4))};
                const bool buy=state==1 && !gesture[1] && hit(detail,"BuyProductButton",pos);
                const bool accept=state==2 && !gesture[1] && hit(confirm,"OK",pos);
                if (buy) approved=visibleOffer(detail);
                bool draw=false;
                if (page==14) {
                    const bool stocked=Inventory::quantity(&inventory,nullptr,165) && Inventory::boxCount(&inventory,nullptr);
                    const bool lucky=stocked && CommercePacket::opensBox(pos.x,pos.y) &&
                        inside(tree.find("LuckyItem","GameUI"),pos);
                    const bool category=pos.x>=463 && pos.x<495 && pos.y>=109 && pos.y<432;
                    const bool grid=inside(gridView,pos);
                    const bool onItemButton=std::any_of(itemButtons.begin(),itemButtons.end(),
                        [&](void *button) { return inside(button,pos); });
                    const bool boxButton=state==4 && !gesture[1] && hit(decoder,"BoxButton",pos);
                    draw=boxButton && stocked && CommercePacket::confirmsBox(pos.x,pos.y);
                    if (!gesture[1] && target.hit(pos.x,pos.y) && pistol(target.item)) {
                        loadout.armed=static_cast<int>(target.item);
                        dispatch(pos,false);
                        loadout.armed=0;
                    } else if ((state==4 && !gesture[1] && inside(decoder,pos) && (!boxButton || draw)) ||
                        (state==5 && !gesture[1] && inside(boxResult,pos)) ||
                        (state==0 && (category || (grid && !onItemButton) || (lucky && !gesture[1])))) dispatch(pos,false);
                } else if (pos.y>=85 && pos.y<734 && (!state || !gesture[1])) dispatch(pos,gesture[1]==1);
                receiptShown=false;
                if (session.shop.requestedOffer) {
                    if (approved!=session.shop.requestedOffer || !accept || page!=13) throw "Purchase outside confirmation";
                    std::printf("Commerce: buy %d %u\n",session.shop.requestedItem,session.shop.requestedOffer);
                    const unsigned code=receive().result;
                    const char *hints[]={"","","BUY_FAIL_NO_POINT","BUY_FAIL_DUPLICATE_INFINITE_ITEM",
                                         "BUY_FAIL_NOITEM","BUY_FAIL_SYSTEM_ERROR"};
                    // The 9D points bit causes the facade to notify its
                    // registered balance listeners before the next paint.
                    for (size_t i=0;i<room.facade.watchers.size();++i) {
                        auto *observer=room.facade.watchers[i];
                        method<Action>(observer,0)(observer);
                    }
                    success=code==1;
                    session.shop.receipt(success,hints[code]);
                    session.shop.refresh();
                    pump();
                    receiptShown=true;
                }
                if (session.inventory.requestedBox) {
                    if (!draw) throw "Password box request outside native confirmation";
                    const auto slot=session.inventory.requestedBox;
                    auto *chip=static_cast<Stock::Item *>(session.inventory.current()->byKey(slot));
                    if (!chip) throw "Selected original decoder was removed";
                    std::printf("Commerce: draw %u\n",slot);
                    if (std::fflush(stdout)) throw "Cannot flush password box request";
                    const auto packet=receive();
                    session.inventory.requestedBox=0;
                    boxWon=packet.result==CommercePacket::boxSuccess;
                    if (boxWon) {
                        const auto &pool=session.records.prizes.decoder.rows;
                        const auto prize=std::find_if(pool.begin(),pool.end(),[&](const ClientItems::Prize &row) {
                            return static_cast<unsigned>(row.product)==packet.product;
                        });
                        if (prize==pool.end() || !prize->item || static_cast<unsigned>(prize->item->fields[0])!=packet.item ||
                            static_cast<unsigned>(prize->grade)!=packet.grade || !packet.includesPrize())
                            throw "Password box result does not match original reward table";
                        boxMessage=ClientItems::Record::localized<1>(prize->item,nullptr);
                    } else {
                        const auto key="CSO_Gachapon_"+std::string(packet.hint);
                        boxMessage=find(local,key.c_str());
                    }
                    if (!boxMessage || !*boxMessage) throw "Missing original password box result label";
                    session.inventory.boxReceipt(packet,chip->definition);
                    pump();
                    boxReplyPending=true;
                }
                if (!popup("BuyConfirmDlg")) approved=0;
                renderPage();
            }
            loadout.submit={};
            std::puts("Commerce: closed");
            method<Action>(system,4)(system);
        } else {
            renderPage();
            servers = tree.find("MainServerListDlg","GameUI");
            if (!servers || tree.parent(servers) != main || !tree.geometry(servers).visible ||
                method<State>(menu,28)(menu) != 1 || !method<Visible>(menu,11)(menu) ||
                !rendered(L"服务器目录") || !rendered(L"刷新") || !rendered(L"快速进入"))
                throw "Missing original server selection UI";
            if (directory && (!rendered(directory->name) || !rendered(L"可以连接") || !rendered(L"无限制")))
                throw "Original server list row not painted";
            std::puts("GameUI: original server list painted");
            if (!directory || !directory->manual) captureMenu(surface);
        }
        if (directory) {
            auto present = [&](unsigned page) {
                captureMenu(surface,page == 1 ? MenuPage::Servers : page == 2 ? MenuPage::Channels :
                                    page == 3 ? MenuPage::Rooms : MenuPage::Members);
                std::printf("GameUI: manual page=%u\n",page);
                std::fflush(stdout);
            };
            unsigned retries = 0;
            auto click = [&](const std::wstring &name, unsigned page, auto received) {
                for (;;) {
                    const auto found = std::find(glyphs.strings.begin(),glyphs.strings.end(),name);
                    if (found == glyphs.strings.end()) throw "Cannot target an unpainted row";
                    const auto origin = glyphs.origins.at(found - glyphs.strings.begin());
                    if (!directory->manual) {
                        dispatch(origin,page <= 3);
                        return;
                    }
                    present(page);
                    POINT point{};
                    if (readManualTarget(page,name,origin,point)) {
                        dispatch(point,page <= 3);
                        if (received()) return;
                    }
                    if (++retries > maxManualRetries) throw "Too many missed lobby clicks";
                    renderPage();
                }
            };
            const auto &chosen = directory->channels.back();
            using Switch = void (__thiscall *)(void *,int);
            auto showRoom=[&](const LobbyReplyData &reply,const LobbyMembers &members) {
                room.facade.roomStatus = find(local,"#CSO_Room_State_Waiting");
                session.gameRoom.id = members.room;
                session.mainOptions.capacity = static_cast<unsigned char>(reply.capacity);
                room.options.bots.difficulty = reply.difficulty;
                auto &limits = room.options;
                limits.rounds = members.winLimit;
                limits.kills = members.killLimit;
                limits.minutes = members.timeLimit;
                limits.roundMinutes = members.roundTime;
                limits.roundReads = limits.killReads = limits.minuteReads = limits.roundMinuteReads = 0;
                session.players.load(members);
                std::printf("GameUI: membership received members=%d\n",directory->returnRoom?1:2);
                method<Switch>(menu,25)(menu,4);
                session.mainOptions.loadMap(surface.readFile,reply.map);
                room.options.roomName = reply.name;
                room.options.capacity = session.mainOptions.capacity;
                std::printf("GameUI: updating %zu room option listeners\n",room.options.panels.size());
                for (auto *watcher : room.options.panels) method<Action>(watcher,0)(watcher);
                session.players.publish(members);
                pump();
                renderPage();
                auto *inside = tree.find("GameRoomDlg","GameUI");
                if (!inside || tree.parent(inside) != main || !tree.geometry(inside).visible ||
                    method<State>(menu,28)(menu) != 4 || !method<Visible>(menu,11)(menu))
                    throw "Actual room UI was not activated";
                if (!limits.roundReads || !limits.killReads || !limits.minuteReads || !limits.roundMinuteReads)
                    throw "Original room did not query all four limits";
                std::printf("GameUI: room limits read win=%u kill=%u time=%u round=%u\n",
                    limits.rounds, limits.kills, limits.minutes, limits.roundMinutes);
                // Mode 24 clamps the native options dropdown to 8 even
                // when the authoritative roster capacity is 12.
                const auto limit = (directory->returnRoom?L"(1/":L"(2/") + std::to_wstring(reply.capacity) + L")";
                if (!rendered(L"玩家列表") || !rendered(limit) || (!directory->returnRoom && !rendered(L"准备完毕")) ||
                    !rendered(reply.name) ||
                    !rendered(L"生命之树(Bigtree)") || !rendered(TextService::gameMode(&session.text,nullptr,reply.mode)) ||
                    !rendered(members.players[0].name) || (!directory->returnRoom && !rendered(members.players[1].name)))
                    throw "Original room did not paint the expected members";
                // Compare the visible selections, not only the four
                // option lookups. Identify each row by its native label.
                auto selection = [&](const wchar_t *label, const std::wstring &value) {
                    for (size_t i=0; i<glyphs.strings.size(); ++i) {
                        if (glyphs.strings[i] != label) continue;
                        const auto from = glyphs.origins.at(i);
                        for (size_t j=0; j<glyphs.strings.size(); ++j) {
                            const auto at = glyphs.origins.at(j);
                            if (at.x > from.x && at.x < 290 && std::abs(at.y-from.y) < 9 &&
                                glyphs.strings[j] == value) return true;
                        }
                    }
                    return false;
                };
                if (!selection(L"最大玩家数",std::to_wstring(directory->returnRoom?8:reply.capacity)) ||
                    !selection(L"胜利目标", std::to_wstring(limits.rounds) + L"局") ||
                    !selection(L"游戏时间", std::to_wstring(limits.minutes)) ||
                    !selection(L"单局时间", std::to_wstring(limits.roundMinutes)))
                    throw "Original mode 24 limit selection not painted";
                if (!directory->manual) captureMenu(surface,MenuPage::Members);
                std::puts("GameUI: room controls activated");
            };
            method<Action>(system,3)(system);
            if (directory->returnRoom) {
                // The lobby connection is still in its channel. Only restore
                // the owner's panel from the server snapshot, never rejoin.
                std::puts("GameUI: requesting owner room");
                const auto frame=readLobbyFrame(maxLobbyMembersBytes);
                LobbyMembers members;
                if (!parseOwnerRoom(frame.data(),frame.size(),members)) throw "Invalid owner snapshot";
                room.facade.serverCategory=directory->category;
                room.facade.serverName=directory->name;
                room.facade.channelName=chosen.name;
                session.core.selectedServer=directory->id;
                session.core.serverCategory=directory->category;
                session.core.selectedChannel=chosen.id;
                session.players.bind(8,&PlayerList::requestStart);
                const LobbyReplyData reply{members.room,24,115,1,12,7,L"巨树"};
                showRoom(reply,members);
                session.chats.enableRoom();
                if (!session.players.player->host || session.players.ordered.size()!=1)
                    throw "Original room did not restore ownership";
                std::printf("GameUI: owner room=%u character=%u column=%u\n",members.room,members.local,
                            session.players.player->column);
                // The owner arrives with opponents configured. Only the
                // confirmed room reply can change its BOT count.
                bool opponent=directory->ownerHasBots, editing=false, retry=false;
                std::wstring typed;
                auto keyCode=[&](int code) {
                    using Key=void (__thiscall *)(void *,int);
                    for (unsigned slot:{48u,49u,51u}) { method<Key>(input,slot)(input,code); pump(); }
                };
                for (unsigned screen=1;;++screen) {
                    if (screen>maxOwnerPages) throw "Too many owner frames";
                    const std::wstring label=L"开始游戏";
                    const auto it=std::find(glyphs.strings.begin(),glyphs.strings.end(),label);
                    if (it==glyphs.strings.end()) throw "No start button in owner room";
                    const auto origin=glyphs.origins.at(it-glyphs.strings.begin());
                    std::printf("GameUI: owner state editing=%d retry=%d\n",int(editing),int(retry));
                    present(4);
                    const auto bytes=readLobbyFrame(6);
                    if (bytes==std::vector<BYTE>{4,2,0,0,0,0}) {
                        std::puts("GameUI: owner leave");
                        break;
                    }
                    retry=false;
                    if (ownerKey(bytes.data(),bytes.size())) {
                        if (!editing) throw "Inactive room chat";
                        const BYTE ch=bytes[2];
                        if (ch==8) {
                            if (!typed.empty()) { keyCode(66); typed.pop_back(); }
                        } else if (ch==13) {
                            const int bots=ownerBotCommand(typed);
                            if (bots<0) retry=true;
                            else {
                                keyCode(64);
                                // Validate the original control's callback before
                                // forwarding only the number, never command text.
                                if (session.chats.sent!=typed) throw "Missing original chat callback";
                                session.chats.sent.clear();
                                std::printf("GameUI: owner bots=%d\n",bots);
                                const auto confirmed=readLobbyFrame(2);
                                if (confirmed.size()!=2 || confirmed[0]!=4 || confirmed[1]!=bots)
                                    throw "Mismatched original BOT reply";
                                session.chats.confirmBots(bots);
                                pump();
                                renderPage();
                                if (!rendered(session.chats.display)) throw "Missing original room chat response";
                                std::printf("GameUI: owner confirmed=%d\n",bots);
                                opponent=bots>0;
                                typed.clear();
                                editing=false;
                                continue;
                            }
                        } else if (typed.size()<7) {
                            using Text=void (__thiscall *)(void *,wchar_t);
                            method<Text>(input,50)(input,ch);
                            pump();
                            typed+=ch;
                        } else throw "Excess owner command input";
                    } else {
                        POINT pos{};
                        if (!parseManualClick(bytes.data(),bytes.size(),4,pos)) throw "Invalid return gesture";
                        if (pos.x>=416 && pos.x<726 && pos.y>=707 && pos.y<730) {
                            if (!editing) dispatch(pos,false);
                            editing=true;
                        } else if (directory->registeredOwner && typed.empty() && ownerTab(pos)!=OwnerTab::None) {
                            const bool store=ownerTab(pos)==OwnerTab::Shop;
                            auto *button=tree.find(store?"ShopButton":"InventoryButton","GameUI");
                            if (!button) throw "Missing owner toolbar button";
                            const auto g=tree.geometry(button);
                            bool visible=g.visible;
                            for (auto *p=tree.parent(button);p && visible;p=tree.parent(p)) visible=tree.geometry(p).visible;
                            if (visible && pos.x>=g.left && pos.x<g.right && pos.y>=g.top && pos.y<g.bottom &&
                                pos.x>=g.screenX && pos.x<g.screenX+g.width && pos.y>=g.screenY && pos.y<g.screenY+g.height) {
                                std::puts(store?"GameUI: owner shop":"GameUI: owner stock");
                                break;
                            }
                            retry=true;
                        } else if (opponent && typed.empty() && nearMenuText(4,label,origin,pos)) {
                            dispatch(pos,false);
                            if (session.players.requestedStart) {
                                std::puts("GameUI: owner start");
                                break;
                            }
                            retry=true;
                        } else retry=true;
                    }
                    if (retry && ++retries>maxManualRetries) throw "Too many missed room clicks";
                    renderPage();
                }
                std::fflush(stdout);
            } else {
                std::puts("GameUI: requesting channel page");
                click(directory->name,1,[&] { return session.core.selectedServer != 0; });
                if (!session.core.selectedServer) throw "Server selection callback not received";
                std::printf("GameUI: channel state=%d visible=%d\n",method<State>(menu,28)(menu),method<Visible>(menu,11)(menu));
                renderPage();
                auto *channels = tree.find("MainChannelListDlg","GameUI");
                if (!channels || tree.parent(channels) != main || !tree.geometry(channels).visible ||
                    tree.geometry(servers).visible || method<State>(menu,28)(menu) != 2 ||
                    !method<Visible>(menu,11)(menu) || !rendered(L"频道目录") || !rendered(L"频道名称"))
                    throw "Missing original channel selection UI";
                std::map<std::wstring,size_t> expected;
                for (const auto &entry : directory->channels) {
                    const auto key = "#CSO_Channel_Status" + std::to_string((std::min)(entry.status/200,3u));
                    const auto *status = find(local,key.c_str());
                    if (!status || !*status || status[0] == L'#') throw "Missing localized channel load";
                    ++expected[entry.name];
                    ++expected[status];
                }
                for (const auto &item : expected)
                    if (static_cast<size_t>(std::count(glyphs.strings.begin(),glyphs.strings.end(),item.first)) != item.second)
                        throw "Original channel list text mismatch";

                if (!directory->manual) captureMenu(surface,MenuPage::Channels);
                click(chosen.name,2,[&] { return session.core.selectedChannel != 0; });
                if (session.core.selectedChannel != chosen.id || !surface.polls || surface.polls != surface.layoutUpdates)
                    throw "Channel selection callback not received";
                std::printf("GameUI: VGUI input verified frames=%u sounds muted=%u\n",surface.polls,
                            surface.sounds+session.musicRequests);
                std::printf("GameUI: directory verified servers=1 channels=%zu\n", directory->channels.size());
                if (directory->live) {
                    std::fflush(stdout);
                    const auto reply = readLobbyLists();
                    if (directory->manual && reply.players != 1) throw "Expected a single public room owner";
                    room.facade.serverCategory = directory->category;
                    room.facade.serverName = directory->name;
                    room.facade.channelName = chosen.name;
                    auto *rooms = session.core.observers.at(33);
                    if (!rooms || method<State>(menu,28)(menu) != 2) throw "Missing original room list listener";
                    method<Switch>(menu,25)(menu,3);
                    session.core.listedRoom = reply.id;
                    fillRoomList(rooms,reply);
                    pump();
                    renderPage();
                    auto *page = tree.find("MainRoomListDlg","GameUI");
                    if (!page || tree.parent(page) != main || !tree.geometry(page).visible ||
                        tree.geometry(channels).visible || method<State>(menu,28)(menu) != 3 ||
                        !method<Visible>(menu,11)(menu) || !rendered(chosen.name+L"房间列表") || !rendered(L"房间名") ||
                        !rendered(L"地图") || !rendered(L"新建房间") || !rendered(L"进入房间"))
                        throw "Missing original room list UI";
                    if (reply.id) {
                        const auto *mode = TextService::gameMode(&session.text,nullptr,reply.mode);
                        const auto *difficulty = TextService::difficulty(&session.text,nullptr,reply.difficulty);
                        const auto count = std::to_wstring(reply.players) + L"/" + std::to_wstring(reply.capacity);
                        if (!rendered(reply.name) || !rendered(std::to_wstring(reply.id)) ||
                            !rendered(std::wstring(mode) + L"(" + difficulty + L")") ||
                            (!rendered(count) && !rendered(count + L" ")))
                            throw "Missing public room details";
                    }
                    if (!directory->manual) captureMenu(surface,MenuPage::Rooms);
                    std::puts("GameUI: original room list painted");
                    if (reply.id) {
                        click(reply.name,3,[&] { return session.core.selectedRoom != 0; });
                        if (session.core.selectedRoom != reply.id) throw "Room selection callback not received";
                        const auto members = readMembers(reply);
                        if (directory->manual && !manualGuest(members)) throw "Expected an unready room visitor";
                        showRoom(reply,members);
                        const auto *ready = find(local,"#CSO_Ready_Game");
                        const auto *cancel = find(local,"#CSO_Cancel_Ready_Game");
                        if (!ready || !cancel || !*ready || !*cancel) throw "No localized ready button";
                        auto setReady = [&](int expectedState) {
                            click(expectedState ? ready : cancel,expectedState ? 4 : 5,
                                  [&] { return session.players.pending >= 0; });
                            if (session.players.pending != expectedState) throw "No matching ready action";
                            const auto response = readLobbyFrame(7);
                            if (!validReadyReply(response.data(),response.size(),members.local,expectedState))
                                throw "Unmatched ready update";
                            session.players.confirm(response[6]);
                            pump();
                            renderPage();
                            if (!rendered(expectedState ? cancel : ready)) throw "Native ready button did not change";
                            std::printf("GameUI: confirmed ready=%d\n",expectedState);
                        };
                        setReady(2);
                        if (!directory->solo) setReady(0);
                        if (directory->manual) present(directory->finalPage());
                    }
                }
            }
            method<Action>(system,4)(system);
        }
        method<void (__thiscall *)(void *)>(menu, 3)(menu);
        shutdown();
        using Close = void (__thiscall *)(void *, bool);
        method<Close>(schemes, 10)(schemes, true);
        if (session.shutdownCalls != 1 || session.releases != 1) throw "Unexpected client shutdown";
        std::puts("GameUI: native base panel initialized and released");
        return;
    }
    using Image = void *(__thiscall *)(void *, const char *, bool, bool);
    using SizedImage = void *(__thiscall *)(void *, const char *, int, bool, bool);
    using ImageSize = void (__thiscall *)(void *, int *, int *);
    for (auto *name : {"resource/zombi/ZombiHeal", "resource/zombi/ZombiCrazy"}) {
        void *image = std::strstr(name, "Heal") ?
            method<Image>(schemes, 5)(schemes, name, true, false) :
            method<SizedImage>(schemes, 6)(schemes, name, 512, true, false);
        int w = 0, h = 0;
        method<ImageSize>(image, 5)(image, &w, &h);
        std::printf("UI: image %s %dx%d\n", name, w, h);
        using Paint = void (__thiscall *)(void *);
        method<Paint>(image, 0)(image);
    }
    std::printf("UI: VGUI image paints=%u sampled pixels=%u\n", surface.paints, surface.touched);
    if (surface.paints != 2 || !surface.touched || !surface.loaded) throw "VGUI rendering unavailable";
    variable("cl_lw","1",0);
    variable("gl_texsort","0",0);
    variable("gl_alphamin","0.25",0);
    variable("gl_zmax","4096",0);
    variable("developer","0",0);
    auto studio = dispatchTable(std::make_index_sequence<46>{});
    studio[11] = reinterpret_cast<void *>(&getVariable);
    studio[13] = reinterpret_cast<void *>(&Studio::chrome);
    studio[14] = reinterpret_cast<void *>(&Studio::counters);
    studio[16] = reinterpret_cast<void *>(&Studio::transforms<16>);
    studio[17] = reinterpret_cast<void *>(&Studio::transforms<17>);
    studio[18] = reinterpret_cast<void *>(&Studio::transforms<18>);
    studio[19] = reinterpret_cast<void *>(&Studio::transforms<19>);
    studio[40] = reinterpret_cast<void *>(&Studio::hardware);
    if (hud && hud->view) variable("crosshair","1",0);
    variable("cl_himodels","0",0);
    variable("r_drawentities","1",0);
    variable("r_hwaccel","0",0);
    using GetStudio = int (__cdecl *)(int, void **, void **);
    void *render = nullptr;
    const auto initStudio = resolve<GetStudio>(module.handle, "HUD_GetStudioModelInterface");
    if (initStudio(1, &render, studio.data()) != 1 || !render || *static_cast<int *>(render) != 1 ||
        session.studio.calls != 1) throw "Studio interface setup failed";
    std::puts("UI: software studio interface v1 connected");
    std::puts("UI: starting client viewport");
    method<void (__thiscall *)(void *)>(viewport, 2)(viewport);
    std::puts("UI: client viewport started");
    resolve<void (__cdecl *)()>(module.handle, "HUD_Init")();
    std::printf("UI: HUD_Init returned messages=%zu commands=%zu cvars=%zu textures=%zu locale=%u listeners=%zu offline=%u\n",
        session.messages.size(), session.commands.size(), session.variables.size(), surface.textures.size(),
        session.text.conversions, session.inventory.listeners.size(), session.offlineRequests);
    if (!session.noMouse || !session.noJoy || session.hudCalls != 1) throw "Missing HUD startup notifications";
    for (const auto *name : {"ResetHUD","GameMode","Health","Battery","RoundTime","CurWeapon"})
        if (!session.messages.count(name)) throw "Missing HUD message receiver";
    std::printf("UI: viewport panels=%zu popups=%zu\n", surface.panels.size(), surface.popups.size());
    variable("r_drawviewmodel","1",0);
    variable("lightgamma","2.5",0);
    variable("direct","0.9",0);
    const auto video = resolve<int (__cdecl *)()>(module.handle, "HUD_VidInit");
    std::puts("UI: entering HUD_VidInit");
    if (video() != 1 || session.videoCalls != 1) throw "HUD_VidInit failed";
    room.report();
    sprites.report(0);
    if (!room.initialized() || !sprites.loaded()) throw "Missing in-game state";
    std::puts("UI: HUD_VidInit verified");
    using Update = int (__cdecl *)(Scene::ClientData *, float);
    using Draw = int (__cdecl *)(float, int);
    const auto update = resolve<Update>(module.handle, "HUD_UpdateClientData");
    const auto draw = resolve<Draw>(module.handle, "HUD_Redraw");
    if (hud && hud->view) {
        // Empty pre-spawn command asks the native prediction client to
        // register and resolve weapon definitions before the first update.
        using PostRun=void (__cdecl *)(void *,void *,Game2012::MoveCommand *,int,double,unsigned);
        const auto post=resolve<PostRun>(module.handle,"HUD_PostRunCmd");
        std::vector<unsigned> from(8192), to(8192);
        Game2012::MoveCommand init{};
        post(from.data(),to.data(),&init,0,0.,0);
        std::puts("View: native weapon prediction initialized");
        if (hud->viewer) runDuoView(scene,sprites,*hud,module.handle,update,draw);
        else runView(scene,sprites,*hud,module.handle,update,draw);
        shutdown();
        method<void (__thiscall *)(void *,bool)>(schemes,10)(schemes,true);
        if (session.shutdownCalls!=1 || session.releases!=1) throw "Incomplete view shutdown";
        std::puts("UI: original in-game view shut down");
        return;
    }
    if (hud) {
        unsigned sent=0, index=0, emptyIcons=0;
        auto deliver = [&](HudTransfer::Message &m) {
            const auto it=session.messages.find(m.name);
            if (it==session.messages.end()) throw "No receiver for original game message";
            const int result=it->second(m.name.c_str(),static_cast<int>(m.body.size()),m.body.data());
            // CurWeapon with zero id clears the crosshair and returns zero.
            if (result!=1 && !(result==0 && m.name=="CurWeapon" && m.body==std::vector<BYTE>(5,0)))
                throw "Unexpected HUD message result";
            ++sent;
        };
        for (auto &m:hud->signOn) deliver(m);
        for (auto &frame:hud->frames) {
            ++index;
            std::copy_n(frame.origin,3,scene.data.origin);
            std::copy_n(frame.angles,3,scene.data.angles);
            std::copy_n(frame.weapons,8,scene.data.weapons);
            scene.frame(frame.time,frame.hp);
            sprites.beginFrame(0xff000000,frame.time);
            for (auto &m:frame.messages) deliver(m);
            if (update(&scene.data,frame.time)!=1 || draw(frame.time,0)!=1 || !sprites.changedPixels())
                throw "Original match HUD frame failed";
            std::printf("Replay: frame=%u messages=%u hp=%d timer=%.2f\n",index,sent,frame.hp,frame.time);
            for (const auto &call:sprites.calls())
                if (call.slot==7 && !call.handle && !call.changed && call.x==1262 && call.y==683) ++emptyIcons;
            if (sprites.missingAssets() || emptyIcons>index || sprites.invalidRequests()!=emptyIcons)
                throw "Unexpected missing HUD resources";
            if (index>=3 && index<=5) {
                auto digit = [&](int x,int left) {
                    const auto &calls=sprites.calls();
                    return std::count_if(calls.begin(),calls.end(),[&](const auto &c) {
                        return c.slot==7 && c.changed && c.x==x && c.y==683 && c.source.top==0 &&
                            c.source.left==left && !_stricmp(sprites.path(c.handle),"sprites/640hud7.spr");
                    })==1;
                };
                if (!digit(34,23) || !digit(54,0) || !digit(74,0) || !digit(94,0) ||
                    !digit(280,23) || !digit(300,0) || !digit(320,0) ||
                    !digit(1140,23) || !digit(1160,index==4 ? 23 : 47) ||
                    !digit(1222,47) || !digit(1242,index==5 ? 70 : 95))
                    throw "HUD did not paint the observed health, armor and ammunition";
                captureHud(sprites,index==3 ? "before" : index==4 ? "fired" : "reloaded");
            } else if (index>5) {
                auto scoreboard = [&](int x,int y,int left) {
                    const auto &calls=sprites.calls();
                    return std::count_if(calls.begin(),calls.end(),[&](const auto &c) {
                        return c.slot==7 && c.changed && c.x==x && c.y==y && c.source.top==0 &&
                            c.source.left==left && !_stricmp(sprites.path(c.handle),"sprites/Scoreboard_Text.spr");
                    })==1;
                };
                if (!scoreboard(624,12,13) || !scoreboard(638,12,39) ||
                    !scoreboard(551,12,0) || !scoreboard(565,12,0) ||
                    !scoreboard(699,12,0) || !scoreboard(713,12,index==6 ? 0 : 13) ||
                    !scoreboard(571,32,130) || !scoreboard(582,32,index==8 ? 130 : 140) ||
                    !scoreboard(687,32,index==8 ? 140 : 130) || !scoreboard(698,32,index==8 ? 130 : 220))
                    throw "Native scoreboard does not match the game messages";
                captureHud(sprites,index==6 ? "selected" : index==7 ? "score" : "restart");
            }
        }
        if (session.redrawCalls!=8 || session.updates!=8 || sent!=294) throw "Incomplete HUD replay";
        std::printf("Replay: ammo icon unavailable on %u of %u frames\n",emptyIcons,index);
        std::puts("Replay: 294 messages verified hp=1000 armor=100 ammo=12/24,11/24,12/23");
        std::puts("Replay: rounds=13 humans=9 zombies=1 CT=1 T=0 restartHumans=10");
        shutdown();
        method<void (__thiscall *)(void *,bool)>(schemes,10)(schemes,true);
        if (session.shutdownCalls!=1 || session.releases!=1) throw "Incomplete HUD shutdown";
        std::puts("UI: match HUD shutdown verified");
        return;
    }
    auto send = [&](const char *key, short value) {
        const int result = session.messages.at(key)(key, sizeof(value), &value);
        std::printf("UI: message %s=%d result=%d\n", key, value, result);
        if (result != 1) throw "Original HUD did not accept the message";
    };
    auto paintFrame = [&](float time, short hp) {
        scene.frame(time, hp);
        sprites.beginFrame(0xff000000, time);
        send("Health", hp);
        send("RoundTime", 90);
        if (update(&scene.data, time) != 1 || draw(time, 0) != 1) throw "Original HUD frame failed";
        if (session.updates != session.redrawCalls || !sprites.draws() || !sprites.changedPixels())
            throw "No original HUD drawing";
        sprites.report(30);
    };
    auto checkTeam = [&](bool eliminated) {
        // Logical digits from Scoreboard_Text.spr. Check source as well as
        // destination, not merely a nonzero number of draws.
        int found = 0;
        bool armor = false;
        for (const auto &c : sprites.calls()) {
            if (c.slot != 7 || !c.changed) continue;
            const auto *name = sprites.path(c.handle);
            if (!_stricmp(name, "sprites/640hud7.spr") && c.x == 256 && c.source.left == 0 &&
                c.source.top == (eliminated ? 46 : 28) && c.y == (eliminated ? 704 : 686)) armor = true;
            if (_stricmp(name, "sprites/Scoreboard_Text.spr") || c.source.top != 0) continue;
            if (c.y == 12 && c.x == 565 && c.source.left == 26) found |= 1;
            if (c.y == 12 && c.x == 638 && c.source.left == 65) found |= 2;
            if (c.y == 12 && c.x == 713 && c.source.left == 39) found |= 4;
            if (c.y == 32 && c.x == 582 && c.source.left == (eliminated ? 210 : 220)) found |= 8;
            if (c.y == 32 && c.x == 698 && c.source.left == 140) found |= 16;
        }
        if (found != 31 || !armor) throw "Unexpected native HUD team or armor update";
        std::printf("UI: scoreboard ZB=02 HM=03 rounds=05 alive=%d/1 armor=%d verified\n",
            eliminated ? 8 : 9, eliminated ? 10 : 85);
    };
    auto checkHealth = [&](bool low) {
        unsigned digits = 0;
        bool cross = false, timer = false, board = false;
        for (const auto &c : sprites.calls()) {
            const auto *path = sprites.path(c.handle);
            if (c.slot == 6 && !_stricmp(path, "sprites/Scoreboard.spr") && c.x == 532 && c.y == 2 && c.changed)
                board = true;
            if (c.slot != 7 || c.y != 683 || !c.changed || _stricmp(path, "sprites/640hud7.spr")) continue;
            if (c.x == 576 && c.source.left == 144 && c.source.top == 72) timer = true;
            if (c.color != (low ? 0xfffa0000u : 0xff643e00u)) continue;
            if (c.x == 12 && c.source.left == 48 && c.source.top == 25) cross = true;
            if (c.source.top == 0) {
                if (c.x == 34 && c.source.left == 23) digits |= 1;
                if (c.x == 54 && c.source.left == (low ? 23 : 0)) digits |= 2;
                if (c.x == 74 && c.source.left == (low ? 119 : 0)) digits |= 4;
            }
        }
        if (!cross || !timer || !board || digits != (low ? 6u : 7u)) throw "Unexpected native HUD layout";
    };
    // Exercise client.dll's own scoreboard with a known ten-slot message fixture.
    scene.maxClients = 10;
    auto notify = [&](const char *name, void *bytes, int length) {
        const auto it = session.messages.find(name);
        if (it == session.messages.end() || it->second(name, length, bytes) != 1) throw "Missing native team message";
    };
    auto score = [&](const char *side, short points) {
        char payload[16]{};
        const auto size = std::strlen(side) + 1;
        std::memcpy(payload, side, size);
        std::memcpy(payload + size, &points, 2);
        notify("TeamScore", payload, static_cast<int>(size + 2));
    };
    auto assign = [&](BYTE slot, BYTE flags) {
        BYTE attribute[] = { slot, flags };
        notify("ScoreAttrib", attribute, sizeof(attribute));
        BYTE data[16] = {slot};
        const char *name = slot == 1 ? "CT" : "TERRORIST";
        const auto n = std::strlen(name) + 1;
        std::memcpy(data + 1, name, n);
        notify("TeamInfo", data, static_cast<int>(n + 1));
    };
    score("TERRORIST", 2);
    score("CT", 3);
    send("ResetHUD", 0);
    paintFrame(.5f, 100);
    for (BYTE slot = 1; slot <= 10; ++slot) assign(slot, 0);
    if (!session.commands.count("drawradar")) throw "Radar control unavailable";
    session.commands.at("drawradar")();
    send("Battery", 85);
    paintFrame(1.f, 100);
    checkHealth(false);
    checkTeam(false);
    captureHud(sprites, "100");
    auto full = sprites.pixels();
    assign(10, 1);
    send("Battery", 10);
    paintFrame(1.1f, 15);
    checkHealth(true);
    checkTeam(true);
    captureHud(sprites, "15");
    unsigned changed = 0;
    for (int y = 683; y < 708; ++y) for (int x = 12; x < 94; ++x) {
        const auto i = y * Surface::width + x;
        if (full[i] != sprites.pixels()[i]) ++changed;
    }
    std::printf("UI: HP 100 -> 15 changed %u pixels\n",changed);
    if (changed < 500 || session.redrawCalls != 3) throw "No visible HP change";
    resolve<void (__cdecl *)()>(module.handle, "HUD_Reset")();
    paintFrame(1.2f, 100);
    checkTeam(true);
    room.report();
    if (session.resets != 1 || session.redrawCalls != 4 ||
        room.facade.hud.size() != 1 || room.facade.effects.size() != 1 || sprites.missingAssets() ||
        sprites.invalidRequests() || sprites.loaded() < 93 || sprites.listEntries() < 446)
        throw "HUD reset/resource verification failed";
    std::puts("UI: 2012 HUD_Redraw health, timer, scoreboard and reset verified");
    shutdown();
    using CloseScheme = void (__thiscall *)(void *, bool);
    method<CloseScheme>(schemes, 10)(schemes, true);
    if (session.shutdownCalls != 1 || session.releases != 1) throw "Client did not close normally";
    std::puts("UI: native client Initialize and HUD_Shutdown verified");
}
} // namespace Client2012
