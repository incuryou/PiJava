#pragma once
// ZIP end-record lookup for launcher metadata readers.
#include "menu_metadata_state.h"
#include "puff_init.h"
#include <algorithm>
#include <array>
#include <string_view>
#include <utility>
#include <vector>

namespace menu_jar {
inline constexpr size_t max_equivalent_members = 4;
inline uint32_t le16(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }
inline uint32_t le32(const uint8_t* p) { return le16(p) | (le16(p + 2) << 16); }

inline bool ascii_equal(std::string_view a, std::string_view b) {
    const auto lower = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](unsigned char x, unsigned char y) {
        return lower(x) == lower(y);
    });
}

inline uint32_t crc32(const uint8_t* data, size_t size) {
    uint32_t crc = ~0u;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

struct EndRecord {
    std::array<uint8_t, 22> bytes;
    long offset = 0;
};
enum class EndCheck { Signature, ExactComment };

inline bool find_end(menu_metadata::detail::File& file, long size, EndCheck check, EndRecord& end,
                     bool* has_signature = nullptr) {
    const long trailer = long(end.bytes.size());
    if (size < trailer) return false;
    const long last = size - trailer;
    auto matches = [check, has_signature](const uint8_t* record, long remaining) {
        if (le32(record) != 0x06054b50u) return false;
        if (has_signature) *has_signature = true;
        return check == EndCheck::Signature || le16(record + 20) == uint32_t(remaining);
    };

    // Most JARs have no comment. Read the fixed-size record before allocating
    // or fetching any of the optional 65,535-byte comment window.
    if (!file.seek(last, SEEK_SET) || !file.read(end.bytes.data(), end.bytes.size())) return false;
    if (matches(end.bytes.data(), 0)) {
        end.offset = last;
        return true;
    }

    const long prefix = std::min(last, 65535L);
    if (!prefix) return false;
    const long start = last - prefix;
    std::vector<uint8_t> tail(size_t(prefix) + end.bytes.size());
    if (!file.seek(start, SEEK_SET) || !file.read(tail.data(), size_t(prefix))) return false;
    std::copy(end.bytes.begin(), end.bytes.end(), tail.begin() + prefix);
    for (long pos = prefix - 1; pos >= 0; --pos) {
        const auto* record = tail.data() + pos;
        if (matches(record, prefix - pos)) {
            std::copy_n(record, end.bytes.size(), end.bytes.begin());
            end.offset = start + pos;
            return true;
        }
    }
    return false;
}

// The caller has validated the member extent, method and size budgets.
inline bool read_payload(menu_metadata::detail::File& file, uint32_t method, uint32_t compressed_size,
                         uint32_t size, uint32_t crc, std::vector<uint8_t>& out) {
    std::vector<uint8_t> compressed(compressed_size ? compressed_size : 1);
    if (!file.read(compressed.data(), compressed_size)) return false;
    if (method == 0) {
        if (compressed_size != size) return false;
        out = std::move(compressed);
    } else {
        out.assign(size ? size : 1, 0);
        unsigned long produced = out.size(), consumed = compressed_size;
        if (j2me_image::inflate_raw(out.data(), &produced, compressed.data(), &consumed) ||
            produced != size || consumed != compressed_size) return false;
    }
    out.resize(size);
    return crc32(out.data(), out.size()) == crc;
}

// A missing central directory does not erase complete early members. Inspect
// at most 128 local headers, seek past unrelated data, and require the target
// member's size and CRC to match. Repeated matches in the readable prefix
// must agree. Unknown-length entries end the fallback.
inline bool read_local_member(menu_metadata::detail::File& file, long size, std::string_view wanted,
                              size_t cap, bool ignore_case, std::vector<uint8_t>& out) {
    if (size < 30 || file.os_error) return false;
    const uint64_t file_size = uint64_t(size);
    uint64_t pos = 0;
    size_t matched = 0;
    for (unsigned count = 0; count < 128 && file_size - pos >= 30; ++count) {
        uint8_t header[30];
        if (!file.seek(long(pos), SEEK_SET) || !file.read(header, sizeof(header)) ||
            le32(header) != 0x04034b50u) break;
        const uint32_t flags = le16(header + 6), method = le16(header + 8);
        const uint32_t compressed = le32(header + 18), expanded = le32(header + 22);
        if ((flags & (1 | 8 | 64)) || compressed == 0xffffffffu || expanded == 0xffffffffu) break;
        const uint32_t names = le16(header + 26), extras = le16(header + 28);
        const uint64_t start = pos + sizeof(header) + names + extras;
        if (start > file_size || compressed > file_size - start) break;
        pos = start + compressed;
        if (names != wanted.size()) continue;
        std::string name(names, '\0');
        if (!file.read(name.data(), name.size())) return false;
        if (ignore_case ? !ascii_equal(name, wanted) : name != wanted) continue;
        if (++matched > max_equivalent_members || (method != 0 && method != 8) ||
            compressed > cap || expanded > cap) return false;
        std::vector<uint8_t> duplicate;
        auto& payload = matched > 1 ? duplicate : out;
        if ((extras && !file.seek(long(start), SEEK_SET)) ||
            !read_payload(file, method, compressed, expanded, le32(header + 14), payload)) return false;
        if (matched > 1 && duplicate != out) return false;
    }
    return matched != 0 && !file.os_error;
}
}
