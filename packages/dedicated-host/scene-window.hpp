#pragma once
#include "scene-input.hpp"
#include "duo-pad.hpp"
#include <memory>
#include <cstdio>
#include <vector>
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")

// The trusted supervisor owns the desktop window. The game task only sees
// an anonymous output stream for pixels and a fixed-size reply per frame.
namespace Scene2012 {
// Only a failed write to the child's own input can signal its disappearance.
// Keep malformed frames and failures on the lobby side distinct.
inline DWORD sendToView(HANDLE destination,const void *data,DWORD size) {
    DWORD n=0;
    if (!WriteFile(destination,data,size,&n,nullptr)) {
        const DWORD code=GetLastError();
        if (code==ERROR_BROKEN_PIPE || code==ERROR_NO_DATA || code==ERROR_PIPE_NOT_CONNECTED)
            return ERROR_PROCESS_ABORTED;
        return ERROR_WRITE_FAULT;
    }
    return n==size ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
}
class ViewWindow {
    using Handle=std::unique_ptr<void,decltype(&CloseHandle)>;
    Handle in{nullptr,CloseHandle}, out{nullptr,CloseHandle}, keys{nullptr,CloseHandle}, events{nullptr,CloseHandle};
    Handle timer{CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE|SYNCHRONIZE),CloseHandle};
    HWND window=nullptr;
    ViewInput input;
    DuoPad pad;
    std::vector<BYTE> packet=std::vector<BYTE>(sizeof(FrameHeader)+FrameHeader::pixelBytes);
    std::vector<BYTE> display=std::vector<BYTE>(FrameHeader::pixelBytes);
    DWORD used=0;
    unsigned count=0, currentRound=0;
    const ViewMode mode;
    bool close=false;
    ULONGLONG begun=0, nextTitle=0;

    static LRESULT CALLBACK route(HWND hwnd,UINT event,WPARAM w,LPARAM l) {
        if (event==WM_NCCREATE) {
            auto *params=reinterpret_cast<CREATESTRUCTW *>(l);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(params->lpCreateParams));
        }
        auto *self=reinterpret_cast<ViewWindow *>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if (self) {
            if (!self->mode.hidden() && self->input.handle(hwnd,event,w,l)) return TRUE;
            switch (event) {
            case WM_CLOSE:
                self->close=true;
                ShowWindow(hwnd,SW_HIDE);
                return 0;
            case WM_KEYDOWN:
                if (!self->mode.hidden() && w==VK_ESCAPE && !(l & (1u<<30))) SendMessageW(hwnd,WM_CLOSE,0,0);
                break;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT paint{};
                HDC dc=BeginPaint(hwnd,&paint);
                self->copy(hwnd,dc);
                EndPaint(hwnd,&paint);
                return 0;
            }
            }
        }
        return DefWindowProcW(hwnd,event,w,l);
    }
    void copy(HWND hwnd,HDC dc) const {
        RECT area{};
        if (!dc || !GetClientRect(hwnd,&area)) return;
        const int unit=(std::min)(area.right/16,area.bottom/9);
        if (!unit) return;
        const int dx=(area.right-unit*16)/2, dy=(area.bottom-unit*9)/2;
        if (dx || dy) {
            ExcludeClipRect(dc,dx,dy,dx+unit*16,dy+unit*9);
            FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SelectClipRgn(dc,nullptr);
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=FrameHeader::width;
        info.bmiHeader.biHeight=-static_cast<int>(FrameHeader::height);
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        info.bmiHeader.biCompression=BI_RGB;
        SetStretchBltMode(dc,COLORONCOLOR);
        StretchDIBits(dc,dx,dy,16*unit,9*unit,0,0,FrameHeader::width,FrameHeader::height,
                      display.data(),&info,DIB_RGB_COLORS,SRCCOPY);
    }
    bool show() {
        WNDCLASSW type{};
        type.hInstance=GetModuleHandleW(nullptr);
        // A concurrent local match must not treat a network window as its
        // foreground pad target.
        type.lpszClassName=mode.network ? L"Reunion2012NetworkView" : L"Reunion2012View";
        type.lpfnWndProc=route;
        if (!RegisterClassW(&type)) return false;
        RECT screen{};
        SystemParametersInfoW(SPI_GETWORKAREA,0,&screen,0);
        const DWORD style=WS_OVERLAPPEDWINDOW;
        RECT border{};
        AdjustWindowRect(&border,style,FALSE);
        const int w=screen.right-screen.left,h=screen.bottom-screen.top;
        const int targetWidth=mode.split() ? w/2 : w;
        const int u=(std::max)(20L,(std::min)({80L,(targetWidth-border.right+border.left)/16,(h-border.bottom+border.top)/9}));
        const int wide=u*16+border.right-border.left, tall=u*9+border.bottom-border.top;
        window=CreateWindowExW(0,type.lpszClassName,L"2012 · 生命之树",style,screen.left+(mode.split() && mode.seat==2?w/2:0)+(targetWidth-wide)/2,
                 screen.top+(h-tall)/2,wide,tall,nullptr,nullptr,type.hInstance,this);
        if (!window) return false;
        if (!mode.hidden()) {
            ShowWindow(window,SW_SHOWNORMAL);
            if (!IsWindowVisible(window)) ShowWindow(window,SW_SHOW);
            UpdateWindow(window);
        }
        return true;
    }
    DWORD present() {
        FrameHeader header{};
        std::memcpy(&header,packet.data(),sizeof(header));
        if (stopped || !mode.accepts(header,count,currentRound)) return ERROR_INVALID_DATA;
        ++count;
        std::memcpy(display.data(),packet.data()+sizeof(FrameHeader),display.size());
        const auto now=GetTickCount64();
        if (!window) {
            begun=now;
            if (!show()) return ERROR_INVALID_WINDOW_HANDLE;
        }
        FrameReply reply{count,mode.hidden()?InputFrame{}:input.sample(),0};
        const bool usingPad=mode.usePad() && pad.sample(reply.input);
        if (usingPad && pad.exitRequested()) close=true;
        if (now>=nextTitle || header.round!=currentRound) {
            wchar_t caption[160]{}, stage[24]{};
            currentRound=header.round;
            if (mode.match) swprintf_s(stage,L"第 %u 回合",currentRound);
            const wchar_t *state=header.state==FrameHeader::zombiesWin?L"僵尸胜利":
                header.state==FrameHeader::humansWin?L"人类胜利":
                header.state==FrameHeader::infected?L"已感染":L"人类";
            swprintf_s(caption,L"2012 · 生命之树   |   生化 BOT %s · %s   |   %s   |   %s",
                mode.match?stage:L"单回合",state,
                input.captured()?L"WASD 移动 · 空格跳 · Ctrl 蹲 · 左键攻击 · R 换弹 · Esc 释放鼠标":
                                 L"点击画面控制角色 · Esc 退出测试",
                mode.deagle?L"原包外观 · Witch":L"原包外观 · Witch / 红色 USP");
            if (mode.network) {
                swprintf_s(caption,L"2012 · 巨树 · 网络对局 · 玩家 %u  |  %s · %s  |  %s",mode.seat,stage,
                    header.state==FrameHeader::finished ? L"比赛结束" : state,
                    input.captured()?L"WASD 移动 · 空格跳 · Ctrl 蹲 · 左键攻击 · R 换弹 · Esc 释放鼠标":
                                     L"点击控制 · Esc 离开对局");
            } else if (mode.seat) {
                swprintf_s(caption,L"2012 · 巨树 · 玩家 %u  |  %s · %s  |  %s",mode.seat,stage,
                    header.state==FrameHeader::finished ? L"比赛结束" : state,
                    usingPad ? L"手柄 · RT 攻击 · X 换弹 · 长按 Start 退出" :
                    input.captured()?L"WASD 移动 · 左键攻击 · R 换弹 · Esc 释放":L"点击控制 · Esc 离开对局");
            }
            SetWindowTextW(window,caption);
            nextTitle=now+200;
        }
        if (!mode.hidden() && !close && !IsIconic(window)) {
            InvalidateRect(window,nullptr,FALSE);
            UpdateWindow(window);
        }
        if (mode.probe) {
            reply.input=mode.probeInput(count);
            if (count==ViewMode::probeFrames) close=true;
        } else if (mode.checked && mode.seat) {
            // Distinct controls come from the two independent view processes.
            if (count<30) {
                reply.input.buttons=mode.seat==1?InputFrame::forward:InputFrame::right;
                reply.input.dx=mode.seat==1 ? -40 : 32;
            }
            if (count==12 && mode.seat==1) reply.input.buttons|=InputFrame::jump;
            if (count==(mode.seat==1?35u:43u)) reply.input.buttons=InputFrame::attack;
            if (count==(mode.seat==1?55u:67u)) reply.input.buttons=InputFrame::reload;
            if (!mode.both && mode.seat==1 && header.round==2) close=true;
            if (mode.seat==2 && header.round==2 && count%7==0) {
                reply.input.buttons=InputFrame::forward;
                reply.input.dx=60;
            }
        } else if (mode.checked) {
            // Test exactly the same frame and feedback pipes without grabbing user input.
            if (count<30) { reply.input.buttons=InputFrame::forward; reply.input.dx=-40; }
            if (count==12) reply.input.buttons|=InputFrame::jump;
            if (count==35) reply.input.buttons=InputFrame::attack;
            if (count==55) reply.input.buttons=InputFrame::reload;
            if (count==ViewMode::checkFrames) close=true;
        }
        if (close || header.state==FrameHeader::finished || now-begun>=mode.playSeconds()*1000u) {
            reply.close=1;
            input.release();
            stopped=true;
        }
        if (!reply.valid(count)) return ERROR_INVALID_DATA;
        return sendToView(events.get(),&reply,sizeof(reply));
    }
public:
    bool stopped=false;
    explicit ViewWindow(ViewMode view):mode(view) {
        HANDLE a=nullptr,b=nullptr;
        if (!CreatePipe(&a,&b,nullptr,1024*1024)) fail("view frame pipe");
        in.reset(a); out.reset(b);
        if (!CreatePipe(&a,&b,nullptr,mode.seat?65536:4096)) fail("view input pipe");
        keys.reset(a); events.reset(b);
        if (!SetHandleInformation(keys.get(),HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT) ||
            !SetHandleInformation(out.get(),HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT))
            fail("view pipe inheritance");
    }
    HANDLE stateWriter() const { return mode.seat?events.get():nullptr; }
    // Two HUD setup snapshots precede the first displayed frame. Do not
    // interleave a later snapshot with a pending frame reply on this pipe.
    bool readyForState(unsigned serial) const { return serial<3 || count>=serial-2; }
    bool endProbe() {
        if (!mode.probe || used) return false;
        events.reset();
        stopped=true;
        return true;
    }
    HANDLE childKeys() const { return keys.get(); }
    HANDLE childFrames() const { return out.get(); }
    void started() { keys.reset(); out.reset(); }
    ~ViewWindow() {
        input.release();
        if (window) DestroyWindow(window);
    }
    DWORD poll(bool &progress) {
        MSG msg{};
        // Bound each batch so a stream of mouse events cannot starve the pipes.
        for (unsigned i=0;i<64 && PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (stopped) return ERROR_SUCCESS;
        for (unsigned n=0;n<8;++n) {
            DWORD available=0, got=0;
            if (!PeekNamedPipe(in.get(),nullptr,0,nullptr,&available,nullptr)) {
                const auto status=GetLastError();
                return status==ERROR_BROKEN_PIPE ? ERROR_SUCCESS : status;
            }
            if (!available) break;
            const auto remaining=static_cast<DWORD>(packet.size())-used;
            if (!ReadFile(in.get(),packet.data()+used,(std::min)(remaining,available),&got,nullptr) || !got)
                return ERROR_READ_FAULT;
            progress=true;
            used+=got;
            if (used==packet.size()) {
                used=0;
                return present();
            }
        }
        return ERROR_SUCCESS;
    }
    void waitIdle(HANDLE child) const {
        // Anonymous pipes are polled. Wake on input or child exit immediately,
        // otherwise retry in 1 ms without changing the system timer resolution.
        LARGE_INTEGER due{};
        due.QuadPart=-10000; // relative time in 100 ns units
        const HANDLE handles[]={child,timer.get()};
        // Older systems can fall back to the message wait's own timeout.
        const DWORD handleCount=timer && SetWaitableTimer(timer.get(),&due,0,nullptr,nullptr,FALSE) ? 2 : 1;
        if (MsgWaitForMultipleObjectsEx(handleCount,handles,1,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_FAILED)
            WaitForSingleObject(child,1);
    }
    bool verified() const {
        return !used && stopped && (count || mode.probe) &&
            (!mode.checked || (mode.seat ? currentRound==mode.checkedRound() && count>=200 : count==ViewMode::checkFrames));
    }
};
}
