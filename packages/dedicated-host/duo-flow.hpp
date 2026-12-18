#pragma once
#include <windows.h>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string_view>
#include <array>
#include <vector>

// Fixed private pipes only. A world accepts two numeric identities and
// bounded control samples. A seat accepts presentation state for its own
// serial. Neither process receives a socket, path or console command.
struct DuoMode {
    bool world=false, check=false;
    unsigned seat=0;
    bool both=false, network=false, probe=false;
    unsigned kitMask=0;
    explicit operator bool() const { return world || seat!=0; }
    template<class T> static DuoMode parse(const T *mode) {
        if (!mode) return {};
        std::basic_string_view<T> s(mode);
        auto take=[&](std::string_view text) {
            if (s.size()<text.size()) return false;
            for (size_t i=0;i<text.size();++i) if (s[i]!=text[i]) return false;
            s.remove_prefix(text.size());
            return true;
        };
        DuoMode result;
        result.network=take("game-net-");
        if (!result.network && !take("game-duo-")) return {};
        if (!result.network && take("world")) result.world=true;
        else if (take("seat1")) result.seat=1;
        else if (take("seat2")) result.seat=2;
        else return {};
        if (result.network) result.probe=take("-probe");
        else {
            result.check=take("-check");
            result.both=result.check && take("-both");
        }
        if (take("-kit")) {
            if (s.size()!=1 || s.front()<'1' || s.front()>'3') return {};
            result.kitMask=static_cast<unsigned>(s.front()-'0');
            s.remove_prefix(1);
        }
        return s.empty()?result:DuoMode{};
    }
    static constexpr unsigned maxBody=49152, maxSerial=100000;
    static unsigned word(const BYTE *p) { unsigned n=0; std::memcpy(&n,p,4); return n; }
    static bool ids(const BYTE *p) {
        const auto a=word(p), b=word(p+4);
        return a && b && a!=b && a<=0x7fffffff && b<=0x7fffffff;
    }
    static bool state(const BYTE *p,unsigned n,unsigned seat,unsigned serial) {
        return n>=12 && n<=maxBody && word(p)==0x32564c44 && word(p+4)==seat && word(p+8)==serial;
    }
};

struct DuoCommand {
    unsigned type=0x32434c44, seat=0, serial=0;
    unsigned short close=0, buttons=0;
    float pitch=0,yaw=0,forward=0,side=0;
    bool valid(unsigned slot,unsigned expected) const {
        return type==0x32434c44 && seat==slot && serial==expected && close<=2 && buttons<=0x3fff &&
            std::isfinite(pitch) && std::abs(pitch)<=90 && std::isfinite(yaw) && std::abs(yaw)<=720 &&
            std::isfinite(forward) && std::abs(forward)<=500 && std::isfinite(side) && std::abs(side)<=500;
    }
    static unsigned batch(const BYTE *bytes,unsigned expected,unsigned mask,DuoCommand (&out)[2]) {
        unsigned removed=0,finished=0;
        constexpr BYTE blank[32]{};
        for (unsigned i=0;i<2;++i) {
            const auto bit=1u<<i;
            const auto *p=bytes+i*32;
            if (!(mask&bit)) {
                if (std::memcmp(p,blank,32)) throw "Input from departed seat";
                continue;
            }
            std::memcpy(&out[i],p,32);
            if (!out[i].valid(i+1,expected)) throw "Invalid player command";
            if (out[i].close==1) removed|=bit;
            if (out[i].close==2) finished|=bit;
        }
        if (finished && finished!=mask) throw "Mixed final acknowledgement";
        return mask&~removed;
    }
};
static_assert(sizeof(DuoCommand)==32 && offsetof(DuoCommand,close)==12 && offsetof(DuoCommand,pitch)==16);

// Supervisor validates one complete length-prefixed message before forwarding it.
struct DuoFlow {
    DuoMode mode;
    unsigned serial=0, mask=3;
    bool closed=false;
    explicit DuoFlow(DuoMode m):mode(m) {}
    bool accept(const BYTE *p,unsigned size) {
        if (closed || !p || !mode || size>DuoMode::maxBody) return false;
        if (mode.world && !serial) {
            if (size!=8 || !DuoMode::ids(p)) return false;
            serial=1;
            return true;
        }
        if (mode.world) {
            if (size!=64 || serial>DuoMode::maxSerial) return false;
            DuoCommand commands[2]{};
            try { mask=DuoCommand::batch(p,serial,mask,commands); }
            catch (const char *) { return false; }
            closed=!mask || commands[0].close==2 || commands[1].close==2;
        } else if (serial>=DuoMode::maxSerial || !DuoMode::state(p,size,mode.seat,serial+1)) return false;
        ++serial;
        return true;
    }
};

// A network probe can end between complete snapshots. A partial header,
// payload or frame reply always indicates a broken protocol.
inline bool duoRead(void *target,DWORD size,bool allowEnd=false) {
    const HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
    if (GetFileType(input)!=FILE_TYPE_PIPE) throw "Missing private match pipe";
    BYTE *p=static_cast<BYTE *>(target);
    while (size) {
        DWORD got=0;
        const bool ok=ReadFile(input,p,size,&got,nullptr)!=FALSE;
        if (!ok || !got) {
            if (allowEnd && (ok || GetLastError()==ERROR_BROKEN_PIPE)) return false;
            throw "Private match pipe ended";
        }
        allowEnd=false;
        p+=got;
        size-=got;
    }
    return true;
}
inline std::vector<BYTE> duoBody(unsigned maxBytes,bool allowEnd=false) {
    unsigned n=0;
    if (!duoRead(&n,4,allowEnd)) return {};
    if (!n || n>maxBytes || maxBytes>DuoMode::maxBody) throw "Invalid private match length";
    std::vector<BYTE> bytes(n);
    duoRead(bytes.data(),n);
    return bytes;
}
