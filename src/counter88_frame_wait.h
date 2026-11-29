#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <vector>

struct Counter88FrameWaitProof {
    int start_clock_pc=-1,end_clock_pc=-1;
    int repaint_pc=-1,service_pc=-1,wait_pc=-1;
    int start_field_cp=0,elapsed_field_cp=0,owner_thread_cp=0,period_field_cp=0,counter_field_cp=0;
    bool valid() const {return wait_pc>=0;}
};

// The field callback checks the descriptor, exact flags and ownership. It
// returns a nonzero identity for a resolved field, including its declaring class.
// A field passed with own=false must be declared on a different class.
template<class Call,class Field,class Handlers,class Catch>
Counter88FrameWaitProof recognize_counter88_frame_wait(const std::vector<uint8_t>& code,
    Call call,Field field,const Handlers& handlers,Catch caught) {
    constexpr int any=-1;
    constexpr int shape[]={
        // Cache the current thread and return if this Canvas has another runner.
        0xb8,any,any,0x4c,0x2b,0x2a,0xb4,any,any,0xa6,0x00,0x66,
        // Increment the external static counter and reset a negative result.
        0xb2,any,any,0x04,0x60,0x59,0xb3,any,any,0x9c,0x00,0x07,0x03,0xb3,any,any,
        // Save the start clock to the instance field and draw when shown.
        0x2a,0xb8,any,any,0xb5,any,any,0x2a,0xb6,any,any,0x99,0x00,0x0b,
        0x2a,0xb6,any,any,0x2a,0xb6,any,any,
        // Save the elapsed time back to the same field.
        0x2a,0xb8,any,any,0x2a,0xb4,any,any,0x65,0xb5,any,any,
        // Go to yield if the elapsed time has reached the current period.
        0x2a,0xb4,any,any,0xb2,any,any,0x85,0x94,0x9c,0x00,0x1e,
        // Wait for the remainder with the Canvas monitor held.
        0x2a,0x59,0x4d,0xc2,0x2a,0xb2,any,any,0x85,0x2a,0xb4,any,any,0x65,
        0xb6,any,any,0x2c,0xc3,0xa7,any,any,
        // Release the monitor before rethrowing, then preserve the Java backedges.
        0x4e,0x2c,0xc3,0x2d,0xbf,0xb8,any,any,0xa7,0xff,0x9c,0x57,0xa7,0xff,0x98,0xb1,
    };
    if(code.size()!=std::size(shape)||handlers.size()!=3)return {};
    for(std::size_t i=0;i<std::size(shape);++i) {
        if(shape[i]!=any&&code[i]!=shape[i])return {};
    }
    auto operand=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    // A normal wake reaches the runner check directly or through the loop backedge.
    const int normal_return=operand(93);
    if(normal_return!=0x000b&&normal_return!=0xffa7)return {};

    auto handler=[&](int index,int start,int end,int destination,const char* type) {
        const auto& h=handlers[index];
        return h.start==start&&h.end==end&&h.pc==destination&&
            (type?h.catch_cp>0&&caught(h.catch_cp,type):h.catch_cp==0);
    };
    if(!handler(0,78,93,96,nullptr)||!handler(1,96,99,96,nullptr)||
       !handler(2,12,104,107,"java/lang/Exception"))return {};

    const char* canvas="javax/microedition/lcdui/Canvas";
    if(!call(operand(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !call(operand(29),"java/lang/System","currentTimeMillis","()J")||
       !call(operand(36),"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(operand(43),canvas,"repaint","()V")||
       !call(operand(47),canvas,"serviceRepaints","()V")||
       !call(operand(51),"java/lang/System","currentTimeMillis","()J")||
       !call(operand(88),"java/lang/Object","wait","(J)V")||
       !call(operand(101),"java/lang/Thread","yield","()V"))return {};

    auto same_field=[&](std::initializer_list<int> sites,const char* desc,uint16_t flags,bool own) -> uint64_t {
        const uint64_t key=field(operand(*sites.begin()),desc,flags,own);
        if(!key)return 0;
        for(auto site=sites.begin()+1;site!=sites.end();++site) {
            if(uint64_t(field(operand(*site),desc,flags,own))!=key)return 0;
        }
        return key;
    };
    const auto period=same_field({66,79},"I",0x0009,true);
    const auto counter=same_field({12,18,25},"I",0x0009,false);
    if(!period||!counter||period==counter||
       !field(operand(6),"Ljava/lang/Thread;",0x0042,true)||
       !same_field({32,55,59,63,84},"J",0x0001,true))return {};

    Counter88FrameWaitProof proof;
    proof.start_clock_pc=29;
    proof.end_clock_pc=51;
    proof.repaint_pc=43;
    proof.service_pc=47;
    proof.wait_pc=88;
    proof.start_field_cp=operand(32);
    proof.elapsed_field_cp=operand(59);
    proof.owner_thread_cp=operand(6);
    proof.period_field_cp=operand(66);
    proof.counter_field_cp=operand(12);
    return proof;
}
