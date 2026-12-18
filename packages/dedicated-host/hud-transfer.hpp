#pragma once
#include "arguments.hpp"
#include <array>
#include <functional>
#include <vector>
#include <string>

// Only copied, fixed-format in-game messages and local player state cross
// from mp.dll to client.dll. The world and its pointers can go away first.
struct HudTransfer {
    struct Message { std::string name; std::vector<BYTE> body; };
    struct Frame {
        float time;
        int hp;
        float origin[3], angles[3];
        unsigned char weapons[8];
        std::vector<Message> messages;
    };
    // If set, the client runs before disconnect and consumes updates in real time.
    std::function<void()> view;
    bool interactive=false, checkView=false;
    int localCharacter=0, localColumn=0, localSecondary=6;
    unsigned viewer=0;
    GameRoom room;
    std::vector<Message> signOn;
    std::vector<Frame> frames;
};
