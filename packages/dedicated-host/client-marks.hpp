#pragma once
#include "client-surface.hpp"

namespace Client2012 {
// Clan[4] returns a borrowed vgui2::ImageSet. Its two scheme-owned images
// may be shared by many marks, so apply the tile coordinates at paint time.
class MenuMarks {
    struct Layer {
        void *image = nullptr;
        unsigned color = 0xffffffffu;
        float u = 0, v = 0, endU = 0, endV = 0;
    };
    struct Mark {
        void **table = nullptr;
        Layer layers[2];
        int count = 2;
        int x = 0, y = 0, w = 32, h = 32;
    };
    static_assert(sizeof(Layer) == 24 && sizeof(Mark) == 72 && offsetof(Mark,x) == 0x38);
    using Pair = void (__thiscall *)(void *,int,int);
    using Query = void (__thiscall *)(void *,int *,int *);
    using Loaded = bool (__thiscall *)(void *);
    static void __fastcall paint(Mark *m,void *) {
        using Color = void (__thiscall *)(void *,unsigned);
        using UV = void (__thiscall *)(void *,float,float,float,float);
        using Paint = void (__thiscall *)(void *);
        for (const auto &layer : m->layers) {
            auto *p = layer.image;
            method<Pair>(p,1)(p,m->x,m->y);
            method<Pair>(p,6)(p,m->w,m->h);
            method<Color>(p,7)(p,layer.color);
            method<UV>(p,10)(p,layer.u,layer.v,layer.endU,layer.endV);
            method<Paint>(p,0)(p);
        }
    }
    static void __fastcall position(Mark *m,void *,int x,int y) { m->x = x; m->y = y; }
    static void __fastcall getPosition(Mark *m,void *,int *x,int *y) { *x = m->x; *y = m->y; }
    static void __fastcall contentSize(Mark *m,void *,int *w,int *h) {
        void *p = m->layers[0].image;
        method<Query>(p,4)(p,w,h);
    }
    static void __fastcall getSize(Mark *m,void *,int *w,int *h) { *w = m->w; *h = m->h; }
    static void __fastcall resize(Mark *m,void *,int w,int h) { m->w = w; m->h = h; }
    static bool __fastcall loaded(Mark *m,void *) {
        for (auto &layer : m->layers)
            if (!layer.image || !method<Loaded>(layer.image,12)(layer.image)) return false;
        return true;
    }
    // ImageSet has no single color or texture id. In this build its global
    // tint and UV mutators do nothing. Clan[5] sets the two tints separately.
    static unsigned *__fastcall color(Mark *,void *,unsigned *out) { *out = 0; return out; }
    static void __fastcall globalColor(Mark *,void *,unsigned) {}
    static int __fastcall texture(Mark *,void *) { return 0; }
    static void __fastcall globalUV(Mark *,void *,float,float,float,float) {}
    static void __fastcall resetUV(Mark *,void *) {}
    struct Dispatch : Interface<Dispatch,14> {
        static constexpr const char *name = "Clan ImageSet";
        Dispatch() {
            bind(0,&paint); bind(1,&position); bind(2,&getPosition); bind(3,&color);
            bind(4,&contentSize); bind(5,&getSize); bind(6,&resize); bind(7,&globalColor);
            // Slot 8 belongs to the owner. The host releases its own cache.
            bind(9,&texture); bind(10,&globalUV); bind(11,&globalUV);
            bind(12,&loaded); bind(13,&resetUV);
        }
    } dispatch;
    std::map<int,Mark> cache;
    static unsigned rgba(const std::array<int,3> &rgb) {
        return 0xff000000u | static_cast<BYTE>(rgb[0]) |
            (static_cast<unsigned>(static_cast<BYTE>(rgb[1])) << 8) |
            (static_cast<unsigned>(static_cast<BYTE>(rgb[2])) << 16);
    }
public:
    static constexpr int count = 900;
    void *get(void *scheme,int index,int variant) {
        if (index < 0 || index >= count) return nullptr;
        if (variant < 0 || variant > 1) throw "Invalid clan mark variant";
        const int key = index + count*variant;
        auto found = cache.find(key);
        if (found != cache.end()) return &found->second;
        using Image = void *(__thiscall *)(void *,const char *,bool,bool);
        const auto image = method<Image>(scheme,5);
        char path[64]{};
        if (sprintf_s(path,"resource/clan/mark/fg_%s_%03d",variant ? "bevel" : "plain",index/64+1) < 0)
            throw "Invalid clan mark path";
        Mark mark;
        mark.table = dispatch.table;
        mark.layers[0].image = image(scheme,"resource/clan/mark/w",true,false);
        mark.layers[1].image = image(scheme,path,true,false);
        if (!loaded(&mark,nullptr)) throw "Missing original clan mark layers";
        for (auto &layer : mark.layers) {
            layer.u = static_cast<float>(index%8)/8;
            layer.v = static_cast<float>((index/8)%8)/8;
            layer.endU = layer.u + 0.125f;
            layer.endV = layer.v + 0.125f;
        }
        return &cache.emplace(key,mark).first->second;
    }
    void tint(void *image,int bg,int fg,const std::vector<std::array<int,3>> &colors) {
        if (bg < -1 || bg >= 72 || fg < -1 || fg >= 250) throw "Invalid clan mark palette index";
        auto it = std::find_if(cache.begin(),cache.end(),[image](const auto &p){ return &p.second == image; });
        if (it == cache.end()) throw "Unknown clan mark";
        auto &layers = it->second.layers;
        layers[0].color = bg < 0 ? 0xff000000u : rgba(colors.at(bg+1));
        layers[1].color = fg < 0 ? 0xffffffffu : rgba(colors.at(fg+72));
    }
    void clear() { cache.clear(); }
};
} // namespace Client2012
