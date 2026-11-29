#pragma once
#include "pure_wait_prover.h"
#include <array>
#include <cstdint>
#include <vector>

struct SerialPrepaintBinding {
    int anchor=0,phase=0,running=0,paused=0,canvas=0;
    bool valid() const {return anchor>0;}
};

// This callback queues its successor before requesting paint. Only the
// comparison at 53 can spend that successor's completed-paint credit.
template<class Call,class Field,class Constant,class Handlers,class Catch>
SerialPrepaintBinding recognize_serial_prepaint(const std::vector<uint8_t>& code,Call call,Field field,
        Constant constant,const Handlers& handlers,Catch caught) {
    constexpr int size=653,prelude_end=93,switch_pc=366,tail_pc=610,any=-1;
    constexpr int16_t prelude[]={
        0x2a,0x4c,0xb8,any,any,0x58,0x09,0x41,0xb8,any,any,0x2b,0xb4,any,any,0x65,
        0x14,any,any,0x94,0x9e,0,20,0xb8,any,any,0x2b,0xb4,any,any,0x65,0x14,
        any,any,0x61,0x14,any,any,0x65,0x41,0xb8,any,any,0x2b,0xb4,any,any,0x65,
        0x20,0x14,any,any,0x61,0x94,0x9c,0,9,0xb8,any,any,0xa7,0xff,0xec,0xb8,
        any,any,0x2b,0xb4,any,any,0x65,0x88,0x59,0xb3,any,any,0x10,125,0xa4,0,
        8,0x10,50,0xb3,any,any,0x2b,0xb8,any,any,0xb5,any,any,
    };
    constexpr int16_t tail[]={
        0xb8,any,any,0xb8,any,any,0xa7,0,4,0x57,0xb2,any,any,0x99,0,29,
        0xb2,any,any,0x02,0x9f,0,18,0x2a,0xb8,any,any,0x2a,0xb6,any,any,0xb2,
        any,any,0xb6,any,any,0xb1,0x2a,0xb6,any,any,0xb1,
    };
    static_assert(sizeof(prelude)/sizeof(*prelude)==prelude_end&&sizeof(tail)/sizeof(*tail)==size-tail_pc);
    if(code.size()!=size||handlers.size()!=2)return {};
    auto matches=[&](int pc,const auto& shape){
        for(int b:shape) {
            if(b!=any&&code[pc]!=b)return false;
            ++pc;
        }
        return true;
    };
    if(!matches(0,prelude)||!matches(tail_pc,tail))return {};
    const auto& inner=handlers[0];
    const auto& outer=handlers[1];
    if(inner.start!=176||inner.end!=214||inner.pc!=217||!caught(inner.catch_cp,"java/lang/Exception")||
       outer.start!=0||outer.end!=616||outer.pc!=619||!caught(outer.catch_cp,"java/lang/Throwable"))return {};
    std::array<bool,size> boundary{};
    for(int pc=0;pc<size;) {
        const int op=code[pc],len=pure_wait_detail::op_len(code,pc);
        if(len<=0||len>size-pc||(op==0xaa&&(pc!=switch_pc||len!=58))||
           op==0xa8||op==0xa9||op==0xab||op==0xc4||op==0xc8||op==0xc9)return {};
        boundary[pc]=true;
        pc+=len;
    }
    for(int pc:{176,214,217,616,619,switch_pc})if(!boundary[pc])return {};
    auto u32=[&](int pc){return uint32_t(code[pc])<<24|uint32_t(code[pc+1])<<16|uint32_t(code[pc+2])<<8|code[pc+3];};
    if(code[switch_pc]!=0xaa||code[367]||u32(368)!=610-switch_pc||u32(372)!=0||u32(376)!=10)return {};
    constexpr int targets[]={507,471,610,543,610,430,610,610,610,610,424};
    for(int i=0;i<11;++i)if(!boundary[targets[i]]||u32(380+4*i)!=uint32_t(targets[i]-switch_pc))return {};
    for(int pc=prelude_end;pc<tail_pc;++pc) {
        if(!boundary[pc]||(!pure_wait_detail::is_cond(code[pc])&&code[pc]!=0xa7))continue;
        const int dest=pc+pure_wait_detail::s2(code,pc);
        if(dest<prelude_end||dest>tail_pc||!boundary[dest])return {};
    }

    auto cp=[&](int pc){return pure_wait_detail::u2(code,pc);};
    const int anchor=field(cp(12),"J",false),phase=field(cp(626),"I",true);
    if(!anchor||!phase||code[344]!=0xb2||code[363]!=0xb2||field(cp(363),"I",true)!=phase||field(cp(73),"I",true)==phase||
       !field(cp(73),"I",true)||field(cp(83),"I",true)!=field(cp(73),"I",true))return {};
    for(int pc:{27,44,67,90})if(field(cp(pc),"J",false)!=anchor)return {};
    for(int pc:{2,8,23,40,63,87})if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
    for(int pc:{57,613})if(!call(cp(pc),"java/lang/Thread","yield","()V"))return {};
    constexpr auto canvas="javax/microedition/lcdui/Canvas";
    constexpr auto display="javax/microedition/lcdui/Display";
    if(constant(cp(16))!=25||cp(16)!=cp(35)||cp(16)!=cp(49)||constant(cp(31))!=5||
       !field(cp(620),"Z",true)||!field(cp(344),"Z",true)||field(cp(620),"Z",true)==field(cp(344),"Z",true)||
       !field(cp(641),"Ljavax/microedition/lcdui/Canvas;",true)||
       !call(cp(634),display,"getDisplay","(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;")||
       !call(cp(638),display,"callSerially","(Ljava/lang/Runnable;)V")||
       !call(cp(644),canvas,"repaint","()V"))return {};
    return {cp(12),cp(626),cp(620),cp(344),cp(641)};
}
