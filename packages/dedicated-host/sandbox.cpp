// Restrict the host test to a read-only 2012 copy with no network capabilities.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <userenv.h>
#include <aclapi.h>
#include <io.h>
#include <fcntl.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "arguments.hpp"
#include "commerce-flow.hpp"
#include "pair-flow.hpp"
#include "duo-flow.hpp"
#include "solo-seat.hpp"

static void fail(const char *stage, DWORD code = GetLastError()) {
    std::fprintf(stderr, "Sandbox error at %s: 0x%08lx\n", stage, code);
    throw 1;
}

#include "scene-window.hpp"

struct TrialProfile {
    std::wstring name;
    SECURITY_CAPABILITIES caps{};
    TrialProfile() : name(L"CSO2012.HostCheck." + std::to_wstring(GetCurrentProcessId())
                           + L"." + std::to_wstring(GetTickCount64())) {
        const HRESULT hr = CreateAppContainerProfile(name.c_str(), name.c_str(),
            L"Temporary CSO2012 local runtime check", nullptr, 0, &caps.AppContainerSid);
        if (FAILED(hr)) fail("temporary AppContainer", hr);
    }
    ~TrialProfile() {
        FreeSid(caps.AppContainerSid);
        const HRESULT hr = DeleteAppContainerProfile(name.c_str());
        if (FAILED(hr)) std::fprintf(stderr, "Temporary profile cleanup failed: 0x%08lx\n", hr);
    }
};

// Only lock the two ACL edits. A match host and the HUD host must be able
// to live concurrently and finish in either order. Each trial SID is unique.
class ReadGrant {
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    using Memory = std::unique_ptr<void, decltype(&LocalFree)>;
    Handle directory{nullptr, CloseHandle}, mutex{nullptr, CloseHandle};
    PSID sid; // The TrialProfile outlives this grant.

    DWORD edit(bool add) const {
        const DWORD wait = WaitForSingleObject(mutex.get(), 30000);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
            return wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
        struct Unlock { HANDLE handle; ~Unlock() { ReleaseMutex(handle); } } unlock{mutex.get()};
        PACL acl = nullptr;
        PSECURITY_DESCRIPTOR raw = nullptr;
        const DWORD status = GetSecurityInfo(directory.get(), SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION, nullptr, nullptr, &acl, nullptr, &raw);
        if (status) return status;
        Memory descriptor(raw, LocalFree);
        if (!acl || !IsValidAcl(acl)) return ERROR_INVALID_ACL;

        constexpr DWORD rights = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
        constexpr BYTE flags = CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE;
        DWORD insertAt = acl->AceCount;
        const DWORD sidBytes = GetLengthSid(sid);
        const DWORD aceBytes = FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + sidBytes;
        for (DWORD i = 0; i < acl->AceCount; ++i) {
            void *value = nullptr;
            if (!GetAce(acl, i, &value)) return GetLastError();
            const auto *header = static_cast<const ACE_HEADER *>(value);
            if (header->AceFlags & INHERITED_ACE) {
                if (insertAt == acl->AceCount) insertAt = i;
                continue;
            }
            if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) continue;
            auto *ace = static_cast<ACCESS_ALLOWED_ACE *>(value);
            if (!EqualSid(sid, &ace->SidStart)) continue;
            if (add) return ERROR_ALREADY_EXISTS;
            if (header->AceFlags != flags || header->AceSize != aceBytes || ace->Mask != rights) continue;
            if (!DeleteAce(acl, i)) return GetLastError();
            return SetSecurityInfo(directory.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                   nullptr, nullptr, acl, nullptr);
        }
        if (!add) return ERROR_NOT_FOUND;

        // Preserve the exact ordering of all other explicit and inherited ACEs.
        ACL_SIZE_INFORMATION info{};
        if (!GetAclInformation(acl, &info, sizeof(info), AclSizeInformation)) return GetLastError();
        const DWORD bytes = info.AclBytesInUse + aceBytes;
        if (bytes > MAXWORD) return ERROR_ALLOTTED_SPACE_EXCEEDED;
        Memory expanded(LocalAlloc(LPTR, bytes), LocalFree);
        if (!expanded) return ERROR_NOT_ENOUGH_MEMORY;
        auto *next = static_cast<PACL>(expanded.get());
        CopyMemory(next, acl, info.AclBytesInUse);
        next->AclSize = static_cast<WORD>(bytes);
        alignas(DWORD) BYTE entry[sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
        auto *ace = reinterpret_cast<ACCESS_ALLOWED_ACE *>(entry);
        ace->Header = {ACCESS_ALLOWED_ACE_TYPE, flags, static_cast<WORD>(aceBytes)};
        ace->Mask = rights;
        if (!CopySid(sidBytes, &ace->SidStart, sid) ||
            !AddAce(next, next->AclRevision, insertAt, ace, aceBytes)) return GetLastError();
        return SetSecurityInfo(directory.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                               nullptr, nullptr, next, nullptr);
    }

public:
    ReadGrant(const std::wstring &path, PSID trial) : sid(trial) {
        const HANDLE handle = CreateFileW(path.c_str(), READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE) fail("open runtime directory");
        directory.reset(handle);
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle, &info)) fail("identify runtime directory");
        if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) fail("runtime directory", ERROR_INVALID_NAME);
        const auto name = L"Global\\CSO2012.RuntimeACL." + std::to_wstring(info.dwVolumeSerialNumber)
            + L"." + std::to_wstring(info.nFileIndexHigh) + L"." + std::to_wstring(info.nFileIndexLow);
        mutex.reset(CreateMutexW(nullptr, FALSE, name.c_str()));
        if (!mutex) fail("runtime permission mutex");
        if (const DWORD status = edit(true)) fail("grant read access", status);
    }
    ~ReadGrant() {
        if (const DWORD status = edit(false))
            std::fprintf(stderr, "Warning: failed to remove runtime read grant (%lu)\n", status);
    }
};

static bool drain(HANDLE input, bool binary, ManualLobbyFlow *manual, CommerceFlow *commerce, PairFlow *pair, bool *progress=nullptr) {
    DWORD pending = 0;
    char chunk[16384];
    for (int i = 0; i < 16 && PeekNamedPipe(input, nullptr, 0, nullptr, &pending, nullptr) && pending; i++) {
        DWORD size = 0;
        if (!ReadFile(input, chunk, min(pending, sizeof(chunk)), &size, nullptr)) break;
        if (progress) *progress=true;
        if (binary) {
            std::fwrite(chunk, 1, size, stdout);
            continue;
        }
        DWORD accepted = 0;
        for (DWORD j = 0; j < size; ++j) {
            const unsigned char c = static_cast<unsigned char>(chunk[j]);
            if (c == '\n' || (c >= 32 && c < 127)) chunk[accepted++] = static_cast<char>(c);
        }
        if (manual && !manual->observe({chunk,accepted})) return false;
        if (commerce && !commerce->observe({chunk,accepted})) return false;
        if (pair && !pair->observe({chunk,accepted})) return false;
        std::fwrite(chunk, 1, accepted, stdout);
        std::fflush(stdout);
    }
    return true;
}

// Both live modes share the private pipe. Only the manual path accepts
// coordinates, one frame at a time after the corresponding native page.
class LobbyReply {
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    Handle reader{nullptr, CloseHandle}, writer{nullptr, CloseHandle};
    HANDLE source = nullptr;
    static_assert(maxLobbyMembersBytes >= maxLobbyReplyBytes);
    static_assert(maxLobbyMembersBytes <= CommercePacket::maxSize);
    BYTE reply[2 + CommercePacket::maxSize]{};
    LobbyReplyData listed;
    unsigned local = 0;
    int expectedState = 2;
    DWORD used = 0;
    ManualLobbyFlow *manual;
    CommerceFlow *commerce;
    PairFlow *pair;
public:
    LobbyReply(bool live, ManualLobbyFlow *flow, CommerceFlow *store, PairFlow *seats) : manual(flow), commerce(store), pair(seats) {
        if (!live) return;
        source = GetStdHandle(STD_INPUT_HANDLE);
        if (GetFileType(source) != FILE_TYPE_PIPE) fail("lobby reply requires stdin pipe", ERROR_INVALID_HANDLE);
        HANDLE input = nullptr, output = nullptr;
        if (!CreatePipe(&input, &output, nullptr, 4096)) fail("lobby reply pipe");
        reader.reset(input);
        writer.reset(output);
        if (!SetHandleInformation(input, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) fail("lobby reader");
    }
    HANDLE childInput() const { return reader.get(); }
    void started() { reader.reset(); }
    // A room-owner click may miss the control. Keep the pipe open until
    // the panel has emitted its final action or requested another click.
    bool pending() const { return writer != nullptr && !(manual && manual->done()) && !(commerce && commerce->done()) && !(pair && pair->done()); }
    DWORD poll() {
        // Never wait for the network side while the child is emitting pixels.
        DWORD available = 0;
        if (!PeekNamedPipe(source, nullptr, 0, nullptr, &available, nullptr)) return GetLastError();
        if (!available) return ERROR_SUCCESS;
        if (available > sizeof(reply) - used) return ERROR_INVALID_DATA;
        DWORD bytes = 0;
        if (!ReadFile(source, reply + used, available, &bytes, nullptr)) return GetLastError();
        if (!bytes) return ERROR_INVALID_DATA;
        used += bytes;
        const bool members = listed.id != 0 && !local;
        LobbyFrame frame = LobbyFrame::Incomplete;
        if (pair) frame = pair->inspect(reply,used);
        else if (commerce) frame = commerce->inspect(reply,used);
        else if (manual) frame = manual->inspect(reply,used);
        else if (local) {
            if (used > 9 || reply[0] != 7 || (used >= 2 && reply[1] != 0)) return ERROR_INVALID_DATA;
            if (used == 9) {
                if (!validReadyReply(reply+2,7,local,expectedState)) return ERROR_INVALID_DATA;
                frame = LobbyFrame::Ready;
            }
        } else frame = inspectLobbyFrame(reply,used,listed);
        if (frame == LobbyFrame::Invalid) return ERROR_INVALID_DATA;
        if (frame == LobbyFrame::Ready) {
            if (!WriteFile(writer.get(), reply, used, &bytes, nullptr)) return GetLastError();
            if (bytes != used) return ERROR_WRITE_FAULT;
            if (commerce || pair) { /* wait for the final callback */ }
            else if (manual) {
                if (manual->inputComplete()) writer.reset();
            } else if (members) {
                // Already validated as a complete 41 00 with two members.
                std::memcpy(&local, reply+2, sizeof(local));
            } else if (!listed.id || (local && !expectedState)) writer.reset();
            else if (local) expectedState = 0;
            used = 0;
        }
        return ERROR_SUCCESS;
    }
};

// Observe only the supervised test process. Record subsystem presence, not
// paths, addresses, module contents, or data from other running applications.
// The supervisor multiplexes only two ordered messages on a seat's input
// pipe. It forwards state, then ViewWindow writes the user's frame reply.
// The next state is sent only after the native client returns a command.
class DuoPipe {
    using Handle=std::unique_ptr<void,decltype(&CloseHandle)>;
    Handle reader{nullptr,CloseHandle}, writer{nullptr,CloseHandle};
    HANDLE source=nullptr, target=nullptr;
    DuoFlow flow;
    Scene2012::ViewWindow *seatView;
    std::vector<BYTE> data=std::vector<BYTE>(4+DuoMode::maxBody);
    DWORD used=0;
public:
    DuoPipe(DuoMode mode,Scene2012::ViewWindow *view):flow(mode),seatView(view) {
        if (mode.network && !view) fail("missing network seat",ERROR_INVALID_PARAMETER);
        source=GetStdHandle(STD_INPUT_HANDLE);
        if (GetFileType(source)!=FILE_TYPE_PIPE) fail("duo input pipe",ERROR_INVALID_HANDLE);
        if (view) target=view->stateWriter();
        else {
            HANDLE a=nullptr,b=nullptr;
            if (!CreatePipe(&a,&b,nullptr,4096)) fail("duo command pipe");
            reader.reset(a);
            writer.reset(b);
            if (!SetHandleInformation(a,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT)) fail("duo input inheritance");
            target=b;
        }
        if (!target) fail("duo writer",ERROR_INVALID_HANDLE);
    }
    HANDLE childInput() const { return reader.get(); }
    void started() { reader.reset(); }
    bool verified() const {
        return !used && (flow.serial || (flow.mode.probe && flow.closed)) && (!flow.mode.world || flow.closed);
    }
    DWORD poll(bool &progress) {
        if (flow.closed) return ERROR_SUCCESS;
        if (flow.mode.network && !seatView->readyForState(flow.serial)) return ERROR_SUCCESS;
        DWORD amount=0,got=0;
        if (!PeekNamedPipe(source,nullptr,0,nullptr,&amount,nullptr)) {
            const DWORD error=GetLastError();
            if (flow.mode.probe && !used && error==ERROR_BROKEN_PIPE && seatView->endProbe()) {
                flow.closed=true;
                return ERROR_SUCCESS;
            }
            return error;
        }
        if (!amount) return ERROR_SUCCESS;
        // The transport may already have queued more than one state. Read
        // just this length field or its validated body, leaving the rest queued.
        if (flow.mode.network) {
            const DWORD end=used<4 ? 4u : 4u+DuoMode::word(data.data());
            amount=(std::min)(amount,end-used);
        }
        if (amount>data.size()-used) return ERROR_INVALID_DATA;
        if (!ReadFile(source,data.data()+used,amount,&got,nullptr) || !got) return ERROR_READ_FAULT;
        used+=got;
        progress=true;
        if (used<4) return ERROR_SUCCESS;
        const unsigned n=DuoMode::word(data.data());
        if (!n || n>DuoMode::maxBody || used>n+4) return ERROR_INVALID_DATA;
        if (used<n+4) return ERROR_SUCCESS;
        if (!flow.accept(data.data()+4,n)) return ERROR_INVALID_DATA;
        const auto result=Scene2012::sendToView(target,data.data(),used);
        if (result) return result;
        used=0;
        return ERROR_SUCCESS;
    }
};

static int run(const wchar_t *mode, const MenuDirectory &menu) {
    std::unique_ptr<CommerceFlow> commerce;
    if (!wcscmp(mode,L"game-shop")) commerce=std::make_unique<CommerceFlow>(13);
    if (!wcscmp(mode,L"game-stock")) commerce=std::make_unique<CommerceFlow>(14);
    std::unique_ptr<PairFlow> pair;
    if (!wcscmp(mode,L"game-pair-room")) pair=std::make_unique<PairFlow>();
    const bool live = menu.live || commerce || pair;
    SoloSeat seat;
    const bool solo=parseSoloSeat(mode,seat);
    const auto duo=DuoMode::parse(mode);
    const bool deagle=duo.seat ? (duo.kitMask&(1u<<(duo.seat-1)))!=0 : solo && seat.secondary==4;
    const Scene2012::ViewMode view{duo.check || (solo && seat.check) || !wcscmp(mode,L"game-view-check"),
                                  solo || duo.seat!=0,duo.seat,duo.both,duo.network,duo.probe,deagle};
    std::unique_ptr<Scene2012::ViewWindow> window;
    if (solo || duo.seat || !wcscmp(mode,L"game-view-check") || !wcscmp(mode,L"game-view-live"))
        window=std::make_unique<Scene2012::ViewWindow>(view);
    std::unique_ptr<DuoPipe> stream;
    if (duo) stream=std::make_unique<DuoPipe>(duo,window.get());
    const bool binary = !wcscmp(mode, L"game-view");
    const bool capture = live || duo || !wcscmp(mode, L"game-login") || !wcscmp(mode,L"game-hud") || !wcscmp(mode, L"client-ui") || !wcsncmp(mode, L"game-ui", 7);
    std::unique_ptr<ManualLobbyFlow> manual;
    if (menu.manual) manual = std::make_unique<ManualLobbyFlow>(menu);
    LobbyReply reply(live,manual.get(),commerce.get(),pair.get());
    if (binary && (_isatty(_fileno(stdout)) || _setmode(_fileno(stdout), _O_BINARY) < 0))
        fail("scene check requires a binary output pipe");
    wchar_t path[MAX_PATH]{}, windows[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH || !GetWindowsDirectoryW(windows, MAX_PATH)) fail("directories");
    std::wstring build(path);
    build.resize(build.find_last_of(L'\\'));
    const std::wstring root = build.substr(0, build.find_last_of(L'\\')) + L"\\runtime";
    DWORD flags = GetFileAttributesW(root.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) fail("runtime path");
    const std::wstring bin = root + L"\\Bin";
    const std::wstring host = root + L"\\cso2012-ds.exe";
    TrialProfile profile;
    auto command = desktopCommand(host, mode);
    ReadGrant grant(root, profile.caps.AppContainerSid);
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE input = nullptr, output = nullptr;
    if (!CreatePipe(&input, &output, &sa, (binary || capture) ? 256 * 1024 : 0) ||
        !SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0)) fail("output pipe");
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
        JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = 1024u * 1024u * 1024u;
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        fail("single process job");
    SIZE_T bytes = 0;
    constexpr DWORD attrCount = 4;
    InitializeProcThreadAttributeList(nullptr, attrCount, 0, &bytes);
    std::vector<BYTE> attrs(bytes);
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    start.StartupInfo.wShowWindow = SW_HIDE;
    start.StartupInfo.hStdInput = window ? window->childKeys() : stream ? stream->childInput() : reply.childInput();
    start.StartupInfo.hStdOutput = output;
    start.StartupInfo.hStdError = window ? window->childFrames() : output;
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, attrCount, 0, &bytes)) fail("attribute list");
    auto attr = [&](DWORD key, void *value, SIZE_T size) {
        if (!UpdateProcThreadAttribute(start.lpAttributeList, 0, key, value, size, nullptr, nullptr))
            fail("child attributes");
    };
    DWORD noChildren = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    attr(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &profile.caps, sizeof(profile.caps));
    attr(PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job));
    HANDLE inherited[] = {output,start.StartupInfo.hStdInput,start.StartupInfo.hStdError};
    attr(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, (window?3:(live||stream)?2:1)*sizeof(HANDLE));
    attr(PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &noChildren, sizeof(noChildren));
    std::wstring environment;
    for (const wchar_t *variable : {L"ALLUSERSPROFILE", L"APPDATA", L"COMMONPROGRAMFILES",
            L"COMPUTERNAME", L"COMSPEC", L"HOMEDRIVE", L"HOMEPATH", L"LOCALAPPDATA", L"OS", L"PATH",
            L"PROGRAMDATA", L"PROGRAMFILES", L"PUBLIC", L"SYSTEMDRIVE", L"SYSTEMROOT", L"TEMP", L"TMP",
            L"USERNAME", L"USERPROFILE", L"WINDIR"}) {
        wchar_t value[1024]{};
        if (wcscmp(variable, L"PATH") == 0) swprintf_s(value, L"%ls\\System32", windows);
        else if (!GetEnvironmentVariableW(variable, value, 1024)) continue;
        environment += std::wstring(variable) + L"=" + value;
        environment += L'\0';
    }
    PROCESS_INFORMATION child{};
    const DWORD creation = EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT;
    if (!CreateProcessW(host.c_str(), command.data(), nullptr, nullptr, TRUE, creation,
                        environment.data(), bin.c_str(), &start.StartupInfo, &child)) {
        fail("create isolated host");
    }
    DeleteProcThreadAttributeList(start.lpAttributeList);
    reply.started();
    if (stream) stream->started();
    if (window) window->started();
    CloseHandle(output);
    CloseHandle(child.hThread);
    const auto deadline = GetTickCount64() + (window ? view.supervisorSeconds()*1000u :
                                            stream ? (duo.check?130000u:1845000u) : 35000u);
    bool timeout = false;
    DWORD replyError = ERROR_SUCCESS;
    while (WaitForSingleObject(child.hProcess, (window || binary) ? 0 : capture ? 1 : 25) == WAIT_TIMEOUT) {
        bool progress=false;
        if (!drain(input,binary,manual.get(),commerce.get(),pair.get(),(window || stream) ? &progress : nullptr)) replyError = ERROR_INVALID_DATA;
        else if (window) replyError=window->poll(progress);
        else if (reply.pending()) replyError = reply.poll();
        if (!replyError && stream && (!window || !window->stopped)) replyError=stream->poll(progress);
        if (replyError) {
            // A render process can exit between polling its handle and
            // writing a state or frame reply. Confirm the OS exit before
            // reporting it, without relaxing validation of frames or input.
            if (duo.seat && !duo.check && replyError==ERROR_PROCESS_ABORTED &&
                WaitForSingleObject(child.hProcess,500)==WAIT_OBJECT_0) {
                DWORD ended=0;
                if (GetExitCodeProcess(child.hProcess,&ended) && ended) {
                    replyError=ERROR_SUCCESS;
                    break;
                }
            }
            TerminateJobObject(job, 125);
            WaitForSingleObject(child.hProcess, 5000);
            break;
        }
        if (binary) SwitchToThread();
        if (GetTickCount64() >= deadline) {
            timeout = true;
            TerminateJobObject(job, 124);
            WaitForSingleObject(child.hProcess, 5000);
            break;
        }
        if (window && !progress) window->waitIdle(child.hProcess);
    }
    for (int i = 0; i < ((binary || capture) ? 10 : 1); ++i)
        if (!drain(input,binary,manual.get(),commerce.get(),pair.get())) replyError = ERROR_INVALID_DATA;
    DWORD code = 0;
    if (!GetExitCodeProcess(child.hProcess, &code)) fail("exit code");
    CloseHandle(child.hProcess);
    CloseHandle(job);
    CloseHandle(input);
    if (replyError) fail(window?"invalid game view":"invalid lobby reply", replyError);
    if (stream && !code && !stream->verified()) fail("incomplete duo input",ERROR_NO_DATA);
    if (window && !code && !window->verified()) fail("incomplete game view",ERROR_NO_DATA);
    if (!code && (reply.pending() || (manual && !manual->done()))) fail("missing lobby reply", ERROR_NO_DATA);
    std::printf("Sandbox: exit=0x%08lx, timeout=%s\n", code, timeout ? "yes" : "no");
    return timeout ? 124 : (code == 0 ? 0 : 1);
}

int wmain(int argc, wchar_t **argv) {
    GameRoom room;
    SoloSeat seat;
    MenuDirectory directory;
    if (argc != 2 || (wcscmp(argv[1], L"isolation") && wcscmp(argv[1], L"resources") &&
                      wcscmp(argv[1], L"catalog") &&
                      wcscmp(argv[1], L"game-module") && wcscmp(argv[1], L"game-world") &&
                      wcscmp(argv[1], L"game-player") && wcscmp(argv[1], L"game-pair") && wcscmp(argv[1], L"game-pair-room") && wcscmp(argv[1], L"game-hud") &&
                      wcscmp(argv[1], L"game-entities") && wcscmp(argv[1], L"game-bots") &&
                      wcscmp(argv[1], L"game-view") &&
                      wcscmp(argv[1], L"game-view-check") && wcscmp(argv[1], L"game-view-live") &&
                      wcscmp(argv[1], L"client-ui") && wcscmp(argv[1], L"game-ui") && wcscmp(argv[1], L"game-login") &&
                      wcscmp(argv[1],L"game-shop") && wcscmp(argv[1],L"game-stock") &&
                      !DuoMode::parse(argv[1]) && !parseSoloSeat(argv[1],seat) && !parseGameRoom(argv[1], room) && !parseMenuDirectory(argv[1], directory))) return 2;
    try { return run(argv[1], directory); }
    catch (int error) { return error; }
}
