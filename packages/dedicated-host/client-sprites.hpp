#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Public 2012 x86 engine services 0..13. The caller supplies read-only NAR
// access. This renderer has no disk, window, input or network dependencies.
namespace Client2012 {
class Sprites {
public:
    using Bytes = std::vector<unsigned char>;
    using Reader = std::function<Bytes(const char *)>;
    using Pixel = std::uint32_t; // 0xAARRGGBB, top row first
    struct Rect { int left, right, top, bottom; };
    struct Entry { char name[64], file[64]; int handle, resolution; Rect rect; };
    struct Screen { int size, width, height, flags, fontHeight; short charWidths[256]; };
    static_assert(sizeof(Entry) == 0x98 && offsetof(Entry, rect) == 0x88);
    static_assert(sizeof(Screen) == 0x214 && offsetof(Screen, charWidths) == 20);

    struct Call {
        int slot, handle, frame, x, y;
        Rect source;
        Pixel color;
        unsigned changed;
    };

private:
    // Client callbacks have no context argument. The isolated host serves one
    // client on the thread which installed the engine services.
    inline static thread_local Sprites *current = nullptr;
    static constexpr unsigned maxSide = 4096;
    static constexpr size_t maxSheet = 16u << 20, maxTotal = 96u << 20;
    struct Frame { int width, height; size_t offset; float until; };
    struct Sheet {
        std::string path;
        Bytes bytes;
        int mode = 0;
        std::vector<std::vector<Frame>> frames;
    };

    Reader readFile;
    Screen info{};
    std::vector<Pixel> buffer;
    std::vector<Call> trace;
    std::map<std::string, std::vector<Entry>> lists;
    std::map<std::string, int> ids;
    std::vector<Sheet> sheets;
    size_t cached = 0, entries = 0;
    unsigned missing = 0, rejected = 0, requests = 0, screenCalls = 0;
    unsigned submitted = 0;
    std::uint64_t changes = 0;
    int selected = 0;
    double seconds = 0;
    Pixel tint = 0xffffffff;
    Rect clip{};
    Call crosshair{};
    unsigned crosshairSets = 0, crosshairClears = 0, crosshairFrames = 0;
    struct Overlays {
        int count=0, handles[10]{};
        Rect first[10]{}, second[10]{};
        BYTE flags[10]{};
    } overlays;
    static void __cdecl setOverlays(int count,const int *handles,const Rect *first,const Rect *second,const BYTE *flags) {
        if (!current || count<0 || count>10 || (count && (!handles || !first || !second || !flags)))
            throw "Unexpected weapon overlays";
        auto &items=current->overlays;
        items={};
        if (!count) return;
        items.count=count;
        std::copy_n(handles,count,items.handles);
        std::copy_n(first,count,items.first);
        std::copy_n(second,count,items.second);
        std::copy_n(flags,count,items.flags);
    }
    static void __cdecl setCrosshair(int handle,Rect rect,int r,int g,int b) {
        if (!current) return;
        if (!handle) { current->crosshair={}; ++current->crosshairClears; return; }
        const auto *frame=frameFor(handle,0);
        if (!frame || rect.left<0 || rect.top<0 || rect.left>=rect.right || rect.top>=rect.bottom ||
            rect.right>frame->width || rect.bottom>frame->height) throw "Bad crosshair sprite";
        current->crosshair={13,handle,0,0,0,rect,rgb(r,g,b,255),0};
        ++current->crosshairSets;
    }

    static bool word(const std::string &part) {
        return !part.empty() && part.size() < 64 &&
            part.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
    }

    static std::string pathFor(const char *input, const char *extension) {
        if (!input) return {};
        size_t length = 0;
        while (length < 128 && input[length]) ++length;
        if (length < 13 || length >= 128) return {};
        std::string path(input, length);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (path.compare(0, 8, "sprites/") || path.compare(length - 4, 4, extension)) return {};
        for (size_t start = 8; start < length; ) {
            auto end = path.find('/', start);
            if (end == std::string::npos) end = length - 4;
            if (end <= start || !word(path.substr(start, end - start))) return {};
            if (end == length - 4) return path;
            start = end + 1;
        }
        return {};
    }

    static bool parseList(const Bytes &data, std::vector<Entry> &out) {
        if (data.empty() || data.size() > (1u << 20)) return false;
        std::istringstream file(std::string(data.begin(), data.end()));
        std::string line;
        int count = 0;
        while (std::getline(file, line)) {
            if (line.size() > 2048) return false;
            const auto comment = line.find("//");
            if (comment != std::string::npos) line.resize(comment);
            if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
            std::istringstream row(line);
            std::string name, fileName, extra;
            if (!count) {
                if (!(row >> count) || count < 1 || count > 4096 || (row >> extra)) return false;
                out.reserve(count);
                continue;
            }
            Entry item{};
            int x, y, w, h;
            if (out.size() >= static_cast<size_t>(count) ||
                !(row >> name >> item.resolution >> fileName >> x >> y >> w >> h) || (row >> extra) ||
                !word(name) || !word(fileName) || (item.resolution != 640 && item.resolution != 320) ||
                x < 0 || y < 0 || w <= 0 || h <= 0 || x > 4096 - w || y > 4096 - h) return false;
            std::memcpy(item.name, name.data(), name.size());
            std::memcpy(item.file, fileName.data(), fileName.size());
            item.rect = {x, x + w, y, y + h};
            out.push_back(item);
        }
        return count > 0 && out.size() == static_cast<size_t>(count);
    }

    // NAR readers may signal a failed read by throwing. Never let an
    // exception from the host propagate through the client's C callbacks.
    static Entry *__cdecl list(const char *name, int *count) noexcept try {
        if (!count) return nullptr;
        *count = 0;
        if (!current) return nullptr;
        auto &s = *current;
        const auto path = pathFor(name, ".txt");
        if (path.empty()) { ++s.rejected; return nullptr; }
        auto pos = s.lists.find(path);
        if (pos == s.lists.end()) {
            if (s.lists.size() >= 256) { ++s.rejected; return nullptr; }
            std::vector<Entry> rows;
            if (!parseList(s.readFile(path.c_str()), rows) || s.entries + rows.size() > 16384) {
                ++s.missing;
                std::vector<Entry>().swap(rows);
            }
            s.entries += rows.size();
            pos = s.lists.emplace(path, std::move(rows)).first;
            std::printf("HUD list: %s entries=%u\n", path.c_str(), static_cast<unsigned>(pos->second.size()));
        }
        *count = static_cast<int>(pos->second.size());
        return *count ? pos->second.data() : nullptr;
    } catch (...) {
        if (current) ++current->missing;
        if (count) *count = 0;
        std::puts("HUD sprite list read failed");
        return nullptr;
    }

    // Read little-endian values without unaligned struct accesses.
    template<class T> static T read(const Bytes &b, size_t at) {
        T v{};
        std::memcpy(&v, b.data() + at, sizeof(v));
        return v;
    }
    static bool decode(Sheet &sheet) {
        const auto &b = sheet.bytes;
        if (b.size() < 830 || b.size() > maxSheet || std::memcmp(b.data(), "IDSP", 4) ||
            read<int>(b, 4) != 2 || read<unsigned short>(b, 40) != 256) return false;
        sheet.mode = read<int>(b, 12);
        const int w = read<int>(b, 20), h = read<int>(b, 24), count = read<int>(b, 28);
        if (sheet.mode < 0 || sheet.mode > 3 || w <= 0 || w > 4096 || h <= 0 || h > 4096 ||
            count <= 0 || count > 4096) return false;
        size_t at = 42 + 256 * 3;
        int total = 0;
        for (int i = 0; i < count; ++i) {
            if (b.size() - at < 8) return false;
            const int kind = read<int>(b, at);
            at += 4;
            if (kind != 0 && kind != 1) return false;
            const int n = kind ? read<int>(b, at) : 1;
            if (n < 1 || n > 4096 || (total += n) > 8192) return false;
            if (kind) at += 4;
            const size_t intervals = at;
            if (kind) {
                if (b.size() - at < n * sizeof(float)) return false;
                at += n * sizeof(float);
            }
            auto &group = sheet.frames.emplace_back();
            float previous = 0;
            for (int j = 0; j < n; ++j) {
                float until = kind ? read<float>(b, intervals + j * sizeof(float)) : 1.f;
                if (!(until > previous) || !std::isfinite(until) || b.size() - at < 16) return false;
                previous = until;
                // The first two fields are the sprite origin, not a HUD crop.
                const int fw = read<int>(b, at + 8), fh = read<int>(b, at + 12);
                at += 16;
                if (fw < 1 || fw > w || fh < 1 || fh > h || static_cast<size_t>(fw * fh) > b.size() - at)
                    return false;
                group.push_back({fw, fh, at, until});
                at += fw * fh;
            }
        }
        return at == b.size();
    }

    static int __cdecl load(const char *name) noexcept try {
        if (!current) return 0;
        auto &s = *current;
        ++s.requests;
        const auto path = pathFor(name, ".spr");
        if (path.empty()) { ++s.rejected; return 0; }
        auto pos = s.ids.find(path);
        if (pos != s.ids.end()) return pos->second;
        if (s.ids.size() >= 1024) { ++s.rejected; return 0; }
        Sheet sheet;
        sheet.path = path;
        sheet.bytes = s.readFile(path.c_str());
        if (sheet.bytes.size() > maxTotal - s.cached || !decode(sheet)) {
            if (++s.missing <= 16)
                std::printf("HUD sprite unavailable: %s bytes=%u\n", path.c_str(), static_cast<unsigned>(sheet.bytes.size()));
            s.ids.emplace(path, 0);
            return 0;
        }
        s.cached += sheet.bytes.size();
        s.sheets.push_back(std::move(sheet));
        const int handle = static_cast<int>(s.sheets.size());
        s.ids.emplace(path, handle);
        return handle;
    } catch (...) {
        if (current) ++current->missing;
        std::puts("HUD sprite read failed");
        return 0;
    }
    static const Sheet *sheetFor(int id) {
        return current && id > 0 && static_cast<size_t>(id) <= current->sheets.size() ?
            &current->sheets[id - 1] : nullptr;
    }
    static const Frame *frameFor(int id, int frame) {
        const auto *sheet = sheetFor(id);
        if (!sheet || frame < 0 || static_cast<size_t>(frame) >= sheet->frames.size()) return nullptr;
        const auto &group = sheet->frames[frame];
        if (group.size() == 1) return &group.front();
        const double t = std::fmod(current->seconds, static_cast<double>(group.back().until));
        for (const auto &part : group) if (t < part.until) return &part;
        return &group.back();
    }
    static int __cdecl frames(int id) {
        auto *sheet = sheetFor(id);
        return sheet ? static_cast<int>(sheet->frames.size()) : 0;
    }
    static int __cdecl height(int id, int frame) {
        auto *f = frameFor(id, frame);
        return f ? f->height : 0;
    }
    static int __cdecl width(int id, int frame) {
        auto *f = frameFor(id, frame);
        return f ? f->width : 0;
    }

    static unsigned channel(int n) { return n < 0 ? 0u : n > 255 ? 255u : static_cast<unsigned>(n); }
    static Pixel rgb(int r, int g, int b, int a = 255) {
        return channel(a) << 24 | channel(r) << 16 | channel(g) << 8 | channel(b);
    }
    static void __cdecl select(int id, int r, int g, int b) {
        if (!current) return;
        current->selected = id;
        current->tint = rgb(r, g, b);
    }
    static Rect intersect(Rect a, Rect b) {
        return {(std::max)(a.left, b.left), (std::min)(a.right, b.right),
                (std::max)(a.top, b.top), (std::min)(a.bottom, b.bottom)};
    }
    static Rect bounds(std::int64_t x, std::int64_t y, int w, int h) {
        auto clamp = [](std::int64_t a) { return a <= 0 ? 0 : a >= maxSide ? static_cast<int>(maxSide) : static_cast<int>(a); };
        return {clamp(x), clamp(x + w), clamp(y), clamp(y + h)};
    }
    static void __cdecl resetClip() {
        if (current) current->clip = {0, current->info.width, 0, current->info.height};
    }
    static void __cdecl scissor(int x, int y, int w, int h) {
        if (!current) return;
        resetClip();
        current->clip = intersect(current->clip, bounds(x, y, w, h));
    }
    static unsigned compose(Pixel &dst, Pixel src, bool additive) {
        const unsigned a = src >> 24;
        if (!a) return 0;
        Pixel next = 0xff000000;
        for (unsigned shift : {0u, 8u, 16u}) {
            const auto d = (dst >> shift) & 255, c = (src >> shift) & 255;
            const auto value = additive ? (std::min)(255u, d + c * a / 255) : (d * (255 - a) + c * a) / 255;
            next |= value << shift;
        }
        const unsigned changed = dst != next;
        dst = next;
        return changed;
    }
    void record(Call call) {
        ++submitted;
        changes += call.changed;
        if (trace.size() < 4096) trace.push_back(call);
    }
    template<int slot> static void __cdecl draw(int frame, int x, int y, const Rect *src) {
        if (!current) return;
        auto &s = *current;
        s.blit(slot, s.selected, frame, x, y, src, s.tint, s.clip);
    }
    void blit(int slot, int handle, int frame, int x, int y, const Rect *src, Pixel colorMask, Rect region) {
        const auto *sheet = sheetFor(handle);
        const auto *f = frameFor(handle, frame);
        const Rect full = f ? Rect{0, f->width, 0, f->height} : Rect{};
        Call call{slot, handle, frame, x, y, src ? *src : full, colorMask, 0};
        const auto crop = intersect(call.source, full);
        if (!sheet || !f || crop.left >= crop.right || crop.top >= crop.bottom) {
            ++rejected;
            record(call);
            return;
        }
        const auto dx = static_cast<std::int64_t>(x) - call.source.left;
        const auto dy = static_cast<std::int64_t>(y) - call.source.top;
        const auto dest = intersect(region, bounds(dx + crop.left, dy + crop.top,
                                                  crop.right - crop.left, crop.bottom - crop.top));
        const bool additive = slot == 7 || (slot == 13 && sheet->mode == 1);
        for (int j = dest.top; j < dest.bottom; ++j) {
            for (int i = dest.left; i < dest.right; ++i) {
                const auto offset = static_cast<size_t>((j - dy) * f->width + (i - dx));
                const unsigned index = sheet->bytes[f->offset + offset];
                // IDSP v2 uses palette[255] as the fixed RGB for index-alpha.
                if ((sheet->mode == 3 || (slot == 6 && sheet->mode != 2)) && index == 255) continue;
                const auto *color = sheet->bytes.data() + 42 + 3 * (sheet->mode == 2 ? 255u : index);
                const auto pixel = rgb(color[0] * ((colorMask >> 16) & 255) / 255,
                                       color[1] * ((colorMask >> 8) & 255) / 255,
                                       color[2] * (colorMask & 255) / 255, sheet->mode == 2 ? index : 255);
                call.changed += compose(buffer[j * info.width + i], pixel, additive);
            }
        }
        record(call);
    }
    static void __cdecl fill(int x, int y, int w, int h, int r, int g, int b, int a) {
        if (!current) return;
        auto &s = *current;
        Call call{11, 0, 0, x, y, {0, w, 0, h}, rgb(r, g, b, a), 0};
        const auto dest = intersect(s.clip, bounds(x, y, w, h));
        for (int j = dest.top; j < dest.bottom; ++j)
            for (int i = dest.left; i < dest.right; ++i)
                call.changed += compose(s.buffer[j * s.info.width + i], call.color, false);
        s.record(call);
    }
    static int __cdecl screen(Screen *out) {
        if (!current || !out || out->size != sizeof(Screen)) return 0;
        ++current->screenCalls;
        *out = current->info;
        return sizeof(Screen);
    }
    void bind(void **slots) {
        if (current && current != this) throw "Only one active HUD sprite renderer allowed per thread";
        current = this;
        slots[0] = reinterpret_cast<void *>(&load);
        slots[1] = reinterpret_cast<void *>(&frames);
        slots[2] = reinterpret_cast<void *>(&height);
        slots[3] = reinterpret_cast<void *>(&width);
        slots[4] = reinterpret_cast<void *>(&select);
        slots[5] = reinterpret_cast<void *>(&draw<5>);
        slots[6] = reinterpret_cast<void *>(&draw<6>);
        slots[7] = reinterpret_cast<void *>(&draw<7>);
        slots[8] = reinterpret_cast<void *>(&scissor);
        slots[9] = reinterpret_cast<void *>(&resetClip);
        slots[10] = reinterpret_cast<void *>(&list);
        slots[11] = reinterpret_cast<void *>(&fill);
        slots[12] = reinterpret_cast<void *>(&screen);
        slots[13] = reinterpret_cast<void *>(&setCrosshair);
    }

public:
    Sprites(Reader reader, int w, int h) : readFile(std::move(reader)) {
        if (!readFile || w <= 0 || h <= 0 || w > 4096 || h > 4096) throw "Invalid HUD sprite session";
        info.size = sizeof(Screen);
        info.width = w;
        info.height = h;
        info.fontHeight = 16;
        for (auto &v : info.charWidths) v = 8;
        buffer.resize(w * h);
        trace.reserve(4096);
        beginFrame();
    }
    Sprites(const Sprites &) = delete;
    Sprites &operator=(const Sprites &) = delete;
    ~Sprites() { if (current == this) current = nullptr; }
    void install(std::array<void *, 180> &slots) {
        bind(slots.data());
        slots[168] = reinterpret_cast<void *>(&setOverlays);
    }
    template<size_t n> void install(void *(&slots)[n]) {
        static_assert(n >= 14);
        bind(slots);
    }
    void fontMetrics(int fontHeight, const std::array<short, 256> &widths) {
        if (fontHeight <= 0 || fontHeight > 4096) throw "Invalid HUD font height";
        for (const auto v : widths) if (v < 0 || v > 4096) throw "Invalid HUD glyph width";
        info.fontHeight = fontHeight;
        std::copy(widths.begin(), widths.end(), info.charWidths);
    }
    void beginFrame(Pixel background = 0xff000000, double time = 0) {
        trace.clear();
        submitted = 0;
        changes = 0;
        seconds = std::isfinite(time) && time > 0 ? time : 0;
        clip = {0, info.width, 0, info.height};
        std::fill(buffer.begin(), buffer.end(), background | 0xff000000);
    }
    void putTextPixel(int x, int y, int r, int g, int b, unsigned alpha) {
        if (x < 0 || y < 0 || x >= info.width || y >= info.height) return;
        changes += compose(buffer[y*info.width+x], rgb(r,g,b,static_cast<int>(alpha)), true);
    }
    Pixel *scenePixels() { return buffer.data(); }
    // pfnSetCrosshair supplies a persistent sprite selection, independent of
    // SPR_Set and SPR_EnableScissor. A zero handle cancels it immediately.
    void drawCrosshair() {
        if (current != this || !crosshair.handle) return;
        const auto &r = crosshair.source;
        const int x = info.width / 2 - (r.right - r.left) / 2;
        const int y = info.height / 2 - (r.bottom - r.top) / 2;
        blit(13, crosshair.handle, 0, x, y, &r, crosshair.color, {0, info.width, 0, info.height});
        ++crosshairFrames;
    }
    void reportCrosshair() const {
        const auto &r = crosshair.source;
        std::printf("View: crosshair sets=%u clears=%u frames=%u path=%s src=%d,%d,%d,%d argb=%08x\n",
                    crosshairSets, crosshairClears, crosshairFrames, path(crosshair.handle),
                    r.left, r.top, r.right, r.bottom, static_cast<unsigned>(crosshair.color));
    }
    const std::vector<Pixel> &pixels() const { return buffer; }
    const std::vector<Call> &calls() const { return trace; }
    unsigned draws() const { return submitted; }
    std::uint64_t changedPixels() const { return changes; }
    unsigned missingAssets() const { return missing; }
    unsigned invalidRequests() const { return rejected; }
    size_t listEntries() const { return entries; }
    size_t loaded() const { return sheets.size(); }
    const char *path(int handle) const {
        return handle > 0 && static_cast<size_t>(handle) <= sheets.size() ?
            sheets[handle - 1].path.c_str() : "";
    }
    void report(size_t limit = 24) const {
        std::printf("HUD sprites: screen=%dx%d queries=%u entries=%u loads=%u sheets=%u missing=%u invalid=%u draws=%u changed=%llu\n",
            info.width, info.height, screenCalls, static_cast<unsigned>(entries), requests,
            static_cast<unsigned>(sheets.size()), missing, rejected, submitted, changes);
        for (const auto &c : trace) {
            if (!limit) break;
            --limit;
            std::printf("HUD draw: slot=%d path=%s frame=%d src=%d,%d,%d,%d dst=%d,%d argb=%08x changed=%u\n",
                c.slot, path(c.handle), c.frame, c.source.left, c.source.top, c.source.right, c.source.bottom,
                c.x, c.y, static_cast<unsigned>(c.color), c.changed);
        }
    }
};
} // namespace Client2012
