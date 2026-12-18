#pragma once

#include <windows.h>
#include <array>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct MenuDirectory {
    struct Channel {
        unsigned id = 0, status = 0;
        std::wstring name;
    };
    unsigned id = 0, status = 0, category = 0;
    std::wstring name;
    std::vector<Channel> channels;
    bool live = false, manual = false, solo = false, returnRoom = false;
    bool registeredOwner = false, ownerHasBots = true;
    unsigned finalPage() const { return returnRoom ? 4u : solo ? 5u : 6u; }
};

inline constexpr size_t maxMenuNameBytes = 31;
inline bool takeMenuName(std::string_view &data, std::wstring &out) {
    const auto len = data.find('\0');
    if (!len || len > maxMenuNameBytes) return false;
    wchar_t wide[maxMenuNameBytes];
    const int n = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, data.data(),
        static_cast<int>(len), wide, static_cast<int>(maxMenuNameBytes));
    if (n <= 0) return false;
    for (int i = 0; i < n; ++i) {
        // Windows also maps some unassigned CP936 bytes to private-use
        // characters which the server's codec does not support.
        const auto c = wide[i];
        if (c < 32 || c == 127 || (c >= 0xe000 && c <= 0xf8ff)) return false;
    }
    char encoded[maxMenuNameBytes];
    BOOL substituted = FALSE;
    const int count = WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, wide, n, encoded,
        static_cast<int>(maxMenuNameBytes), nullptr, &substituted);
    if (substituted || count != static_cast<int>(len) ||
        data.substr(0, len) != std::string_view(encoded, len)) return false;
    out.assign(wide, n);
    data.remove_prefix(len + 1);
    return true;
}

struct LobbyReplyData {
    unsigned id = 0, mode = 0, map = 0, players = 0, capacity = 0, difficulty = 0;
    std::wstring name;
};

// Empty 99 roster, 97 header, optional public room with one CP936 name.
// The two-byte little-endian pipe size is separate from these payloads.
inline constexpr size_t maxLobbyReplyBytes = 4 + 4 + 6 + maxMenuNameBytes + 1 + 5;
inline bool parseLobbyReply(const unsigned char *data, size_t size, LobbyReplyData &result) {
    if (!data || size < 8 || size > maxLobbyReplyBytes ||
        data[0] != 0x99 || data[1] || data[2] || data[3] ||
        data[4] != 0x97 || data[5] || data[6] > 1 || data[7]) return false;
    LobbyReplyData value;
    if (!data[6]) {
        if (size != 8) return false;
    } else {
        // encodeRooms: id:u16, mask:u32, name:Z, mode/map/count/capacity/difficulty.
        if (size < 21 || data[10] != 0xf1 || data[11] != 0x80 || data[12] || data[13]) return false;
        value.id = data[8] | (data[9] << 8);
        std::string_view row(reinterpret_cast<const char *>(data + 14), size - 14);
        if (!value.id || !takeMenuName(row, value.name) || row.size() != 5) return false;
        const auto *fields = data + size - 5;
        value.mode = fields[0];
        value.map = fields[1];
        value.players = fields[2];
        value.capacity = fields[3];
        value.difficulty = fields[4];
        if (value.mode != 24 || value.map != 115 || !value.players ||
            value.players > value.capacity || value.capacity < 2 ||
            value.capacity > 16 || value.difficulty > 7) return false;
    }
    result = std::move(value);
    return true;
}

struct LobbyMembers {
    struct Player {
        unsigned id = 0;
        std::wstring name;
        bool ready = false;
        unsigned column = 0;
    };
    unsigned local = 0, owner = 0, room = 0;
    unsigned winLimit = 0, killLimit = 0, timeLimit = 0, roundTime = 0;
    std::array<Player,2> players;
};

// The private pipe adds a local character ID to the unmodified 41 00 message.
// Its length prefix does not count towards the payload size.
inline constexpr size_t lobbyMembersFixedBytes = 4 + 9 + 8 + 3 + 5 + 4 + 1 + 2 * 27;
inline constexpr size_t minLobbyMembersBytes = lobbyMembersFixedBytes + 3 * 2;
inline constexpr size_t maxLobbyMembersBytes = lobbyMembersFixedBytes + 3 * (maxMenuNameBytes + 1);
inline bool parseLobbyMembers(const unsigned char *data, size_t size, const LobbyReplyData &listed,
                              LobbyMembers &result) {
    if (!data || size < minLobbyMembersBytes || size > maxLobbyMembersBytes ||
        !listed.id || listed.players != 1 || listed.mode != 24 || listed.map != 115 ||
        listed.capacity < 2 || listed.capacity > 16 || listed.difficulty > 7) return false;
    auto id = [](const unsigned char *p) {
        return unsigned(p[0]) | (unsigned(p[1]) << 8) | (unsigned(p[2]) << 16) | (unsigned(p[3]) << 24);
    };
    LobbyMembers value;
    value.local = id(data);
    value.owner = id(data + 6);
    value.room = data[10] | (data[11] << 8);
    // Bits 0,6..12,34. The lobby list has no win, kill or timer fields.
    // Read those from the server's 41 00 before notifying GameUI.
    constexpr BYTE settings[] = {0xc1,0x1f,0,0,4,0,0,0};
    if (!value.local || !value.owner || value.local == value.owner || value.room != listed.id ||
        data[4] != 0x41 || data[5] || data[12] ||
        std::memcmp(data + 13, settings, sizeof(settings))) return false;
    std::string_view rest(reinterpret_cast<const char *>(data + 21), size - 21);
    std::wstring title;
    if (!takeMenuName(rest, title) || title != listed.name || rest.size() < 13) return false;
    const auto *fields = reinterpret_cast<const unsigned char *>(rest.data());
    value.winLimit = fields[3];
    value.killLimit = fields[4] | (fields[5] << 8);
    value.timeLimit = fields[6];
    value.roundTime = fields[7];
    if (fields[0] != listed.mode || fields[1] != listed.map || fields[2] != listed.capacity ||
        !value.roundTime || value.roundTime > 60 || fields[8] != listed.difficulty ||
        fields[9] != 1 || fields[10] != 1 || fields[11] || fields[12] != value.players.size()) return false;
    rest.remove_prefix(13);
    for (auto &player : value.players) {
        if (rest.size() < 27) return false;
        const auto *p = reinterpret_cast<const unsigned char *>(rest.data());
        player.id = id(p);
        player.column = p[4];
        if ((player.id != value.owner && player.id != value.local) || (p[4] != 1 && p[4] != 2) ||
            (p[5] != 0 && p[5] != 2) || p[6] || id(p + 23) != 2) return false;
        // Neither address group is used for a public room on the local lobby.
        for (int i = 7; i < 23; ++i) if (p[i]) return false;
        player.ready = p[5] == 2;
        rest.remove_prefix(27);
        if (!takeMenuName(rest,player.name)) return false;
    }
    if (!rest.empty() || value.players[0].id == value.players[1].id) return false;
    result = std::move(value);
    return true;
}

// A room creator occupies column 1. A visitor who took ownership keeps
// column 2. Only that column, room number, ID and display name may vary.
inline constexpr size_t ownerRoomFixedBytes = 4 + 9 + 8 + 5 + 3 + 5 + 4 + 1 + 27;
inline constexpr size_t minOwnerRoomBytes = ownerRoomFixedBytes + 2;
inline constexpr size_t maxOwnerRoomBytes = ownerRoomFixedBytes + maxMenuNameBytes + 1;
inline bool parseOwnerRoom(const BYTE *data, size_t size, LobbyMembers &result) {
    if (!data || size < minOwnerRoomBytes || size > maxOwnerRoomBytes) return false;
    LobbyMembers value;
    std::memcpy(&value.local, data, 4);
    std::memcpy(&value.owner, data + 6, 4);
    value.room = data[10] | (data[11] << 8);
    if (!value.local || value.local > 0x7fffffffu || value.owner != value.local || !value.room ||
        data[4] != 0x41 || data[5] || data[12]) return false;

    // Settings mask, "巨树" and the same 12-seat mode 24 options as the match.
    constexpr BYTE title[] = {0xc1,0x1f,0,0,4,0,0,0, 0xbe,0xde,0xca,0xf7,0};
    constexpr BYTE options[] = {24,115,12, 13,0,0,30,2, 7,1,1,0, 1};
    const auto *fields = data + 13 + sizeof(title);
    if (std::memcmp(data + 13, title, sizeof(title)) || std::memcmp(fields, options, sizeof(options)))
        return false;
    value.winLimit = fields[3];
    value.killLimit = fields[4] | (fields[5] << 8);
    value.timeLimit = fields[6];
    value.roundTime = fields[7];

    const auto *member = fields + sizeof(options);
    auto &owner = value.players[0];
    std::memcpy(&owner.id, member, 4);
    owner.column = member[4];
    if (owner.id != value.local || (owner.column != 1 && owner.column != 2)) return false;
    // Unready, no addresses, only the player name follows (mask 2).
    for (unsigned i = 5; i < 27; ++i)
        if (member[i] != (i == 23 ? 2 : 0)) return false;
    static_assert(13 + sizeof(title) + sizeof(options) + 27 == ownerRoomFixedBytes);
    std::string_view name(reinterpret_cast<const char *>(member + 27), size - ownerRoomFixedBytes);
    if (!takeMenuName(name, owner.name) || !name.empty()) return false;
    result = std::move(value);
    return true;
}

// A short pipe read can end between the two length bytes or in either list.
enum class LobbyFrame { Incomplete, Invalid, Ready };
inline bool validReadyReply(const BYTE *packet, size_t size, unsigned local, int state) {
    if (!packet || size != 7 || packet[0] != 0x41 || packet[1] != 3 ||
        !local || (state != 0 && state != 2) || packet[6] != state) return false;
    unsigned id = 0;
    std::memcpy(&id,packet+2,sizeof(id));
    return id == local;
}
inline LobbyFrame inspectLobbyFrame(const unsigned char *data, size_t used, LobbyReplyData &listed) {
    if (!data) return LobbyFrame::Invalid;
    if (used < 2) return LobbyFrame::Incomplete;
    const size_t size = data[0] | (data[1] << 8);
    const bool members = listed.id != 0;
    if (size < (members ? minLobbyMembersBytes : 8) ||
        size > (members ? maxLobbyMembersBytes : maxLobbyReplyBytes) || used > size + 2)
        return LobbyFrame::Invalid;
    if (used < size + 2) return LobbyFrame::Incomplete;
    if (!members)
        return parseLobbyReply(data + 2, size, listed) ? LobbyFrame::Ready : LobbyFrame::Invalid;
    LobbyMembers decoded;
    return parseLobbyMembers(data + 2, size, listed, decoded) ? LobbyFrame::Ready : LobbyFrame::Invalid;
}

inline constexpr unsigned maxManualRetries = 8;
inline constexpr unsigned maxOwnerPages = 49;
inline bool ownerKey(const BYTE *data, size_t size) {
    if (!data || size != 6 || data[0] != 4 || data[1] != 3 || data[3] || data[4] || data[5])
        return false;
    const BYTE key = data[2];
    return key == '/' || key == 'b' || key == 'o' || key == 't' || key == ' ' ||
           (key >= '0' && key <= '9') || key == 8 || key == 13;
}

inline bool parseManualClick(const BYTE *data, size_t size, unsigned page, POINT &point) {
    if (!data || size != 6 || page < 1 || page > 5 || data[0] != page ||
        data[1] != (page <= 3 ? 1 : 0)) return false;
    const int x = data[2] | (data[3] << 8), y = data[4] | (data[5] << 8);
    if (x >= 1024 || y >= 768) return false;
    point = {x,y};
    return true;
}

// Fixed native 1024x768 TaskBarVer5 bounds. GameUI also checks that the
// named button is visible and that the point lies inside its current clip.
enum class OwnerTab { None, Shop, Stock };
inline OwnerTab ownerTab(POINT p) {
    if (p.y<0 || p.y>=64 || p.x<528 || p.x>=652) return OwnerTab::None;
    return p.x<590 ? OwnerTab::Shop : OwnerTab::Stock;
}

inline bool manualGuest(const LobbyMembers &members) {
    // parseLobbyMembers already requires an owner and a distinct visitor.
    for (const auto &player : members.players)
        if (player.id == members.local) return !player.ready;
    return false;
}

// A gesture is permitted exactly once per emitted page. A successful native
// callback permits the corresponding data packet instead of a second click.
// No data here is used to synthesize input or to choose a different target.
class ManualLobbyFlow {
    enum class Stage { Page, Click, Callback, Reply, Confirm, OwnerRequest, OwnerTable,
                       OwnerEnter, OwnerBots, OwnerClose, Done };
    static constexpr std::string_view botsMarker = "GameUI: owner bots=";
    Stage stage;
    bool returnRoom, registeredOwner, ownerHasBots;
    OwnerTab clicked = OwnerTab::None;
    unsigned finalPage, page, retries = 0, local = 0;
    unsigned ownerPages = 0, ownerBots = 0;
    LobbyReplyData listed;
    std::string server, channels;
    std::string partial;
    bool oversize = false;

    bool line(std::string_view text) {
        constexpr std::string_view marker = "GameUI: manual page=";
        if (text == "GameUI: requesting owner room") {
            if (stage != Stage::OwnerRequest) return false;
            stage = Stage::OwnerTable;
        } else if (text.substr(0,botsMarker.size()) == botsMarker) {
            if (stage != Stage::OwnerEnter) return false;
            const auto count = text.substr(botsMarker.size());
            if (count.size() == 1 && count[0] >= '0' && count[0] <= '9') ownerBots = count[0]-'0';
            else if (count == "10" || count == "11") ownerBots = 10 + count[1]-'0';
            else return false;
            stage = Stage::OwnerBots;
        } else if (text == "GameUI: owner shop" || text == "GameUI: owner stock") {
            if (!returnRoom || !registeredOwner || stage != Stage::Callback ||
                clicked != (text == "GameUI: owner shop" ? OwnerTab::Shop : OwnerTab::Stock)) return false;
            stage = Stage::Done;
        } else if (text == "GameUI: owner start" || text == "GameUI: owner leave") {
            if (!returnRoom || stage != (text == "GameUI: owner leave" ? Stage::OwnerClose : Stage::Callback))
                return false;
            if (text == "GameUI: owner start" && (clicked != OwnerTab::None || !ownerHasBots)) return false;
            stage = Stage::Done;
        } else if (text.substr(0,marker.size()) == marker) {
            if (text.size() != marker.size()+1 || text.back() != '0'+static_cast<int>(page)) return false;
            if (returnRoom) {
                // Normal typing, editing and missed clicks all repaint page 4.
                // A rejected Enter can repaint it without a BOT request.
                if ((stage != Stage::Page && stage != Stage::OwnerEnter && stage != Stage::Callback) ||
                    ++ownerPages > maxOwnerPages) return false;
            } else if (stage == Stage::Callback) {
                if (++retries > maxManualRetries) return false;
            } else if (stage != Stage::Page) return false;
            stage = !returnRoom && page == finalPage ? Stage::Done : Stage::Click;
        } else if (text == server) {
            if (stage != Stage::Callback || page != 1) return false;
            ++page;
            stage = Stage::Page;
        } else if (text == channels || text.substr(0,22) == "GameUI: selected room=" ||
                   text.substr(0,22) == "GameUI: request ready=") {
            if (returnRoom || stage != Stage::Callback ||
                !((page == 2 && text == channels) ||
                  (page == 3 && text == "GameUI: selected room=" + std::to_string(listed.id)) ||
                  (page == 4 && text == "GameUI: request ready=2") ||
                  (page == 5 && text == "GameUI: request ready=0"))) return false;
            stage = Stage::Reply;
        } else if (text == "GameUI: confirmed ready=2" || text == "GameUI: confirmed ready=0") {
            if (stage != Stage::Confirm || text.back() != (page == 5 ? '2' : '0')) return false;
            stage = Stage::Page;
        }
        return true;
    }
public:
    explicit ManualLobbyFlow(const MenuDirectory &menu)
        : stage(menu.returnRoom ? Stage::OwnerRequest : Stage::Page), returnRoom(menu.returnRoom),
          registeredOwner(menu.registeredOwner), ownerHasBots(menu.ownerHasBots),
          finalPage(menu.finalPage()), page(menu.returnRoom ? 4u : 1u),
          server("GameUI: selected server=" + std::to_string(menu.id)),
          channels("GameUI: directory verified servers=1 channels=" + std::to_string(menu.channels.size())) {}
    bool observe(std::string_view chunk) {
        // Pixel rows span pipe reads and are much longer than any marker.
        while (!chunk.empty()) {
            const size_t end = chunk.find('\n');
            const auto part = chunk.substr(0,end);
            if (!oversize && part.size() > 64-partial.size()) {
                // Long pixel rows are ignored; a malformed BOT marker must
                // still be rejected even when split over several reads.
                if (returnRoom) {
                    partial.append(part.substr(0,64-partial.size()));
                    if (partial.compare(0,botsMarker.size(),botsMarker)==0) return false;
                }
                oversize = true;
            }
            if (!oversize) partial.append(part);
            if (end == std::string_view::npos) break;
            if (!partial.empty() && partial.back() == '\r') partial.pop_back();
            if (!oversize && !line(partial)) return false;
            partial.clear();
            oversize = false;
            chunk.remove_prefix(end+1);
        }
        return true;
    }
    LobbyFrame inspect(const BYTE *data, size_t used) {
        if (!data || (stage != Stage::Click && stage != Stage::Reply &&
                      stage != Stage::OwnerTable && stage != Stage::OwnerBots))
            return LobbyFrame::Invalid;
        if (used < 2) return LobbyFrame::Incomplete;
        const size_t size = data[0] | (data[1] << 8);
        const bool click = stage == Stage::Click;
        if (used > size+2 || (click ? size != 6 :
            stage == Stage::OwnerBots ? size != 2 :
            stage == Stage::OwnerTable ? size < minOwnerRoomBytes || size > maxOwnerRoomBytes :
            page == 2 ? size < 8 || size > maxLobbyReplyBytes :
            page == 3 ? size < minLobbyMembersBytes || size > maxLobbyMembersBytes :
            size != 7)) return LobbyFrame::Invalid;
        if (used < size+2) return LobbyFrame::Incomplete;
        const auto *payload = data+2;
        if (stage == Stage::OwnerTable) {
            LobbyMembers members;
            if (!parseOwnerRoom(payload, size, members)) return LobbyFrame::Invalid;
            stage = Stage::Page;
        } else if (stage == Stage::OwnerBots) {
            if (payload[0] != 4 || payload[1] != ownerBots) return LobbyFrame::Invalid;
            ownerHasBots = ownerBots != 0;
            stage = Stage::Page;
        } else if (click) {
            constexpr BYTE close[] = {4,2,0,0,0,0};
            POINT point{};
            if (returnRoom && !std::memcmp(payload, close, sizeof(close))) stage = Stage::OwnerClose;
            else if (returnRoom && ownerKey(payload,size)) stage = payload[2] == 13 ? Stage::OwnerEnter : Stage::Page;
            else if (parseManualClick(payload,size,page,point)) {
                if (returnRoom) clicked = ownerTab(point);
                stage = Stage::Callback;
            }
            else return LobbyFrame::Invalid;
        } else {
            if (page == 2) {
                if (!parseLobbyReply(payload,size,listed) || listed.players != 1) return LobbyFrame::Invalid;
            } else if (page == 3) {
                LobbyMembers members;
                if (!parseLobbyMembers(payload,size,listed,members) || !manualGuest(members))
                    return LobbyFrame::Invalid;
                local = members.local;
            } else if (!validReadyReply(payload,size,local,page == 4 ? 2 : 0)) return LobbyFrame::Invalid;
            stage = page >= 4 ? Stage::Confirm : Stage::Page;
            ++page;
        }
        return LobbyFrame::Ready;
    }
    // Close the incoming pipe after the last accepted ready-state reply.
    // The native confirmation and the redrawn final page are still required.
    // A returning owner's click can miss. Keep the pipe until GameUI confirms.
    bool inputComplete() const { return returnRoom ? done() : page == finalPage; }
    bool done() const { return stage == Stage::Done; }
};

// A single encodeDirectory() packet, transported as lowercase hex. The
// supervisor and the isolated process both validate it before use.
template<class Char> inline bool parseMenuDirectory(const Char *arg, MenuDirectory &result) {
    if (!arg) return false;
    std::basic_string_view<Char> line(arg);
    auto consume = [&](std::string_view prefix) {
        if (line.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i)
            if (line[i] != prefix[i]) return false;
        line.remove_prefix(prefix.size());
        return true;
    };
    const bool returnRoom = consume("game-return-");
    const bool registeredOwner = returnRoom && consume("account-");
    const bool noBots = registeredOwner && consume("zero-");
    const bool solo = !returnRoom && consume("game-solo-");
    const bool manual = returnRoom || solo || consume("game-manual-");
    const bool live = manual || consume("game-lobby-");
    if (!live && !consume("game-ui-")) return false;
    constexpr size_t maxPacket = 5 + maxMenuNameBytes + 2 + 255 * (maxMenuNameBytes + 4);
    if ((line.size() & 1) || line.size() > 2 * maxPacket) return false;
    auto nibble = [](Char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string bytes;
    bytes.reserve(line.size() / 2);
    for (size_t i = 0; i < line.size(); i += 2) {
        const int hi = nibble(line[i]), lo = nibble(line[i+1]);
        if (hi < 0 || lo < 0) return false;
        bytes.push_back(static_cast<char>((hi << 4) | lo));
    }
    std::string_view data(bytes);
    auto byte = [&](size_t i) { return static_cast<unsigned char>(data[i]); };
    if (data.size() < 5 || byte(0) != 5 || byte(1) != 1 || !byte(2) ||
        byte(3) != 1 || byte(4) != 0) return false;
    MenuDirectory value;
    value.live = live;
    value.manual = manual;
    value.solo = solo;
    value.returnRoom = returnRoom;
    value.registeredOwner = registeredOwner;
    value.ownerHasBots = !noBots;
    value.id = byte(2);
    value.status = byte(3);
    value.category = byte(4);
    data.remove_prefix(5);
    if (!takeMenuName(data,value.name) || data.empty() || !byte(0)) return false;
    const unsigned channels = byte(0);
    data.remove_prefix(1);
    bool seen[256]{};
    for (unsigned i = 0; i < channels; ++i) {
        if (data.empty() || !byte(0) || seen[byte(0)]) return false;
        auto &channel = value.channels.emplace_back();
        channel.id = byte(0);
        seen[channel.id] = true;
        data.remove_prefix(1);
        if (!takeMenuName(data,channel.name) || data.size() < 2) return false;
        channel.status = byte(0) | (byte(1) << 8);
        data.remove_prefix(2);
    }
    if (!data.empty()) return false;
    result = std::move(value);
    return true;
}

struct GameRoom {
    int mode = 24, map = 115, capacity = 16, humans = 0, bots = 0, difficulty = 3;
    int rounds = 0, kills = 0, timeLimit = 0, roundTime = 0;
};

// Accept only a numeric description of a reviewed map. This parameter passes
// through CreateProcess, so both the supervisor and child check it.
template<class Char> inline bool parseGameRoom(const Char *arg, GameRoom &result) {
    if (!arg) return false;
    std::basic_string_view<Char> line(arg);
    for (const char c : std::string_view("game-room-")) {
        if (line.empty() || line.front() != c) return false;
        line.remove_prefix(1);
    }
    GameRoom value;
    for (int *field : {&value.mode, &value.map, &value.capacity, &value.humans, &value.bots, &value.difficulty,
                       &value.rounds, &value.kills, &value.timeLimit, &value.roundTime}) {
        unsigned digits = 0;
        int number = 0;
        while (!line.empty() && line.front() >= '0' && line.front() <= '9') {
            if (++digits > (field == &value.kills ? 5u : 3u) || (digits > 1 && !number)) return false;
            number = number * 10 + static_cast<int>(line.front() - '0');
            line.remove_prefix(1);
        }
        if (!digits) return false;
        *field = number;
        if (field == &value.difficulty && line.empty()) break;
        if (field == &value.roundTime && !number) return false;
        if (field != &value.roundTime) {
            if (line.empty() || line.front() != '-') return false;
            line.remove_prefix(1);
        }
    }
    if (!line.empty() || value.mode != 24 || value.map != 115 || value.capacity < 2 ||
        value.capacity > 16 || !value.humans || value.humans + value.bots < 2 ||
        value.humans + value.bots > value.capacity || value.difficulty > 7 ||
        value.rounds > 255 || value.kills > 65535 || value.timeLimit > 255 || value.roundTime > 60) return false;
    result = value;
    return true;
}

// The supervisor passes one validated mode to the isolated host.
inline std::wstring desktopCommand(const std::wstring &file, const wchar_t *mode) {
    return L"\"" + file + L"\" " + mode;
}
