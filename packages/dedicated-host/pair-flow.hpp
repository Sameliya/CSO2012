#pragma once
#include "arguments.hpp"

// Only the private two-seat test has this input pipe. The two frames
// cannot contain strings, an address, match results or arbitrary commands.
struct PairFlow {
    enum class State { Initial, Seats, Running, Leave, Departing, Finished };
    State state=State::Initial;
    unsigned owner=0,guest=0;
    std::string partial;

    bool observe(std::string_view text) {
        while (!text.empty()) {
            const auto n=text.find('\n');
            if (partial.size()+text.substr(0,n).size()>4096) return false;
            partial.append(text.substr(0,n));
            if (n==std::string_view::npos) break;
            if (partial=="Pair: identities") {
                if (state!=State::Initial) return false;
                state=State::Seats;
            } else if (partial=="Pair: departure requested") {
                if (state!=State::Running) return false;
                state=State::Leave;
            } else if (partial=="Pair: owner removed") {
                if (state!=State::Departing) return false;
                state=State::Finished;
            }
            partial.clear();
            text.remove_prefix(n+1);
        }
        return true;
    }

    LobbyFrame inspect(const BYTE *p,size_t size) {
        if (!p || (state!=State::Seats && state!=State::Leave) || size>9) return LobbyFrame::Invalid;
        if (size==0) return LobbyFrame::Incomplete;
        if (p[0]!=(state==State::Seats ? 1 : 2)) return LobbyFrame::Invalid;
        if (size<9) return LobbyFrame::Incomplete;
        unsigned first=0,second=0;
        std::memcpy(&first,p+1,4);
        std::memcpy(&second,p+5,4);
        if (!first || !second || first==second || first>0x7fffffff || second>0x7fffffff) return LobbyFrame::Invalid;
        if (state==State::Seats) {
            owner=first; guest=second;
            state=State::Running;
        } else {
            if (first!=owner || second!=guest) return LobbyFrame::Invalid;
            state=State::Departing;
        }
        return LobbyFrame::Ready;
    }
    bool done() const { return state==State::Finished; }
    void receive(const char *marker) {
        if (!observe(marker) || !observe("\n")) throw "Invalid pair callback order";
        std::puts(marker);
        std::fflush(stdout);
        HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
        if (GetFileType(input)!=FILE_TYPE_PIPE) throw "Missing two-seat room pipe";
        BYTE packet[9]{};
        for (DWORD used=0;used<sizeof(packet);) {
            DWORD received=0;
            if (!ReadFile(input,packet+used,sizeof(packet)-used,&received,nullptr) || !received)
                throw "Missing two-seat room reply";
            used+=received;
        }
        if (inspect(packet,sizeof(packet))!=LobbyFrame::Ready) throw "Invalid two-seat room reply";
    }
};
