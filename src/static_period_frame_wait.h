#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

struct StaticPeriodFrameWaitProof {
    int start_clock_pc=-1,end_clock_pc=-1,start_local=-1;
    int repaint_pc=-1,service_pc=-1,wait_pc=-1;
    int elapsed_field_cp=0,period_field_cp=0,owner_thread_cp=0;
    bool valid() const {return wait_pc>=0;}
};

// The original runner draws synchronously, then waits on the same Canvas for
// the remainder of a static int period. Both clock reads stay in Java.
template<class Call,class Field,class Handlers,class Catch>
StaticPeriodFrameWaitProof recognize_static_period_frame_wait(const std::vector<uint8_t>& code,
    Call call,Field field,const Handlers& handlers,Catch caught) {
    const std::size_t size=code.size();
    if((size!=101&&size!=104&&size!=109)||handlers.size()!=3)return {};
    const bool has_update=size!=104;
    const bool has_visibility=size!=101;
    constexpr int operand=-1;
    auto matches=[&](int pc,std::initializer_list<int> bytes) {
        if(pc<0||std::size_t(pc)+bytes.size()>code.size())return false;
        for(int byte:bytes) {
            if(byte!=operand&&byte!=code[pc])return false;
            ++pc;
        }
        return true;
    };
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto target=[&](int pc) {
        const int offset=cp(pc);
        return pc+offset-(offset&0x8000?0x10000:0);
    };
    auto handler=[&](int index,int start,int end,int destination,const char* type) {
        const auto& h=handlers[index];
        return h.start==start&&h.end==end&&h.pc==destination&&
               (type?h.catch_cp>0&&caught(h.catch_cp,type):h.catch_cp==0);
    };
    auto same_field=[&](std::initializer_list<int> sites,const char* desc,bool is_static) {
        const auto key=field(cp(*sites.begin()),desc,is_static,true);
        if(!key)return false;
        for(int pc:sites)if(field(cp(pc),desc,is_static,true)!=key)return false;
        return true;
    };

    if(!matches(0,{0xb8,operand,operand,0x4c,0x2b,0x2a,0xb4,operand,operand,0xa6})||
       target(9)!=int(size)-1||!matches(12,{0xb8,operand,operand,0x41})||
       !call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !same_field({6},"Ljava/lang/Thread;",false))return {};
    int draw=16;
    if(has_update) {
        if(!matches(draw,{0x2a,0xb6,operand,operand})||!call(cp(draw+1),nullptr,nullptr,"()V"))return {};
        draw+=4;
    }
    if(has_visibility) {
        if(!matches(draw,{0x2a,0xb6,operand,operand,0x99,0x00,0x0b})||
           !call(cp(draw+1),"javax/microedition/lcdui/Displayable","isShown","()Z"))return {};
        draw+=7;
    }
    if(!matches(draw,{
        // this.repaint(); this.serviceRepaints(); this.elapsed = clock() - local2;
        0x2a,0xb6,operand,operand,0x2a,0xb6,operand,operand,0x2a,0xb8,operand,operand,0x20,0x65,
        0xb5,operand,operand,0x2a,0xb4,operand,operand,0xb2,operand,operand,0x85,0x94,0x9c,0x00,0x26,
        // synchronized(this) { this.wait((long) period - this.elapsed); }
        0x2a,0x59,0x3a,0x04,0xc2,0x2a,0xb2,operand,operand,0x85,0x2a,0xb4,operand,operand,0x65,
        0xb6,operand,operand,0x19,0x04,0xc3,0xa7,0x00,0x0b,0x3a,0x05,0x19,0x04,0xc3,0x19,0x05,
        // Rethrow after monitor release. Keep the original overtime yield.
        0xbf,0xa7,0x00,0x08,0x2b,0x57,0xb8,operand,operand,0xa7,
    }))return {};
    const int end_clock=draw+9;
    const int wait=end_clock+35;
    const int backedge=end_clock+60;
    const int exception=backedge+3;
    if(target(backedge)!=4||
       !handler(0,wait-10,wait+6,wait+9,nullptr)||
       !handler(1,wait+9,wait+14,wait+9,nullptr)||
       !handler(2,12,backedge,exception,"java/lang/Exception"))return {};
    if(size==109) {
        if(!matches(exception,{0x4d,0x2a,0x2c,0xb6,operand,operand,0xa7,0xff,0x9b,0xb1})||
           !call(cp(exception+3),nullptr,nullptr,"(Ljava/lang/Exception;)V"))return {};
    } else {
        if(!matches(exception,{0x4d,0x2c,0xb6,operand,operand,0xa7})||
           target(exception+5)!=4||code.back()!=0xb1||
           !call(cp(exception+2),"java/lang/Throwable","printStackTrace","()V"))return {};
    }

    const char* canvas="javax/microedition/lcdui/Canvas";
    if(!call(cp(12),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(end_clock),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(draw+1),canvas,"repaint","()V")||
       !call(cp(draw+5),canvas,"serviceRepaints","()V")||
       !same_field({end_clock+5,end_clock+9,end_clock+31},"J",false)||
       !same_field({end_clock+12,end_clock+26},"I",true)||
       !call(cp(wait),"java/lang/Object","wait","(J)V")||
       !call(cp(end_clock+57),"java/lang/Thread","yield","()V"))return {};

    StaticPeriodFrameWaitProof proof;
    proof.start_clock_pc=12;
    proof.end_clock_pc=end_clock;
    proof.start_local=2;
    proof.repaint_pc=draw+1;
    proof.service_pc=draw+5;
    proof.wait_pc=wait;
    proof.elapsed_field_cp=cp(end_clock+5);
    proof.period_field_cp=cp(end_clock+12);
    proof.owner_thread_cp=cp(6);
    return proof;
}
