#pragma once
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace Game2012 {
// The fixed, verified giant-tree map references exactly these Studio v10
// files from cycler_sprite. No path is passed to the OS by this registry.
struct StudioAsset { unsigned bytes, references; };
inline const std::map<std::string, StudioAsset> cyclerAssets{
    {"models/grass2.mdl", {85700, 7}},
    {"models/props/temple_grass02.mdl", {7028, 7}},
    {"models/props/temple_grass03.mdl", {6436, 6}},
    {"models/grass4.mdl", {90516, 5}},
    {"models/pi_twig.mdl", {20568, 6}},
    {"models/props/temple_tree01.mdl", {360500, 1}},
    {"models/rat.mdl", {63632, 5}},
};

struct StudioModel {
    std::string name;
    float mins[3], maxs[3];
    int frames = 1;
    unsigned registrations = 0, assignments = 0, queries = 0;
    StudioModel() = default;
    StudioModel(const std::string &path, const std::vector<unsigned char> &bytes, bool worldMetadata = false) : name(path) {
        if (bytes.size() < 244 || std::memcmp(bytes.data(), "IDST", 4)) throw "Invalid Studio header";
        auto field = [&](size_t at) {
            if (at > bytes.size() - 4) throw "Truncated Studio field";
            unsigned value;
            std::memcpy(&value, bytes.data() + at, sizeof(value));
            return value;
        };
        // v20/21 world models expose the same bounds and body-group
        // metadata. No textures, animation streams or meshes are interpreted.
        if ((field(4) != 10 && !(worldMetadata && (field(4) == 20 || field(4) == 21))) || field(72) != bytes.size())
            throw "Unexpected Studio version or length";
        std::memcpy(mins, bytes.data() + 88, sizeof(mins));
        std::memcpy(maxs, bytes.data() + 100, sizeof(maxs));
        for (unsigned axis = 0; axis < 3; ++axis)
            if (!std::isfinite(mins[axis]) || !std::isfinite(maxs[axis]) || mins[axis] > maxs[axis])
                throw "Invalid Studio hull";
        // ModelFrames uses the body group product, not the sequence count.
        const auto groups = field(204), start = field(208);
        if (!groups || start < 244 || start > bytes.size() || groups > (bytes.size() - start) / 76)
            throw "Invalid Studio body group table";
        for (unsigned n = 0; n < groups; ++n) {
            const auto group = start + 76 * n;
            const auto count = field(group + 64), first = field(group + 72);
            if (!count || first < 244 || first > bytes.size() || count > (bytes.size() - first) / 112 ||
                count > static_cast<unsigned>((std::numeric_limits<int>::max)() / frames))
                throw "Invalid Studio body model table";
            frames *= static_cast<int>(count);
        }
    }
};
} // namespace Game2012
