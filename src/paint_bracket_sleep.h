#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct PaintBracketBinding {
    int running=0,paused=0,anchor=0;
    bool valid()const{return anchor>0;}
};
template<class Call,class Field,class Constant,class Handlers,class Catch>
PaintBracketBinding recognize_paint_bracket_loop(const std::vector<uint8_t>& code,Call call,Field field,
        Constant constant,const Handlers& handlers,Catch caught) {
    constexpr int any=-1;
    constexpr int16_t shape[]={
        0xb2,any,any,0x99,0,53,0xb2,any,any,0x99,0,12,0x14,any,any,0xb8,
        any,any,0xa7,0xff,0xee,0xb8,any,any,0xb3,any,any,0x2a,0xb6,any,any,0x14,
        any,any,0xb8,any,any,0xb2,any,any,0x65,0x65,0x5c,0x40,0x09,0x94,0x9e,0xff,
        0xd2,0x1f,0xb8,any,any,0xa7,0xff,0xcb,0xb2,any,any,0xc6,0,16,0xb2,any,
        any,0xb2,any,any,0xb6,any,any,0x01,0xb3,any,any,0xb2,any,any,0x04,0xb6,
        any,any,0xb2,any,any,0xb6,any,any,0xb1,0x59,0x4c,0xb6,any,any,0xb1,
    };
    if(code.size()!=sizeof(shape)/sizeof(*shape)||handlers.size()!=1)return {};
    for(std::size_t i=0;i<code.size();++i)if(shape[i]!=any&&shape[i]!=code[i])return {};
    auto cp=[&](int pc){return int(code[pc+1])<<8|code[pc+2];};
    const auto& h=handlers.front();
    if(h.start!=0||h.end!=88||h.pc!=89||!caught(h.catch_cp,"java/lang/Exception")||
       !field(cp(0),"Z")||!field(cp(6),"Z")||cp(0)==cp(6)||!field(cp(24),"J")||cp(24)!=cp(37)||
       !call(cp(21),"java/lang/System","currentTimeMillis","()J")||cp(21)!=cp(34)||
       !call(cp(28),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(50),"java/lang/Thread","sleep","(J)V")||cp(15)!=cp(50)||
       constant(cp(12))!=10||constant(cp(31))!=50)return {};
    return {cp(0),cp(6),cp(24)};
}

struct Method;
struct JavaThreadContext;
// A single synchronous invocation can contribute two ordinary timed waits.
// Any missing/repeated site or additional blocking event revokes the credit.
struct PaintBracketSleepReceipt {
    const Method* paint=nullptr;
    const JavaThreadContext* owner=nullptr;
    unsigned count=0,disruptions=0;
    bool complete()const{return paint&&count==2&&disruptions==4;}
    void disrupt(const JavaThreadContext* context) {
        if(context==owner&&disruptions<5)++disruptions;
    }
    bool expects(int pc)const{return count==0?pc==3:count==1&&pc==1113;}
};
