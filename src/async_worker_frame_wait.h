#pragma once
#include <vector>
#include <cstdint>
struct AsyncWorkerFrameWaitProof {int canvas_cp=0,wait_pc=35;bool valid()const{return canvas_cp>0;}};
// Complete unconditional remainder-wait loop; the monitor is its Runnable
// receiver and the repaint target is the receiver's own Canvas field.
template<class Call,class Field,class Constant,class Handlers,class Catch>
AsyncWorkerFrameWaitProof recognize_async_worker_frame_wait(const std::vector<uint8_t>& code,int flags,
 Call call,Field field,Constant constant,const Handlers& handlers,Catch caught){
 const bool wider_monitor=code.size()==61;
 if((!wider_monitor&&code.size()!=58)||flags!=0x11||handlers.size()!=3)return {};
 if(wider_monitor) {
    constexpr int any=-1;
    constexpr int variant[]={
       0xb8,any,any,0x40,0x2a,0xb4,any,any,0xb6,any,any,0xb8,any,any,0x1f,0x65,0x5c,0x42,
       0x14,any,any,0x94,0x9c,0,27,0x2a,0x59,0x3a,5,0xc2,0x2a,0x14,any,any,0x21,0x65,
       0xb6,any,any,0x19,5,0xc3,0xa7,255,214,0x19,5,0xc3,0xbf,0xb8,any,any,0xa7,255,204,
       0x59,0x4c,0xb6,any,any,0xb1,
    };
    for(std::size_t i=0;i<code.size();++i)if(variant[i]!=any&&variant[i]!=code[i])return {};
    const auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    for(int pc:{0,11})if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
    if(!field(cp(5))||!call(cp(8),"","repaint","()V")||!call(cp(36),"java/lang/Object","wait","(J)V")||
       !call(cp(49),"java/lang/Thread","yield","()V")||!call(cp(57),"java/lang/Throwable","printStackTrace","()V")||
       !constant(cp(18),100)||!constant(cp(31),100))return {};
    const auto& a=handlers[0];const auto& b=handlers[1];const auto& outer=handlers[2];
    if(a.start!=30||a.end!=42||a.pc!=45||a.catch_cp||b.start!=45||b.end!=48||b.pc!=45||b.catch_cp||
       outer.start!=0||outer.end!=55||outer.pc!=55||!caught(outer.catch_cp))return {};
    return {cp(5),36};
 }
 constexpr int shape[]={
 0xb8,-1,-1,0x40,0x2a,0xb4,-1,-1,0xb6,-1,-1,0xb8,-1,-1,0x1f,0x65,
 0x5c,0x42,0x14,-1,-1,0x94,0x9c,0x0,0x18,0x2a,0x59,0x4c,0xc2,0x2a,0x14,-1,
 -1,0x21,0x65,0xb6,-1,-1,0x2b,0xc3,0xa7,0xff,0xd8,0x2b,0xc3,0xbf,0xb8,-1,
 -1,0xa7,0xff,0xcf,0x59,0x4c,0xb6,-1,-1,0xb1,
 };
 for(int i=0;i<58;++i)if(shape[i]>=0&&code[i]!=shape[i])return {};
 auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
 for(int pc:{0,11})if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
 if(!field(cp(5))||!call(cp(8),"","repaint","()V")||
    !call(cp(35),"java/lang/Object","wait","(J)V")||
    !call(cp(46),"java/lang/Thread","yield","()V")||
    !call(cp(54),"java/lang/Exception","printStackTrace","()V")||
    !constant(cp(18),100)||!constant(cp(30),100))return {};
 const auto& a=handlers[0];const auto& b=handlers[1];const auto& outer=handlers[2];
 if(a.start!=29||a.end!=40||a.pc!=43||a.catch_cp||
    b.start!=43||b.end!=45||b.pc!=43||b.catch_cp||
    outer.start!=0||outer.end!=52||outer.pc!=52||!caught(outer.catch_cp))return {};
 return {cp(5)};
}
