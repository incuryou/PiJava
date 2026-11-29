#pragma once
#include <algorithm>
#include <cstdint>
#include <string_view>
#include <vector>

struct FlushRepeatWaitProof {
    int flush_cp=0,before_cp=0,after_cp=0,publish_cp=0,anchor_cp=0;
    bool valid() const {return flush_cp!=0;}
};

// A submitted buffer followed by 10 ms sleeps and the same elapsed
// comparison against an 80 ms period. The clocks and publications still run.
template<class Call,class Constant,class Handlers,class Catch>
FlushRepeatWaitProof recognize_flush_repeat_wait(const std::vector<uint8_t>& code,int flags,
        Call call,Constant constant,const Handlers& handlers,Catch caught) {
    if(code.size()!=395||flags!=0x0011||handlers.size()!=3)return {};
    constexpr int16_t tail[]={
        0xb8,-1,-1,0x14,-1,-1,0xb8,-1,-1,0xa7,0x00,0x04,0x57,0xb8,-1,-1,
        0xb8,-1,-1,0xb8,-1,-1,0xc6,0x00,0x1d,0xb8,-1,-1,0xb8,-1,-1,0x65,
        0x09,0x94,0x9e,0x00,0x11,0xb8,-1,-1,0xb8,-1,-1,0x65,0x10,0x50,0x85,0x94,
        0x9b,0xff,0xd3,0xb8,-1,-1,0xb8,-1,-1,0xb8,-1,-1,0x99,0xfe,0xe5,
    };
    for(size_t i=0;i<sizeof(tail)/sizeof(*tail);++i)
        if(tail[i]>=0&&tail[i]!=code[312+i])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    if(!call(cp(318),"java/lang/Thread","sleep","(J)V")||
       !call(cp(325),"java/lang/System","currentTimeMillis","()J")||
       cp(363)!=cp(325)||cp(337)!=cp(349)||cp(340)!=cp(352)||cp(337)==cp(340)||
       constant(cp(315))!=10)return {};
    for(size_t i=0;i<2;++i)if(handlers[i].end>312||handlers[i].pc>=312)return {};
    const auto& h=handlers.back();
    if(h.start!=315||h.end!=321||h.pc!=324||!caught(h.catch_cp))return {};
    return {cp(312),cp(340),cp(337),cp(328),cp(366)};
}
