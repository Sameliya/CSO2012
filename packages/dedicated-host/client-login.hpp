#pragma once
#include "client-panel.hpp"
#include "client-glyphs.hpp"

namespace Client2012 {
// The 2012 menu opens LoginPopup on its third frame. Do not supply a
// directory or cached user while exercising its unauthenticated state.
inline void startLogin(void *menu, void *system, const PanelTree &tree) {
    using Action = void (__thiscall *)(void *);
    for (int frame = 0; frame <= 3; ++frame) {
        if (frame) {
            method<Action>(menu,7)(menu);
            method<Action>(system,6)(system);
        }
        auto *popup = tree.find("LoginPopup","GameUI");
        if (!popup || tree.geometry(popup).visible != (frame == 3))
            throw "Unexpected original login popup lifecycle";
        std::printf("GameUI: login frame=%d visible=%d\n",frame,frame == 3);
    }
}

inline void checkLogin(const PanelTree &tree, const Surface &surface, const GlyphPainter &glyphs) {
    auto *popup = tree.find("LoginPopup","GameUI");
    if (!popup || tree.root(popup) != surface.desktop || !tree.report(popup).visible)
        throw "Missing original login panel";
    const auto box = tree.geometry(popup);
    if (!box.visible || !box.popup || box.width != 379 || box.height != 203 ||
        box.screenX != (surface.windowWidth-box.width)/2 || box.screenY != (surface.windowHeight-box.height)/2)
        throw "Invalid login popup layout";
    auto control = [&](const char *name, const wchar_t *label) {
        void *found = nullptr;
        for (int i = 0, n = tree.count(popup); i < n; ++i) {
            auto *p = tree.child(popup,i);
            if (tree.name(p) != name) continue;
            if (found) throw "Duplicate login control";
            found = p;
        }
        if (!found) throw "Missing login control";
        const auto g = tree.geometry(found);
        if (!g.visible || g.left < box.left || g.right > box.right || g.top < box.top ||
            g.bottom > box.bottom || g.left >= g.right || g.top >= g.bottom)
            throw "Invalid login control bounds";
        bool matched = false;
        for (size_t i = 0; i < glyphs.strings.size(); ++i) {
            const auto &p = glyphs.origins.at(i);
            if (p.x < g.left || p.x >= g.right || p.y < g.top || p.y >= g.bottom) continue;
            if (!label) throw "Login input is not empty";
            if (glyphs.strings[i] == label) matched = true;
        }
        if (label && !matched) throw "Unexpected login label";
    };
    control("ID",nullptr);
    control("Password",nullptr);
    control("IDLabel",L"账号");
    control("PasswordLabel",L"密码");
    control("LoginBtn",L"登录");
    control("CloseBtn",L"结束");
    std::puts("GameUI: original LoginPopup centered, both fields empty, labels verified");
}
} // namespace Client2012
