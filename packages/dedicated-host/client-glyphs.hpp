#pragma once
#include "client-surface.hpp"
#include <climits>

namespace Client2012 {
// GameUI selects the face, advances and panel-local origin. The original
// VGUI font service supplies ABC widths. GDI is used only for coverage.
struct GlyphPainter {
    std::vector<std::wstring> strings;
    // A first painted pixel per run, in screen coordinates. This lets an
    // input test target an actual row after VGUI layout, without fixed XY.
    std::vector<POINT> origins;
    unsigned runs = 0, glyphs = 0, additive = 0, painted = 0, missing = 0;
    unsigned long long pixels = 0;

    GlyphPainter() = default;
    GlyphPainter(const GlyphPainter &) = delete;
    GlyphPainter &operator=(const GlyphPainter &) = delete;
    ~GlyphPainter() {
        if (current == this) current = nullptr;
        if (dc) DeleteDC(dc);
        if (dib) DeleteObject(dib);
        for (auto &entry : fonts) if (entry.second) DeleteObject(entry.second);
    }
    void install(Surface &s) {
        if (current || target || !s.original) throw "Invalid glyph surface";
        dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = side;
        info.bmiHeader.biHeight = -side;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void *raw = nullptr;
        if (dc) dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
        if (!dc || !dib || !raw || !SelectObject(dc, dib) ||
            SetTextColor(dc, RGB(255,255,255)) == CLR_INVALID ||
            SetBkColor(dc, RGB(0,0,0)) == CLR_INVALID || !SetBkMode(dc, TRANSPARENT))
            throw "Cannot create private text canvas";
        bits = static_cast<BYTE *>(raw);
        target = &s;
        current = this;
        s.bind(44, &print);
        s.bind(45, &character);
        s.bind(46, &addCharacter);
    }
    // Optional between frames. Keep GDI objects and the bounded glyph cache.
    void beginFrame() {
        runs = glyphs = additive = painted = missing = 0;
        pixels = 0;
        strings.clear();
        origins.clear();
        lastPanel = nullptr;
        lastFont = 0;
    }
private:
    static constexpr int side = 512;
    static_assert(sizeof(wchar_t) == 2);
    inline static thread_local GlyphPainter *current = nullptr;
    Surface *target = nullptr;
    HDC dc = nullptr;
    HBITMAP dib = nullptr;
    BYTE *bits = nullptr;
    std::map<unsigned, HFONT> fonts;
    struct Mask {
        int first = 0, width = 0, height = 0, advance = 0;
        std::vector<BYTE> alpha;
    };
    std::map<std::pair<unsigned,wchar_t>, Mask> masks;
    size_t memory = 0;
    int nextX = 0, lastY = 0;
    void *lastPanel = nullptr;
    unsigned lastFont = 0;

    static GlyphPainter &active(Surface *s) {
        if (!current || s != current->target) throw "Missing glyph context";
        return *current;
    }
    static void __fastcall print(Surface *s, void *, const wchar_t *text, int count) {
        if (!text || count <= 0) return;
        if (count > 65536) throw "Unexpected VGUI text length";
        auto &g = active(s);
        ++g.runs;
        for (int i = 0; i < count; ++i) g.write(*s, text[i], false);
    }
    static void __fastcall character(Surface *s, void *, wchar_t ch) {
        active(s).write(*s, ch, false);
    }
    static void __fastcall addCharacter(Surface *s, void *, wchar_t ch) {
        active(s).write(*s, ch, true);
    }

    template<class T> static auto style(const T &f, int) -> decltype(f.flags) { return f.flags; }
    static int style(const Surface::Face &, long) { return 16; }
    template<class T> static auto drawAdd(T &s, int x, int y, Surface::Pixel c, int)
            -> decltype(s.blendAdd(x,y,c), void()) { s.blendAdd(x,y,c); }
    static void drawAdd(Surface &s, int x, int y, Surface::Pixel c, long) { s.blend(x,y,c); }

    HFONT fontFor(unsigned id, const Surface::Face &face) {
        auto it = fonts.find(id);
        if (it != fonts.end()) return it->second;
        if (fonts.size() >= 512 || face.size < -256 || face.size > 256) throw "Unexpected VGUI font";
        const int flags = style(face, 0);
        auto slot = fonts.try_emplace(id, nullptr).first;
        slot->second = CreateFontA(face.size, 0, 0, 0, face.weight, (flags & 1) != 0,
            (flags & 2) != 0, (flags & 4) != 0, (flags & 8) ? SYMBOL_CHARSET : DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            (flags & 16) ? ANTIALIASED_QUALITY : NONANTIALIASED_QUALITY,
            DEFAULT_PITCH, face.family.c_str());
        if (!slot->second) throw "Cannot open selected menu font";
        return slot->second;
    }

    const Mask &mask(Surface &s, const Surface::Face &face, wchar_t ch) {
        auto key = std::make_pair(s.fontId, ch);
        auto cached = masks.find(key);
        if (cached != masks.end()) return cached->second;

        using Height = int (__thiscall *)(void *, unsigned);
        using Widths = void (__thiscall *)(void *, unsigned, int, int *, int *, int *);
        int a = 0, b = 0, c = 0;
        int h = method<Height>(&s, 95)(&s, s.fontId);
        method<Widths>(&s, 96)(&s, s.fontId, static_cast<int>(ch), &a, &b, &c);
        if (a < -side || a > side || b < 0 || b > side || c < -side || c > side ||
            h < 0 || h > side) throw "Out-of-range VGUI metrics";

        Mask out;
        out.advance = a+b+c;
        // TextOutW uses the pen origin, so the A bearing already contributes
        // to emitted coverage. Include negative overhang without counting A twice.
        out.first = (std::min)(0, a);
        out.width = (std::max)(a+b, out.advance) - out.first;
        out.height = h;
        if (out.width > side) throw "Oversize VGUI glyph";
        if (out.width > 0 && h > 0 && ch >= L' ') {
            if (!SelectObject(dc, fontFor(s.fontId, face))) throw "Cannot select VGUI font";
            // Keep VGUI's pen advance. The private DC can substitute a
            // different Latin face, so measure its actual ink bounds too.
            ABC actual{};
            if (GetCharABCWidthsW(dc,ch,ch,&actual) && actual.abcB > 0 && actual.abcB < side &&
                actual.abcA >= -side && actual.abcA <= side) {
                out.first = actual.abcA;
                out.width = static_cast<int>(actual.abcB);
            }
            const RECT clip{0,0,out.width,h};
            if (!ExtTextOutW(dc,-out.first,0,ETO_CLIPPED|ETO_OPAQUE,&clip,&ch,1,nullptr) || !GdiFlush())
                throw "Cannot rasterize VGUI glyph";
            out.alpha.resize(out.width * h);
            for (int y=0; y<h; ++y)
                for (int x=0; x<out.width; ++x)
                    out.alpha[y*out.width+x] = bits[(y*side+x)*4+1];
        } else out.width = 0;

        if (masks.size() >= 8192 || memory+out.alpha.size() > 16u*1024*1024) {
            masks.clear();
            memory = 0;
        }
        memory += out.alpha.size();
        return masks.emplace(key,std::move(out)).first->second;
    }
    void write(Surface &s, wchar_t ch, bool add) {
        ++glyphs;
        if (add) ++additive;
        if (!s.fontId) { ++missing; return; }
        auto face = s.faces.find(s.fontId);
        if (face == s.faces.end()) { ++missing; return; }
        const auto &glyph = mask(s, face->second, ch);
        const int x = s.tx, y = s.ty;
        if (x < INT_MIN+3*side || x > INT_MAX-3*side || y > INT_MAX-side || y < INT_MIN+side)
            throw "Out-of-range text origin";
        s.tx += glyph.advance;
        auto ink = s.text;
        if (ink.a == 0) return;
        const auto before = s.touched;
        POINT first{};
        for (int j=0; j<glyph.height; ++j) {
            for (int i=0; i<glyph.width; ++i) {
                const int a = glyph.alpha[j*glyph.width+i];
                if (!a) continue;
                ink.a = static_cast<BYTE>((a * s.text.a + 127)/255);
                if (s.touched == before) first = {x + glyph.first + i + s.view.x, y + j + s.view.y};
                if (add) drawAdd(s, x + glyph.first + i, y + j, ink, 0);
                else s.blend(x + glyph.first + i, y + j, ink);
            }
        }
        if (s.touched != before) {
            ++painted;
            pixels += s.touched - before;
        }
        const bool same = !strings.empty() && nextX == x && lastY == y &&
                          lastPanel == s.view.panel && lastFont == s.fontId && strings.back().size()<1024;
        // A single-character call is common in labels. Retain contiguous
        // visible runs, including spaces, for in-process assertions only.
        if (s.touched != before || (same && ch == L' ')) {
            if (same) strings.back().push_back(ch);
            else if (strings.size()<4096) {
                strings.emplace_back(1,ch);
                origins.push_back(first);
            }
            nextX = s.tx; lastY = y; lastPanel = s.view.panel; lastFont = s.fontId;
        }
    }
};
} // namespace Client2012
