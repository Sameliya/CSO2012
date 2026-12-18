#pragma once

#include "scene-data.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

// Static geometry for the supplied 2012 bzm_bigtree map. Assets are read
// through the caller's reader, never via paths taken from the map itself.
namespace Scene2012 {
namespace Bsp {

struct Span {
    const unsigned char *data;
    size_t size;

    Span slice(size_t start, size_t length) const {
        if (start > size || length > size - start) throw "Truncated world resource";
        return {data + start, length};
    }
    Span record(size_t i, size_t stride) const {
        if (i >= size / stride) throw "Invalid world record";
        return {data + i * stride, stride};
    }
    template<class T> T get(size_t offset) const {
        T result;
        std::memcpy(&result, slice(offset, sizeof(T)).data, sizeof(T));
        return result;
    }
    unsigned u32(size_t i) const { return get<std::uint32_t>(i); }
    unsigned u16(size_t i) const { return get<std::uint16_t>(i); }
    std::string name(size_t offset) const {
        const auto bytes = slice(offset, 16).data;
        std::string result;
        // The BSP has trailing bytes after the first NUL.
        for (int i = 0; i < 16 && bytes[i]; ++i) {
            const auto c = bytes[i];
            result += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        }
        return result;
    }
};

struct Material {
    std::string name;
    unsigned width, height, batch;
};

inline Image decodeMip(Span mip, const Material &material) {
    const unsigned w = mip.u32(16), h = mip.u32(20);
    if (mip.name(0) != material.name || w != material.width || h != material.height ||
        w < 16 || h < 16 || w > 512 || h > 512 || w % 16 || h % 16)
        throw "Invalid WAD3 mip texture";
    unsigned next = 40;
    for (unsigned level = 0; level < 4; ++level) {
        if (mip.u32(24 + level * 4) != next) throw "Invalid WAD3 mip offset";
        next += (w >> level) * (h >> level);
    }
    if (mip.u16(next) != 256) throw "Missing WAD3 palette";
    const auto palette = mip.slice(next + 2, 256 * 3).data;
    const auto indices = mip.slice(40, w * h).data;
    const bool mask = material.name[0] == '{';
    Image image{static_cast<int>(w), static_cast<int>(h), Bytes(w * h * 4)};
    for (unsigned i = 0; i < w * h; ++i) {
        auto pixel = &image.rgba[i * 4];
        if (mask && indices[i] == 255) {
            // Fill invisible RGB from opaque neighbors so bilinear filtering
            // cannot leak the pure blue palette key along vines and grates.
            unsigned rgb[3]{}, count = 0;
            for (unsigned y = 0; y < 3; ++y) {
                for (unsigned x = 0; x < 3; ++x) {
                    const unsigned u = (i % w + w + x - 1) % w;
                    const unsigned v = (i / w + h + y - 1) % h;
                    const unsigned index = indices[v * w + u];
                    if (index == 255) continue;
                    for (int c = 0; c < 3; ++c) rgb[c] += palette[3 * index + c];
                    ++count;
                }
            }
            if (count) for (int c = 0; c < 3; ++c) pixel[c] = static_cast<unsigned char>(rgb[c] / count);
        } else {
            std::memcpy(pixel, palette + 3 * indices[i], 3);
            pixel[3] = 255;
        }
    }
    return image;
}

using Materials = std::array<Material, 41>;
inline Materials loadTextures(Span names, const Reader &read, Geometry &map) {
    Materials materials{};
    if (names.u32(0) != materials.size()) throw "Unexpected bzm_bigtree texture table";
    for (unsigned i = 0; i < materials.size(); ++i) {
        auto header = names.slice(names.u32(4 + i * 4), 40);
        auto &m = materials[i];
        m = {header.name(0), header.u32(16), header.u32(20), ~0u};
        if (m.name.empty() || header.u32(24)) throw "Expected external BSP textures";
        if (m.name == "sky" || m.name == "aaatrigger" || m.name == "null" || m.name == "clip") continue;
        m.batch = static_cast<unsigned>(map.textures.size());
        map.batches.push_back({m.batch, {}});
        map.textures.emplace_back();
    }
    if (map.textures.size() != 37) throw "Unexpected bzm_bigtree visible material count";
    // This map stores only mip headers. Resolve by name in worldspawn order.
    for (const char *file : {"awp_ruin.wad", "bzm_bigtree.wad", "chateau.wad", "czcs_downed.wad",
                             "de_airstrip.wad", "grid.wad", "zm_tomb.wad"}) {
        const auto bytes = read(file);
        const Span wad{bytes.data(), bytes.size()};
        if (std::memcmp(wad.slice(0, 4).data, "WAD3", 4) || wad.u32(4) > 1024)
            throw "Invalid WAD3 header";
        const auto count = wad.u32(4);
        const auto entries = wad.slice(wad.u32(8), count * 32);
        for (unsigned i = 0; i < count; ++i) {
            const auto item = entries.record(i, 32);
            const auto name = item.name(16);
            for (const auto &m : materials) {
                if (m.batch == ~0u || m.name != name || map.textures[m.batch].width) continue;
                if (item.u16(12) != 0x43 || item.u32(4) != item.u32(8))
                    throw "Expected uncompressed WAD3 texture";
                map.textures[m.batch] = decodeMip(wad.slice(item.u32(0), item.u32(4)), m);
            }
        }
    }
    for (const auto &tex : map.textures)
        if (tex.rgba.empty()) throw "Missing bzm_bigtree texture";
    return materials;
}

// Pack one RGB lightmap per face. A one-texel gutter on every side keeps
// independent surfaces separate while sampling with a bilinear filter.
struct Atlas {
    Image &image;
    Span light;
    unsigned consumed = 0;
    int x = 0, y = 0, row = 0;

    void add(Vertex *vertices, unsigned n, unsigned offset) {
        int mins[2]{}, size[2]{};
        for (unsigned k = 0; k < 2; ++k) {
            float low = vertices[0].lm[k], high = low;
            for (unsigned j = 1; j < n; ++j) {
                const float v = vertices[j].lm[k];
                if (v < low) low = v;
                if (v > high) high = v;
            }
            mins[k] = static_cast<int>(std::floor(low));
            size[k] = static_cast<int>(std::ceil(high)) - mins[k] + 1;
            if (size[k] < 1 || size[k] > 17) throw "Unexpected BSP lightmap extent";
        }
        const int w = size[0], h = size[1];
        if (offset != consumed) throw "Inconsistent BSP lightmap range";
        const auto src = light.slice(offset, w * h * 3).data;
        consumed += w * h * 3;
        if (x + w + 2 > image.width) { x = 0; y += row; row = 0; }
        if (y + h + 2 > image.height) throw "BSP lightmap atlas full";
        for (int j = -1; j <= h; ++j) {
            for (int i = -1; i <= w; ++i) {
                const int sample = std::clamp(j, 0, h - 1) * w + std::clamp(i, 0, w - 1);
                const int dest = (y + j + 1) * image.width + x + i + 1;
                std::memcpy(&image.rgba[dest * 4], src + sample * 3, 3);
            }
        }
        for (unsigned j = 0; j < n; ++j) {
            auto lm = vertices[j].lm;
            lm[0] = (lm[0] + static_cast<float>(x - mins[0]) + 1.5f) / static_cast<float>(image.width);
            lm[1] = (lm[1] + static_cast<float>(y - mins[1]) + 1.5f) / static_cast<float>(image.height);
        }
        x += w + 2;
        if (h + 2 > row) row = h + 2;
    }
};
} // namespace Bsp

// All visible brush models on this map already use world-space coordinates.
// This includes the non-solid func_illusionary geometry around the tree.
// Texture UVs wrap. The lightmap stores the original unscaled RGB samples.
inline Geometry buildWorld(const Bytes &bsp, const Reader &read) {
    const Bsp::Span file{bsp.data(), bsp.size()};
    if (file.u32(0) != 30 || file.size != 699724) throw "Unexpected bzm_bigtree BSP";
    const auto lump = [&](unsigned n, unsigned stride) {
        const unsigned offset = file.u32(4 + 8 * n), length = file.u32(8 + 8 * n);
        if (offset < 124 || !length || length % stride) throw "Invalid BSP lump";
        return file.slice(offset, length);
    };
    const auto vertices = lump(3, 12), info = lump(6, 40), faces = lump(7, 20);
    const auto edges = lump(12, 4), directed = lump(13, 4);
    Geometry result;
    const auto materials = Bsp::loadTextures(lump(2, 1), read, result);
    result.lightmap = {1024, 512, Bytes(1024 * 512 * 4, 255)};
    Bsp::Atlas atlas{result.lightmap, lump(8, 3)};
    unsigned visible = 0, sky = 0, triggers = 0;
    for (unsigned index = 0; index < faces.size / 20; ++index) {
        const auto face = faces.record(index, 20);
        const auto tex = info.record(face.u16(10), 40);
        const unsigned id = tex.u32(32);
        if (id >= materials.size()) throw "Invalid BSP texture index";
        const auto &material = materials[id];
        if (material.name == "sky") { ++sky; continue; }
        if (material.name == "aaatrigger") { ++triggers; continue; }
        if (material.batch >= result.batches.size() || face.u32(12) != 0xffffff00)
            throw "Unexpected unlit BSP surface";
        const unsigned start = face.u32(4), n = face.u16(8);
        std::array<Vertex, 16> polygon{};
        if (n < 3 || n > polygon.size() || start >= directed.size / 4)
            throw "Invalid BSP surface edges";
        const auto axes = tex.get<std::array<float, 8>>(0);
        for (unsigned j = 0; j < n; ++j) {
            const auto edge = directed.record(start + j, 4).get<std::int32_t>(0);
            const auto ref = edge < 0 ? 0u - static_cast<unsigned>(edge) : static_cast<unsigned>(edge);
            const auto point = edges.record(ref, 4).u16(edge < 0 ? 2 : 0);
            auto &v = polygon[j];
            std::memcpy(v.xyz, vertices.record(point, 12).data, 12);
            for (float coordinate : v.xyz)
                if (!std::isfinite(coordinate) || std::abs(coordinate) > 4096.f)
                    throw "Invalid BSP vertex";
            for (unsigned k = 0; k < 2; ++k) {
                // Match the map compiler's double dot product rounded once
                // to float before snapping the lightmap to 16-unit cells.
                const auto a = &axes[4 * k];
                const float value = static_cast<float>(static_cast<double>(a[0]) * v.xyz[0] +
                    static_cast<double>(a[1]) * v.xyz[1] + static_cast<double>(a[2]) * v.xyz[2] + a[3]);
                if (!std::isfinite(value) || std::abs(value) > 65536.f)
                    throw "Invalid BSP texture coordinate";
                v.uv[k] = value / static_cast<float>(k ? material.height : material.width);
                v.lm[k] = value / 16.f;
            }
        }
        atlas.add(polygon.data(), n, face.u32(16));
        auto &triangles = result.batches[material.batch].triangles;
        // Preserve the clockwise winding and the cut points on shared edges.
        for (unsigned j = 2; j < n; ++j) {
            triangles.push_back(polygon[0]);
            triangles.push_back(polygon[j - 1]);
            triangles.push_back(polygon[j]);
        }
        ++visible;
    }
    if (visible != 2005 || sky != 150 || triggers != 36 || atlas.consumed != atlas.light.size)
        throw "Incomplete bzm_bigtree surfaces";
    return result;
}

// tdm is a set of six bottom-up, uncompressed BGR24 Targas. Build a
// camera-centered unit cube. Each basis gives center, image right, image down.
inline Geometry buildSky(const Reader &read) {
    struct Side { const char *path; float center[3], right[3], down[3]; };
    static constexpr Side sides[] = {
        {"gfx/env/tdmrt.tga", { 1, 0, 0}, { 0,-1, 0}, { 0, 0,-1}},
        {"gfx/env/tdmlf.tga", {-1, 0, 0}, { 0, 1, 0}, { 0, 0,-1}},
        {"gfx/env/tdmbk.tga", { 0, 1, 0}, { 1, 0, 0}, { 0, 0,-1}},
        {"gfx/env/tdmft.tga", { 0,-1, 0}, {-1, 0, 0}, { 0, 0,-1}},
        {"gfx/env/tdmup.tga", { 0, 0, 1}, { 0,-1, 0}, { 1, 0, 0}},
        {"gfx/env/tdmdn.tga", { 0, 0,-1}, { 0,-1, 0}, {-1, 0, 0}}
    };
    Geometry sky;
    constexpr int size = 512;
    for (const auto &side : sides) {
        const auto bytes = read(side.path);
        const Bsp::Span tga{bytes.data(), bytes.size()};
        if (tga.u16(0) || tga.get<unsigned char>(2) != 2 || tga.u16(12) != size ||
            tga.u16(14) != size || tga.u16(16) != 24) throw "Unexpected tdm sky format";
        const auto bgr = tga.slice(18, size * size * 3).data;
        Image image{size, size, Bytes(size * size * 4, 255)};
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const auto src = bgr + ((size - y - 1) * size + x) * 3;
                auto dst = &image.rgba[(y * size + x) * 4];
                dst[0] = src[2];
                dst[1] = src[1];
                dst[2] = src[0];
            }
        }
        Batch batch{static_cast<unsigned>(sky.textures.size()), {}};
        for (int corner : {0, 1, 3, 0, 3, 2}) {
            Vertex v{};
            const float x = (corner & 1) ? 1.f : -1.f, y = (corner & 2) ? 1.f : -1.f;
            for (int k = 0; k < 3; ++k)
                v.xyz[k] = side.center[k] + x * side.right[k] + y * side.down[k];
            v.uv[0] = 0.5f + x * (0.5f - 0.5f / size);
            v.uv[1] = 0.5f + y * (0.5f - 0.5f / size);
            batch.triangles.push_back(v);
        }
        sky.textures.push_back(std::move(image));
        sky.batches.push_back(std::move(batch));
    }
    return sky;
}
} // namespace Scene2012
