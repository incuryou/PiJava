#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

inline bool stateful_timer_repaint_shape(const std::vector<uint8_t>& code) {
    constexpr int cp=-1;
    constexpr int16_t dispatch[]={0x2a,0xb4,cp,cp,0xaa,0,0,0,0,0,0x11,0xb9,0,0,0,0,0,0,0,1,0,0,0,0x18,0,0,0,0x23};
    constexpr int16_t game[]={0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4b,0xb4,cp,cp,0x9a,0x11,0x86};
    constexpr int16_t tail[]={0x2a,0xb6,cp,cp,0xb1};
    const auto matches=[&](const auto& shape,int start) {
        return std::equal(std::begin(shape),std::end(shape),code.begin()+start,
            [](int16_t expected,uint8_t actual){return expected==cp||expected==actual;});
    };
    return code.size()==4542&&matches(dispatch,0)&&matches(game,39)&&matches(tail,4537);
}
