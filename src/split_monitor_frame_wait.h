#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

// The Canvas releases its update monitor, completes a synchronous paint,
// and reacquires the monitor only for the positive remainder. The separate
// overrun yield and both monitor cleanup paths retain their original behavior.
template<class Call,class Field,class Work,class Constant,class Handlers,class Catch>
bool recognize_split_monitor_frame_wait(const std::vector<uint8_t>& code,Call call,Field field,
        Work work,Constant constant,const Handlers& handlers,Catch caught) {
    constexpr int cp_byte=-1;
    constexpr int16_t shape[]={
        0xa7,0,95,0xb8,cp_byte,cp_byte,0x40,
        0x2a,0x59,0x4e,0xc2,0x2a,0xb4,cp_byte,cp_byte,0x9a,0,10,0x2a,
        0xb7,cp_byte,cp_byte,0xa7,0,7,0x2a,0xb7,cp_byte,cp_byte,0x2d,0xc3,
        0xa7,0,11,0x2d,0xc3,0xbf,0x59,0x4e,0xb6,cp_byte,cp_byte,
        0x2a,0xb6,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,
        0x1f,0x65,0x5c,0x42,0x14,cp_byte,cp_byte,0x94,0x9c,0,31,
        0x2a,0x59,0x3a,5,0xc2,0x2a,0x14,cp_byte,cp_byte,0x21,0x65,0xb6,cp_byte,cp_byte,
        0xa7,0,4,0x57,0x19,5,0xc3,0xa7,0,10,0x19,5,0xc3,0xbf,
        0xb8,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x99,0xff,0xa0,0xb1,
    };
    if(code.size()!=sizeof(shape)/sizeof(*shape)||handlers.size()!=6)return false;
    for(std::size_t i=0;i<code.size();++i)
        if(shape[i]!=cp_byte&&code[i]!=shape[i])return false;
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto handler=[&](int index,int start,int stop,int target,const char* type){
        const auto& h=handlers[index];
        return h.start==start&&h.end==stop&&h.pc==target&&
            (type?caught(h.catch_cp,type):!h.catch_cp);
    };
    const char* canvas="javax/microedition/lcdui/Canvas";
    return handler(0,11,31,34,nullptr)&&handler(1,34,36,34,nullptr)&&
        handler(2,7,37,37,"java/lang/RuntimeException")&&
        handler(3,69,78,81,"java/lang/InterruptedException")&&
        handler(4,69,85,88,nullptr)&&handler(5,88,91,88,nullptr)&&
        call(cp(3),"java/lang/System","currentTimeMillis","()J")&&cp(50)==cp(3)&&
        field(cp(12),"B")&&field(cp(96),"Z")&&work(cp(19))&&work(cp(26))&&cp(19)!=cp(26)&&
        call(cp(39),"java/lang/Throwable","printStackTrace","()V")&&
        call(cp(43),canvas,"repaint","()V")&&call(cp(47),canvas,"serviceRepaints","()V")&&
        call(cp(75),"java/lang/Object","wait","(J)V")&&call(cp(92),"java/lang/Thread","yield","()V")&&
        cp(57)==cp(70)&&constant(cp(57))==50;
}
