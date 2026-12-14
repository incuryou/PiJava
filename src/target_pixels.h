#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Synchronous transfer between MIDP's RGB + optional alpha and Java int[].
// Callers own the checked spans and finish all VM allocation before borrowing.
namespace target_pixels {
inline void pack_argb(const uint8_t* rgb,const uint8_t* alpha,uint8_t* words,size_t count) {
    size_t i=0;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ && (defined(__GNUC__) || defined(__clang__))
    // Convert the three color bytes in one load and byte-swap. The fourth
    // byte comes from the next pixel and is discarded; never overread a row.
    for(;i+1<count;++i) {
        uint32_t rgbx;
        std::memcpy(&rgbx,rgb+3*i,sizeof(rgbx));
        const uint32_t word=(uint32_t(alpha?alpha[i]:255)<<24)|(__builtin_bswap32(rgbx)>>8);
        std::memcpy(words+4*i,&word,sizeof(word));
    }
#endif
    for(;i<count;++i) {
        const uint32_t word=(uint32_t(alpha?alpha[i]:255)<<24)|(uint32_t(rgb[3*i])<<16)|
                            (uint32_t(rgb[3*i+1])<<8)|rgb[3*i+2];
        std::memcpy(words+4*i,&word,sizeof(word));
    }
}
inline void unpack_argb(const uint8_t* words,uint8_t* rgb,uint8_t* alpha,size_t count) {
    for(size_t i=0;i<count;++i) {
        uint32_t word;
        std::memcpy(&word,words+4*i,sizeof(word));
        rgb[3*i]=uint8_t(word>>16);
        rgb[3*i+1]=uint8_t(word>>8);
        rgb[3*i+2]=uint8_t(word);
        if(alpha)alpha[i]=uint8_t(word>>24);
    }
}
}
