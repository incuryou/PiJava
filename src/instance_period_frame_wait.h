#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

struct InstancePeriodWaitProof {
    int start=-1, finish=-1, service=-1, wait=-1;
    int thread_cp=0, elapsed_cp=0, period_cp=0;
    bool valid() const {return wait>=0;}
};

// Sample a Canvas-owned clock, run the original visible repaint and synchronous
// service, then wait for the remainder of an instance int period on that Canvas.
template<class Call,class Field,class Handlers,class Catch>
InstancePeriodWaitProof recognize_instance_period_wait(const std::vector<uint8_t>& code,Call call,
        Field field,const Handlers& handlers,Catch caught) {
    if(code.size()!=114||handlers.size()!=3)return {};
    constexpr int any=-1;
    auto matches=[&](int pc,std::initializer_list<int> bytes) {
        if(pc<0||std::size_t(pc)+bytes.size()>code.size())return false;
        for(int expected:bytes) {
            if(expected!=any&&code[pc]!=expected)return false;
            ++pc;
        }
        return true;
    };
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto target=[&](int pc){return pc+int16_t(cp(pc));};
    if(!matches(0,{0xb8,any,any,0x4c})||
       !call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;"))return {};
    const bool check_at_end=code[4]==0xa7;
    const int loop=check_at_end?7:12;
    const int identity=check_at_end?105:4;
    const int begin=loop+17, wait=begin+61;
    const int thread=cp(identity+2);
    if(!matches(identity,{0x2b,0x2a,0xb4,any,any,check_at_end?0xa5:0xa6})||
       !field(thread,"Ljava/lang/Thread;")||
       (check_at_end?(target(4)!=identity||target(identity+5)!=loop):target(identity+5)!=113)||
       !matches(loop,{0xb2,any,any,0x04,0x60,0x59,0xb3,any,any,0x9c,0,7,0x03,0xb3,any,any,0x2a})||
       cp(loop)!=cp(loop+6)||cp(loop)!=cp(loop+13))return {};
    if(!matches(begin,{
        0xb8,any,any,0xb5,any,any,0x2a,0xb6,any,any,0x99,0,11,
        0x2a,0xb6,any,any,0x2a,0xb6,any,any,
        0x2a,0xb8,any,any,0x2a,0xb4,any,any,0x65,0xb5,any,any,
        0x2a,0xb4,any,any,0x2a,0xb4,any,any,0x85,0x94,0x9c,0,31,
        0x2a,0x59,0x4d,0xc2,0x2a,0x2a,0xb4,any,any,0x85,0x2a,0xb4,any,any,0x65,
        0xb6,any,any,0x2c,0xc3,0xa7,any,any,0x4e,0x2c,0xc3,0x2d,0xbf,
        0xb8,any,any,0xa7,any,any,0x57,
    }))return {};
    const int normal_edge=wait+5, continuation=wait+16, caught_at=wait+19;
    const int normal_target=target(normal_edge);
    if(target(continuation)!=identity||
       (normal_target!=continuation&&normal_target!=identity)||
       !matches(113,{0xb1})||
       (!check_at_end&&(!matches(caught_at+1,{0xa7,any,any})||target(caught_at+1)!=identity)))return {};
    const auto& a=handlers[0];const auto& b=handlers[1];const auto& e=handlers[2];
    if(a.start!=wait-11||a.end!=normal_edge||a.pc!=wait+8||a.catch_cp||
       b.start!=wait+8||b.end!=wait+11||b.pc!=wait+8||b.catch_cp||
       e.start!=loop||e.end!=continuation||e.pc!=caught_at||!caught(e.catch_cp))return {};
    const int elapsed=cp(begin+3), period=cp(begin+38);
    if(!field(elapsed,"J")||!field(period,"I")||cp(begin+26)!=elapsed||cp(begin+30)!=elapsed||
       cp(begin+34)!=elapsed||cp(begin+57)!=elapsed||cp(begin+52)!=period||cp(begin+22)!=cp(begin)||
       !call(cp(begin),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(begin+7),"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(cp(begin+14),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(begin+18),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       !call(cp(wait),"java/lang/Object","wait","(J)V")||
       !call(cp(wait+13),"java/lang/Thread","yield","()V"))return {};
    return {begin,begin+22,begin+18,wait,thread,elapsed,period};
}
