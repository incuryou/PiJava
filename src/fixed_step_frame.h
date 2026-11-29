#pragma once
#include <cstdint>
#include <vector>

struct FixedStepLoop {
    int active_cp=0, accumulator_cp=0, helper_pc=-1, clock_store_pc=-1;
    int repaint_pc=-1, service_pc=-1, sleep_pc=-1, step_ms=0, sleep_ms=0;
};

struct FixedStepBinding {
    FixedStepLoop loop;
    int scanned_sleep=-1, anchor_slot=-1, accumulator_slot=-1, active_slot=-1;
};

struct FixedStepPaint {
    const void* method=nullptr;
    uint64_t draw=0;
    int service_pc=-1;
    bool clean=false;
};

struct SynchronousMovementSleep {
    const void* method=nullptr;
    int canvas=0;
    uint32_t generation=0;
    uint64_t epoch=0,draw=0,request=0;
    int64_t clock_epoch=0,wake_us=0;
};

// The outer loop adds elapsed time, executes fixed updates until the remainder
// is below a step, and only then repaints and sleeps. Offsets follow the actual
// branch targets, so the update's body may be inlined or called as a method.
template<class Call,class Constant,class Handlers,class Catch>
FixedStepLoop recognize_fixed_step_loop(const std::vector<uint8_t>& code,int sleep,int64_t delay,
                                       Call call,Constant constant,const Handlers& handlers,Catch caught){
    const int size=int(code.size());
    auto op=[&](int pc,int value){return pc>=0&&pc<size&&code[pc]==value;};
    auto cp=[&](int pc){return pc>=0&&pc+2<size?(int(code[pc+1])<<8)|code[pc+2]:0;};
    auto branch=[&](int pc,int opcode){return op(pc,opcode)&&pc+2<size?pc+int16_t(cp(pc)):-1;};
    auto field=[&](int pc,int opcode,int slot){return slot>0&&op(pc,opcode)&&cp(pc)==slot;};
    auto invoke=[&](int pc,int opcode,const char* owner,const char* name,const char* desc){
        return op(pc,opcode)&&call(cp(pc),owner,name,desc);
    };
    auto handler=[&](int start,int end,int pc,bool paint){
        for(const auto& h:handlers)if(h.start==start&&h.end==end&&h.pc==pc&&caught(h.catch_cp,paint))return true;
        return false;
    };
    auto trace=[&](int pc){return op(pc,0x59)&&op(pc+1,0x4c)&&
        invoke(pc+2,0xb6,"java/lang/Throwable","printStackTrace","()V");};

    const int tail=sleep-3,loop=branch(sleep+3,0xa7);
    if(delay<=0||!op(tail,0x14)||constant(cp(tail))!=delay||
       !invoke(sleep,0xb8,"java/lang/Thread","sleep","(J)V")||loop<0||loop+40>=tail||
       !handler(tail,sleep+3,sleep+6,false)||!trace(sleep+6)||branch(sleep+11,0xa7)!=loop)return {};
    const int active=cp(loop),dirty=cp(loop+7),acc=cp(loop+10);
    const int exit=branch(loop+3,0x99);
    if(exit<sleep+14||exit>=size||!field(loop,0xb2,active)||!op(loop+6,0x03)||!field(loop+7,0xb3,dirty)||
       !field(loop+10,0xb2,acc)||active==dirty||!op(loop+13,0x85))return {};
    const bool receiver=op(loop+14,0x2a);
    const int helper=loop+(receiver?15:14),store=helper+5,compare=store+3;
    if(!(op(helper,0xb8)||(receiver&&op(helper,0xb6)))||!op(helper+3,0x61)||!op(helper+4,0x88)||
       !field(store,0xb3,acc)||!field(compare,0xb2,acc)||!op(compare+3,0x10))return {};
    const int step=code[compare+4],draw=branch(compare+5,0xa1);
    if(step<34||step>120||delay>=step||draw<=compare+18||draw>=tail||!field(compare+8,0xb2,active)||
       branch(compare+11,0x99)!=draw||!op(compare+14,0x04)||!field(compare+15,0xb3,dirty))return {};

    const int update_back=branch(draw-3,0xa7);
    int clock_store=-1,subtract=draw-9;
    if(update_back==compare){
        subtract-=3;
        if(invoke(draw-9,0xb8,"java/lang/System","currentTimeMillis","()J")&&op(draw-6,0xb3)){
            clock_store=draw-6;
            subtract-=6;
        }
        if(!field(subtract+6,0xb3,acc))return {};
    }else if(update_back!=store)return {};
    if(subtract<compare+18||!field(subtract,0xb2,acc)||!op(subtract+3,0x10)||
       !op(subtract+4,step)||!op(subtract+5,0x64))return {};

    const int skip=branch(draw+3,0x99);
    if(!field(draw,0xb2,dirty)||skip<draw+14||skip>tail)return {};
    int paint=draw+6;
    if(field(paint,0xb2,active)&&branch(paint+3,0x99)==skip)paint+=6;
    if(!op(paint,0x2a)||!invoke(paint+1,0xb6,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !op(paint+4,0x2a)||!invoke(paint+5,0xb6,"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       paint+8!=skip)return {};
    if(skip==tail){if(handlers.size()!=1)return {};}
    else if(handlers.size()!=2||branch(skip,0xa7)!=tail||skip+8!=tail||!trace(skip+3)||!handler(draw,skip,skip+3,true))return {};
    return {active,acc,helper,clock_store,paint+1,paint+5,sleep,step,int(delay)};
}
