#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace Game2012 {

struct HullHit {
    float fraction;
    float end[3];
    float normal[3];
    float distance;
    bool startSolid;
    bool allSolid;
    int entity;
};

// Static collision service for the verified 2012 bzm_bigtree BSP.
// PM coordinates are hull centers. The clip trees already include the extents.
class MapHulls {
    static constexpr int solid = -2;
    static constexpr double clearance = 1.0 / 32.0;
    struct Plane {
        float n[3], distance;
        double side(const float *p) const {
            return double(n[0])*p[0] + double(n[1])*p[1] + double(n[2])*p[2] - distance;
        }
    };
    static_assert(sizeof(Plane) == 16 && sizeof(int) == 4);
    struct Node {
        unsigned plane;
        int children[2];
    };
    using Nodes = std::vector<Node>;
    std::vector<Plane> planes;
    Nodes points, clips;
    std::array<std::array<int, 4>, 4> roots{};

    // All fields are little-endian on the target x86 host. Do not assume
    // alignment of a lump or cast the byte buffer to an engine structure.
    template<class T> static T read(const unsigned char *data) {
        T value;
        std::memcpy(&value, data, sizeof(value));
        return value;
    }
    struct Lump {
        const unsigned char *bytes;
        unsigned count;
    };
    static Lump lump(const std::vector<unsigned char> &bsp, unsigned id, unsigned stride) {
        const auto header = bsp.data() + 4 + id * 8;
        const auto start = read<unsigned>(header);
        const auto length = read<unsigned>(header + 4);
        if (start < 124 || start > bsp.size() || !length || length > bsp.size() - start || length % stride)
            throw "Invalid collision lump";
        return {bsp.data() + start, length / stride};
    }
    void decode(const std::vector<unsigned char> &bsp, bool point) {
        auto &nodes = point ? points : clips;
        const unsigned stride = point ? 24 : 8;
        const auto tree = lump(bsp, point ? 5 : 9, stride);
        const auto leaves = lump(bsp, 10, 28);
        nodes.resize(tree.count);
        // This map stores parents before children. Validate all links and
        // bound recursion when decoding rather than on every movement trace.
        std::vector<unsigned> depth(tree.count);
        for (unsigned i = tree.count; i-- > 0;) {
            auto &node = nodes[i];
            const auto row = tree.bytes + i * stride;
            node.plane = read<unsigned>(row);
            if (node.plane >= planes.size()) throw "Invalid hull plane";
            unsigned height = 1;
            for (unsigned side = 0; side < 2; ++side) {
                int child = read<std::int16_t>(row + 4 + 2 * side);
                if (child >= 0) {
                    const auto next = static_cast<unsigned>(child);
                    if (next <= i || next >= tree.count) throw "Invalid collision tree";
                    height = (std::max)(height, depth[next] + 1);
                } else if (point) {
                    const auto leaf = static_cast<unsigned>(-1 - child);
                    if (leaf >= leaves.count) throw "Invalid BSP leaf";
                    child = read<int>(leaves.bytes + 28 * leaf);
                    if (child >= 0) throw "Invalid BSP contents";
                }
                node.children[side] = child;
            }
            if (height > 64) throw "Unexpected collision tree depth";
            depth[i] = height;
        }
    }

    int classify(const Nodes &nodes, int index, const float *at) const {
        while (index >= 0) {
            const auto &node = nodes[index];
            index = node.children[planes[node.plane].side(at) < 0];
        }
        return index;
    }

    struct Sweep {
        const float *from, *to;
        const Plane *contact = nullptr;
        int sign = 0;
        double first = 1.0;
        bool inside = false;
        std::vector<std::pair<double, double>> occupied;
        Sweep(const float *a, const float *b) : from(a), to(b) {}
    };

    // Cut the original segment using double precision. Delay the epsilon
    // adjustment until the closest entering plane across all models is known.
    void walk(const Nodes &nodes, int index, double lo, double hi,
              const Plane *entry, int sign, Sweep &sweep) const {
        if (!sweep.inside && sweep.contact && lo >= sweep.first) return;
        if (index < 0) {
            if (index != solid) return;
            if (sweep.inside) {
                sweep.occupied.emplace_back(lo, hi);
            } else if (entry && (!sweep.contact || lo < sweep.first)) {
                sweep.first = lo;
                sweep.contact = entry;
                sweep.sign = sign;
            }
            return;
        }
        const auto &node = nodes[index];
        const auto &plane = planes[node.plane];
        const double a = plane.side(sweep.from), delta = plane.side(sweep.to) - a;
        const bool nearBack = a + delta * lo < 0;
        const bool farBack = a + delta * hi < 0;
        if (nearBack == farBack) {
            walk(nodes, node.children[nearBack], lo, hi, entry, sign, sweep);
            return;
        }
        const double cut = std::clamp(-a / delta, lo, hi);
        walk(nodes, node.children[nearBack], lo, cut, entry, sign, sweep);
        walk(nodes, node.children[farBack], cut, hi, &plane, nearBack ? -1 : 1, sweep);
    }

public:
    explicit MapHulls(const std::vector<unsigned char> &bsp) {
        if (bsp.size() != 699724 || read<unsigned>(bsp.data()) != 30) throw "Expected giant tree BSP 30";
        const auto table = lump(bsp, 1, 20);
        planes.reserve(table.count);
        for (unsigned i = 0; i < table.count; ++i) {
            const auto plane = read<Plane>(table.bytes + i * 20);
            const auto &n = plane.n;
            const float square = n[0]*n[0] + n[1]*n[1] + n[2]*n[2];
            if (!(square > 0.999f && square < 1.001f) || !std::isfinite(plane.distance))
                throw "Invalid collision plane";
            planes.push_back(plane);
        }
        decode(bsp, true);
        decode(bsp, false);
        const auto models = lump(bsp, 14, 64);
        const auto entities = lump(bsp, 0, 1);
        const std::string text(reinterpret_cast<const char *>(entities.bytes), entities.count);
        // World and the three func_wall instances in this exact BSP. Their
        // origins are zero and their planes are in world coordinates.
        constexpr unsigned ids[] = {0, 1, 4, 30};
        constexpr unsigned heads[] = {1, 3, 0, 2};
        for (unsigned m = 0; m < 4; ++m) {
            const unsigned id = ids[m];
            if (id >= models.count) throw "Missing collision model";
            const auto row = models.bytes + id * 64;
            if (id) {
                const auto start = text.find("\"model\" \"*" + std::to_string(id) + "\"");
                const auto close = text.find('}', start);
                if (close == std::string::npos || text.find("\"classname\" \"func_wall\"", start) >= close)
                    throw "Unexpected static wall";
                for (int axis = 0; axis < 3; ++axis)
                    if (read<float>(row + 24 + 4*axis) != 0) throw "Translated wall unsupported";
            }
            for (unsigned h = 0; h < 4; ++h) {
                const int index = read<int>(row + 36 + 4 * heads[h]);
                if (index < 0 || static_cast<unsigned>(index) >= (h == 2 ? points : clips).size())
                    throw "Invalid model root";
                roots[h][m] = index;
            }
        }
    }

    int contents(const float *at) const {
        if (!at || !std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2]))
            throw "Invalid contents point";
        const auto worldContents = classify(points, roots[2][0], at);
        for (unsigned i = 1; i < 4; ++i)
            if (classify(points, roots[2][i], at) == solid) return solid;
        return worldContents;
    }

    HullHit trace(const float *from, const float *to, int hull) const {
        if (hull < 0 || hull > 3 || !from || !to) throw "Invalid movement trace";
        HullHit result{};
        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(from[i]) || !std::isfinite(to[i])) throw "Non-finite trace point";
            result.end[i] = to[i];
        }
        const auto &nodes = hull == 2 ? points : clips;
        Sweep sweep(from, to);
        for (int root : roots[hull]) if (classify(nodes, root, from) == solid) sweep.inside = true;
        for (int root : roots[hull]) walk(nodes, root, 0, 1, nullptr, 0, sweep);
        if (sweep.inside) {
            result.startSolid = true;
            double edge = 0;
            std::sort(sweep.occupied.begin(), sweep.occupied.end());
            for (const auto &interval : sweep.occupied) {
                if (interval.first > edge) break;
                edge = (std::max)(edge, interval.second);
            }
            // A segment may end exactly on the open side of a boundary.
            if (edge >= 1) for (int root : roots[hull])
                if (classify(nodes, root, to) == solid) result.allSolid = true;
            std::memcpy(result.end, from, sizeof(result.end));
        } else if (sweep.contact) {
            const auto &plane = *sweep.contact;
            const double projected = std::abs(plane.side(to) - plane.side(from));
            const double t = (std::max)(0.0, sweep.first - clearance / projected);
            result.fraction = static_cast<float>(t);
            result.distance = plane.distance * static_cast<float>(sweep.sign);
            for (int i = 0; i < 3; ++i) {
                result.normal[i] = plane.n[i] * static_cast<float>(sweep.sign);
                result.end[i] = static_cast<float>(from[i] + (double(to[i]) - from[i]) * t);
            }
        } else {
            result.fraction = 1;
            result.entity = -1;
        }
        return result;
    }
};
} // namespace Game2012
