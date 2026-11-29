#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

struct FlushRemainderSleep {
    int anchor_cp=0,canvas_cp=0;
};

struct FlushRemainderLayout {
    int anchor_pc,flush_pc,first_ms,period_ms;
    uint8_t first_catch,repeat_jump,catch_jump;
    int first_sleep_pc() const { return flush_pc+10; }
    int remainder_pc() const { return flush_pc+36; }
};

inline const FlushRemainderLayout* flush_remainder_layout(std::size_t size) {
    static constexpr FlushRemainderLayout twenty{15,161,10,20,0x57,0x3e,0x3a};
    static constexpr FlushRemainderLayout forty{16,155,20,40,0x4c,0x44,0x40};
    return size==268?&twenty:size==262?&forty:nullptr;
}

// The first wait follows a complete buffer submission. The second is the
// positive remainder of the same interval. The native clock still runs,
// and the caller requires a completed first sleep on the same frame.
template<class Handlers,class Clock,class Flush,class Sleep,class Constant,class Catch>
FlushRemainderSleep recognize_flush_remainder_sleep(const std::vector<uint8_t>& code,int flags,
        const Handlers& handlers,Clock clock,Flush flush,Sleep sleep,Constant constant,Catch caught) {
    constexpr int cp_byte=-1;
    const auto* layout=flush_remainder_layout(code.size());
    if(!layout||flags!=0x0011||handlers.size()!=3||code[12]!=0xb8||code[layout->anchor_pc]!=0xb3||
       (layout->anchor_pc==16&&code[15]!=0x5c))return {};
    const int16_t tail[]={
        0xb2,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,
        0x14,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0xa7,0,4,layout->first_catch,
        0x14,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x65,0x65,
        0x5c,0x40,0x09,0x94,0x9e,0,11,0x1f,0xb8,cp_byte,cp_byte,
        0xa7,0xff,layout->repeat_jump,0x57,0xa7,0xff,layout->catch_jump,
    };
    const int start=layout->flush_pc-3, first=layout->first_sleep_pc(), remainder=layout->remainder_pc();
    for(size_t i=0;i<std::size(tail);++i)
        if(tail[i]!=cp_byte&&tail[i]!=code[start+i])return {};
    const int geometry[][3]={{first-3,first+3,first+6},{remainder-1,remainder+3,remainder+6},
                            {remainder+17,remainder+23,remainder+26}};
    for(size_t i=0;i<std::size(geometry);++i) {
        const auto& h=handlers[i];
        if(h.start!=geometry[i][0]||h.end!=geometry[i][1]||h.pc!=geometry[i][2]||!caught(h.catch_cp))return {};
    }
    auto cp=[&](int pc){return int(code[pc+1])*256+code[pc+2];};
    if(cp(12)!=cp(first+10)||cp(layout->anchor_pc)!=cp(first+13)||cp(first)!=cp(remainder)||!clock(cp(12))||
       !flush(cp(layout->flush_pc))||!sleep(cp(first))||constant(cp(first-3))!=layout->first_ms||
       constant(cp(first+7))!=layout->period_ms)return {};
    if(layout->anchor_pc==16) {
        // A different Java state waits 500 ms without submitting a buffer.
        // Its branch and catch must stay disjoint from the paced waits.
        constexpr int16_t inactive[]={0xb2,cp_byte,cp_byte,5,0xa0,0xff,0x39,0x14,cp_byte,cp_byte,
                                      0xb8,cp_byte,cp_byte,0xa7,0,4,0x57};
        const int other=remainder+10;
        for(size_t i=0;i<std::size(inactive);++i)
            if(inactive[i]!=cp_byte&&inactive[i]!=code[other+i])return {};
        if(cp(other+10)!=cp(first)||constant(cp(other+7))!=500)return {};
    }
    return {cp(layout->anchor_pc),cp(start)};
}
