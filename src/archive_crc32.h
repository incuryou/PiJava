#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

// Reflected IEEE CRC-32 for ZIP entries, PNG chunks, and menu icon records.
// The four 1 KiB slices are read-only and initialized at compile time. In
// particular the menu worker and VM need no lazy table initialization lock.
namespace archive_crc32 {
namespace detail {
constexpr auto make_table() {
    std::array<std::array<uint32_t,256>,4> table{};
    for (uint32_t i=0;i<256;++i) {
        uint32_t c=i;
        for (auto& slice:table) {
            for (int bit=0;bit<8;++bit) c=(c>>1)^(0xedb88320u&(0u-(c&1u)));
            slice[i]=c;
        }
    }
    return table;
}
inline constexpr auto table=make_table();
}
inline uint32_t compute(const uint8_t* p,std::size_t n) {
    const auto& t=detail::table;
    uint32_t c=0xffffffffu;
    while (n>=4) {
        // Bytes are ordered explicitly: no alignment, aliasing or endian assumption.
        const uint32_t v=c^uint32_t(p[0])^(uint32_t(p[1])<<8)^
                         (uint32_t(p[2])<<16)^(uint32_t(p[3])<<24);
        c=t[3][v&255u]^t[2][(v>>8)&255u]^t[1][(v>>16)&255u]^t[0][v>>24];
        p+=4;n-=4;
    }
    for (std::size_t i=0;i<n;++i) c=(c>>8)^t[0][(c^p[i])&255u];
    return ~c;
}
}
