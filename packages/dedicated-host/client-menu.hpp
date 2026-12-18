#pragma once
#include "client-surface.hpp"
#include "arguments.hpp"

namespace Client2012 {
// GameUI007's synchronous CSOCommand dispatch reads two KeyValues methods.
// It makes and owns its own item objects for the VGUI lists. No menu retains
// this read-only input beyond the call. Never pass this to an async VGUI queue.
class DirectoryCommand : public Interface<DirectoryCommand,25> {
    const MenuDirectory &server;
    const MenuDirectory::Channel *channel;
    bool channels, clear;
    unsigned reads = 0;
    static int __fastcall number(DirectoryCommand *s, void *, const char *key, int fallback) {
        if (!key) return fallback;
        if (!std::strcmp(key,"DlgNum")) { s->reads |= 1; return s->channels ? 1 : 0; }
        if (!std::strcmp(key,"CommandNum")) { s->reads |= 2; return s->clear ? 2 : 1; }
        if (s->clear) return fallback;
        if (!std::strcmp(key, s->channels ? "Channel/ServerID" : "Server/ServerID")) {
            s->reads |= 4; return s->server.id;
        }
        if (!std::strcmp(key, s->channels ? "Channel/ServerStatus" : "Server/ServerStatus")) {
            s->reads |= 8; return s->server.status;
        }
        if (!std::strcmp(key, s->channels ? "Channel/ServerCategory" : "Server/ServerType")) {
            s->reads |= 16; return s->server.category;
        }
        if (s->channel && !std::strcmp(key,"Channel/ChannelID")) { s->reads |= 64; return s->channel->id; }
        if (s->channel && !std::strcmp(key,"Channel/ChannelStatus")) { s->reads |= 128; return s->channel->status; }
        return fallback;
    }
    static const wchar_t *__fastcall label(DirectoryCommand *s, void *, const char *key, const wchar_t *fallback) {
        if (s->clear || !key || std::strcmp(key,s->channel ? "Channel/ChannelName" : "Server/ServerName")) return fallback;
        s->reads |= 32;
        return s->channel ? s->channel->name.c_str() : s->server.name.c_str();
    }
    DirectoryCommand(const MenuDirectory &d, bool group, bool reset, const MenuDirectory::Channel *item = nullptr)
        : server(d), channel(item), channels(group), clear(reset) {
        bind(10,&number);
        bind(13,&label);
    }
    void send(void *ui) {
        using Deliver = void (__thiscall *)(void *,void *);
        method<Deliver>(ui,51)(ui,this);
        if (reads != (clear ? 3u : channels ? 255u : 63u)) throw "GameUI did not consume the directory data";
    }
public:
    static constexpr const char *name = "CSOCommand";
    static void populate(void *ui, const MenuDirectory &d) {
        DirectoryCommand(d,false,true).send(ui);
        DirectoryCommand(d,false,false).send(ui);
        DirectoryCommand(d,true,true).send(ui);
        for (const auto &entry : d.channels) DirectoryCommand(d,true,false,&entry).send(ui);
    }
};

// IRoomListEventListener receives an inline, by-value record, distinct
// from both the 97 message and the C++ server-side room representation.
struct MenuRoom {
    int id = 0;
    int flags[4]{};
    int players = 0, capacity = 0, mode = 0, map = 0, ping = INT_MAX;
    int unused[2]{};
    int difficulty = 0, money = 800;
    BYTE rules[4] = {1,1,1,1};
    BYTE state[16]{};
    wchar_t name[64]{};
    BYTE tail[60]{};
};
static_assert(sizeof(MenuRoom)==0x108 && offsetof(MenuRoom,name)==0x4c &&
              offsetof(MenuRoom,players)==0x14 && offsetof(MenuRoom,difficulty)==0x30);

inline std::vector<BYTE> readLobbyFrame(DWORD limit) {
    std::fflush(stdout);
    HANDLE pipe = GetStdHandle(STD_INPUT_HANDLE);
    if (GetFileType(pipe) != FILE_TYPE_PIPE) throw "Missing lobby reply pipe";
    auto take = [&](BYTE *p, DWORD remaining) {
        while (remaining) {
            DWORD got = 0;
            if (!ReadFile(pipe,p,remaining,&got,nullptr) || !got)
                throw "Missing server reply to original selection";
            remaining -= got;
            p += got;
        }
    };
    BYTE header[2]{};
    take(header,2);
    const DWORD size = header[0] | (header[1] << 8);
    if (!size || size > limit) throw "Bad lobby response size";
    std::vector<BYTE> bytes(size);
    take(bytes.data(),size);
    return bytes;
}
inline bool nearMenuText(unsigned page, std::wstring_view label, POINT origin, POINT point) {
    // The first ink pixel is inside the first glyph. Limit input to the
    // text vicinity, especially for channels spaced only 16 pixels apart.
    // This is a filter only. Native VGUI still tests the actual coordinates.
    const bool button = page >= 4;
    long width = 0;
    for (const wchar_t ch : label) width += ch < 128 ? 7 : button ? 16 : 13;
    const long dx = point.x - origin.x, dy = point.y - origin.y;
    return button ? dx >= -24 && dx <= width+18 && dy >= -6 && dy <= 18
                  : dx >= -18 && dx <= width+18 && dy >= -2 && dy <= 13;
}
inline bool readManualTarget(unsigned page, std::wstring_view label, POINT origin, POINT &point) {
    const auto bytes = readLobbyFrame(6);
    if (!parseManualClick(bytes.data(),bytes.size(),page,point)) throw "Invalid manual lobby click";
    return nearMenuText(page,label,origin,point);
}
inline LobbyReplyData readLobbyLists() {
    auto bytes = readLobbyFrame(maxLobbyReplyBytes);
    LobbyReplyData reply;
    if (!parseLobbyReply(bytes.data(),bytes.size(),reply)) throw "Unexpected lobby lists";
    return reply;
}
inline LobbyMembers readMembers(const LobbyReplyData &room) {
    auto bytes = readLobbyFrame(maxLobbyMembersBytes);
    LobbyMembers members;
    if (!parseLobbyMembers(bytes.data(),bytes.size(),room,members)) throw "Unexpected room member list";
    return members;
}

inline void fillRoomList(void *listener,const LobbyReplyData &room) {
    using Clear = void (__thiscall *)(void *);
    using Add = void (__thiscall *)(void *,MenuRoom);
    method<Clear>(listener,0)(listener);
    if (!room.id) return;
    MenuRoom row{};
    row.id = room.id;
    row.players = room.players;
    row.capacity = room.capacity;
    row.mode = room.mode;
    row.map = room.map;
    row.difficulty = room.difficulty;
    if (room.name.size() >= std::size(row.name)) throw "Room name exceeds native slot";
    std::copy(room.name.begin(), room.name.end(), row.name);
    method<Add>(listener,1)(listener,row);
}

inline int ownerBotCommand(std::wstring_view message) {
    if (message.size()==6 && message.substr(0,5)==L"/bot " && message[5]>=L'0' && message[5]<=L'9')
        return message[5]-L'0';
    return message==L"/bot 10"?10:message==L"/bot 11"?11:-1;
}

// Keep each native panel's observer in its own slot until GameUI shuts down.
// The menu test has no account, login transaction or network connection.
template<int Slot> struct PageService : Interface<PageService<Slot>,96> {
    static constexpr const char *name = "menu observer";
    static constexpr int source = Slot == 3 ? 142 : Slot == 13 ? 166 : Slot == 2 ? 170 : 179;
    std::vector<void *> panels;
    static void __fastcall receive(PageService *s, void *, void *p) {
        s->panels.push_back(p);
    }
    // The owner window accepts only the game's room-chat channel. Keep
    // the original text entry, send callback and RichText listeners.
    std::wstring sent, display;
    static void __fastcall chat(PageService *s,void *,int kind,const wchar_t *message) {
        if (kind!=2 || !message || !s->sent.empty() || wcsnlen_s(message,8)>7)
            throw "Unexpected original room message";
        s->sent=message;
    }
    static const unsigned *__fastcall roomColor(PageService *,void *,int kind) {
        if (kind!=2) throw "Unexpected chat color";
        static const unsigned color=0xfffff0bc;
        return &color;
    }
    static const wchar_t *__fastcall roomLine(PageService *s,void *,const wchar_t *from,const wchar_t *body,int tag,int kind) {
        if (!from || !body || kind!=2 || tag || std::wcscmp(from,L"系统") || wcsnlen_s(body,64)>=64)
            throw "Unexpected chat notification";
        s->display=std::wstring(L"[")+from+L"] "+body;
        return s->display.c_str();
    }
    void enableRoom() {
        this->bind(2,&chat);
        this->bind(9,&roomLine);
        this->bind(20,&roomColor);
    }
    void confirmBots(unsigned count) {
        if (count>11 || panels.empty()) throw "Invalid original BOT notice";
        const auto body=L"BOT 数量 "+std::to_wstring(count)+L"，难度 7";
        display.clear();
        using Show=void (__thiscall *)(void *,const wchar_t *,int,const wchar_t *);
        for (auto *p:panels) method<Show>(p,0)(p,L"系统",2,body.c_str());
        if (display.empty()) throw "Room status not received";
    }
    static const wchar_t *__fastcall emptyChat(PageService *, void *, void *) { return nullptr; }
    static void __fastcall checkGifts(PageService *,void *) {} // No gift service on this host.
    static int __fastcall giftCount(PageService *,void *) { return 0; }
    PageService() {
        if constexpr (Slot == 13) { this->bind(7, &checkGifts); this->bind(14,&giftCount); }
        this->bind(Slot, &receive);
        if constexpr (Slot == 3) {
            this->bind(13, &emptyChat); this->bind(14, &emptyChat); this->bind(15, &emptyChat); // no broadcast items
        }
    }
};
// Room selection requests the running quest and special-event metadata
// for the selected map. The local server has supplied neither at this point.
struct MenuQuests : Interface<MenuQuests,48> {
    static constexpr const char *name="quests";
    std::vector<void *> listeners;
    int mode = 0, map = 0;
    static void __fastcall listen(MenuQuests *s,void *,void *p) { s->listeners.push_back(p); }
    static int __fastcall getMode(MenuQuests *s,void *) { return s->mode; }
    static int __fastcall getMap(MenuQuests *s,void *) { return s->map; }
    static void *__fastcall current(MenuQuests *,void *) { return nullptr; }
    static bool __fastcall hasNotice(MenuQuests *,void *) { return false; } // No quest feed at startup.
    MenuQuests() { bind(1,&listen); bind(17,&hasNotice); bind(28,&getMode); bind(29,&getMap); bind(33,&current); }
};
struct MenuEvents : Interface<MenuEvents,5> {
    static constexpr const char *name="menu events";
    std::vector<std::pair<int,int>> events;
    static bool __fastcall matches(MenuEvents *s,void *,int map,int mode) {
        return std::find(s->events.begin(),s->events.end(),std::make_pair(map,mode))!=s->events.end();
    }
    MenuEvents() { bind(4,&matches); }
};
struct Survey : Interface<Survey,16> {
    static constexpr const char *name = "survey";
    void *panel = nullptr;
    static void __fastcall attach(Survey *s, void *, void *p) { s->panel = p; }
    Survey() { bind(1,&attach); }
};
struct MenuVideo : Interface<MenuVideo,24> {
    static constexpr const char *name = "VideoMode_CSO";
    struct Dimensions { int w,h,bpp; } current{1024,768,32};
    unsigned queries = 0;
    static Dimensions *__fastcall mode(MenuVideo *s, void *) { ++s->queries; return &s->current; }
    static Dimensions *__fastcall get(MenuVideo *s, void *, int i) { return !i ? &s->current : nullptr; }
    static int __fastcall count(MenuVideo *, void *) { return 1; }
    static bool __fastcall windowed(MenuVideo *, void *) { return true; }
    MenuVideo() { bind(4,&mode); bind(5,&get); bind(6,&count); bind(7,&windowed); }
};
struct MenuItems : Interface<MenuItems,96> {
    static constexpr const char *name = "menu items";
    // No shop selection or equipped items before connection.
    static void *__fastcall lookup(MenuItems *, void *, int, int, int, int) { return nullptr; }
    MenuItems() { bind(8,&lookup); }
};
struct CoreMenu : Interface<CoreMenu,128> {
    static constexpr const char *name = "CSOCoreSDM001";
    std::array<void *,128> observers{};
    std::vector<std::array<unsigned char,400>> entries;
    static int __fastcall count(CoreMenu *s, void *) { return static_cast<int>(s->entries.size()); }
    static void *__fastcall entry(CoreMenu *s, void *, unsigned i) {
        return i < s->entries.size() ? s->entries[i].data() : nullptr;
    }
    std::vector<void *> panels, groups;
    static void __fastcall group(CoreMenu *s, void *, void *observer) { s->groups.push_back(observer); }
    static void __fastcall attach(CoreMenu *s, void *, void *observer) { s->panels.push_back(observer); }
    static void __fastcall refresh(CoreMenu *s, void *) {
        // Empty disconnected list. Invoke the original recipients' clear callbacks.
        for (void *target : s->groups)
            method<void (__thiscall *)(void *)>(target, 2)(target);
    }
    // No 112-byte social records received in a directory-only session.
    static int __fastcall pending(CoreMenu *,void *) { return 0; }
    bool socialUpdated = false;
    static bool __fastcall updated(CoreMenu *s,void *) { return s->socialUpdated; }
    int serverCategory = 0;
    unsigned selectedServer = 0, selectedChannel = 0;
    unsigned listedRoom = 0, selectedRoom = 0;
    static void __fastcall selectRoom(CoreMenu *s,void *,unsigned id,const void *option) {
        if (!s->selectedChannel || !id || s->listedRoom != id || s->selectedRoom || option)
            throw "Unexpected public room selection";
        s->selectedRoom = id;
        std::printf("GameUI: selected room=%u\n",id);
    }
    const MenuDirectory *directory = nullptr;
    static void __fastcall selectServer(CoreMenu *s, void *, unsigned id) {
        if (!s->directory || s->selectedServer || s->directory->id != id) throw "Unexpected server selection";
        s->selectedServer = id;
        s->serverCategory = s->directory->category;
        std::printf("GameUI: selected server=%u\n",id);
    }
    static void __fastcall selectChannel(CoreMenu *s, void *, unsigned id, unsigned channel) {
        if (!s->directory || !s->selectedServer || s->selectedChannel || id != s->selectedServer ||
            std::none_of(s->directory->channels.begin(),s->directory->channels.end(),
                [channel](const auto &c) { return c.id == channel; })) throw "Unexpected channel selection";
        s->selectedChannel = channel;
        std::printf("GameUI: selected channel=%u/%u\n",id,channel);
    }
    static int __fastcall category(CoreMenu *s, void *) { return s->serverCategory; }
    static int __fastcall region(CoreMenu *, void *) { return 2; } // 2012 China
    CoreMenu() {
        bind(70,&pending); bind(13,&updated);
        bind(56,&category); bind(57,&region);
        bind(6, &refresh);
        bind(19,&selectServer); bind(20,&selectChannel); bind(21,&selectRoom);
        bind(29, &group); bind(31, &attach);
        bind(44, &count); bind(45, &entry);
        bind(30, &store<30>);
        bind(32, &store<32>);
        bind(33, &store<33>);
        bind(34, &store<34>);
    }
    template<unsigned N> static void __fastcall store(CoreMenu *s, void *, void *observer) {
        s->observers[N] = observer;
        std::printf("GameUI: observer %u attached=%d\n", N, !!observer);
    }
};

// Non-owning, fixed-size list consumed by GameUI's VGUI controls.
struct IconList {
    void **items = nullptr;
    int capacity = 0, grow = 0, count = 0;
    void **elements = nullptr;
    bool owns = false;
};
static_assert(sizeof(IconList)==24 && offsetof(IconList, count)==12);
struct MenuIcons {
    void *scheme = nullptr;
    IconList list;
    std::array<void *,143> images{};
    IconList *load() {
        if (list.count) return &list;
        using Image = void *(__thiscall *)(void *,const char *,bool,bool);
        using Box = void (__thiscall *)(void *,float,float,float,float);
        using Size = void (__thiscall *)(void *,int,int);
        const auto image = method<Image>(scheme,5);
        for (int i=0; i<72; ++i) {
            void *cell = image(scheme,"resource/Class/Class_China_27X19",false,true);
            const float x = static_cast<float>(i/13) * 27/255;
            const float y = static_cast<float>(i%13) * 19/255;
            method<Box>(cell,10)(cell,x,y,x+27.f/255,y+19.f/255);
            method<Size>(cell,6)(cell,27,19);
            images[i+1] = cell;
        }
        static const char *const names[] = {
            "gfx/vgui/item",
            "gfx/vgui/pcbang",
            "gfx/vgui/Item+pcbang",
            "resource/Roomchief",
            "gfx/vgui/result/Win1",
            "gfx/vgui/result/Win2",
            "gfx/vgui/result/Win3",
            "gfx/vgui/result/Win4",
            "resource/icon/Ready",
            "resource/Control/Checkbox/Checkbox_Off",
            "resource/Control/Checkbox/Checkbox_On",
            "gfx/vgui/secret",
            "resource/icon/Playing",
            "resource/icon/Waiting",
            "resource/icon/Clanmatch",
            "resource/icon/KillDeathCheck",
            "resource/icon/Online",
            "resource/icon/Offline",
            "resource/icon/Block",
            "resource/icon/Wait",
            "resource/icon/HitpointIncrease",
            "resource/icon/InGame",
            "resource/icon/FriendlyFire_on",
            "resource/icon/FriendlyFire_off",
            "resource/icon/Room_Myself",
            "resource/icon/Room_Myself_SP",
            "resource/icon/Room_Restrict_NoAWP",
            "resource/icon/Room_Restrict_classicmode",
            "resource/icon/Room_Restrict_LimitSniper",
            "resource/icon/Room_Restrict_LimitPistol",
            "resource/icon/Room_Restrict_LimitKnife",
            "resource/icon/Room_Restrict_LimitFlash",
            "resource/icon/Room_Restrict_LimitAWP",
            "resource/icon/Room_Restrict_LimitFraghe",
            "resource/icon/Room_Pinggood",
            "resource/icon/Room_Pingnormal",
            "resource/icon/Room_Pingbad",
            "resource/icon/Room_Pingx",
            "resource/icon/Item_character",
            "resource/icon/TeamBonusGive",
            "resource/icon/TeamBonusTake",
            "resource/zombi/status_hm",
            "resource/zombi/status_defaultzb",
            "resource/zombi/status_lightzb",
            "resource/zombi/status_heavyzb",
            "resource/zombi/status_pczb",
            "resource/zombi/status_doctorzb",
            "resource/zombi/status_deimoszb",
            "resource/zombi/status_deimos2zb",
            "resource/zombi/status_undertakerzb",
            "resource/zombi/status_witchzb",
            "resource/zombi/status_chinazb",
            "resource/zombi/status_boomerzb",
            "resource/zombi/status_residentzb",
            "resource/CombatInfo/GunKill",
            "resource/CombatInfo/HegrenadeKill",
            "resource/CombatInfo/KnifeKill",
            "resource/CombatInfo/HeadshotKill",
            "resource/CombatInfo/RevengeKill",
            "resource/pvpve/ma_rifleman",
            "resource/pvpve/ma_tanker",
            "resource/pvpve/ma_alice",
            "resource/MapModeV2/Playing1",
            "resource/MapModeV2/Playing2",
            "resource/MapModeV2/Playing3",
            "resource/MapModeV2/Waiting",
            "resource/community/btn_ok_n",
            "resource/community/btn_no_n",
            "gfx/vgui/pcbangex",
            "gfx/vgui/Item+pcbangex",
        };
        static_assert(std::size(names) == 70);
        for (unsigned i=0; i<std::size(names); ++i)
            images[i+73] = image(scheme,names[i],true,false);
        list.items = list.elements = images.data();
        list.capacity = list.count = static_cast<int>(images.size());
        std::printf("GameUI: image list size=%d\n",list.count);
        return &list;
    }
};
} // namespace Client2012
