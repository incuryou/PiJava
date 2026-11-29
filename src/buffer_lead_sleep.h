#pragma once
#include <cstdint>
#include <vector>

struct BufferLeadSleep {
    static constexpr int update_pc=89, update_sleep_pc=182, lead_pc=143, flush_pc=183;
    static constexpr int helper_sleep_pc=15, lead_ms=20;
};

namespace buffer_lead {
constexpr int cp_byte=-1;

template<std::size_t N>
bool matches(const std::vector<uint8_t>& code,int offset,const int16_t (&shape)[N]) {
    if(std::size_t(offset)+N>code.size())return false;
    for(std::size_t i=0;i<N;++i)
        if(shape[i]!=cp_byte&&shape[i]!=code[offset+i])return false;
    return true;
}
}

inline bool recognize_buffer_lead_loop(const std::vector<uint8_t>& code) {
    using namespace buffer_lead;
    // Constant pre-submission wait, live/visible test, GameCanvas buffer work,
    // and a complete flush before returning to the owning update loop.
    constexpr int16_t tail[]={
        0x10,20,0xb8,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x07,0xa0,0,4,0xb1,
        0x2a,0xb6,cp_byte,cp_byte,0x99,0,41,0x2a,0x2a,0xb4,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,
        0x2a,0x03,0xb5,cp_byte,cp_byte,0x2a,0x2a,0xb6,cp_byte,cp_byte,0xb7,cp_byte,cp_byte,
        0x2a,0xb6,cp_byte,cp_byte,0xa7,0,13,
    };
    constexpr int16_t update[]={0x2a,0xb7,cp_byte,cp_byte};
    constexpr int16_t back_edge[]={0xb2,cp_byte,cp_byte,0x07,0xa0,0xff,0x73};
    return code.size()==221&&matches(code,88,update)&&matches(code,141,tail)&&matches(code,202,back_edge)&&
        code[147]==code[203]&&code[148]==code[204]&&code[164]==code[172]&&code[165]==code[173];
}

inline bool recognize_buffer_lead_update(const std::vector<uint8_t>& code) {
    using namespace buffer_lead;
    constexpr int16_t division[]={0x2a,0xb4,cp_byte,cp_byte,0x10,8,0x6c,0xb8,cp_byte,cp_byte};
    return code.size()==260&&matches(code,175,division);
}

inline bool recognize_buffer_lead_helper(const std::vector<uint8_t>& code) {
    using namespace buffer_lead;
    constexpr int16_t helper[]={0x1a,0x9e,0,19,0x1a,0x10,50,0xa1,0,6,
                                0xb8,cp_byte,cp_byte,0x1a,0x85,0xb8,cp_byte,cp_byte,0xb1,0x57,0xb1};
    return code.size()==21&&matches(code,0,helper);
}
