#pragma once
#include "game_icon_pixels.h"
#include "menu_io.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// One sequential packed cache: every game's 40x40 icon, display sidecars and
// speed SHA. Next boot is one fread; entries are kept only when jar size+mtime
// match the catalog collected at scan. Browse/page/scroll must not touch this
// file — load at start, save on exit / enter-game / idle after fill.
//
// R12: icon_status is Unloaded / Decoded / Absent. Unloaded counts as missing
// and must be filled. R11 (kVersion=1) packs, including the icons=0 ones that
// froze the library, are rejected as "version" and rebuilt.
namespace menu_pack {
constexpr uint32_t kMagic = 0x4B41504Du; // 'MPAK' little-endian
constexpr uint32_t kVersion = 2;
constexpr uint32_t kLegacyVersion = 1;
enum class IconStatus : uint8_t { Unloaded = 0, Decoded = 1, Absent = 2 };
constexpr size_t kIconPixels = game_icons::side * game_icons::side;
constexpr size_t kIconBytes = kIconPixels * 4;
constexpr size_t kShaLen = 64;

struct Identity {
    std::string path;
    uint64_t size = 0;
    int64_t mtime = 0;
};

struct Display {
    int rotation = 0, screen_state = 0, w = 240, h = 320;
    bool has_view = false;
    int bezel = 0, filter = 0, show_fps = 1;
};

struct Entry {
    Identity id;
    IconStatus icon_status = IconStatus::Unloaded;
    bool has_icon = false; // true iff Decoded and pixels are present
    std::array<uint32_t, kIconPixels> icon{};
    bool has_display = false;
    Display display{};
    bool has_speed = false;
    std::string speed_sha; // 64 lowercase hex, or empty
    void set_decoded() { icon_status = IconStatus::Decoded; has_icon = true; }
    void set_absent() { icon_status = IconStatus::Absent; has_icon = false; }
    void set_unloaded() { icon_status = IconStatus::Unloaded; has_icon = false; }
    bool icon_resolved() const {
        return icon_status == IconStatus::Decoded || icon_status == IconStatus::Absent || has_icon;
    }
};

struct File {
    std::vector<Entry> entries;
    size_t icon_bytes() const {
        size_t n = 0;
        for (const auto& e : entries) if (e.has_icon) n += kIconBytes;
        return n;
    }
    size_t memory_bytes() const {
        size_t n = 0;
        for (const auto& e : entries) {
            n += e.id.path.size() + e.speed_sha.size() + 64;
            if (e.has_icon) n += kIconBytes;
        }
        return n;
    }
};

inline bool identity_match(const Identity& a, const Identity& b) {
    return a.path == b.path && a.size == b.size && a.mtime == b.mtime;
}

inline Entry* find(File& f, const std::string& path) {
    for (auto& e : f.entries) if (e.id.path == path) return &e;
    return nullptr;
}

// Keep only entries whose path+size+mtime match the catalog (scan-time stats,
// no extra stat during this filter). O(N) hash lookup instead of O(N^2).
inline File filter_valid(const File& in, const std::vector<Identity>& catalog) {
    File out;
    if (in.entries.empty() || catalog.empty()) return out;
    std::unordered_map<std::string_view, const Identity*> by_path;
    by_path.reserve(catalog.size() * 2);
    for (const auto& c : catalog) by_path.emplace(c.path, &c);
    out.entries.reserve(std::min(in.entries.size(), catalog.size()));
    for (const auto& e : in.entries) {
        const auto it = by_path.find(e.id.path);
        if (it != by_path.end() && identity_match(e.id, *it->second)) out.entries.push_back(e);
    }
    return out;
}

// Catalog entries with no pack row, or a row whose icon was never loaded. O(N).
inline size_t missing_icons(const File& valid, const std::vector<Identity>& catalog) {
    if (catalog.empty()) return 0;
    std::unordered_map<std::string_view, const Entry*> by_path;
    by_path.reserve(valid.entries.size() * 2 + 1);
    for (const auto& x : valid.entries) by_path.emplace(x.id.path, &x);
    size_t n = 0;
    for (const auto& c : catalog) {
        const auto it = by_path.find(c.path);
        const Entry* e = (it != by_path.end() && identity_match(it->second->id, c)) ? it->second : nullptr;
        if (!e || !e->icon_resolved()) ++n;
    }
    return n;
}

inline size_t count_status(const File& f, IconStatus s) {
    size_t n = 0;
    for (const auto& e : f.entries) {
        const IconStatus st = e.has_icon ? IconStatus::Decoded : e.icon_status;
        if (st == s) ++n;
    }
    return n;
}

namespace detail {
// Keep bit 3 for older readers. Bit 4 marks absence confirmed by the current extractor.
constexpr uint32_t kCurrentAbsentFlags = 8u | 16u;
inline void put_u16(std::vector<uint8_t>& o, uint16_t v) {
    o.push_back(uint8_t(v)); o.push_back(uint8_t(v >> 8));
}
inline void put_u32(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i)));
}
inline void put_u64(std::vector<uint8_t>& o, uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(uint8_t(v >> (8 * i)));
}
inline bool get(const uint8_t*& p, const uint8_t* end, void* dst, size_t n) {
    if (size_t(end - p) < n) return false;
    std::memcpy(dst, p, n); p += n; return true;
}
inline bool get_u16(const uint8_t*& p, const uint8_t* end, uint16_t& v) {
    uint8_t b[2]; if (!get(p, end, b, 2)) return false;
    v = uint16_t(b[0] | (uint16_t(b[1]) << 8)); return true;
}
inline bool get_u32(const uint8_t*& p, const uint8_t* end, uint32_t& v) {
    uint8_t b[4]; if (!get(p, end, b, 4)) return false;
    v = uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
    return true;
}
inline bool get_u64(const uint8_t*& p, const uint8_t* end, uint64_t& v) {
    uint8_t b[8]; if (!get(p, end, b, 8)) return false;
    v = 0; for (int i = 0; i < 8; ++i) v |= uint64_t(b[i]) << (8 * i); return true;
}
}

inline bool save_bytes(const File& f, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(32 + f.entries.size() * (64 + kIconBytes));
    detail::put_u32(out, kMagic);
    detail::put_u32(out, kVersion);
    detail::put_u32(out, uint32_t(f.entries.size()));
    for (const auto& e : f.entries) {
        if (e.id.path.size() > 0xffff) return false;
        detail::put_u16(out, uint16_t(e.id.path.size()));
        out.insert(out.end(), e.id.path.begin(), e.id.path.end());
        detail::put_u64(out, e.id.size);
        detail::put_u64(out, uint64_t(e.id.mtime));
        const bool decoded = e.has_icon || e.icon_status == IconStatus::Decoded;
        const bool absent = !decoded && e.icon_status == IconStatus::Absent;
        const uint32_t flags = (decoded ? 1u : 0u) | (e.has_display ? 2u : 0u) |
            (e.has_speed ? 4u : 0u) | (absent ? detail::kCurrentAbsentFlags : 0u);
        detail::put_u32(out, flags);
        if (decoded) {
            const auto* pix = reinterpret_cast<const uint8_t*>(e.icon.data());
            out.insert(out.end(), pix, pix + kIconBytes);
        }
        if (e.has_display) {
            const int fields[] = {e.display.rotation, e.display.screen_state, e.display.w,
                e.display.h, e.display.has_view ? 1 : 0, e.display.bezel, e.display.filter,
                e.display.show_fps};
            for (int v : fields) detail::put_u32(out, uint32_t(v));
        }
        if (e.has_speed) {
            std::string sha = e.speed_sha;
            if (sha.size() > kShaLen) return false;
            sha.resize(kShaLen, '0');
            out.insert(out.end(), sha.begin(), sha.end());
        }
    }
    return true;
}

inline bool load_bytes(const uint8_t* data, size_t n, File& out, std::string* err=nullptr, size_t max_entries=16384) {
    out = {};
    const uint8_t* p = data;
    const uint8_t* end = data + n;
    uint32_t magic = 0, ver = 0, count = 0;
    auto fail = [&](const char* m) { if (err) *err = m; out = {}; return false; };
    if (!detail::get_u32(p, end, magic) || magic != kMagic) return fail("magic");
    if (!detail::get_u32(p, end, ver) || ver != kVersion) return fail("version"); // R11 v1 (incl. icons=0) rejected
    if (!detail::get_u32(p, end, count)) return fail("count");
    if (count > 16384 || count > max_entries) return fail("count_limit");
    out.entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        Entry e;
        uint16_t path_len = 0;
        if (!detail::get_u16(p, end, path_len)) return fail("path_len");
        if (size_t(end - p) < path_len) return fail("path");
        e.id.path.assign(reinterpret_cast<const char*>(p), path_len); p += path_len;
        uint64_t size = 0, mt = 0;
        if (!detail::get_u64(p, end, size) || !detail::get_u64(p, end, mt)) return fail("identity");
        e.id.size = size; e.id.mtime = int64_t(mt);
        uint32_t fl = 0;
        if (!detail::get_u32(p, end, fl)) return fail("flags");
        e.has_icon = (fl & 1u) != 0;
        e.has_display = (fl & 2u) != 0;
        e.has_speed = (fl & 4u) != 0;
        if (e.has_icon) e.icon_status = IconStatus::Decoded;
        else if ((fl & detail::kCurrentAbsentFlags) == detail::kCurrentAbsentFlags) e.icon_status = IconStatus::Absent;
        else e.icon_status = IconStatus::Unloaded;
        if (e.has_icon) {
            if (size_t(end - p) < kIconBytes) return fail("icon");
            std::memcpy(e.icon.data(), p, kIconBytes); p += kIconBytes;
        }
        if (e.has_display) {
            uint32_t f[8];
            for (int k = 0; k < 8; ++k) if (!detail::get_u32(p, end, f[k])) return fail("display");
            e.display.rotation = int(f[0]); e.display.screen_state = int(f[1]);
            e.display.w = int(f[2]); e.display.h = int(f[3]);
            e.display.has_view = f[4] != 0;
            e.display.bezel = int(f[5]); e.display.filter = int(f[6]); e.display.show_fps = int(f[7]);
        }
        if (e.has_speed) {
            if (size_t(end - p) < kShaLen) return fail("speed");
            e.speed_sha.assign(reinterpret_cast<const char*>(p), kShaLen); p += kShaLen;
        }
        out.entries.push_back(std::move(e));
    }
    return true;
}

inline bool save_path(const std::string& path, const File& f, int64_t now_ms=-1) {
    std::vector<uint8_t> bytes;
    if (!save_bytes(f, bytes)) return false;
    menu_io::note(menu_io::Source::Pack, 'o', 0, now_ms);
    const std::string tmp = path + ".tmp";
    std::FILE* fp = std::fopen(tmp.c_str(), "wb");
    if (!fp) return false;
    const size_t n = std::fwrite(bytes.data(), 1, bytes.size(), fp);
    const bool closed = std::fclose(fp) == 0;
    const bool ok = n == bytes.size() && closed;
    menu_io::note(menu_io::Source::Pack, 'w', n, now_ms);
    if (!ok) { std::remove(tmp.c_str()); return false; }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        // FAT may refuse replacement. Move the old complete cache aside only
        // for EEXIST; arbitrary IO failures must leave it untouched.
        const std::string previous = path + ".previous";
        if (errno != EEXIST || std::rename(path.c_str(), previous.c_str()) != 0) {
            std::remove(tmp.c_str()); return false;
        }
        if (std::rename(tmp.c_str(), path.c_str()) != 0) {
            std::rename(previous.c_str(), path.c_str());
            std::remove(tmp.c_str()); return false;
        }
    }
    std::remove((path + ".previous").c_str());
    return true;
}

inline bool load_path(const std::string& path, File& out, std::string* err=nullptr, int64_t now_ms=-1, size_t max_bytes=64 * 1024 * 1024, size_t max_entries=16384) {
    menu_io::note(menu_io::Source::Pack, 'o', 0, now_ms);
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp && errno == ENOENT) fp = std::fopen((path + ".previous").c_str(), "rb");
    if (!fp) { if (err) *err = "open"; return false; }
    if (std::fseek(fp, 0, SEEK_END) != 0) { std::fclose(fp); return false; }
    const long sz = std::ftell(fp);
    if (sz < 12 || static_cast<size_t>(sz) > max_bytes) { std::fclose(fp); if (err) *err = "size"; return false; }
    if (std::fseek(fp, 0, SEEK_SET) != 0) { std::fclose(fp); return false; }
    std::vector<uint8_t> bytes;
    bytes.resize(size_t(sz));
    const size_t n = std::fread(bytes.data(), 1, bytes.size(), fp);
    const bool closed = std::fclose(fp) == 0;
    const bool ok = n == bytes.size() && closed;
    menu_io::note(menu_io::Source::Pack, 'r', n, now_ms);
    if (!ok) { if (err) *err = "read"; return false; }
    return load_bytes(bytes.data(), bytes.size(), out, err, max_entries);
}

// Memory budget helper for the report / logs: 1573 icons ≈ 9.6 MiB, plus
// display (~32 B) and speed SHA (64 B) per game, plus paths.
inline size_t budget_bytes(size_t games, size_t path_avg=80) {
    return games * (kIconBytes + 32 + kShaLen + path_avg);
}
}
