#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

inline bool elapsed_repaint_poll_shape(const std::vector<uint8_t>& code) {
    constexpr int cp=-1;
    constexpr int16_t tail[]={
        0xb8,cp,cp,0xb3,cp,cp,0x2a,0xb6,cp,cp,
        0xb8,cp,cp,0xb2,cp,cp,0x65,0x14,cp,cp,0x94,0x9c,0xff,0x99,
        0xb8,cp,cp,0xa7,0xff,0xef,
    };
    return code.size()==211&&std::equal(std::begin(tail),std::end(tail),code.begin()+91,
        [](int16_t expected,uint8_t actual){return expected==cp||expected==actual;})&&
        code[92]==code[102]&&code[93]==code[103]&&code[95]==code[105]&&code[96]==code[106];
}

inline bool elapsed_repaint_poll_due(int cap,int64_t now,int64_t due,int64_t elapsed,int64_t period) {
    return (cap==60||cap==30)&&period==66&&elapsed>=8&&elapsed<period&&now>0&&due>=1000&&now>=due-1000;
}
