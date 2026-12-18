#pragma once
#include "scene-input.hpp"
#include <xinput.h>
#include <cwchar>
#ifdef _MSC_VER
#pragma comment(lib,"xinput.lib")
#pragma comment(lib,"user32.lib")
#endif

namespace Scene2012 {
// Only the live seat-2 window's supervisor calls sample(). Construction does
// not poll devices, capture input, or change the foreground window.
class DuoPad {
    DWORD device=XUSER_MAX_COUNT;
    ULONGLONG nextScan=0, lastFrame=0, startAt=0;
    bool active=false, triggerReady=false, holdingStart=false, exiting=false;
    double carryX=0, carryY=0;

    bool read(ULONGLONG now,XINPUT_STATE &state) {
        if (device<XUSER_MAX_COUNT) {
            if (XInputGetState(device,&state)==ERROR_SUCCESS) return true;
            device=XUSER_MAX_COUNT;
        } else if (now>=nextScan) {
            for (DWORD i=0;i<XUSER_MAX_COUNT;++i) {
                if (XInputGetState(i,&state)==ERROR_SUCCESS) {
                    device=i;
                    return true;
                }
            }
        } else return false;
        // Missing devices can be expensive to query. Keep the keyboard and
        // mouse live while waiting for a reconnect.
        nextScan=now+500;
        return false;
    }
    static bool gameForeground() {
        const HWND front=GetForegroundWindow();
        wchar_t name[32]{};
        return front && GetClassNameW(front,name,32)>0 && std::wcscmp(name,L"Reunion2012View")==0;
    }
    static std::int16_t counts(double motion,double &carry) {
        carry+=motion;
        const long whole=std::lround(carry);
        carry-=whole;
        return static_cast<std::int16_t>(whole);
    }
    void look(const XINPUT_GAMEPAD &pad,double seconds,InputFrame &out) {
        const double x=pad.sThumbRX, y=pad.sThumbRY;
        const double magnitude=std::sqrt(x*x+y*y);
        constexpr double dead=XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
        if (magnitude<=dead) {
            carryX=carryY=0;
            return;
        }
        // A radial dead zone and quadratic response preserve fine aiming.
        const double strength=((std::min)(magnitude,32767.0)-dead)/(32767.0-dead);
        const double scale=seconds*strength*strength/magnitude;
        out.dx=counts(3000.0*x*scale,carryX);
        out.dy=counts(-2200.0*y*scale,carryY);
    }
public:
    bool sample(InputFrame &out) {
        const ULONGLONG now=GetTickCount64();
        XINPUT_STATE state{};
        const bool connected=read(now,state);
        if (connected) out={};
        if (!connected || !gameForeground()) {
            active=triggerReady=holdingStart=exiting=false;
            carryX=carryY=0;
            return connected;
        }
        const auto &pad=state.Gamepad;
        constexpr int dead=XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
        if (pad.sThumbLX>dead) out.buttons|=InputFrame::right;
        if (pad.sThumbLX<-dead) out.buttons|=InputFrame::left;
        if (pad.sThumbLY>dead) out.buttons|=InputFrame::forward;
        if (pad.sThumbLY<-dead) out.buttons|=InputFrame::back;
        if (pad.wButtons&XINPUT_GAMEPAD_A) out.buttons|=InputFrame::jump;
        if (pad.wButtons&XINPUT_GAMEPAD_X) out.buttons|=InputFrame::reload;
        if (pad.wButtons&XINPUT_GAMEPAD_B) out.buttons|=InputFrame::duck;
        // A held trigger must return to neutral after attaching or refocusing.
        if (pad.bRightTrigger<=XINPUT_GAMEPAD_TRIGGER_THRESHOLD) triggerReady=true;
        else if (triggerReady) out.buttons|=InputFrame::attack;

        const auto elapsed=active ? (std::min)(now-lastFrame,100ULL) : 0ULL;
        look(pad,static_cast<double>(elapsed)*0.001,out);
        active=true;
        lastFrame=now;
        const bool start=(pad.wButtons&XINPUT_GAMEPAD_START)!=0;
        if (start && !holdingStart) startAt=now;
        holdingStart=start;
        exiting=start && now-startAt>=1500;
        return true;
    }
    bool exitRequested() const { return exiting; }
};
} // namespace Scene2012
