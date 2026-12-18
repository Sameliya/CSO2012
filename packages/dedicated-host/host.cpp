#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "arguments.hpp"
#include "solo-seat.hpp"
#include "game-module.hpp"
#include "client-ui.hpp"

static_assert(sizeof(void *) == 4, "The 2012 engine requires x86");

// ABI for the 2012 VFileSystem009 implementation. Only call checked entry points.
struct FileSystem {
    virtual ~FileSystem() = default;
    virtual void mount() = 0;
    virtual void unmount() = 0;
    virtual void removeSearchPaths() = 0;
    virtual void addSearchPath(const char *, const char *) = 0;
    virtual bool removeSearchPath(const char *) = 0;
    virtual void removeFile(const char *, const char *) = 0;
    virtual void createDir(const char *, const char *) = 0;
    virtual bool exists(const char *) = 0;
    virtual bool isDirectory(const char *) = 0;
    virtual void *open(const char *, const char *, const char *) = 0;
    virtual void close(void *) = 0;
    virtual void seek(void *, int, int) = 0;
    virtual unsigned tell(void *) = 0;
    virtual unsigned sizeByName(const char *) = 0;
    virtual unsigned sizeByHandle(void *) = 0;
    virtual long fileTime(const char *) = 0;
    virtual void timeToString(char *, int, long) = 0;
    virtual bool ok(void *) = 0;
    virtual void flush(void *) = 0;
    virtual bool endOfFile(void *) = 0;
    virtual int read(void *, int, void *) = 0;
};

static void inspectMetadata(FileSystem *fs, const char *file) {
    void *handle = fs->open(file, "rb", nullptr);
    if (!handle) return;
    unsigned size = fs->sizeByHandle(handle);
    if (size == 0 || size > 128 * 1024 * 1024) throw "Unexpected metadata length";
    std::vector<char> content(size + 1);
    int count = fs->read(content.data(), static_cast<int>(size), handle);
    fs->close(handle);
    if (count < 0 || static_cast<unsigned>(count) != size) throw "Incomplete read";
    std::printf("Metadata: %s bytes=%u\n", file, size);
    const char hex[] = "0123456789abcdef";
    std::string encoded;
    for (unsigned i = 0; i < size; ++i) {
        const unsigned char ch = content[i];
        encoded += hex[ch >> 4];
        encoded += hex[ch & 15];
        if (encoded.size() == 512) {
            std::printf("CSV %s %s\n", file, encoded.c_str());
            encoded.clear();
        }
    }
    if (!encoded.empty()) std::printf("CSV %s %s\n", file, encoded.c_str());
}

static void mountResources(FileSystem *fs, const std::string &root) {
    const std::string data = root + "/Data";
    if (data.size() >= 200) throw "Use a shorter local path for legacy modules";
    fs->mount();
    // The 2012 build extends the standard filesystem with NAR mount operations.
    // The engine calls them with (filename, prefix) and (baseDataDirectory).
    auto table = *reinterpret_cast<void ***>(fs);
    using Archive = bool(__thiscall *)(FileSystem *, const char *, const char *);
    using DataDirectory = void(__thiscall *)(FileSystem *, const char *);
    auto mountArchive = reinterpret_cast<Archive>(table[53]);
    auto setDataDirectory = reinterpret_cast<DataDirectory>(table[54]);
    std::puts("Filesystem: mounting verified archives");
    setDataDirectory(fs, data.c_str());
    for (const std::string name : {"cstrike_chn", "cstrike", "valve"}) {
        auto path = data + "/" + name + ".nar";
        auto prefix = "/" + name + "/";
        const bool registered = mountArchive(fs, path.c_str(), prefix.c_str());
        std::printf("Archive: %s registered=%d\n", name.c_str(), registered);
    }
}

static void inspectResources(FileSystem *fs, const std::string &root, bool catalog) {
    mountResources(fs, root);
    struct Unmount { FileSystem *fs; ~Unmount() { fs->unmount(); } } unmount{fs};
    for (const char *file : {"maps/bzm_bigtree.bsp", "maps/bzm_bigtree.nav",
                            "resource/cstrike_chn.txt"}) {
        void *handle = fs->open(file, "rb", nullptr);
        const unsigned size = handle ? fs->sizeByHandle(handle) : 0;
        if (handle) fs->close(handle);
        if (!size) throw "Required map or localization resource unavailable";
        std::printf("Read test: %s bytes=%u\n", file, size);
    }
    if (catalog) {
        for (const char *file : {"resource/MapList.csv", "resource/GameModeList.csv",
                                "resource/DefaultItems.csv", "resource/item.csv",
                                "resource/itemBox.csv", "resource/relation_product_ver2.csv",
                                "resource/level.csv", "resource/default_bot_setting.csv",
                                "resource/max_bot.csv"}) {
            inspectMetadata(fs, file);
        }
    }
}

static void checkIsolation() {
    HANDLE token = GetCurrentProcessToken();
    DWORD isContainer = 0, needed = 0;
    if (!GetTokenInformation(token, TokenIsAppContainer, &isContainer, sizeof(isContainer), &needed))
        throw "Token inspection failed";
    if (!isContainer) throw "Not an AppContainer";
    GetTokenInformation(token, TokenCapabilities, nullptr, 0, &needed);
    std::vector<BYTE> storage(needed);
    if (!GetTokenInformation(token, TokenCapabilities, storage.data(), needed, &needed) ||
        reinterpret_cast<TOKEN_GROUPS *>(storage.data())->GroupCount != 0) throw "Unexpected capabilities";
    BOOL inJob = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &inJob) || !inJob) throw "No process containment";
    HANDLE dir = CreateFileW(L".", FILE_ADD_FILE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (dir != INVALID_HANDLE_VALUE) {
        CloseHandle(dir);
        throw "Runtime is writable";
    }
    std::puts("Sandbox: AppContainer, zero capabilities, read-only Bin, x86");
}

struct Module {
    HMODULE handle;
    void *(__cdecl *factory)(const char *, int *);
    explicit Module(const std::string &path) {
        std::printf("Load: %s\n", path.c_str());
        handle = LoadLibraryExA(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
            LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
        if (!handle) {
            std::printf("Load error: %lu\n", GetLastError());
            throw "LoadLibrary failed";
        }
        auto symbol = GetProcAddress(handle, "CreateInterface");
        if (!symbol) {
            FreeLibrary(handle);
            throw "Missing CreateInterface export";
        }
        static_assert(sizeof(symbol) == sizeof(factory));
        std::memcpy(&factory, &symbol, sizeof(symbol));
    }
    void *request(const char *name) const {
        int code = -1;
        std::printf("Request: %s\n", name);
        void *result = factory(name, &code);
        std::printf("Interface: %s code=%d object=%s\n", name, code, result ? "yes" : "no");
        if (!result || code != 0) throw "Factory failed";
        return result;
    }
    ~Module() { FreeLibrary(handle); }
    Module(const Module &) = delete;
    Module &operator=(const Module &) = delete;
};

static int run(const char *mode) {
    checkIsolation();
    if (std::strcmp(mode, "isolation") == 0) return 0;
    char path[MAX_PATH]{};
    auto length = GetCurrentDirectoryA(MAX_PATH, path);
    if (!length || length >= MAX_PATH) throw "Invalid working directory";
    std::string bin(path);
    wchar_t widePath[MAX_PATH]{};
    if (!GetCurrentDirectoryW(MAX_PATH, widePath) ||
        !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS) ||
        !AddDllDirectory(widePath)) throw "Search path setup failed";
    if (!std::strcmp(mode, "game-module")) {
        Game2012::query(widePath);
        return 0;
    }
    Module filesystem(bin + "\\FileSystem_Nar.dll");
    auto *fs = static_cast<FileSystem *>(filesystem.request("VFileSystem009"));
    MenuDirectory directory;
    const bool snapshot = parseMenuDirectory(mode, directory);
    if (!snapshot && (!std::strncmp(mode, "game-ui-", 8) || !std::strncmp(mode, "game-lobby-", 11) ||
                      !std::strncmp(mode, "game-return-", 12) || !std::strncmp(mode, "game-solo-", 10) || !std::strncmp(mode, "game-manual-", 12))) throw "Invalid menu directory";
    const bool login = !std::strcmp(mode, "game-login");
    const int commerce = !std::strcmp(mode,"game-shop") ? 1 : !std::strcmp(mode,"game-stock") ? 2 : 0;
    const bool lobby = commerce || login || snapshot || !std::strcmp(mode, "game-ui");
    if (!std::strcmp(mode, "client-ui") || lobby) {
        mountResources(fs, bin.substr(0, bin.find_last_of('\\')));
        struct Unmount { FileSystem *fs; ~Unmount() { fs->unmount(); } } unmount{fs};
        Client2012::check<Module>(bin, filesystem.factory, fs, lobby,
                                 snapshot ? &directory : nullptr, nullptr, login, commerce);
        return 0;
    }
    GameRoom room;
    SoloSeat seat;
    const bool solo=parseSoloSeat(mode,seat);
    const bool fromRoom=solo || parseGameRoom(mode, room);
    if (solo) room=seat.room;
    const auto duo=DuoMode::parse(mode);
    const bool view = solo || duo.seat || !std::strcmp(mode,"game-view") || !std::strcmp(mode,"game-view-live") || !std::strcmp(mode,"game-view-check");
    const bool renderHud = view || !std::strcmp(mode, "game-hud");
    const bool pairRoom = !std::strcmp(mode,"game-pair-room");
    const bool pair = duo || pairRoom || !std::strcmp(mode,"game-pair");
    const bool demo = pair || renderHud || !std::strcmp(mode, "game-player");
    const bool enterPlayer = demo || (fromRoom && room.humans == 1 && room.bots > 0 && room.bots <= 11);
    if (demo && !solo) room = {24,115,12,1,renderHud ? 9 : 1,renderHud ? 7 : 2,13,0,30,2};
    if (pair) room={24,115,12,2,1,7,13,0,30,2};
    const bool startWorld = fromRoom || enterPlayer || !std::strcmp(mode, "game-world");
    if (startWorld || !std::strcmp(mode, "game-entities") || !std::strcmp(mode, "game-bots")) {
        mountResources(fs, bin.substr(0, bin.find_last_of('\\')));
        struct Unmount { FileSystem *fs; ~Unmount() { fs->unmount(); } } unmount{fs};
        Game2012::Assets resources;
        for (const char *asset : {"maps/bzm_bigtree.bsp", "maps/bzm_bigtree.nav", "BotChatter.db",
                "BotPackList.db", "TestBotProfile.db", "BotProfile.db", "resource/BotZombieProfile.cso",
                "resource/BotZombieProfile.csv", "resource/MapList.csv", "sound/materials.txt",
                "models/grass2.mdl", "models/props/temple_grass02.mdl", "models/props/temple_grass03.mdl",
                "models/pi_twig.mdl", "models/grass4.mdl", "models/rat.mdl", "models/props/temple_tree01.mdl",
                "models/bat_witch.mdl", "sound/ambience/misc_veryniceBirdys_loop.wav", "sound/ambience/birds9.wav",
                "sound/ambience/forest_amb2.wav", "sound/ambience/birds4.wav", "sound/ambience/birds3.wav",
                "sound/ambience/forest_amb1.wav", "sound/ambience/cicada3.wav", "sound/ambience/kajika.wav",
                "sound/ambience/forest_amb6_verb.wav", "sound/ambience/birds7.wav", "sound/ambience/birds5.wav",
                "sound/ambience/birds6.wav", "sound/ambience/Jungle_03.wav", "sound/ambience/rat.wav",
                "sound/ambience/birds8.wav", "sound/ambience/Jungle_01.wav", "sound/ambience/sparrow.wav",
                "sound/ambience/mine_jungleamb_loop.wav", "sound/ambience/birds2.wav",
                "sound/ambience/bats.wav", "sound/ambience/Jungle_02.wav"}) {
            auto entry = fs->open(asset, "rb", nullptr);
            if (!entry) {
                if (!std::strncmp(asset, "models/", 7) || !std::strncmp(asset, "sound/", 6))
                    std::printf("Missing map resource: %s\n", asset);
                continue;
            }
            const unsigned size = fs->sizeByHandle(entry);
            if (!size || size > 16 * 1024 * 1024) { fs->close(entry); throw "Unexpected map resource size"; }
            auto &bytes = resources.files[asset];
            bytes.resize(size);
            const auto count = static_cast<int>(size);
            const bool read = fs->read(bytes.data(), count, entry) == count;
            fs->close(entry);
            if (!read) throw "Truncated map resource";
        }
        resources.wave = [fs](const char *name) -> unsigned {
            auto file = fs->open(name, "rb", nullptr);
            if (!file) return 0;
            const auto size = fs->sizeByHandle(file);
            unsigned char header[512]{};
            const auto bytes = fs->read(header, static_cast<int>(size < sizeof(header) ? size : sizeof(header)), file);
            fs->close(file);
            if (bytes < 44 || std::memcmp(header, "RIFF", 4) || std::memcmp(header + 8, "WAVE", 4)) return 0;
            unsigned rate = 0;
            for (unsigned off = 12; off + 8 <= static_cast<unsigned>(bytes); ) {
                unsigned chunk = 0;
                std::memcpy(&chunk, header + off + 4, sizeof(chunk));
                if (chunk > size - off - 8) return 0;
                if (!std::memcmp(header + off, "fmt ", 4) && chunk >= 16 && off + 20 <= static_cast<unsigned>(bytes))
                    std::memcpy(&rate, header + off + 16, sizeof(rate));
                if (!std::memcmp(header + off, "data", 4) && rate)
                    return static_cast<unsigned>(1000ULL * chunk / rate);
                if (chunk > sizeof(header)) break;
                off += 8 + chunk + (chunk & 1);
            }
            return 0;
        };
        if (startWorld) {
            for (const char *name : {"game.cfg", "sound/sentences.txt", "tutordata.txt", "maps/bzm_bigtree.txt",
                                      "maps/default.txt", "decals.wad", "maps/MOSQ_EVENT_bzm_bigtree.cso", "resource/default_buy_menu.csv",
                                      "resource/DefaultItems.csv", "resource/item.csv"}) {
                if (!enterPlayer && !std::strncmp(name, "resource/",9)) continue;
                auto *file = fs->open(name, "rb", nullptr);
                if (!file) continue;
                const unsigned fileSize = fs->sizeByHandle(file);
                if (fileSize > 16 * 1024 * 1024) { fs->close(file); throw "World resource too large"; }
                auto &bytes = resources.files[name];
                bytes.resize(fileSize);
                const auto count = static_cast<int>(fileSize);
                const bool ok = !count || fs->read(bytes.data(), count, file) == count;
                fs->close(file);
                if (!ok) throw "Truncated world data";
                std::printf("World: loaded %s bytes=%u\n", name, fileSize);
            }
            HudTransfer hud;
            if (view) {
                hud.interactive=std::strcmp(mode,"game-view")!=0;
                hud.checkView=duo ? duo.check : solo?seat.check:std::strcmp(mode,"game-view-live")!=0;
                hud.viewer=duo.seat;
                hud.localCharacter=seat.id;
                if (solo) {
                    hud.localColumn=seat.column;
                    hud.localSecondary=seat.secondary;
                }
                hud.view=[&] { Client2012::check<Module>(bin,filesystem.factory,fs,false,nullptr,&hud); };
            }
            {
                Game2012::Precache::Session cache(fs);
                Game2012::query(widePath, &resources, false, room, true, enterPlayer, renderHud ? &hud : nullptr, pairRoom, duo);
            }
            if (renderHud && !view) Client2012::check<Module>(bin,filesystem.factory,fs,false,nullptr,&hud);
            return 0;
        }
        Game2012::query(widePath, &resources, !std::strcmp(mode, "game-bots"), room);
        return 0;
    }
    if (!std::strcmp(mode, "resources") || !std::strcmp(mode, "catalog")) {
        inspectResources(fs, bin.substr(0, bin.find_last_of('\\')), !std::strcmp(mode, "catalog"));
        return 0;
    }
    throw "Unsupported test";
}

int main(int argc, char **argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    // A GameUI screen emits over four million text bytes. Group writes to
    // the anonymous pipe and flush explicitly before every VGUI input read.
    const bool pixels = argc==2 && (!std::strncmp(argv[1],"game-manual-",12) || !std::strncmp(argv[1],"game-solo-",10) ||
        !std::strncmp(argv[1],"game-return-",12) || !std::strncmp(argv[1],"game-lobby-",11) || !std::strncmp(argv[1],"game-ui",7) ||
        !std::strcmp(argv[1],"game-shop") || !std::strcmp(argv[1],"game-stock") || !std::strcmp(argv[1],"game-login") || !std::strcmp(argv[1],"client-ui") || !std::strcmp(argv[1],"game-hud"));
    static char buffer[65536];
    if (pixels) std::setvbuf(stdout,buffer,_IOFBF,sizeof(buffer));
    else std::setvbuf(stdout,nullptr,_IONBF,0);
    if (argc != 2) return 2;
    try {
        int result = run(argv[1]);
        std::puts("Host: clean exit");
        return result;
    } catch (const char *error) {
        std::printf("Host error: %s\n", error);
        return 1;
    }
}
