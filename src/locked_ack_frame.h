#pragma once
#include "pure_wait_prover.h"
#include <array>

struct LockedAckBinding {
    int anchor=0,elapsed=0,period=0,ack=0,run=0,scene=0;
    bool valid()const{return ack>0;}
};
template<class Call,class Field,class Handlers,class Catch>
LockedAckBinding recognize_locked_ack(const std::vector<uint8_t>& code,Call call,Field field,
        const Handlers& handlers,Catch caught) {
    constexpr int size=957,tail=875,any=-1;
    constexpr int16_t prefix[]={
        0x2a,0x59,0x4c,0xc2,0x2a,0xb8,any,any,0xb5,any,any,0x2a,0xb4,any,any,0x99,3,22,
    };
    constexpr int16_t suffix[]={
        0x2a,0x03,0xb5,any,any,0x2a,0xb6,any,any,0xa7,0,6,0xb8,any,any,0x2a,0xb4,any,any,0x99,0xff,0xf9,
        0x2a,0xb8,any,any,0x2a,0xb4,any,any,0x65,0xb5,any,any,0xa7,0,18,
        0xb8,any,any,0x2a,0xb8,any,any,0x2a,0xb4,any,any,0x65,0xb5,any,any,
        0x2a,0xb4,any,any,0x2a,0xb4,any,any,0x94,0x9b,0xff,0xe8,
        0x2b,0xc3,0xa7,0,8,0x4d,0x2b,0xc3,0x2c,0xbf,0x2a,0xb4,any,any,0x9a,0xfc,0x8d,0xb1,
    };
    static_assert(sizeof(suffix)/sizeof(*suffix)==size-tail);
    if(code.size()!=size||handlers.size()!=3)return {};
    auto match=[&](int pc,const auto& shape) {
        for(int b:shape){if(b!=any&&code[pc]!=b)return false;++pc;}
        return true;
    };
    if(!match(70,prefix)||!match(tail,suffix))return {};
    if(handlers[0].start!=57||handlers[0].end!=63||handlers[0].pc!=66||!caught(handlers[0].catch_cp)||
       handlers[1].start!=88||handlers[1].end!=839||handlers[1].pc!=842||!caught(handlers[1].catch_cp)||
       handlers[2].start!=74||handlers[2].end!=944||handlers[2].pc!=944||handlers[2].catch_cp)return {};
    std::array<bool,size> boundary{};
    for(int p=0;p<size;){
        const int op=code[p],n=pure_wait_detail::op_len(code,p);
        if(n<=0||n>size-p||op==0xa8||op==0xa9||op==0xc4||op==0xc8||op==0xc9)return {};
        boundary[p]=true;p+=n;
    }
    for(int pc:{57,63,66,70,74,88,839,842,875,944,949})if(!boundary[pc])return {};
    auto u32=[&](int p){return uint32_t(code[p])<<24|uint32_t(code[p+1])<<16|uint32_t(code[p+2])<<8|code[p+3];};
    for(int p=0;p<tail;++p) {
        if(!boundary[p])continue;
        auto edge=[&](int64_t d){
            return d>=0&&d<size&&boundary[d]&&(d<=tail||d==949)&&!(d>70&&d<88);
        };
        const int op=code[p];
        if((pure_wait_detail::is_cond(op)||op==0xa7)&&!edge(p+pure_wait_detail::s2(code,p)))return {};
        if(op==0xaa||op==0xab) {
            const int q=(p+4)&~3,end=p+pure_wait_detail::op_len(code,p);
            if(!edge(int64_t(p)+int32_t(u32(q))))return {};
            const int step=op==0xaa?4:8;
            for(int at=q+12;at<end;at+=step)if(!edge(int64_t(p)+int32_t(u32(at))))return {};
        }
    }
    auto cp=[&](int p){return pure_wait_detail::u2(code,p);};
    const int anchor=cp(78),elapsed=cp(906),period=cp(932),ack=cp(877);
    if(cp(902)!=anchor||cp(920)!=anchor||cp(924)!=elapsed||cp(928)!=elapsed||cp(891)!=ack||
       anchor==elapsed||anchor==period||elapsed==period||!field(anchor,"J")||!field(elapsed,"J")||
       !field(period,"J")||!field(ack,"I")||!field(cp(950),"Z")||!field(cp(82),"I")||
       !call(cp(881),"javax/microedition/lcdui/Canvas","repaint","()V"))return {};
    for(int p:{75,898,916})if(!call(cp(p),"java/lang/System","currentTimeMillis","()J"))return {};
    for(int p:{887,912})if(!call(cp(p),"java/lang/Thread","yield","()V"))return {};
    return {anchor,elapsed,period,ack,cp(950),cp(82)};
}

struct LockedAckFrame {
    const void* method=nullptr;
    const void* paint=nullptr;
    int canvas=0,cap=0,anchor=-1,elapsed=-1,period=-1,ack=-1,running=-1,scene=-1,visible=-1;
    uint32_t generation=0;
    uint64_t epoch=0,request=0,draws=0;
    int64_t start_ms=0,started_us=0,completed_us=0;
};
