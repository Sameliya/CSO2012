#pragma once
#include "arguments.hpp"

// One host-owned room. No user names, free-form arguments,
// login data or destinations go into the game process.
struct SoloSeat {
    GameRoom room;
    int id=0, column=2, secondary=6;
    bool check=false;
};
template<class Char> inline bool parseSoloSeat(const Char *text,SoloSeat &result) {
    if (!text) return false;
    auto take=[&](std::string_view word) {
        auto *p=text;
        for (char c:word) if (*p++!=c) return false;
        text=p;
        return true;
    };
    SoloSeat seat;
    if (!take("game-seat-")) return false;
    seat.check=take("check-");
    if (!seat.check && !take("live-")) return false;
    // A creator occupies the first roster column. A visitor who took
    // ownership keeps the second column and the original argument form.
    if (take("owner-")) {
        seat.column=1;
        if (take("4kit-")) seat.secondary=4;
    }
    if (*text<'1' || *text>'9') return false;
    while (*text>='0' && *text<='9') {
        const int digit=*text++-'0';
        if (seat.id>(2147483647-digit)/10) return false;
        seat.id=10*seat.id+digit;
    }
    auto &r=seat.room;
    if (!take("-") || !parseGameRoom(text,r) || r.humans!=1 || r.capacity!=12 || r.bots<1 || r.bots>11 ||
        r.difficulty!=7 || r.rounds!=13 || r.kills || r.timeLimit!=30 || r.roundTime!=2) return false;
    result=seat;
    return true;
}
