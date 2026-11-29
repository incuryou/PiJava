#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

struct AsyncHelperFrameWaitMember {
    int tag=0;
    std::string owner,name,desc;

    bool same(const AsyncHelperFrameWaitMember& other) const {
        return tag==other.tag&&owner==other.owner&&name==other.name&&desc==other.desc;
    }
};

struct AsyncHelperFrameWaitProof {
    static constexpr int loop_call_pc=179,repaint_pc=1,draw_call_pc=7,wait_pc=6;
    static constexpr int gameplay_mode=3,period_ms=100;
    int running_slot=-1,exit_slot=-1,mode_slot=-1;

    bool valid() const {return mode_slot>=0;}
};

// Member returns a symbolic CP reference. Field returns the one-based slot of a
// directly declared nonstatic field on canvas_owner with the supplied flags.
// The caller resolves both helper methods and verifies native Canvas dispatch.
template<class Method,class Member,class Field,class Catch>
AsyncHelperFrameWaitProof recognize_async_helper_frame_wait(const Method& loop,const Method& draw,
    const Method& monitor,std::string_view canvas_owner,std::string_view monitor_owner,
    Member member,Field field,Catch caught) {
    constexpr int cp=-1;
    // Complete bytecode with symbolic pool operands. In particular, case 3 is
    // the only switch edge to the update arm at 118, and its exit is the backedge.
    constexpr int16_t loop_code[]={
        0x2a,0x04,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x9a,0x01,0x7c,0x2a,0xb4,cp,cp,
        0x99,0xff,0xf5,0x2a,0xb6,cp,cp,0x9a,0x00,0x06,0xa7,0xff,0xeb,0x2a,0xb4,cp,
        cp,0xaa,0x00,0x00,0x00,0x00,0x01,0x61,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x09,
        0x00,0x00,0x00,0x37,0x00,0x00,0x00,0x40,0x00,0x00,0x01,0x61,0x00,0x00,0x00,0x55,
        0x00,0x00,0x01,0x61,0x00,0x00,0x00,0xcd,0x00,0x00,0x01,0x61,0x00,0x00,0x00,0x98,
        0x00,0x00,0x01,0x1c,0x00,0x00,0x01,0x1c,0x2a,0x10,0x64,0xb7,cp,cp,0xa7,0x01,
        0x24,0x2a,0xb4,cp,cp,0x04,0xb6,cp,cp,0x2a,0x10,0x0a,0xb7,cp,cp,0x2a,
        0xb7,cp,cp,0xa7,0x01,0x0f,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,
        cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,
        cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,
        cp,0x03,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb7,cp,cp,
        0x2a,0x10,0x64,0xb7,cp,cp,0xa7,0x00,0xcc,0x2a,0xb4,cp,cp,0xb6,cp,cp,
        0x2a,0xb4,cp,cp,0x03,0xb5,cp,cp,0x2a,0x11,0x01,0xf4,0xb7,cp,cp,0x2a,
        0xb4,cp,cp,0x9e,0x00,0x12,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0x06,0xb5,
        cp,cp,0xa7,0x00,0xa0,0x2a,0x10,0x09,0xb5,cp,cp,0xa7,0x00,0x97,0x2a,0xb4,
        cp,cp,0xb6,cp,cp,0x03,0x3c,0x1b,0x10,0x14,0xa2,0x00,0x18,0x2a,0xb4,cp,
        cp,0xb6,cp,cp,0x2a,0x10,0x64,0xb7,cp,cp,0x1b,0x04,0x60,0x91,0x3c,0xa7,
        0xff,0xe8,0x2a,0xb4,cp,cp,0x10,0x0a,0xa1,0x00,0x0c,0x2a,0x10,0x08,0xb5,cp,
        cp,0xa7,0x00,0x12,0x2a,0x59,0xb4,cp,cp,0x04,0x60,0xb5,cp,cp,0x2a,0x04,
        0xb5,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0xa7,0x00,0x48,0x2a,0xb4,cp,
        cp,0xb6,cp,cp,0x03,0x3c,0x1b,0x10,0x14,0xa2,0x00,0x18,0x2a,0xb4,cp,cp,
        0xb6,cp,cp,0x2a,0x10,0x64,0xb7,cp,cp,0x1b,0x04,0x60,0x91,0x3c,0xa7,0xff,
        0xe8,0x2a,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x99,0x00,0x10,0x2a,
        0xb6,cp,cp,0x12,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0x12,cp,0xb6,
        cp,cp,0xa7,0xfe,0x83,0xb1,
    };
    constexpr int16_t draw_code[]={0x2a,0xb6,cp,cp,0x1b,0x85,0x2a,0xb8,cp,cp,0xb1};
    constexpr int16_t monitor_code[]={0x2c,0x59,0x4e,0xc2,0x2c,0x1e,0xb6,cp,cp,0xa7,0x00,0x05,
        0x3a,0x04,0x2d,0xc3,0xa7,0x00,0x0a,0x3a,0x05,0x2d,0xc3,0x19,0x05,0xbf,0xb1};
    static_assert(sizeof(loop_code)/sizeof(*loop_code)==390);
    auto matches=[&](const std::vector<uint8_t>& code,const auto& shape) {
        const size_t size=sizeof(shape)/sizeof(*shape);
        if(code.size()!=size)return false;
        for(size_t i=0;i<size;++i)if(shape[i]!=cp&&code[i]!=shape[i])return false;
        return true;
    };
    if(canvas_owner.empty()||monitor_owner.empty()||canvas_owner==monitor_owner||
       loop.native||draw.native||monitor.native||
       loop.desc!="()V"||draw.desc!="(I)V"||monitor.desc!="(JLjava/lang/Object;)V"||
       loop.flags!=0x0001||draw.flags!=0x0002||monitor.flags!=0x0009||
       !loop.handlers.empty()||!draw.handlers.empty()||monitor.handlers.size()!=3||
       !matches(loop.code,loop_code)||!matches(draw.code,draw_code)||!matches(monitor.code,monitor_code))return {};
    auto operand=[](const Method& method,int pc){return (int(method.code[pc+1])<<8)|method.code[pc+2];};
    auto ref=[&](const Method& method,int pc){return member(method,operand(method,pc));};
    auto call=[&](const Method& method,int pc,std::string_view owner,std::string_view name,std::string_view desc) {
        const auto r=ref(method,pc);
        return r.tag==10&&r.owner==owner&&r.name==name&&r.desc==desc;
    };
    if(!call(loop,20,"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(draw,1,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(draw,7,monitor_owner,monitor.name,monitor.desc)||
       !call(monitor,6,"java/lang/Object","wait","(J)V"))return {};
    for(int site:{91,108,179,204,263,342})
        if(!call(loop,site,canvas_owner,draw.name,draw.desc))return {};
    const auto entry=ref(loop,173);
    if(entry.tag!=10||entry.owner!=canvas_owner||entry.desc!="()V"||entry.name==loop.name)return {};

    const int running=field(operand(loop,2),"Z",0x0002),exit=field(operand(loop,6),"Z",0x0002);
    const int mode=field(operand(loop,30),"B",0x0001);
    if(!running||!exit||running==exit||!mode||field(operand(loop,13),"Z",0x0002)!=running)return {};
    for(int site:{223,232,286,304})if(field(operand(loop,site),"B",0x0001)!=mode)return {};

    // The active arm uses the same typed service objects for its calls.
    const auto draw_state=ref(loop,126);
    const auto actor=ref(loop,154);
    if(!draw_state.same(ref(loop,158))||!actor.same(ref(loop,166)))return {};
    for(const auto sites:{std::initializer_list<int>{119,122}, {126,129}, {133,136},
                          {140,143}, {147,150}, {166,169}}) {
        const auto f=ref(loop,*sites.begin()),m=ref(loop,*(sites.begin()+1));
        if(f.tag!=9||f.owner!=canvas_owner||f.desc.size()<3||f.desc.front()!='L'||f.desc.back()!=';'||
           !field(operand(loop,*sites.begin()),f.desc.c_str(),0x0001)||
           m.tag!=10||m.owner!=f.desc.substr(1,f.desc.size()-2)||m.desc!="()V")return {};
    }
    const auto update=ref(loop,162);
    if(update.tag!=10||update.owner!=actor.desc.substr(1,actor.desc.size()-2)||update.desc.size()<7||
       update.desc.substr(0,2)!="(L"||update.desc.substr(update.desc.size()-4)!=";Z)V")return {};

    const auto& interrupted=monitor.handlers[0];
    const auto& release=monitor.handlers[1];
    const auto& cleanup=monitor.handlers[2];
    if(interrupted.start!=4||interrupted.end!=9||interrupted.pc!=12||
       !caught(monitor,interrupted.catch_cp,"java/lang/InterruptedException")||
       release.start!=4||release.end!=16||release.pc!=19||release.catch_cp||
       cleanup.start!=19||cleanup.end!=23||cleanup.pc!=19||cleanup.catch_cp)return {};
    return {running-1,exit-1,mode-1};
}
