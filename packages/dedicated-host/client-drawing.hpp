#pragma once
#include "client-surface.hpp"
#include "client-sprites.hpp"
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")

namespace Client2012 {
// Read the installed 2012 scheme's metrics via VGUI and rasterize the text
// requested by HUD_Redraw into a private, top-down DIB. No desktop DC.
inline void renderString(const Surface::Face &face, Sprites &out, const char *text,
                         int x, int y, int w, int h, int r, int g, int b) {
    if (!w || !h) return;
    if (w < 0 || w > 2048 || h < 0 || h > 128) throw "Invalid UI text size";
    wchar_t wide[1024]{};
    int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 1024);
    if (length <= 0) throw "Invalid UI text";
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void *bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    HFONT font = CreateFontA(face.size,0,0,0,face.weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face.family.c_str());
    bool ok = false;
    if (dc && bmp && bits && font) {
        auto old = SelectObject(dc, bmp);
        auto saved = SelectObject(dc, font);
        std::memset(bits, 0, static_cast<size_t>(w*h)*4);
        SetBkColor(dc, RGB(0,0,0));
        SetTextColor(dc, RGB(255,255,255));
        ok = TextOutW(dc,0,0,wide,length-1) && GdiFlush();
        if (ok) for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
            const auto a = static_cast<unsigned char *>(bits)[(j*w+i)*4+1];
            if (a) out.putTextPixel(x+i,y+j,r,g,b,a);
        }
        SelectObject(dc, saved);
        SelectObject(dc, old);
    }
    if (font) DeleteObject(font);
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    if (!ok) throw "HUD text rendering failed";
}

// Only export the native surface after PaintTraverse has restored the stack.
enum class MenuPage { Servers, Channels, Rooms, Members };
inline void captureMenu(const Surface &s, MenuPage page = MenuPage::Servers) {
    static_assert(sizeof(Surface::Pixel) == 4);
    if (s.windowWidth != 1024 || s.windowHeight != 768 ||
        s.buffer.size() != 1024*768 || !s.previous.empty() || s.view.panel ||
        !s.paints || !s.presentations || !s.touched) throw "Incomplete GameUI frame";
    const auto lit = std::count_if(s.buffer.begin(), s.buffer.end(), [](const Surface::Pixel &p) {
        return p.r || p.g || p.b;
    });
    std::printf("GameUI: nonblack pixels=%d\n",static_cast<int>(lit));
    if (lit < 1024*384) throw "Empty GameUI frame";
    for (int y = 0; y < s.windowHeight; ++y) {
        const auto *row = s.buffer.data() + y*s.windowWidth;
        char encoded[5465]{};
        DWORD n = sizeof(encoded);
        if (!CryptBinaryToStringA(reinterpret_cast<const BYTE *>(row), 4096,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded, &n) || std::strlen(encoded) != 5464)
            throw "Cannot encode GameUI frame";
        std::printf("%s row %d %s\n",page == MenuPage::Servers ? "Menu" : page == MenuPage::Channels ? "Channel" :
                    page == MenuPage::Rooms ? "Room" : "Member",y,encoded);
    }
    // The native UI writes teardown diagnostics through a different CRT.
    // Commit the whole image before another callback can use the pipe.
    if (std::fflush(stdout)) throw "Cannot flush GameUI pixels";
}

// A diagnostic copy of the full, unmodified output of one HUD_Redraw.
// Omit only zero-RGB rows. Each remaining row has exactly 1280 BGRA pixels.
inline void captureHud(const Sprites &sprites, const char *label) {
    const auto &data = sprites.pixels();
    if (data.size() != Surface::width * Surface::height) throw "Invalid HUD dimensions";
    for (int y = 0; y < Surface::height; ++y) {
        auto row = data.data() + y * Surface::width;
        if (std::all_of(row,row + Surface::width,[](unsigned p) { return p == 0xff000000; })) continue;
        char encoded[6840]{};
        DWORD n = sizeof(encoded);
        if (!CryptBinaryToStringA(reinterpret_cast<const BYTE *>(row), Surface::width*4,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded, &n)) throw "Cannot encode HUD evidence";
        std::printf("HUD row %s %d %s\n",label,y,encoded);
    }
    if (std::fflush(stdout)) throw "Cannot flush HUD pixels";
}
} // namespace Client2012
