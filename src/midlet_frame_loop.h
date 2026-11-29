#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct MidletFrameLoop {
    int anchor_cp=0,period_cp=0,count_cp=0,stop_cp=0,hold_cp=0,canvas_cp=0,sample_cp=0,draw_count_cp=0;
    bool valid() const {return anchor_cp>0;}
};

// The loop measures against a recurring tick, computes its update count, and
// always executes the short sleep before incrementing the tick anchor. Match
// the control flow through the update legs and exception handlers so no other
// path can enter the recognized draw/sleep tail.
template<class Call,class Constant,class Handlers>
MidletFrameLoop recognize_midlet_frame_loop(const std::vector<uint8_t>& code,Call call,Constant constant,
                                           const Handlers& handlers){
    static constexpr int operand=-1;
    static constexpr int16_t shape[]={
        // Initialize the update count and tick anchor, then check the stop flag.
        0x04,0xb3,operand,operand,0xb8,operand,operand,0xb3,operand,operand,0xb2,operand,operand,0x9a,0x01,0x2c,
        // Original update paths, including monitored input and exception cleanup.
        0xb2,operand,operand,0x99,0,0x0b,0x04,0xb3,operand,operand,0x03,0xb3,operand,operand,0xb2,operand,
        operand,0x99,0,7,0x03,0xb3,operand,operand,0xb2,operand,operand,0x59,0x4c,0xc2,0xb2,operand,
        operand,0x9e,0,0x46,0x03,0x3d,0x1c,0xb2,operand,operand,0xa2,0,0x35,0xb2,operand,operand,
        0x1c,0x2e,0x59,0xb3,operand,operand,0xab,0,0,0,0,0x23,0,0,0,2,
        0,0,0,1,0,0,0,0x1a,0,0,0,2,0,0,0,0x20,
        0xb8,operand,operand,0xa7,0,6,0xb8,operand,operand,0x84,2,1,0xa7,0xff,0xca,0x03,
        0xb3,operand,operand,0x04,0xb3,operand,operand,0x2b,0xc3,0xa7,0,8,0x4d,0x2b,0xc3,0x2c,
        0xbf,0xb2,operand,operand,0x9a,0,0x62,0xb2,operand,operand,0x9e,0,0x33,0xb2,operand,operand,
        0x99,0,0x2d,0xb2,operand,operand,0xab,0,0,0,0,0x23,0,0,0,2,
        0,0,0,1,0,0,0,0x1a,0,0,0,2,0,0,0,0x20,
        0xb8,operand,operand,0xa7,0,0x0a,0xb8,operand,operand,0xa7,0,4,0x57,0xb8,operand,operand,
        0xa7,0,0x1e,0x4c,0xbb,operand,operand,0x59,0xb7,operand,operand,0xb2,operand,operand,0xb6,operand,
        operand,0x2b,0xb6,operand,operand,0xb6,operand,operand,0xb6,operand,operand,0xb3,operand,operand,
        // One repaint and its synchronous service, both on the same static Canvas.
        0xb2,operand,operand,0x04,0x60,0xb3,operand,operand,0xb2,operand,operand,0xb6,operand,operand,0xb2,operand,
        operand,0xb6,operand,operand,
        // Calculate the update count. If early, use one and poll the original tick.
        0xb8,operand,operand,0x5c,0xb3,operand,operand,0xb2,operand,operand,0x65,0xb2,operand,operand,0x85,0x6d,
        0x88,0x59,0xb3,operand,operand,0x9d,0,0x16,0x04,0xb3,operand,operand,
        0xb8,operand,operand,0xb2,operand,operand,0x65,0xb2,operand,operand,0x85,0x94,0x9b,0xff,0xf4,0x14,
        operand,operand,0xb8,operand,operand,0xa7,0,4,0x57,
        // Sleep complete: advance the anchor by count * period, then loop or exit.
        0xb2,operand,operand,0xb2,operand,operand,0xb2,operand,operand,0x68,0x85,0x61,0xb3,operand,operand,0xa7,
        0xfe,0xd4,0xa7,0,8,0x59,0x4c,0xb6,operand,operand,0xb2,operand,operand,0xb6,operand,operand,0xb1,
    };
    if(code.size()!=sizeof(shape)/sizeof(*shape)||handlers.size()!=6)return {};
    for(std::size_t i=0;i<code.size();++i)if(shape[i]!=operand&&code[i]!=shape[i])return {};
    constexpr int geometry[][3]={{46,121,124},{124,127,124},{147,185,188},{189,192,195},{285,291,294},{10,313,316}};
    for(std::size_t i=0;i<handlers.size();++i){
        const auto& h=handlers[i];
        if(h.start!=geometry[i][0]||h.end!=geometry[i][1]||h.pc!=geometry[i][2])return {};
    }
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const int anchor=cp(7),period=cp(253),count=cp(1),canvas=cp(230);
    if(cp(249)!=anchor||cp(273)!=anchor||cp(295)!=anchor||cp(307)!=anchor||
       cp(277)!=period||cp(301)!=period||cp(260)!=count||cp(267)!=count||cp(298)!=count||
       cp(236)!=canvas||cp(222)!=cp(227)||cp(4)!=cp(242)||cp(4)!=cp(270)||constant(cp(285))!=20||
       !call(cp(4),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(233),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(239),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       !call(cp(288),"java/lang/Thread","sleep","(J)V"))return {};
    return {anchor,period,count,cp(10),cp(129),canvas,cp(246),cp(222)};
}
