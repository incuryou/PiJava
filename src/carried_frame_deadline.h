#pragma once
#include "compound_sleep.h"
#include <algorithm>
#include <initializer_list>

// The runner stores its scheduled frame end before sleeping. An optional tail
// may do Java work, but has no separate sleep, clock, or callback entry.
template<class Call,class Constant,class Length,class Handlers>
RecurringFrameWait recognize_carried_frame_deadline(const std::vector<uint8_t>& code,Call call,
        Constant constant,Length length,const Handlers& handlers) {
    if(code.size()<80||code.size()>1024||handlers.size()!=1)return {};
    const int n=int(code.size());
    constexpr int any=-1;
    auto match=[&](int pc,std::initializer_list<int> bytes){
        if(pc<0||std::size_t(pc)+bytes.size()>code.size())return false;
        for(int op:bytes){if(op!=any&&code[pc]!=op)return false;++pc;}
        return true;
    };
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto jump=[&](int pc){return pc+int16_t(cp(pc));};
    const int head=match(0,{0xa7,0,3})?3:0;
    if(!match(head,{
        0x2a,0xb4,any,any,0x09,0x94,0x9a,0,10,0x2a,0xb8,any,any,0xb5,any,any,
        0xb2,any,any,0x04,0x60,0xb3,any,any,
        0x2a,0xb4,any,any,0xb6,any,any,0xb8,any,any
    }))return {};
    const int clock=head+31, draw=head+24, anchor=cp(head+1);
    if(!anchor||cp(head+13)!=anchor||cp(head+16)!=cp(head+21)||cp(clock)!=cp(head+10)||
       !call(cp(clock),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(draw+4),"javax/microedition/lcdui/Canvas","repaint","()V")||
       (!match(clock+3,{0x5c,0x40})&&!match(clock+3,{0x40,0x1f})))return {};
    const int time=clock+5;
    if(!match(time,{
        0x2a,0xb4,any,any,0x65,0x42,0x2a,0x1f,0xb5,any,any,
        0x21,0x14,any,any,0x94,0x9c,any,any,0x14,any,any,0x21,0x65,0x37,5,
        0x2a,0x59,0xb4,any,any,0x16,5,0x61,0xb5,any,any
    })||cp(time+1)!=anchor||cp(time+8)!=anchor||cp(time+28)!=anchor||
       cp(time+34)!=anchor||cp(time+12)!=cp(time+19))return {};
    const int64_t period=constant(cp(time+12));
    if(period<8||period>120)return {};
    int cursor=time+37,thread=0;
    if(match(cursor,{0x2a,0xb4,any,any,0x57})) {
        thread=cp(cursor+1);
        if(!thread)return {};
        cursor+=5;
    }
    if(!match(cursor,{0x16,5,0xb8,any,any})||
       !call(cp(cursor+2),"java/lang/Thread","sleep","(J)V")||jump(time+16)!=cursor+5)return {};
    const int sleep=cursor+2, after=sleep+3;
    const auto& handler=handlers[0];
    if(handler.start!=draw||handler.end<after||handler.end>n-11||handler.pc!=handler.end+3||
       !match(handler.end,{0xa7,any,any})||
       (!match(handler.pc,{0x59,0x4c,0xb6,any,any})&&!match(handler.pc,{0x4c,0x2b,0xb6,any,any}))||
       !call(cp(handler.pc+2),"java/lang/Throwable","printStackTrace","()V")||
       !match(handler.pc+5,{0xa7,any,any}))return {};
    const int next=jump(handler.end);
    if(jump(handler.pc+5)!=next)return {};
    if(next==head){
        if(handler.pc+8!=n)return {};
    } else if(next!=handler.pc+8||next+3!=n||!match(next,{0xa7,any,any})||jump(next)!=head)return {};

    // Every ordinary exit from the post-sleep block goes through the known
    // backedge. Its exception handler likewise reaches the original entry.
    std::vector<int> boundaries,targets;
    for(int pc=after;pc<handler.end;) {
        const int len=length(code,std::size_t(pc));
        const auto op=code[pc];
        if(len<=0||len>handler.end-pc||op>=0xca||(op>=0xa8&&op<=0xb1)||
           (op>=0xb6&&op<=0xbb)||op==0xbf||op==0xc2||op==0xc3||op==0xc4||
           op==0xc8||op==0xc9)return {};
        // Elapsed and requested duration occupy long slots 3--6. Their
        // values may influence frame timing only, including on the tail.
        int slot=-1, width=1;
        if((op>=0x15&&op<=0x19)||op==0x84){
            slot=code[pc+1];
            width=(op==0x16||op==0x18)?2:1;
        } else if(op>=0x1a&&op<=0x2d){
            slot=(op-0x1a)%4;
            width=((op>=0x1e&&op<=0x21)||(op>=0x26&&op<=0x29))?2:1;
        }
        if(slot>=0&&slot<7&&slot+width>3)return {};
        boundaries.push_back(pc);
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7){
            if(len!=3)return {};
            targets.push_back(jump(pc));
        }
        pc+=len;
    }
    boundaries.push_back(handler.end);
    for(int target:targets)
        if(!std::binary_search(boundaries.begin(),boundaries.end(),target))return {};
    return {anchor,cp(draw+1),thread,period,sleep,draw,handler.pc,true,time+4};
}
