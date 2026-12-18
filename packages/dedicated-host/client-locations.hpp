#pragma once
#include "client-surface.hpp"
#include <memory>
#include <string_view>

// Original GameUI reads this hierarchy through engine getter 155. Nodes remain
// stable across repeated calls to the initialization method and panel refresh.
namespace Client2012 {
struct Locations : Interface<Locations,9> {
    static constexpr const char *name = "LocationTable";
    static constexpr int source = 155;
    ReadFileBytes reader;
    void *local = nullptr;

    struct Node : Interface<Node,6> {
        static constexpr const char *name = "Location";
        int level = 0, id = 0;
        Node *parent = nullptr;
        std::wstring label;
        std::vector<Node *> children;

        Node() {
            bind(0, &depth); bind(1, &number); bind(2, &text);
            bind(3, &count); bind(4, &child); bind(5, &up);
        }
        static int __fastcall depth(Node *s, void *) { return s->level; }
        static int __fastcall number(Node *s, void *) { return s->id; }
        static const wchar_t *__fastcall text(Node *s, void *) { return s->label.c_str(); }
        static int __fastcall count(Node *s, void *) { return static_cast<int>(s->children.size()); }
        static Node *__fastcall child(Node *s, void *, unsigned i) {
            return i < s->children.size() ? s->children[i] : nullptr;
        }
        static Node *__fastcall up(Node *s, void *) { return s->parent; }
    };

    Locations() {
        bind(0, &initialize); bind(1, &finish);
        bind(3, &label); bind(4, &fullName); bind(5, &pathName);
        bind(6, &ancestors); bind(7, &root); bind(8, &lookup);
    }

    void load() {
        if (tree) return;
        if (!reader) throw "LocationTable has no NAR reader";
        auto bytes = reader("Resource/location.csv");
        if (bytes.size() != 128184 || std::memcmp(bytes.data(), "\xef\xbb\xbfNum,",7))
            throw "Missing or unexpected 2012 location.csv";
        auto data = std::make_unique<Tree>();
        data->root.label = L"Root Location";
        std::string_view input(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        unsigned lines = 0;
        while (!input.empty()) {
            auto end = input.find('\n');
            auto row = input.substr(0,end);
            input.remove_prefix(end == input.npos ? input.size() : end + 1);
            if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
            if (row.empty() || !lines++) continue;
            // The verified file has six nonempty, unquoted fields. Preserve
            // spaces in names, including the final thirteen padded district rows.
            Node *parent = &data->root;
            for (int depth = 1; depth <= 3; ++depth) {
                auto number = field(row, false);
                auto text = field(row, depth == 3);
                if (number.size() > 4 || text.size() > 128) throw "Invalid location width";
                int id = 0;
                for (char c : number) {
                    if (c < '0' || c > '9') throw "Invalid location ID";
                    id = id*10 + (c-'0');
                }
                if (!id || id > limits[depth-1]) throw "Location ID out of range";
                wchar_t converted[128]{};
                int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                                  static_cast<int>(text.size()), converted, 128);
                if (!length) throw "Invalid location UTF-8";
                auto [pos,fresh] = data->byLevel[depth-1].try_emplace(id);
                auto &node = pos->second;
                Node *ancestor = depth == 1 ? nullptr : parent;
                if (fresh) {
                    node.level = depth; node.id = id; node.parent = ancestor;
                    node.label.assign(converted, length);
                    parent->children.push_back(&node);
                } else if (node.parent != ancestor || node.label.compare(0, node.label.size(), converted, length)) {
                    throw "Conflicting location hierarchy";
                }
                parent = &node;
            }
        }
        if (lines != 2857) throw "Incomplete 2012 location rows";
        for (size_t i=0; i<limits.size(); ++i)
            if (data->byLevel[i].size() != static_cast<size_t>(limits[i])) throw "Incomplete location tree";
        std::printf("GameUI: location tree levels=%zu/%zu/%zu rows=%u\n",
            data->byLevel[0].size(),data->byLevel[1].size(),data->byLevel[2].size(),lines-1);
        tree = std::move(data);
    }

private:
    static constexpr std::array<int,3> limits{34,387,2856};
    struct Tree {
        Node root;
        std::array<std::map<int, Node>,3> byLevel;
    };
    std::unique_ptr<Tree> tree;
    std::wstring joined;

    static std::string_view field(std::string_view &row, bool last) {
        const auto end = row.find(',');
        if ((end == row.npos) != last) throw "Invalid location columns";
        const auto value = row.substr(0,end);
        if (value.empty() || value.find_first_of("\"\r\0",0,3) != value.npos)
            throw "Invalid location field";
        row.remove_prefix(last ? row.size() : end + 1);
        return value;
    }
    const wchar_t *localized(const char *key) const {
        using Find = const wchar_t *(__thiscall *)(void *,const char *);
        return method<Find>(local,3)(local,key);
    }
    static void __fastcall initialize(Locations *s,void *) { s->load(); }
    static void __fastcall finish(Locations *, void *) {} // module keeps the table alive
    static Node *__fastcall root(Locations *s,void *) {
        s->load();
        return &s->tree->root;
    }
    static Node *__fastcall lookup(Locations *s,void *,unsigned depth,int id) {
        if (depth < 1 || depth > limits.size()) return nullptr;
        s->load();
        auto &level = s->tree->byLevel[depth-1];
        auto found = level.find(id);
        return found != level.end() ? &found->second : nullptr;
    }
    static const wchar_t *__fastcall label(Locations *s,void *,unsigned depth,int id) {
        Node *n = lookup(s,nullptr,depth,id);
        return n ? n->label.c_str() : s->localized("#CSO_Unknown_Area");
    }
    static bool __fastcall ancestors(Locations *s,void *,unsigned depth,int id,int *a,int *b,int *c) {
        if (!a || !b || !c) return false;
        *a = *b = *c = 0;
        int *fields[] = {a,b,c};
        Node *n = lookup(s,nullptr,depth,id);
        if (!n) return false;
        for (; n; n=n->parent) *fields[n->level-1] = n->id;
        return true;
    }
    static const wchar_t *__fastcall fullName(Locations *s,void *,unsigned depth,int id) {
        if (!id) return s->localized("#CSO_NONE");
        Node *n = lookup(s,nullptr,depth,id);
        if (!n) return s->localized("#CSO_Unknown_Area");
        s->joined = n->label;
        while ((n=n->parent) != nullptr) s->joined = n->label + L" " + s->joined;
        return s->joined.c_str();
    }
    static const wchar_t *__fastcall pathName(Locations *s,void *,int a,int b,int c) {
        if (!a && !b && !c) return s->localized("#CSO_NONE");
        Node *parent = lookup(s,nullptr,1,a);
        if (!parent) return s->localized("#CSO_Unknown_Area");
        s->joined = parent->label;
        if (auto *city = lookup(s,nullptr,2,b)) {
            s->joined += L" " + city->label;
            if (auto *district = lookup(s,nullptr,3,c)) s->joined += L" " + district->label;
        }
        return s->joined.c_str();
    }
};
} // namespace Client2012
