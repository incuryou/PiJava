#pragma once

#include <cstdint>
#include <initializer_list>
#include <vector>

struct AsyncCanvasFrameWaitProof {
    int repaint_pc=-1,end_pc=-1,wait_pc=-1;
    int start_field_cp=0,elapsed_field_cp=0,period_cp=0;
    int running_slot=-1,screen_slot=-1,phase_slot=-1,game_cp=0;
    int phase_cp[3]={};
    bool valid() const {return wait_pc>=0;}
};

// Certify the gameplay arm of a direct-clock asynchronous Canvas loop.
// Both compiler layouts leave an independent idle wait and a late drawing arm.
template<class Length,class Call,class Field,class Handlers,class Catch>
AsyncCanvasFrameWaitProof recognize_async_canvas_frame_wait(const std::vector<uint8_t>& code,
    uint16_t flags,Length length,Call call,Field field,const Handlers& handlers,Catch caught) {
    struct Layout {int size,draw,late,leave;};
    constexpr Layout layouts[]={{2951,1855,2777,2919},{4744,3520,4570,4712},
        {5480,4155,5260,5448},{5927,4602,5707,5895},{1977,654,1790,1942},{2023,654,1790,1988}};
    const int size=int(code.size());
    const Layout* layout=nullptr;
    for(const auto& candidate:layouts)if(candidate.size==size)layout=&candidate;
    if(!layout)return {};
    const bool wide_cleanup=layout->draw==654;
    if(flags!=(wide_cleanup?0x0001:0x0011)||handlers.size()!=(wide_cleanup?7u:8u))return {};

    constexpr int any=-1;
    auto matches=[&](int pc,std::initializer_list<int> bytes) {
        for(int byte:bytes) {
            if(byte!=any&&code[pc]!=byte)return false;
            ++pc;
        }
        return true;
    };
    auto u2=[&](int pc){return (int(code[pc])<<8)|code[pc+1];};
    auto cp=[&](int pc){return u2(pc+1);};
    auto target=[&](int pc){return pc+int16_t(cp(pc));};
    const int draw=layout->draw;
    const int guard=draw-30,idle=draw+(wide_cleanup?65:62),join=draw+(wide_cleanup?199:194);
    const int wait=draw+49;
    if(!matches(0,{0x2a,0xb4,any,any,0x99,any,any,
                   0x2a,0xb4,any,any,0xb2,any,any,0xa0,any,any,
                   0x2a,0xb8,any,any,0xb5,any,any})||
       target(4)!=layout->leave||target(14)!=layout->late||
       !matches(draw,{0x2a,0xb6,any,any,0x2a,0xb8,any,any,0xb5,any,any,
                      0x2a,0xb8,any,any,0x2a,0xb4,any,any,0x65,0xb5,any,any,
                      0x2a,0xb4,any,any,0xb2,any,any,0x85,0x94,0x9c,any,any,
                      0x2a,0x59,0x4c,0xc2,0x2a,0xb2,any,any,0x85,0x2a,0xb4,any,any,0x65,
                      0xb6,any,any,0x2b,0xc3,0xa7,any,any})||
       target(draw+32)!=join||target(draw+54)!=(wide_cleanup?draw+62:join)||
       !matches(draw+57,{wide_cleanup?0x4e:0x4d,0x2b,0xc3,wide_cleanup?0x2d:0x2c,0xbf})||
       (wide_cleanup&&(!matches(draw+62,{0xa7,any,any})||target(draw+62)!=join)))return {};

    const auto clock="java/lang/System";
    for(int pc:{18,draw+5,draw+12})if(!call(cp(pc),clock,"currentTimeMillis","()J"))return {};
    if(!call(cp(draw+1),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(wait),"java/lang/Object","wait","(J)V"))return {};
    const uint16_t owner_flags=wide_cleanup?1:2, static_flags=wide_cleanup?9:10;
    const int running=field(cp(1),"Z",owner_flags),screen=field(cp(8),"I",owner_flags);
    const int start=field(cp(21),"J",2),last=field(cp(draw+8),"J",2),elapsed=field(cp(draw+20),"J",2);
    const int period=field(cp(draw+27),"I",static_flags);
    if(!running||!screen||!field(cp(11),"I",static_flags)||!start||!last||!elapsed||
       start==last||start==elapsed||last==elapsed||!period||
       field(cp(draw+16),"J",2)!=start||field(cp(draw+24),"J",2)!=elapsed||
       field(cp(draw+45),"J",2)!=elapsed||field(cp(draw+40),"I",static_flags)!=period)return {};

    AsyncCanvasFrameWaitProof proof;
    const int phase=field(cp(guard+1),"I",1);
    if(!phase||screen==phase)return {};
    for(int n=0;n<3;++n) {
        const int pc=guard+10*n;
        if(!matches(pc,{0x2a,0xb4,any,any,0xb2,any,any,n==2?0xa0:0x9f,any,any})||
           target(pc+7)!=(n==2?idle:draw)||field(cp(pc+1),"I",1)!=phase||
           !field(cp(pc+4),"I",n==2&&!wide_cleanup?10:25))return {};
        proof.phase_cp[n]=cp(pc+4);
    }

    const auto& release=handlers[wide_cleanup?0:1];
    const auto& cleanup=handlers[wide_cleanup?1:2];
    const auto& outer=handlers.back();
    if(release.start!=draw+39||release.end!=draw+54||release.pc!=draw+57||release.catch_cp||
       cleanup.start!=draw+57||cleanup.end!=draw+60||cleanup.pc!=draw+57||cleanup.catch_cp||
       outer.start!=0||outer.end!=layout->leave||outer.pc!=layout->leave+(wide_cleanup?3:1)||
       !caught(outer.catch_cp,"java/lang/Exception"))return {};
    for(const auto& h:handlers)if(&h!=&release&&&h!=&cleanup&&&h!=&outer&&
        (h.start<idle&&h.end>guard))return {};

    // Decode the method before proving that neither the other arm nor an
    // exception handler can enter the certified arm past its start sample.
    std::vector<int> widths(size);
    for(int pc=0;pc<size;) {
        const int n=length(code,pc);
        if(n<=0||n>size-pc)return {};
        widths[pc]=n;pc+=n;
    }
    auto legal_target=[&](int pc,int64_t to) {
        return to>=0&&to<size&&widths[size_t(to)]&&
            !(to>guard&&to<idle&&(pc<guard||pc>=idle))&&
            !(to>17&&to<layout->late&&(pc<17||pc>=layout->late));
    };
    for(const auto& h:handlers)if(!legal_target(h.start,h.pc))return {};
    auto i32=[&](int pc){return int32_t((uint32_t(u2(pc))<<16)|uint32_t(u2(pc+2)));};
    for(int pc=0;pc<size;pc+=widths[pc]) {
        const int op=code[pc];
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(!legal_target(pc,target(pc)))return {};
        } else if(op==0xaa||op==0xab) {
            int first=(pc+4)&~3;
            const int stop=pc+widths[pc];
            const int head=op==0xaa?12:8,stride=op==0xaa?4:8;
            if(first>stop-head||!legal_target(pc,int64_t(pc)+i32(first)))return {};
            const int64_t count=op==0xaa?int64_t(i32(first+8))-i32(first+4)+1:i32(first+4);
            first+=head;
            if(count<0||count!=(stop-first)/stride||(stop-first)%stride)return {};
            for(int i=0;i<count;++i)
                if(!legal_target(pc,int64_t(pc)+i32(first+i*stride+stride-4)))return {};
        } else if(op==0xa8||op==0xa9||op==0xc8||op==0xc9) return {};
        if(op==0xb5&&field(cp(pc),"J",2)==start&&pc!=21&&pc!=layout->late+14)return {};
    }
    if(!widths[guard]||!widths[draw]||!widths[wait]||!widths[layout->leave])return {};

    proof.repaint_pc=draw+1;proof.end_pc=draw+12;proof.wait_pc=wait;
    proof.start_field_cp=cp(21);proof.elapsed_field_cp=cp(draw+20);proof.period_cp=cp(draw+27);
    proof.running_slot=running-1;proof.screen_slot=screen-1;proof.phase_slot=phase-1;proof.game_cp=cp(11);
    return proof;
}
