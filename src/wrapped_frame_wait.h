#pragma once
#include <cstdint>
#include <initializer_list>
#include <vector>

struct WrappedFrameWaitProof {
    int start_clock_cp=0,end_clock_cp=0,start_field_cp=0,elapsed_field_cp=0,period_field_cp=0;
    int phase_field_cp=0,lifecycle_field_cp=0,draw_helper_cp=0,thread_field_cp=0;
    int start_pc=-1,end_pc=-1,wait_pc=-1,repaint_pc=-1;
    bool valid() const {return start_pc>=0;}
};

template<class Call,class Field,class Constant,class Handlers,class Catch>
WrappedFrameWaitProof recognize_wrapped_frame_wait(const std::vector<uint8_t>& code,Call call,Field field,
                                                   Constant constant,const Handlers& handlers,Catch caught) {
    constexpr int cp_byte=-1;
    static constexpr int16_t sync[]={
        // Confirm the thread is still the original runner.
        0xb8,cp_byte,cp_byte,0x4c,0x2b,0x2a,0xb4,cp_byte,cp_byte,0xa6,0x00,0x6d,
        // Sample the start time through the wrapper and store it.
        0x2a,0x01,0x3a,0x04,0x09,0x37,0x05,0x01,0x3a,0x07,0x19,0x07,0x57,0xb8,cp_byte,
        cp_byte,0x37,0x05,0x16,0x05,0xb5,cp_byte,cp_byte,
        // Run the original update, then subtract the original start sample.
        0x2a,0xb7,cp_byte,cp_byte,0x2a,0x01,0x3a,0x04,0x09,0x37,0x05,0x01,0x3a,0x07,0x19,
        0x07,0x57,0xb8,cp_byte,cp_byte,0x37,0x05,0x16,0x05,0x2a,0xb4,cp_byte,cp_byte,0x65,0xb5,
        cp_byte,cp_byte,
        // Compare against 50, perform the original wait, and release the monitor.
        0x2a,0xb4,cp_byte,cp_byte,0x14,cp_byte,cp_byte,0x94,0x9c,0x00,0x1d,0x2a,0x59,0x4d,0xc2,
        0x2a,0x14,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x65,0xb6,cp_byte,cp_byte,0x2c,0xc3,0xa7,
        0x00,0x0b,0x4e,0x2c,0xc3,0x2d,0xbf,0xb8,cp_byte,cp_byte,0xa7,0xff,0x99,0x59,0x4d,
        0xb6,cp_byte,cp_byte,0xa7,0xff,0x91,0xb1,
    };
    static constexpr int16_t async[]={
        // Confirm the thread is still the original runner.
        0xb8,cp_byte,cp_byte,0x4c,0x2b,0x2a,0xb4,cp_byte,cp_byte,0xa6,0x00,0xea,
        // Sample the start time through the wrapper and keep it in local 2.
        0x01,0x3a,0x06,0x09,0x37,0x07,0x01,0x3a,0x09,0x19,0x09,0x57,0xb8,cp_byte,cp_byte,
        0x37,0x07,0x16,0x07,0x41,
        // Update the original Java state and request an asynchronous repaint.
        0xb2,cp_byte,cp_byte,0x9a,0x00,0x4a,0xb2,cp_byte,cp_byte,0x04,0x60,0xb3,cp_byte,cp_byte,0x2a,
        0xb4,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x9e,0x00,0x0b,0xb2,cp_byte,cp_byte,
        0x04,0x64,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x9e,0x00,0x0b,0xb2,cp_byte,cp_byte,0x04,
        0x64,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x9e,0x00,0x0b,0xb2,cp_byte,cp_byte,0x04,0x64,
        0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x9e,0x00,0x0b,0xb2,cp_byte,cp_byte,0x04,0x64,0xb3,
        cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,
        // Leave the lifecycle and platform-request paths intact.
        0xb2,cp_byte,cp_byte,0x04,0xa0,0x00,0x11,0x03,0xb3,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,
        0xb6,cp_byte,cp_byte,0xa7,0x00,0x2d,0xb2,cp_byte,cp_byte,0x05,0xa0,0x00,0x26,0x03,0xb3,
        cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x3a,0x05,0x3a,0x04,0x19,0x04,
        0x19,0x05,0xb6,cp_byte,cp_byte,0x57,0xa7,0x00,0x0c,0x57,0xb2,cp_byte,cp_byte,0x12,cp_byte,
        0xb6,cp_byte,cp_byte,
        // Sample elapsed time and compare it against the original static period.
        0x2a,0x01,0x3a,0x06,0x09,0x37,0x07,0x01,0x3a,0x09,0x19,0x09,0x57,0xb8,cp_byte,
        cp_byte,0x37,0x07,0x16,0x07,0x20,0x65,0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0xb2,
        cp_byte,cp_byte,0x85,0x94,0x9c,0x00,0x1e,0x2a,0x59,0x4d,0xc2,
        // Wait on this Canvas and retain the original cleanup and return.
        0x2a,0xb2,cp_byte,cp_byte,0x85,0x2a,0xb4,cp_byte,cp_byte,0x65,0xb6,cp_byte,cp_byte,0x2c,0xc3,
        0xa7,0xff,0x1c,0x4c,0x2c,0xc3,0x2b,0xbf,0xa7,0xff,0x14,0xb1,0x59,0x4d,0xb6,
        cp_byte,cp_byte,0xb1,
    };
    static_assert(sizeof(sync)/sizeof(*sync)==119&&sizeof(async)/sizeof(*async)==250);
    const bool synchronous=code.size()==119;
    if((!synchronous&&code.size()!=250)||handlers.size()!=(synchronous?3u:4u))return {};
    const auto* shape=synchronous?sync:async;
    for(std::size_t i=0;i<code.size();++i)
        if(shape[i]!=cp_byte&&shape[i]!=code[i])return {};

    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto handler=[&](int index,int start,int end,int target,const char* type) {
        const auto& h=handlers[index];
        return h.start==start&&h.end==end&&h.pc==target&&
               (type?h.catch_cp>0&&caught(h.catch_cp,type):h.catch_cp==0);
    };
    auto bind=[&](const char* desc,bool is_static,bool own,std::initializer_list<int> sites) {
        const auto key=field(cp(*sites.begin()),desc,is_static,own);
        if(!key)return false;
        for(int pc:sites)if(field(cp(pc),desc,is_static,own)!=key)return false;
        return true;
    };
    if(!call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !bind("Ljava/lang/Thread;",false,true,{6}))return {};

    WrappedFrameWaitProof proof;
    proof.thread_field_cp=cp(6);
    if(synchronous) {
        if(!handler(0,82,96,99,nullptr)||!handler(1,99,102,99,nullptr)||
           !handler(2,12,107,110,"java/lang/Exception")||
           !bind("J",false,true,{32,60,64,68,87})||
           constant(cp(71))!=50||constant(cp(83))!=50||
           !call(cp(91),"java/lang/Object","wait","(J)V")||
           !call(cp(104),"java/lang/Thread","yield","()V")||!cp(36))return {};
        proof.start_pc=25;proof.end_pc=52;proof.wait_pc=91;
        proof.start_field_cp=cp(32);proof.elapsed_field_cp=cp(64);proof.draw_helper_cp=cp(36);
    } else {
        if(!handler(0,156,164,167,"java/lang/Exception")||!handler(1,217,232,235,nullptr)||
           !handler(2,235,238,235,nullptr)||!handler(3,4,243,244,"java/lang/InterruptedException")||
           !bind("J",false,true,{198,202,223})||!bind("I",true,true,{32})||
           !bind("I",true,false,{113,121,134,142})||!bind("I",true,false,{205,218})||
           !bind("I",true,false,{38,43})||!bind("I",true,false,{53,59,64})||
           !bind("I",true,false,{67,73,78})||!bind("I",true,false,{81,87,92})||
           !bind("I",true,false,{95,101,106})||
           !call(cp(110),nullptr,"repaint","()V")||!call(cp(227),"java/lang/Object","wait","(J)V"))return {};
        proof.start_pc=24;proof.end_pc=189;proof.wait_pc=227;proof.repaint_pc=110;
        proof.elapsed_field_cp=cp(198);proof.period_field_cp=cp(205);
        proof.phase_field_cp=cp(32);proof.lifecycle_field_cp=cp(113);
    }
    // These raw references can be distinct entries for the same Java helper.
    // The caller resolves and certifies the wrapper before observing its clock.
    proof.start_clock_cp=cp(proof.start_pc);proof.end_clock_cp=cp(proof.end_pc);
    if(!proof.start_clock_cp||!proof.end_clock_cp)return {};
    return proof;
}
