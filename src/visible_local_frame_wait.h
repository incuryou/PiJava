#pragma once
#include <cstdint>
#include <string_view>
#include <vector>
struct VisibleLocalFrameWaitProof {int thread_cp=0;bool valid()const{return thread_cp!=0;}};
// A local timestamp encloses a conditional synchronous region repaint and
// statistics updates. The complete identity tail and monitor cleanup remain Java.
template<class Call,class Field,class Constant,class Handlers,class Catch>
VisibleLocalFrameWaitProof recognize_visible_local_frame_wait(const std::vector<uint8_t>& code,int flags,
 Call call,Field field,Constant constant,const Handlers& handlers,Catch caught) {
 if(code.size()!=152||flags!=0x11||handlers.size()!=3)return {};
 constexpr int shape[]={
    0xb8,-1,-1,0x4c,0xa7,0x0,0x89,0xb8,-1,-1,0x41,0x2a,0x59,0x3a,0x4,0xb4,
    -1,-1,0xc6,0x0,0x53,0x19,0x4,0x3,0x3,0xb2,-1,-1,0xb2,-1,-1,0xb6,
    -1,-1,0x19,0x4,0xb6,-1,-1,0x19,0x4,0x59,0xb4,-1,-1,0x4,0x60,0xb5,
    -1,-1,0x19,0x4,0x59,0xb4,-1,-1,0xb8,-1,-1,0x19,0x4,0xb4,-1,-1,
    0x65,0x61,0xb5,-1,-1,0x19,0x4,0xb4,-1,-1,0x14,-1,-1,0x94,0x9b,0x0,
    0xf,0x19,0x4,0x3,0xb5,-1,-1,0x19,0x4,0x9,0xb5,-1,-1,0x19,0x4,0xb8,
    -1,-1,0xb5,-1,-1,0xb8,-1,-1,0x20,0x65,0x5c,0x37,0x4,0x14,-1,-1,
    0x94,0x9c,0x0,0x19,0x2a,0x59,0x4d,0xc2,0x2a,0x14,-1,-1,0x16,0x4,0x65,0xb6,
    -1,-1,0x2c,0xc3,0xa7,0x0,0x9,0x2c,0xc3,0xbf,0xb8,-1,-1,0x2b,0x2a,0xb4,
    -1,-1,0xa5,0xff,0x75,0xb1,0x57,0xb1,
 };
 for(int i=0;i<152;++i)if(shape[i]>=0&&code[i]!=shape[i])return {};
 auto cp=[&](int at){return (int(code[at+1])<<8)|code[at+2];};
 if(!call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
    !call(cp(31),"","repaint","(IIII)V")||!call(cp(36),"","serviceRepaints","()V")||
    !call(cp(127),"java/lang/Object","wait","(J)V")||
    !call(cp(138),"java/lang/Thread","yield","()V"))return {};
 for(int at:{7,56,95,101})if(!call(cp(at),"java/lang/System","currentTimeMillis","()J"))return {};
 if(!constant(cp(74),1000)||!constant(cp(109),100)||!constant(cp(121),100))return {};
 if(!field(cp(15),"object",1)||!field(cp(25),"I",8)||!field(cp(28),"I",8))return {};
 const auto count=field(cp(42),"I",2),sum=field(cp(53),"J",2),last=field(cp(61),"J",2);
 if(!count||!sum||!last||sum==last||
    field(cp(47),"I",2)!=count||field(cp(84),"I",2)!=count||
    field(cp(66),"J",2)!=sum||field(cp(71),"J",2)!=sum||field(cp(90),"J",2)!=sum||
    field(cp(98),"J",2)!=last||!field(cp(143),"Ljava/lang/Thread;",2))return {};
 const auto& a=handlers[0];const auto& b=handlers[1];const auto& outer=handlers[2];
 if(a.start!=120||a.end!=132||a.pc!=135||a.catch_cp||
    b.start!=135||b.end!=137||b.pc!=135||b.catch_cp||
    outer.start!=4||outer.end!=149||outer.pc!=150||!caught(outer.catch_cp))return {};
 return {cp(143)};
}


// Visible repaint followed by author timing feedback in one instance field.
// The alternate timed Thread.sleep branch remains separate.
struct VisibleBranchFrameWaitProof {
    int anchor_cp=0,thread_cp=0;
    bool valid() const {return anchor_cp!=0&&thread_cp!=0;}
};

template<class Call,class Field,class Constant,class Handlers,class Catch>
VisibleBranchFrameWaitProof recognize_visible_branch_frame_wait(const std::vector<uint8_t>& code,
        int flags,Call call,Field field,Constant constant,const Handlers& handlers,Catch caught) {
    if(code.size()!=144||flags!=0x0001||handlers.size()!=2)return {};
    constexpr int16_t shape[]={
        0xb8,-1,-1,0x4c,0x2b,0x2a,0xb4,-1,-1,0xa6,0x00,0x86,0xb2,-1,-1,0x04,
        0x60,0x91,0x59,0xb3,-1,-1,0x10,0x78,0xa1,0x00,0x07,0x03,0xa7,0x00,0x06,0xb2,
        -1,-1,0xb3,-1,-1,0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0xb6,-1,-1,
        0x99,0x00,0x0b,0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb8,-1,-1,0x2a,
        0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x14,-1,-1,0x94,0x9c,
        0x00,0x36,0x2a,0x59,0x4d,0xc2,0x2a,0x59,0x4e,0xb4,-1,-1,0x10,0xfe,0xa0,0x00,
        0x11,0x14,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb8,-1,-1,0xa7,0x00,0x0f,0x2a,
        0x14,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb6,-1,-1,0x2c,0xc3,0xa7,0x00,0x0b,
        0x4e,0x2c,0xc3,0x2d,0xbf,0xb8,-1,-1,0xa7,0xff,0x7c,0x57,0xa7,0xff,0x78,0xb1,
    };
    for(size_t i=0;i<code.size();++i)if(shape[i]>=0&&shape[i]!=code[i])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    if(!call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !call(cp(38),"java/lang/System","currentTimeMillis","()J")||cp(60)!=cp(38)||
       !call(cp(45),"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(cp(52),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(56),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       !call(cp(105),"java/lang/Thread","sleep","(J)V")||
       !call(cp(120),"java/lang/Object","wait","(J)V")||
       !call(cp(133),"java/lang/Thread","yield","()V")||
       constant(cp(75))!=100||constant(cp(97))!=60||constant(cp(112))!=100)return {};
    const int owner=field(cp(6),"Ljava/lang/Thread;",false);
    const int clock=field(cp(41),"J",false),counter=field(cp(12),"B",true);
    if(!owner||!clock||!counter||!field(cp(89),"B",false))return {};
    for(int pc:{64,68,72,101,116})if(field(cp(pc),"J",false)!=clock)return {};
    for(int pc:{19,31,34})if(field(cp(pc),"B",true)!=counter)return {};
    const auto& cleanup=handlers[0];
    const auto& outer=handlers[1];
    if(cleanup.start!=86||cleanup.end!=125||cleanup.pc!=128||cleanup.catch_cp||
       outer.start!=12||outer.end!=136||outer.pc!=139||!caught(outer.catch_cp))return {};
    return {cp(41),cp(6)};
}
