#pragma once
#include <cstdint>
#include <vector>

struct ArrayAckBinding {
    int array=0, ack=0, period_index=-1, gate_index=-1;
    bool valid() const {return array>0;}
};

template<class Call,class Field,class Handlers,class Catch>
ArrayAckBinding recognize_array_ack(const std::vector<uint8_t>& code, Call call,Field field,
                                  const Handlers& handlers,Catch caught) {
    constexpr int any=-1;
    constexpr int16_t loop[]={
        0xb8,any,any,0x40,0xb8,any,any,0x5c,0x42,0x1f,0x65,0x2a,0xb4,any,any,0x10,any,0x2e,0x85,0x94,0x9b,0xff,0xf0,
        0xb8,any,any,0x40,0x2a,0xb4,any,any,0x10,any,0x2e,0x04,0xa0,0,11,
        0x2a,0xb4,any,any,0x10,any,0x03,0x4f,0x2a,0x04,0xb5,any,any,0x2a,0xb6,any,any,0xa7,0,11,
        0x09,0xb8,any,any,0xa7,0,4,0x57,0x2a,0xb4,any,any,0x04,0x9f,0xff,0xf3,0xa7,0xff,0xba,
    };
    constexpr int16_t entry[]={
        0x2a,0xb4,any,any,0x07,0x2e,0x9a,0,36,0x2a,0xb6,any,any,0x2a,0xb6,any,any,0x14,any,any,
        0xb8,any,any,0xa7,0,4,0x57,0x2a,0xb4,any,any,0x07,0x04,0x4f,0x2a,0x01,0xb5,any,any,0xb8,any,any,
    };
    if(code.size()!=119||handlers.size()!=2)return {};
    auto match=[&](int at,const auto& shape) {
        for(int b:shape){if(b!=any&&code[at]!=b)return false;++at;}
        return true;
    };
    if(!match(0,entry)||!match(42,loop))return {};
    if(handlers[0].start!=17||handlers[0].end!=23||handlers[0].pc!=26||!caught(handlers[0].catch_cp)||
       handlers[1].start!=100||handlers[1].end!=104||handlers[1].pc!=107||!caught(handlers[1].catch_cp))return {};
    auto cp=[&](int at){return int(code[at+1])<<8|code[at+2];};
    const int arr=cp(54),ack=cp(90);
    for(int p:{1,28,70,81})if(cp(p)!=arr)return {};
    if(!field(arr,"[I")||!field(ack,"I")||cp(109)!=ack||
       !call(cp(94),"javax/microedition/lcdui/Canvas","repaint","()V")||cp(10)!=cp(94)||
       !call(cp(101),"java/lang/Thread","sleep","(J)V")||cp(20)!=cp(101)||
       !call(cp(46),"java/lang/System","currentTimeMillis","()J")||cp(42)!=cp(46)||cp(65)!=cp(46))return {};
    const int period=code[58],gate=code[74];
    if(period>127||gate>127||gate!=code[85]||period==gate)return {};
    return {arr,ack,period,gate};
}
struct ArrayAckState {
    const void* method=nullptr;
    const void* paint=nullptr;
    int array_slot=-1,ack_slot=-1,period_index=-1,canvas=0,array=0,period=0,cap=0;
    uint32_t generation=0,array_generation=0;
    uint64_t request=0,draws=0,epoch=0;
    int64_t completed_us=0,anchor=0;
};
