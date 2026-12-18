#pragma once
#include <array>
#include <string>
#include <functional>
#include <vector>
#include <cstdint>

namespace Scene2012 {
using Bytes=std::vector<unsigned char>;
using Reader=std::function<Bytes(const char *)>;
struct Image {
    int width=0, height=0;
    // RGBA8, top row first. Alpha zero for masked texels only.
    Bytes rgba;
};
struct Vertex {
    float xyz[3]{}, uv[2]{}, lm[2]{};
    std::uint32_t color=0xffffffff; // low byte red, high byte alpha
};
struct Batch {
    unsigned texture=0;
    std::vector<Vertex> triangles;
};
struct Geometry {
    std::vector<Image> textures;
    Image lightmap;
    std::vector<Batch> batches;
};
struct Pose {
    float origin[3]{}, angles[3]{};
    int sequence=0;
    float frame=0; // engine animation phase, 0..255
    int skin=0, body=0;
    int gait=0;
    float gaitFrame=0;
    unsigned char controllers[4]{}, blending[2]{};
};
}
