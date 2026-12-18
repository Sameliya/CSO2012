#pragma once
#include "client-surface.hpp"
#include <set>

namespace Client2012 {
// Same-build VGUI_Panel007 wrappers. All VPANEL values are borrowed for one
// synchronous read on the UI thread; never retain a pointer across frames.
class PanelTree {
public:
    struct Geometry {
        int x = 0, y = 0, width = 0, height = 0;
        int screenX = 0, screenY = 0, left = 0, top = 0, right = 0, bottom = 0;
        bool visible = false, popup = false;
    };
    struct Summary {
        size_t nodes = 0, visible = 0, popups = 0, maxDepth = 0;
    };
    PanelTree(void *panelInterface, void *vguiSystem, const Surface &surface)
        : panels(panelInterface), system(vguiSystem), host(surface) {
        if (!panels || !system) throw "Missing VGUI panel services";
    }

    // An allocation notification precedes Init(VPANEL,IClientPanel*). The name
    // accessor forwards to IClientPanel, so skip allocations still in progress.
    void *find(const char *wanted, const char *provider = nullptr) const {
        if (!wanted || !*wanted) throw "Missing VGUI panel name";
        for (const auto &entry : host.panels) {
            auto p = entry.first;
            if (registered(p) && call<void *>(63,p) && name(p) == wanted &&
                (!provider || module(p) == provider)) return p;
        }
        return nullptr;
    }

    void *parent(void *p) const {
        check(p);
        auto result = call<void *>(19,p);
        if (result) check(result);
        return result;
    }
    void *root(void *p) const {
        std::set<void *> path;
        for (;;) {
            if (!path.insert(p).second) throw "Cyclic VGUI parent chain";
            auto next = parent(p);
            if (!next) return p;
            p = next;
        }
    }
    std::string name(void *p) const {
        check(p);
        return label(call<const char *>(41,p));
    }
    std::string module(void *p) const {
        check(p);
        return label(call<const char *>(64,p));
    }
    Geometry geometry(void *p) const {
        check(p);
        Geometry g{};
        call<void>(3,p,&g.x,&g.y);
        call<void>(5,p,&g.width,&g.height);
        call<void>(10,p,&g.screenX,&g.screenY);
        call<void>(11,p,&g.left,&g.top,&g.right,&g.bottom);
        g.visible = call<bool>(15,p);
        g.popup = call<bool>(23,p);
        return g;
    }
    int count(void *p) const {
        check(p);
        const int n = call<int>(17,p);
        if (n < 0 || static_cast<size_t>(n) > host.panels.size()) throw "Invalid VGUI child count";
        return n;
    }
    void *child(void *p, int index) const {
        if (index < 0 || index >= count(p)) throw "VGUI child index out of range";
        auto result = call<void *>(18,p,index);
        if (parent(result) != p) throw "Unexpected VGUI parent";
        return result;
    }
    // Iterate in native panel order and bound log volume without truncating the
    // statistics. An ancestor's hidden bit is included even for a subtree root.
    Summary report(void *start, size_t lines = 32) const {
        struct Visit { void *p; size_t depth; bool ancestors; };
        bool shown = true;
        std::set<void *> seen;
        for (auto *p = parent(start); p; p = parent(p)) {
            if (!seen.insert(p).second) throw "Cyclic VGUI ancestors";
            shown = shown && call<bool>(15,p);
        }
        std::vector<Visit> pending{{start,0,shown}};
        Summary totals;
        while (!pending.empty()) {
            const auto entry = pending.back();
            pending.pop_back();
            if (!seen.insert(entry.p).second) throw "Repeated VGUI panel";
            const bool visible = entry.ancestors && call<bool>(15,entry.p);
            ++totals.nodes;
            totals.visible += visible ? 1u : 0u;
            totals.popups += call<bool>(23,entry.p) ? 1u : 0u;
            totals.maxDepth = (std::max)(totals.maxDepth,entry.depth);
            const int n = count(entry.p);
            if (visible && totals.visible <= lines) {
                const auto g = geometry(entry.p);
                std::printf("UI panel depth=%zu name=%s pos=%d,%d size=%dx%d abs=%d,%d "
                            "clip=%d,%d,%d,%d visible=%d ancestors=%d popup=%d children=%d\n",
                    entry.depth, name(entry.p).c_str(), g.x,g.y,g.width,g.height,g.screenX,g.screenY,
                    g.left,g.top,g.right,g.bottom,g.visible,entry.ancestors,g.popup,n);
            }
            if (pending.size() + seen.size() + static_cast<size_t>(n) > host.panels.size())
                throw "Invalid VGUI subtree size";
            for (int i = n; i > 0; --i)
                pending.push_back({child(entry.p,i-1),entry.depth+1,visible});
        }
        std::printf("UI tree root=%s nodes=%zu visible=%zu popups=%zu maxDepth=%zu\n",
                    name(start).c_str(),totals.nodes,totals.visible,totals.popups,totals.maxDepth);
        return totals;
    }

private:
    void *panels, *system;
    const Surface &host;
    // No title, user text, file path or address is part of the report.
    static std::string label(const char *raw) {
        if (!raw) return {};
        std::string result;
        for (size_t n = 0; n < 128 && raw[n]; ++n) {
            unsigned char c = static_cast<unsigned char>(raw[n]);
            result += c >= 32 && c < 127 ? static_cast<char>(c) : '?';
        }
        return result;
    }
    template<class T, class... A> T call(unsigned index, A... args) const {
        using Fn = T (__thiscall *)(void *, A...);
        return method<Fn>(panels,index)(panels,args...);
    }
    bool registered(void *p) const {
        if (!p || !host.panels.count(p)) return false;
        using Handle = unsigned (__thiscall *)(void *, void *);
        using Resolve = void *(__thiscall *)(void *, unsigned);
        const unsigned token = method<Handle>(system,13)(system,p);
        return token != 0xffffffffu && method<Resolve>(system,14)(system,token) == p;
    }
    void check(void *p) const {
        if (!registered(p) || !call<void *>(63,p)) throw "Unbound or stale VGUI panel";
    }
};
} // namespace Client2012
