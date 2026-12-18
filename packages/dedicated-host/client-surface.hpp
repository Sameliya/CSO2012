#pragma once
#include <windows.h>
#include <array>
#include <algorithm>
#include <vector>
#include <map>
#include <string>
#include <functional>
#include <utility>
#include <cmath>
#include <cstdio>
#include <cstring>
#pragma comment(lib, "gdi32.lib")

namespace Client2012 {
using ReadFileBytes = std::function<std::vector<unsigned char>(const char *)>;
template<class Fn> inline Fn method(void *object, unsigned index) {
    if (!object) throw "Missing UI object";
    auto *table = *reinterpret_cast<void ***>(object);
    if (!table || !table[index]) throw "Missing UI method";
    return reinterpret_cast<Fn>(table[index]);
}

// __fastcall entries consume ECX (this), ignore EDX and use the same stack
// parameters as the x86 __thiscall methods used in the 2012 interfaces.
template<class Owner, size_t Count> struct Interface {
    template<size_t N> [[noreturn]] static void __fastcall unavailable(void *, void *) {
        std::printf("UI: unsupported %s method=%zu\n", Owner::name, N);
        if constexpr (Owner::source != 0) std::printf("UI: engine slot=%d\n",Owner::source);
        std::fflush(stdout);
        ExitProcess(64); // Cannot return through an unverified ABI.
    }
    template<size_t... N> static auto entries(std::index_sequence<N...>) {
        return std::array<void *, Count>{reinterpret_cast<void *>(&unavailable<N>)...};
    }
    static constexpr int source = 0;
    void **table;
    std::array<void *, Count> methods = entries(std::make_index_sequence<Count>{});
    Interface() : table(nullptr) { table = methods.data(); }
    Interface(const Interface &) = delete;
    Interface &operator=(const Interface &) = delete;
    template<class T> void bind(size_t slot, T entry) {
        methods.at(slot) = reinterpret_cast<void *>(entry);
    }
};

struct Surface : Interface<Surface,128> {
    static constexpr const char *name = "VGUI_Surface026";
    static constexpr int width = 1280, height = 720;
    int windowWidth = width, windowHeight = height;
    void *original = nullptr;
    ReadFileBytes readFile;
    std::map<std::string,HANDLE> fonts;
    struct Face { std::string family; int size, weight; };
    std::map<unsigned, Face> faces;
    unsigned created = 0, loaded = 0, failed = 0;
    explicit Surface(ReadFileBytes read) : readFile(std::move(read)) {
        bind(1, &forward<1,void,void *,int>);
        bind(2, &forward<2,void,void *,int>);
        bind(3, &forward<3,void,int>);
        bind(4, &forward<4,bool,int>);
        bind(5, &forward<5,void,void *>);
        bind(6, &forward<6,void,void *>);
        bind(7, &forward<7,void>);
        bind(8, &forward<8,bool>);
        bind(9, &forward<9,void,void *>);
        bind(10, &forward<10,void,void *>);
        bind(11, &forward<11,void>);
        bind(12, &forward<12,bool>);
        bind(14, &forward<14,void,void *>);
        bind(15, &forward<15,void,void *>);
        bind(16, &forward<16,void>);
        bind(17, &forward<17,bool>);
        bind(18, &forward<18,void,void *>);
        bind(19, &forward<19,void,void *>);
        bind(20, &forward<20,void>);
        bind(21, &forward<21,bool>);
        bind(28, &poll);
        bind(29, &root);
        bind(31, &push); bind(32, &pop);
        bind(35, &fill); bind(36, &outline);
        bind(37, &line); bind(38, &polyline);
        bind(58, &subImage);
        bind(76, &present);
        bind(33, &packedColor);
        bind(34, &color);
        bind(39, &selectFont);
        bind(40, &packedTextColor);
        bind(41, &textColor);
        bind(42, &position);
        bind(43, &getPosition);
        bind(47, &forward<47,void>);
        bind(51, &setFile);
        bind(52, &setSized);
        // Native Win32Surface's optional extended texture method takes 19 x86 words.
        bind(53, &forward<53,bool,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned>);
        bind(54, &upload);
        bind(55, &use);
        bind(56, &size);
        bind(57, &paint);
        bind(62, &valid);
        bind(63, &allocate);
        bind(64, &dispose);
        bind(65, &screen);
        // Activate within our off-screen popup stack only.
        bind(67, &raise); bind(68, &raise);
        bind(69, &visible);
        bind(70, &minimize);
        bind(71, &isMinimized);
        bind(72, &enable);
        bind(73, &title);
        bind(74, &topmost);
        bind(75, &popup);
        bind(77, &invalidate);
        bind(78, &setCursor);
        bind(79, &forward<79,bool>);
        bind(80, &applyPopups);
        bind(81, &contains);
        bind(82, &focus);
        bind(83, &forward<83,bool,int>);
        bind(86, &forward<86,void *>);
        bind(91, &forward<91,void,void *>);
        bind(92, &newFont);
        bind(93, &addFace);
        bind(94, &loadFont);
        bind(95, &forward<95,int,unsigned>);
        bind(96, &forward<96,void,unsigned,int,int *,int *,int *>);
        bind(97, &forward<97,int,unsigned,int>);
        bind(98, &forward<98,void,unsigned,const wchar_t *,int *,int *>);
        bind(99, &forward<99,int>);
        bind(101, &sound);
        bind(102, &popupCount);
        bind(103, &getPopup);
        bind(104, &forward<104,bool,void *>);
        bind(105, &invalidate);
        bind(107, &removed);
        bind(106, &added);
        bind(108, &raise);
        bind(109, &forward<109,void,void *>);
        bind(110, &forward<110,void,void *,bool>);
        bind(111, &traverse);
        bind(112, &forward<112,void,void *>);
        bind(113, &capturePointer);
        bind(114, &workspace);
        bind(115, &workspace);
        bind(116, &forward<116,void,int *,int *>);
        bind(117, &evaluateInput);
        bind(118, &wantsKeyboard);
        bind(119, &wantsOtherInput);
        bind(120, &forward<120,bool>);
        bind(124, &forward<124,int,unsigned,int>);
    }
    ~Surface() {
        for (auto &f : fonts) if (f.second) RemoveFontMemResourceEx(f.second);
    }
    void *captured = nullptr;
    static void __fastcall capturePointer(Surface *s,void *,void *p,bool enabled) {
        if (enabled && !s->panels.count(p)) throw "Invalid VGUI mouse capture panel";
        s->captured = enabled ? p : nullptr;
    }
    int mouseX = -1, mouseY = -1, cursor = 0;
    unsigned polls = 0, layoutUpdates = 0, sounds = 0;
    // A private, windowless input surface. Only VGUI events supplied by the
    // host can move this cursor. Never read or reposition the desktop cursor.
    void useLocalPointer() {
        bind(120, &hasPointer);
        bind(121, &getPointer);
        bind(122, &setPointer);
    }
    static bool __fastcall focus(Surface *s,void *) { return s->desktop && contains(s,nullptr,s->mouseX,s->mouseY); }
    static bool __fastcall hasPointer(Surface *, void *) { return true; }
    static void __fastcall getPointer(Surface *s,void *,int *x,int *y) { *x = s->mouseX; *y = s->mouseY; }
    static void __fastcall setPointer(Surface *s,void *,int x,int y) { s->mouseX = x; s->mouseY = y; }
    static void __fastcall setCursor(Surface *s,void *,int id) { s->cursor = id; }
    static void __fastcall sound(Surface *s, void *, const char *) { ++s->sounds; }
    static void __fastcall poll(Surface *s,void *) { ++s->polls; }
    static void __fastcall applyPopups(Surface *s,void *) {
        // Popups share one target. The layout is applied at PaintTraverse.
        ++s->layoutUpdates;
        evaluateInput(s,nullptr);
    }
    static bool __fastcall isMinimized(Surface *s,void *,void *p) {
        auto it = s->panels.find(p);
        return it != s->panels.end() && it->second.minimized;
    }
    static bool __fastcall contains(Surface *s,void *,int x,int y) {
        return x >= 0 && y >= 0 && x < s->windowWidth && y < s->windowHeight;
    }
    template<unsigned N, class T, class... A>
    static T __fastcall forward(Surface *self, void *, A... args) {
        using Fn = T (__thiscall *)(void *, A...);
        return method<Fn>(self->original, N)(self->original, args...);
    }
    static void __fastcall workspace(Surface *s, void *, int *x, int *y, int *w, int *h) {
        *x = *y = 0; *w = s->windowWidth; *h = s->windowHeight;
    }
    static void __fastcall screen(Surface *s, void *, int *w, int *h) {
        *w = s->windowWidth; *h = s->windowHeight;
    }
    struct Pixel { unsigned char b, g, r, a; };
    struct PanelState { bool visible = false, minimized = false, enabled = true, top = false; std::wstring title; };
    std::map<void *, PanelState> panels;
    bool keyboardWanted = false, extraInput = false, mouseWanted = false;
    // Mirror VGUI's visibility walk, without ever acquiring a physical input device.
    static void __fastcall evaluateInput(Surface *s, void *) {
        s->keyboardWanted = s->mouseWanted = s->extraInput = false;
        using Flag = bool (__thiscall *)(void *);
        using Parent = void *(__thiscall *)(void *);
        for (auto *p : s->popups) {
            auto *root = p;
            int depth = 0;
            while (root && method<Flag>(root, 25)(root)) {
                if (++depth > 128) throw "Invalid VGUI parent chain";
                root = method<Parent>(root, 30)(root);
            }
            if (root) continue;
            s->mouseWanted |= method<Flag>(p, 42)(p);
            s->keyboardWanted |= method<Flag>(p, 41)(p);
            s->extraInput |= method<Flag>(p, 43)(p);
        }
    }
    static bool __fastcall wantsKeyboard(Surface *s, void *) { return s->keyboardWanted; }
    static bool __fastcall wantsOtherInput(Surface *s, void *) { return s->extraInput; }
    std::vector<void *> popups;
    bool attachDialogs=false;
    static void __fastcall popup(Surface *s, void *, void *panel, bool minimized, bool, bool, bool mouse, bool keyboard) {
        auto &p = s->panels[panel];
        p.minimized = minimized;
        // Win32Surface attaches a parentless popup to its current desktop.
        // Keep dialog layout and input on the off-screen VGUI desktop.
        if (s->attachDialogs && s->desktop && panel!=s->desktop &&
            !method<void *(__thiscall *)(void *)>(panel,30)(panel))
            method<void (__thiscall *)(void *,void *)>(panel,27)(panel,s->desktop);
        using State = void (__thiscall *)(void *, bool);
        method<State>(panel, 7)(panel, true);
        method<State>(panel, 39)(panel, keyboard);
        method<State>(panel, 40)(panel, mouse);
        if (std::find(s->popups.begin(), s->popups.end(),panel) == s->popups.end()) s->popups.push_back(panel);
    }
    static void __fastcall raise(Surface *s, void *, void *panel) {
        auto it = std::find(s->popups.begin(), s->popups.end(), panel);
        if (it != s->popups.end()) std::rotate(it, it + 1, s->popups.end());
    }
    static int __fastcall popupCount(Surface *s, void *) { return static_cast<int>(s->popups.size()); }
    static void *__fastcall getPopup(Surface *s, void *, int i) {
        return i >= 0 && i < static_cast<int>(s->popups.size()) ? s->popups[i] : nullptr;
    }
    static void __fastcall added(Surface *s, void *, void *panel) { s->panels.try_emplace(panel); }
    static void __fastcall removed(Surface *s, void *, void *panel) {
        s->panels.erase(panel);
        s->popups.erase(std::remove(s->popups.begin(), s->popups.end(), panel), s->popups.end());
        if (s->captured == panel) s->captured = nullptr;
        if (s->dirty == panel) s->dirty = nullptr;
    }
    static void __fastcall enable(Surface *s, void *, void *panel, bool on) { s->panels[panel].enabled = on; }
    static void __fastcall title(Surface *s, void *, void *panel, const wchar_t *caption) {
        s->panels[panel].title = caption ? caption : L"";
    }
    static void __fastcall topmost(Surface *s, void *, void *panel, bool flag) { s->panels[panel].top = flag; }
    static void __fastcall visible(Surface *s, void *, void *panel, bool show) { s->panels[panel].visible = show; }
    static void __fastcall minimize(Surface *s, void *, void *panel, bool flag) { s->panels[panel].minimized = flag; }
    void *dirty = nullptr;
    static void __fastcall invalidate(Surface *s, void *, void *panel) { s->dirty = panel; }
    Pixel text{};
    int tx = 0, ty = 0;
    unsigned fontId = 0;
    static void __fastcall position(Surface *s, void *, int x, int y) { s->tx = x; s->ty = y; }
    static void __fastcall getPosition(Surface *s, void *, int *x, int *y) { *x = s->tx; *y = s->ty; }
    static void __fastcall selectFont(Surface *s, void *, unsigned id) { s->fontId = id; }
    static void __fastcall textColor(Surface *s, void *, int r, int g, int b, int a) {
        s->text = {static_cast<BYTE>(b),static_cast<BYTE>(g),static_cast<BYTE>(r),static_cast<BYTE>(a)};
    }
    static void __fastcall packedTextColor(Surface *s, void *, unsigned c) {
        textColor(s, nullptr, c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24);
    }
    static void __fastcall packedColor(Surface *s, void *, unsigned c) {
        color(s, nullptr, c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24);
    }
    struct Texture {
        std::string path;
        int w = 0, h = 0;
        std::vector<Pixel> pixels;
        bool decode(const std::vector<unsigned char> &data) {
            if (data.size() < 18 || data[1] || (data[2] != 2 && data[2] != 10) ||
                (data[16] != 24 && data[16] != 32) || (data[17] & 0xc0)) return false;
            const int xSize = data[12] + (data[13] << 8), ySize = data[14] + (data[15] << 8);
            if (!xSize || !ySize || xSize > 4096 || ySize > 4096) return false;
            const int bytes = data[16] / 8;
            size_t pos = 18 + data[0], index = 0;
            std::vector<Pixel> out(xSize * ySize);
            while (index < out.size()) {
                if (pos >= data.size()) return false;
                int run = data[2] == 10 ? data[pos++] : 0;
                const size_t n = (run & 127) + 1;
                if (n > out.size() - index) return false;
                Pixel sample{};
                for (size_t i = 0; i < n; ++i, ++index) {
                    if (!i || !(run & 128)) {
                        if (bytes > static_cast<int>(data.size() - pos)) return false;
                        sample = {0,0,0,255};
                        std::memcpy(&sample, data.data() + pos, bytes);
                        pos += bytes;
                    }
                    const int x = static_cast<int>(index) % xSize, y = static_cast<int>(index) / xSize;
                    out[(data[17] & 32 ? y : ySize - 1 - y) * xSize + (data[17] & 16 ? xSize - 1 - x : x)] = sample;
                }
            }
            pixels = std::move(out); w = xSize; h = ySize;
            return true;
        }
    };
    std::map<int,Texture> textures;
    int last = 0, bound = 0;
    unsigned paints = 0, touched = 0;
    int red = 255, green = 255, blue = 255, alpha = 255;
    std::vector<Pixel> buffer = std::vector<Pixel>(width * height);
    static int __fastcall allocate(Surface *self, void *, int) {
        if (self->last >= 8192) throw "Too many textures";
        self->textures.try_emplace(++self->last);
        return self->last;
    }
    static void __fastcall dispose(Surface *self, void *, int id) { self->textures.erase(id); }
    static bool __fastcall valid(Surface *self, void *, int id) {
        auto it = self->textures.find(id);
        return it != self->textures.end() && !it->second.pixels.empty();
    }
    static void __fastcall use(Surface *self, void *, int id) { self->bound = id; }
    static void __fastcall upload(Surface *s, void *, int id, const BYTE *rgba, int w, int h, int, int) {
        auto it = s->textures.find(id);
        if (it == s->textures.end() || !rgba || w <= 0 || h <= 0 || w > 4096 || h > 4096)
            throw "Invalid VGUI texture upload";
        auto &tex = it->second;
        tex.path.clear();
        tex.w = w; tex.h = h;
        tex.pixels.resize(w*h);
        for (auto &p : tex.pixels) {
            p = {rgba[2],rgba[1],rgba[0],rgba[3]};
            rgba += 4;
        }
        use(s,nullptr,id);
        std::printf("UI: uploaded texture %d %dx%d\n",id,w,h);
    }
    static void __fastcall setFile(Surface *self, void *, int id, const char *nameIn, int, int reload, int) {
        use(self, nullptr, id);
        auto it = self->textures.find(id);
        if (!nameIn || it == self->textures.end()) return;
        auto &tex = it->second;
        if (tex.path == nameIn && !reload) return;
        tex = Texture{};
        tex.path = nameIn;
        std::string file = tex.path + ".tga";
        auto bytes = self->readFile(file.c_str());
        if (!tex.decode(bytes)) std::printf("UI: image unavailable %.128s bytes=%zu\n", file.c_str(), bytes.size());
    }
    static void __fastcall setSized(Surface *self, void *, int id, const char *file, int, int filter, int reload) {
        setFile(self, nullptr, id, file, filter, reload, 0);
    }
    static void __fastcall size(Surface *self, void *, int id, int *w, int *h) {
        const auto it = self->textures.find(id);
        *w = it == self->textures.end() ? 0 : it->second.w;
        *h = it == self->textures.end() ? 0 : it->second.h;
    }
    static void __fastcall color(Surface *s, void *, int r, int g, int b, int a) {
        s->red = r & 255; s->green = g & 255; s->blue = b & 255; s->alpha = a & 255;
    }
    // VGUI threads the origin and clip rectangle through nested panel
    // traversal. Geometry is always taken from the native VPanel.
    struct Drawing {
        void *panel = nullptr;
        int x=0,y=0,x0=0,y0=0,x1=width,y1=height;
    } view;
    void *panelApi = nullptr, *desktop = nullptr;
    std::vector<Drawing> previous;
    unsigned fills = 0, activePanels = 0, presentations = 0;
    static void *__fastcall root(Surface *s, void *) { return s->desktop; }
    // ListPanel lays out one shared row label per cell. Keep the existing
    // software target and let the original IClientPanel paint each label.
    static void __fastcall traverse(Surface *s, void *, void *p) {
        if (!s->panels.count(p)) throw "Invalid VGUI traversal root";
        using Paint = void (__thiscall *)(void *,void *,bool,bool);
        method<Paint>(s->panelApi,46)(s->panelApi,p,false,true);
    }
    static void __fastcall push(Surface *s, void *, void *p, bool insets) {
        if (!s->panels.count(p) || s->previous.size() >= 192) throw "VGUI drawing scope invalid";
        using Origin = void (__thiscall *)(void *,void *,int *,int *);
        using Edges = void (__thiscall *)(void *,void *,int *,int *,int *,int *);
        auto &v = s->view;
        s->previous.push_back(v);
        v.panel = p;
        method<Origin>(s->panelApi,10)(s->panelApi,p,&v.x,&v.y);
        method<Edges>(s->panelApi,11)(s->panelApi,p,&v.x0,&v.y0,&v.x1,&v.y1);
        v.x0 = (std::max)(v.x0,0); v.x1 = (std::min)(v.x1,s->windowWidth);
        v.y0 = (std::max)(v.y0,0); v.y1 = (std::min)(v.y1,s->windowHeight);
        if (insets) {
            int l=0,t=0,r=0,b=0;
            method<Edges>(s->panelApi,13)(s->panelApi,p,&l,&t,&r,&b);
            v.x += l; v.y += t;
        }
        ++s->activePanels;
    }
    static void __fastcall pop(Surface *s, void *, void *p) {
        if (s->previous.empty() || s->view.panel != p) throw "Mismatched VGUI drawing scope";
        s->view = s->previous.back();
        s->previous.pop_back();
    }
    static void __fastcall present(Surface *s, void *, void *p) {
        if (!s->panels.count(p)) throw "Unknown VGUI presentation target";
        ++s->presentations;
    }
    static BYTE mix(int value, int alphaIn, int dest) {
        return static_cast<BYTE>((value*alphaIn + dest*(255-alphaIn))/255);
    }
    void blend(int x,int y,Pixel src) {
        if (!src.a || x < view.x0-view.x || x >= view.x1-view.x ||
            y < view.y0-view.y || y >= view.y1-view.y) return;
        auto &dst = buffer[(y+view.y)*windowWidth+x+view.x];
        if (src.a==255) dst=src;
        else dst = {mix(src.b,src.a,dst.b),mix(src.g,src.a,dst.g),
                    mix(src.r,src.a,dst.r),mix(255,src.a,dst.a)};
        ++touched;
    }
    Pixel ink() const {
        return {static_cast<BYTE>(blue),static_cast<BYTE>(green),static_cast<BYTE>(red),static_cast<BYTE>(alpha)};
    }
    static void __fastcall fill(Surface *s, void *, int x, int y,int x1,int y1) {
        auto &v=s->view;
        x=(std::max)(x,v.x0-v.x); x1=(std::min)(x1,v.x1-v.x);
        y=(std::max)(y,v.y0-v.y); y1=(std::min)(y1,v.y1-v.y);
        auto ink=s->ink();
        ++s->fills;
        for (int j=y;j<y1;++j) for (int i=x;i<x1;++i) s->blend(i,j,ink);
    }
    static void __fastcall outline(Surface *s, void *, int x,int y,int x1,int y1) {
        if (x>=x1 || y>=y1) return;
        fill(s,nullptr,x,y,x1,y+1);
        if (y1-y > 1) fill(s,nullptr,x,y1-1,x1,y1);
        fill(s,nullptr,x,y+1,x+1,y1-1);
        if (x1-x > 1) fill(s,nullptr,x1-1,y+1,x1,y1-1);
    }
    static void __fastcall line(Surface *s, void *, int x,int y,int x1,int y1) {
        if (std::abs(static_cast<long long>(x1)-x)>16384 || std::abs(static_cast<long long>(y1)-y)>16384) return;
        const int dx=std::abs(x1-x), dy=-std::abs(y1-y), sx=x<x1?1:-1, sy=y<y1?1:-1;
        int d = dx+dy;
        while (x!=x1 || y!=y1) {
            s->blend(x,y,s->ink());
            const int d2=2*d;
            if (d2>=dy) { d+=dy; x+=sx; }
            if (d2<=dx) { d+=dx; y+=sy; }
        }
    }
    static void __fastcall polyline(Surface *s, void *, int *xs,int *ys,int n) {
        if (!xs || !ys || n<2 || n>4096) return;
        for(int i=1;i<n;++i) line(s,nullptr,xs[i-1],ys[i-1],xs[i],ys[i]);
    }
    static void __fastcall paint(Surface *s, void *, int left, int top, int right, int bottom) {
        subImage(s,nullptr,left,top,right,bottom,0,0,1,1);
    }
    static void __fastcall subImage(Surface *s, void *, int left, int top, int right, int bottom,
                                    float u0,float v0,float u1,float v1) {
        if (!valid(s, nullptr, s->bound) || left>=right || top>=bottom ||
            left < -16384 || right > 16384 || top < -16384 || bottom > 16384) return;
        const auto &tex = s->textures.at(s->bound);
        auto &v=s->view;
        const auto x0=(std::max)(left,v.x0-v.x), y0=(std::max)(top,v.y0-v.y);
        const auto x1=(std::min)(right,v.x1-v.x), y1=(std::min)(bottom,v.y1-v.y);
        if (!(std::abs(u0)<=16 && std::abs(u1)<=16 && std::abs(v0)<=16 && std::abs(v1)<=16)) return;
        auto index = [](float u,float uEnd,int offset,int span,int size) {
            return std::clamp(static_cast<int>((u+(uEnd-u)*static_cast<float>(offset)/
                static_cast<float>(span))*static_cast<float>(size)),0,size-1);
        };
        ++s->paints;
        for (int y=y0;y<y1;++y) {
            const int row = index(v0,v1,y-top,bottom-top,tex.h)*tex.w;
            for (int x=x0;x<x1;++x) {
                const auto &pixel = tex.pixels[row+index(u0,u1,x-left,right-left,tex.w)];
                s->blend(x,y,{static_cast<BYTE>(pixel.b*s->blue/255),static_cast<BYTE>(pixel.g*s->green/255),
                              static_cast<BYTE>(pixel.r*s->red/255),static_cast<BYTE>(pixel.a*s->alpha/255)});
            }
        }
    }
    static unsigned __fastcall newFont(Surface *self, void *) {
        const auto font = forward<92, unsigned>(self, nullptr);
        if (font) ++self->created;
        return font;
    }
    static bool __fastcall addFace(Surface *self, void *, unsigned font, const char *face,
            int tall, int weight, int blur, int scanlines, int flags, int low, int high) {
        const auto ok = forward<93,bool>(self, nullptr, font, face, tall, weight, blur, scanlines, flags, low, high);
        if (ok) {
            ++self->loaded;
            if (face && *face) self->faces.try_emplace(font, Face{face,tall,weight});
        }
        else ++self->failed;
        return ok;
    }
    static bool __fastcall loadFont(Surface *self, void *, const char *file) {
        if (!file || !*file) return false;
        auto [it, fresh] = self->fonts.try_emplace(file, nullptr);
        if (fresh) {
            auto bytes = self->readFile(file);
            DWORD count = 0;
            if (!bytes.empty()) it->second = AddFontMemResourceEx(bytes.data(),
                static_cast<DWORD>(bytes.size()), nullptr, &count);
            std::printf("UI: private font %.128s bytes=%zu faces=%lu\n", file, bytes.size(), count);
        }
        return it->second != nullptr;
    }
};
} // namespace Client2012
