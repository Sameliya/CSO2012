#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace Game2012 {

// Texture traces use the render polygons on the original BSP, not the
// expanded player clip hull. The caller verifies the bzm_bigtree digest.
class MapTextures {
    using Vec = std::array<float, 3>;
    struct Lump {
        const unsigned char *bytes;
        size_t size;
        template<class T> T get(size_t offset) const {
            if (offset > size || sizeof(T) > size - offset) throw "Missing BSP texture field";
            T result;
            std::memcpy(&result, bytes + offset, sizeof(T));
            return result;
        }
        size_t at(unsigned index, size_t stride) const {
            if (index >= size / stride) throw "Invalid BSP texture record";
            return index * stride;
        }
    };
    struct Plane {
        Vec n;
        float d;
        float distance(const Vec &v) const { return dot(n, v) - d; }
    };
    struct Surface {
        Vec lo, hi;
        Plane plane;
        size_t start;
        unsigned count;
        std::array<char, 17> name{};
    };
    std::vector<Surface> faces;
    std::vector<Plane> boundaries;

    static float dot(const Vec &a, const Vec &b) {
        return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
    }
    static void include(Vec &lo, Vec &hi, const Vec &v) {
        for (int k = 0; k < 3; ++k) {
            if (v[k] < lo[k]) lo[k] = v[k];
            if (v[k] > hi[k]) hi[k] = v[k];
        }
    }
    void addBoundary(const Vec &a, const Vec &b, const Vec &normal, const Vec &center) {
        const float x = b[0]-a[0], y = b[1]-a[1], z = b[2]-a[2];
        Vec n{y*normal[2]-z*normal[1], z*normal[0]-x*normal[2], x*normal[1]-y*normal[0]};
        const float length = std::sqrt(dot(n,n));
        if (!(length > 0)) throw "Degenerate BSP texture edge";
        const float sign = dot(n,center) < dot(n,a) ? -1.f : 1.f;
        for (float &v : n) v *= sign / length;
        boundaries.push_back({n, dot(n,a)});
    }
public:
    explicit MapTextures(const std::vector<unsigned char> &bsp) {
        const Lump file{bsp.data(), bsp.size()};
        if (file.get<unsigned>(0) != 30) throw "Unsupported BSP texture version";
        auto table = [&](unsigned number) {
            const auto offset = file.get<unsigned>(4 + number*8);
            const auto size = file.get<unsigned>(8 + number*8);
            if (offset > file.size || size > file.size - offset) throw "Invalid BSP texture lump";
            return Lump{file.bytes + offset, size};
        };
        const auto planes = table(1), names = table(2), vertices = table(3), info = table(6);
        const auto polygons = table(7), edges = table(12), directed = table(13), models = table(14);
        faces.reserve(2018);
        boundaries.reserve(directed.size / 4);
        // Verified static models without transforms in this one map.
        for (unsigned model : {0u,1u,4u,30u}) {
            const auto m = models.at(model,64);
            const auto first = models.get<unsigned>(m+56), count = models.get<unsigned>(m+60);
            if (first > polygons.size / 20 || count > polygons.size / 20 - first)
                throw "Invalid BSP texture face range";
            for (unsigned index = first; index < first+count; ++index) {
                const size_t f = index*20;
                const auto plane = planes.at(polygons.get<uint16_t>(f), 20);
                const auto start = polygons.get<unsigned>(f+4);
                const auto texture = info.at(polygons.get<uint16_t>(f+10),40);
                const auto id = info.get<unsigned>(texture+32);
                if (id >= names.get<unsigned>(0) || id >= names.size / 4)
                    throw "Invalid BSP texture index";
                const auto offset = names.get<unsigned>(4 + id*4);
                Surface face{};
                const auto raw = names.get<std::array<char,16>>(offset);
                std::memcpy(face.name.data(), raw.data(), raw.size());
                face.plane = {planes.get<Vec>(plane), planes.get<float>(plane+12)};
                face.start = boundaries.size();
                face.count = polygons.get<uint16_t>(f+8);
                std::array<Vec, 16> points;
                if (face.count < 3 || face.count > points.size() ||
                    start > directed.size / 4 || face.count > directed.size / 4 - start)
                    throw "Unexpected BSP texture polygon";
                Vec center{};
                for (unsigned j = 0; j < face.count; ++j) {
                    const auto edge = directed.get<int32_t>((start+j)*4);
                    const auto ref = edge < 0 ? 0u - static_cast<unsigned>(edge) : static_cast<unsigned>(edge);
                    const auto v = edges.get<uint16_t>(edges.at(ref,4) + (edge < 0 ? 2 : 0));
                    points[j] = vertices.get<Vec>(vertices.at(v,12));
                    if (!j) face.lo = face.hi = points[0];
                    else include(face.lo,face.hi,points[j]);
                    for (int k = 0; k < 3; ++k) center[k] += points[j][k];
                }
                for (float &v : center) v /= static_cast<float>(face.count);
                for (unsigned j = 0; j < face.count; ++j)
                    addBoundary(points[j], points[(j+1)%face.count], face.plane.n, center);
                faces.push_back(face);
            }
        }
        if (faces.size() != 2018) throw "Unexpected bzm_bigtree texture face count";
    }
    const char *trace(const float *from, const float *to) const {
        if (!from || !to) return nullptr;
        const Vec a{from[0],from[1],from[2]}, b{to[0],to[1],to[2]};
        for (int k = 0; k < 3; ++k) if (!std::isfinite(a[k]) || !std::isfinite(b[k])) return nullptr;
        Vec lo = a, hi = a;
        include(lo,hi,b);
        constexpr float tolerance = 0.01f;
        for (int k = 0; k < 3; ++k) { lo[k] -= tolerance; hi[k] += tolerance; }
        const char *result = nullptr;
        float nearest = 2.f;
        for (const auto &face : faces) {
            if (hi[0] < face.lo[0] || lo[0] > face.hi[0] ||
                hi[1] < face.lo[1] || lo[1] > face.hi[1] ||
                hi[2] < face.lo[2] || lo[2] > face.hi[2]) continue;
            const float d0 = face.plane.distance(a), d1 = face.plane.distance(b);
            if (d0 == d1) continue;
            const float t = d0 / (d0 - d1);
            if (!(t >= 0 && t <= 1 && t < nearest)) continue;
            Vec hit;
            for (int k = 0; k < 3; ++k) hit[k] = a[k] + t * (b[k] - a[k]);
            bool inside = true;
            for (size_t j = face.start; j < face.start + face.count; ++j) {
                if (boundaries[j].distance(hit) < -tolerance) { inside = false; break; }
            }
            if (inside) { nearest = t; result = face.name.data(); }
        }
        return result;
    }
};
} // namespace Game2012
