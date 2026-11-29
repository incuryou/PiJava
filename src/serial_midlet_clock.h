#pragma once
#include "pure_wait_prover.h"
#include <array>
#include <cstdint>
#include <vector>

struct SerialMidletClockBinding {
    int anchor_cp=0,phase_cp=0,queue_cp=0,canvas_cp=0;
    int clock_pc=-1,repaint_pc=-1,serial_pc=-1,lead_slot=-1;
    int64_t period_ms=0;
    bool valid() const {return anchor_cp>0;}
};

template<class Call,class Field,class Constant,class Handlers>
SerialMidletClockBinding recognize_serial_midlet_clock(const std::vector<uint8_t>& code,Call call,Field field,
                                                       Constant constant,const Handlers& handlers) {
    constexpr int size=788,gate=52,gate_end=145,dispatch=428,publish=737;
    if(code.size()!=size||handlers.size()!=2)return {};
    constexpr int cp_byte=-1;
    static constexpr int16_t entry[]={0x04,0x3c,0x1b,0x99,0x03,0x10,0x03,0x3c};
    static constexpr int16_t timing[]={
        // Ordinary sample, zero lead, and the optional late lead.
        0x2a,0x4d,0xb8,cp_byte,cp_byte,0x58,0x09,0x42,0xb8,cp_byte,cp_byte,0x2c,0xb4,cp_byte,cp_byte,0x65,
        0x14,cp_byte,cp_byte,0x94,0x9e,0,20,0xb8,cp_byte,cp_byte,0x2c,0xb4,cp_byte,cp_byte,0x65,
        0x14,cp_byte,cp_byte,0x61,0x14,cp_byte,cp_byte,0x65,0x42,
        // while (now - anchor + lead < 30) yield();
        0xb8,cp_byte,cp_byte,0x2c,0xb4,cp_byte,cp_byte,0x65,0x21,0x14,cp_byte,cp_byte,0x61,0x94,0x9c,0,9,
        0xb8,cp_byte,cp_byte,0xa7,0xff,0xec,
        // Publish the original bounded elapsed time and resample the anchor.
        0xb8,cp_byte,cp_byte,0x2c,0xb4,cp_byte,cp_byte,0x65,0x88,0x59,0xb3,cp_byte,cp_byte,
        0x10,90,0xa4,0,8,0x10,90,0xb3,cp_byte,cp_byte,0x2c,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,
    };
    static constexpr int16_t update_exit[]={0xb8,cp_byte,cp_byte,0xa7,0,4,0x57};
    static constexpr int16_t publication[]={
        // Check the live loop flag and phase, request a repaint, and enqueue this Runnable.
        0xb2,cp_byte,cp_byte,0x99,0xfd,0x1e,0xb2,cp_byte,cp_byte,0x02,0x9f,0,0x23,
        0x04,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x99,0,0x0e,
        0x2a,0xb8,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,0xa7,0xfc,0xfc,
        0x04,0x3c,0xa7,0xfc,0xf7,0x04,0x3c,0xa7,0xfc,0xf2,0xb1,
    };
    static_assert(sizeof(timing)/sizeof(*timing)==gate_end-gate&&
                  sizeof(publication)/sizeof(*publication)==size-publish);
    auto matches=[&](int at,const auto& shape) {
        for(int byte:shape) {
            if(byte!=cp_byte&&code[at]!=byte)return false;
            ++at;
        }
        return true;
    };
    if(!matches(0,entry)||!matches(gate,timing)||!matches(690,update_exit)||!matches(publish,publication))return {};

    const auto& update_catch=handlers[0];
    const auto& loop_catch=handlers[1];
    if(update_catch.start!=228||update_catch.end!=266||update_catch.pc!=269||update_catch.catch_cp<=0||
       loop_catch.start!=8||loop_catch.end!=693||loop_catch.pc!=696||loop_catch.catch_cp<=0||
       loop_catch.catch_cp==update_catch.catch_cp)return {};

    // Decode the existing update body to exclude jumps into the middle of
    // either certified sequence. The update instructions themselves stay opaque.
    std::array<bool,size> boundary{};
    for(int pc=0;pc<size;) {
        const int op=code[pc],len=pure_wait_detail::op_len(code,pc);
        if(len<=0||len>size-pc||(op==0xaa&&(pc!=dispatch||len!=60))||
           op==0xa8||op==0xa9||op==0xab||op==0xc4||op==0xc8||op==0xc9)return {};
        boundary[pc]=true;
        pc+=len;
    }
    for(int pc:{8,15,gate,gate_end,228,266,269,425,dispatch,488,690,693,696,737})
        if(!boundary[pc])return {};
    auto u32=[&](int pc) {
        return uint32_t(code[pc])<<24|uint32_t(code[pc+1])<<16|uint32_t(code[pc+2])<<8|code[pc+3];
    };
    if(code[dispatch]!=0xaa||code[429]||code[430]||code[431]||
       u32(432)!=690-dispatch||u32(436)!=0||u32(440)!=10)return {};
    constexpr int states[]={571,535,690,623,690,494,690,690,690,690,488};
    for(int i=0;i<11;++i)
        if(!boundary[states[i]]||u32(444+4*i)!=uint32_t(states[i]-dispatch))return {};
    for(int pc=0;pc<size;++pc) {
        if(!boundary[pc]||(!pure_wait_detail::is_cond(code[pc])&&code[pc]!=0xa7))continue;
        const int dest=pc+pure_wait_detail::s2(code,pc);
        if(dest<0||dest>=size||!boundary[dest]||
           (pc>=8&&pc<gate&&(dest<8||dest>gate))||
           (pc>=gate_end&&pc<publish&&(dest<gate_end||dest>publish)))return {};
    }

    auto cp=[&](int pc){return pure_wait_detail::u2(code,pc);};
    const int anchor=field(cp(64),"J",false),phase=field(cp(743),"I",true),elapsed=field(cp(125),"I",true);
    const int queue=field(cp(751),"Z",true),live=field(cp(737),"Z",true);
    if(anchor<=0||phase<=0||elapsed<=0||phase==elapsed||queue<=0||live<=0||queue==live||
       field(cp(754),"Ljavax/microedition/lcdui/Canvas;",true)<=0||
       field(cp(135),"I",true)!=elapsed||field(cp(760),"Z",true)!=queue)return {};
    for(int pc:{79,96,119,142})
        if(field(cp(pc),"J",false)!=anchor)return {};
    for(int pc:{8,15,425})
        if(code[pc]!=0xb2||field(cp(pc),"I",true)!=phase)return {};
    for(int pc:{54,60,75,92,115,139})
        if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
    for(int pc:{109,690})
        if(!call(cp(pc),"java/lang/Thread","yield","()V"))return {};
    if(constant(cp(68))!=30||constant(cp(83))!=5||constant(cp(87))!=30||constant(cp(101))!=30||
       !call(cp(757),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(767),"javax/microedition/lcdui/Display","getDisplay",
             "(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;")||
       !call(cp(771),"javax/microedition/lcdui/Display","callSerially","(Ljava/lang/Runnable;)V"))return {};
    return {cp(64),cp(743),cp(751),cp(754),92,757,771,3,30};
}
