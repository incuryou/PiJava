// Long waits need a separate structural proof and this exact repaint's success.
// The existing <=120ms pacing route is deliberately unchanged.
#include "paint_bracket_sleep.h"
static const Field* long_frame_field(const Method& m,int cp) {
    const auto& cls=VMS_CL(g_classes)[m.class_id];std::string c,n,d;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,c,n,d))return nullptr;
    const auto it=VMS_CL(g_class_index).find(c);if(it==VMS_CL(g_class_index).end())return nullptr;
    const auto* f=find_field(it->second,n,d);
    return f&&!f->is_static&&!(f->flags&0x0040)?f:nullptr;
}
static bool long_frame_value(const Frame& fr,int cp,int64_t& out) {
    if(fr.locals.empty()||!fr.method)return false;
    const int ref=fr.locals[0].ref;const auto* f=long_frame_field(*fr.method,cp);
    if(!f||ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size()||f->slot<0||
       !type_compatible(ref,VMS_CL(g_classes)[f->owner].name)||size_t(f->slot)>=VMS_HEAP(g_heap)[ref].fields.size())return false;
    const auto& v=VMS_HEAP(g_heap)[ref].fields[f->slot];out=as_long(v);return true;
}
static const Field* static_repaint_deadline_field(const Method& method,int cp) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    return wrapped_wait_field(cls,method.class_id,cp,"J",true,true);
}
static bool static_repaint_deadline_value(const Frame& fr,int cp,int64_t& value) {
    const auto* field=static_repaint_deadline_field(*fr.method,cp);
    if(!field)return false;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    if(cls.init_state!=2||field->slot<0||size_t(field->slot)>=cls.statics.size()||!cls.statics[field->slot].is_long)return false;
    value=cls.statics[field->slot].l;
    return true;
}

#include "long_frame_sync_sleep.inc"

// The second sleep implements a saved speed option. Prove the complete
// two-sleep loop and bind the draw dispatch so the title, loading and pause
// frames retain their existing timing.
static LongFrameSleepPattern split_frame_sleep_pattern(const Method& method) {
    constexpr int any=-1;
    constexpr int16_t shape[]={
        0x09,0x40,0x09,0x42,0xb8,any,any,0x40,0x2a,0xb6,any,any,0xb8,any,any,
        0x1f,0x65,0x42,0x21,0x14,any,any,0x94,0x9c,0,11,0x14,any,any,0x21,0x65,0xb8,any,any,
        0x2a,0xb4,any,any,0x10,30,0x68,0x85,0xb8,any,any,0xb2,any,any,0x9a,0,30,
        0xb2,any,any,0x12,any,0xb6,any,any,0x57,0xa7,0,5,0x3a,5,0xb2,any,any,0xb6,any,any,
        0x04,0xb3,any,any,0xa7,0,16,0xa7,0xff,0xb6,0x3a,5,0x19,5,0xb6,any,any,0xa7,0xff,0xac,0xb1,
    };
    static_assert(sizeof(shape)/sizeof(*shape)==92);
    // Both variants keep the two Java sleeps. One derives the option delay
    // from a live multiplier; the other derives it from its distance from 3.
    constexpr int16_t complement_shape[]={
        0x09,0x40,0x09,0x42,0xb8,any,any,0x40,0x2a,0xb6,any,any,0xb8,any,any,
        0x1f,0x65,0x42,0x21,0x14,any,any,0x94,0x9c,0,11,0x14,any,any,0x21,0x65,0xb8,any,any,
        0x06,0x2a,0xb4,any,any,0x64,0x10,30,0x68,0x85,0xb8,any,any,0xb2,any,any,0x9a,0,31,
        0xb2,any,any,0x13,any,any,0xb6,any,any,0x57,0xa7,0,5,0x3a,5,0xb2,any,any,0xb6,any,any,
        0x04,0xb3,any,any,0xa7,0,16,0xa7,0xff,0xb3,0x3a,5,0x19,5,0xb6,any,any,0xa7,0xff,0xa9,0xb1,
    };
    static_assert(sizeof(complement_shape)/sizeof(*complement_shape)==95);
    const auto& code=method.code;
    const bool complement=code.size()==95;
    const auto matches=[&](const auto& expected) {
        return code.size()==std::size(expected)&&std::equal(std::begin(expected),std::end(expected),code.begin(),
            [](int16_t a,uint8_t b){return a==any||a==b;});
    };
    if(method.flags!=1||method.max_stack!=4||method.max_locals!=6||method.handlers.size()!=2||
       !(complement?matches(complement_shape):matches(shape)))return {};
    const int sleep_offset=complement?2:0;
    const int exit_offset=complement?3:0;
    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||!frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto member=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    auto tag=[&](int index,int type){return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==type;};
    const char* system="java/lang/System";
    const char* thread="java/lang/Thread";
    const char* midlet="javax/microedition/midlet/MIDlet";
    if(!member(4,system,"currentTimeMillis","()J")||!member(12,system,"currentTimeMillis","()J")||
       !member(9,canvas,"repaint","()V")||!member(31,thread,"sleep","(J)V")||!member(42+sleep_offset,thread,"sleep","(J)V")||
       !member(56+exit_offset,midlet,"platformRequest","(Ljava/lang/String;)Z")||
       !member(68+exit_offset,midlet,"notifyDestroyed","()V")||
       !member(85+exit_offset,"java/lang/Throwable","printStackTrace","()V")||
       !tag(complement?cp(56):code[55],8))return {};
    for(int pc:{19,26})if(!tag(cp(pc),5)||cls.cp[cp(pc)].l!=100)return {};
    const auto* option=wrapped_wait_field(cls,cid,cp(35+int(complement)),"I",false,true);
    const auto* running=wrapped_wait_field(cls,cid,cp(45+sleep_offset),"Z",true,true);
    std::string midlet_owner,midlet_name,midlet_desc;
    if(!option||option->flags!=1||!running||running->flags!=9||
       wrapped_wait_field(cls,cid,cp(72+exit_offset),"Z",true,true)!=running||
       !tag(cp(51+sleep_offset),9)||!pacing_resolve_member(cls,cp(51+sleep_offset),midlet_owner,midlet_name,midlet_desc)||
       midlet_desc.empty()||midlet_desc.front()!='L')return {};
    const auto* instance=wrapped_wait_field(cls,cid,cp(51+sleep_offset),midlet_desc.c_str(),true,true);
    if(!instance||wrapped_wait_field(cls,cid,cp(65+exit_offset),midlet_desc.c_str(),true,true)!=instance)return {};
    const auto& optional_request=method.handlers[0];
    const auto& retry=method.handlers[1];
    if(optional_request.start!=51+sleep_offset||optional_request.end!=60+exit_offset||optional_request.pc!=63+exit_offset||
       retry.start!=18||retry.end!=75+exit_offset||retry.pc!=81+exit_offset||
       !frame_wait_catch_is(cls,optional_request.catch_cp,"java/lang/Exception")||
       !frame_wait_catch_is(cls,retry.catch_cp,"java/lang/Exception"))return {};

    const char* graphics="(Ljavax/microedition/lcdui/Graphics;)V";
    const auto* paint=find_method(cid,"paint",graphics,false);
    if(!paint||paint->class_id!=cid||paint->native||paint->flags!=4||paint->code.size()!=(complement?135:141)||!paint->handlers.empty()||
       !frame_wait_bytes(*paint,14,{0x2a,0xb4,any,any,0x99,0,complement?106:112})||
       !frame_wait_bytes(*paint,complement?124:130,{0x2a,0xb2,any,any,0xb6,any,any}))return {};
    const auto* pause=wrapped_wait_field(cls,cid,frame_wait_operand(*paint,15,0xb4),"Z",false,true);
    const auto* dispatch=wrapped_wait_method(cls,frame_wait_operand(*paint,complement?128:134,0xb6),nullptr,graphics,false);
    if(!pause||pause->flags!=0||!dispatch||dispatch->class_id!=cid||dispatch->native||dispatch->code.size()!=(complement?238:258)||
       !dispatch->handlers.empty()||!frame_wait_bytes(*dispatch,0,{0x2a,0xb4,any,any,0xaa})||
       !frame_wait_bytes(*dispatch,8,{0,0,0,complement?233:253,0,0,0,1,0,0,0,complement?19:20})||
       !frame_wait_bytes(*dispatch,76,{0,0,0,complement?212:208})||
       !frame_wait_bytes(*dispatch,complement?216:212,{0x2a,0x2b,0xb6,any,any,0xa7,0,complement?16:40}))return {};
    const auto* scene=wrapped_wait_field(cls,cid,frame_wait_operand(*dispatch,1,0xb4),"I",false,true);
    const auto* play=wrapped_wait_method(cls,frame_wait_operand(*dispatch,complement?218:214,0xb6),nullptr,graphics,false);
    if(!scene||scene==option||scene->flags!=1||!play||play->class_id!=cid||play->native)return {};
    LongFrameSleepPattern proof;
    proof.kind=complement?14:3;proof.sleep_pc=31;proof.repaint_pc=9;proof.period_ms=100;proof.step_ms=30;
    proof.base_ms=complement?2:1;
    if(complement) {
        if(!frame_wait_bytes(*play,70,{0x2a,0xb4,any,any,0x06,0x9f,0,42}))return {};
        const auto* phase=wrapped_wait_field(cls,cid,frame_wait_operand(*play,71,0xb4),"I",false,true);
        if(!phase||phase==scene||phase==option)return {};
        proof.phase_slot=phase->slot;
    }
    proof.option_slot=option->slot;proof.scene_slot=scene->slot;proof.pause_slot=pause->slot;proof.running_slot=running->slot;
    return proof;
}

// Some Canvas loops spend a small fixed sleep before repaint, then
// sleep only the remainder of a larger timestamped cycle after repaint.
static LongFrameSleepPattern leading_remainder_pattern(const Method& m) {
    constexpr int cp=-1;
    if(m.flags!=0x0011||m.code.size()!=142||m.max_stack!=6||m.max_locals!=2||m.handlers.size()!=1||
       !frame_wait_bytes(m,0,{0xb2,cp,cp,0x99,0,111,0xb8,cp,cp,0xb3,cp,cp,0x2a,0xb6,cp,cp,
           0x99,0,54,0x14,cp,cp,0xb8,cp,cp,0x2a,0xb6,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0xb2,cp,cp,
           0x85,0x61,0x94,0x9c,0,18,0xb2,cp,cp,0xb2,cp,cp,0x85,0x61,0xb8,cp,cp,0x65,
           0xb8,cp,cp,0xa7,0,14,0x59,0x4c,0xb6,cp,cp,0xa7,0,6,0xb8,cp,cp,0xb8,cp,cp,
           0xb2,cp,cp,0x65,0x14,cp,cp,0x94,0x9e,0,19,0xb8,cp,cp,0xb3,cp,cp,0xb2,cp,cp,
           0xb3,cp,cp,0x03,0xb3,cp,cp,0xb2,cp,cp,0x04,0x60,0xb3,cp,cp,0xa7,0xff,0x91}))return {};
    const int cid=m.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    auto operand=[&](int pc){return int(ru16(m.code.data()+pc+1));};
    auto member=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,operand(pc),owner,name,desc);
    };
    auto field=[&](int pc,const char* desc) {
        return wrapped_wait_field(cls,cid,operand(pc),desc,true,true);
    };
    auto constant=[&](int pc,int64_t value) {
        const int index=operand(pc);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    const auto& h=m.handlers.front();
    if(h.start!=19||h.end!=59||h.pc!=62||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
       !constant(19,10)||!constant(80,1000)||
       !member(13,"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !frame_wait_canvas_native(cid,"isShown","()Z","javax/microedition/lcdui/Displayable")||
       !member(26,canvas,"repaint","()V")||!frame_wait_canvas_native(cid,"repaint","()V",canvas)||
       !member(22,"java/lang/Thread","sleep","(J)V")||operand(22)!=operand(56)||
       !member(64,"java/lang/Throwable","printStackTrace","()V")||!member(70,"java/lang/Thread","yield","()V")||
       !field(0,"Z")||!field(9,"J")||field(9,"J")!=field(32,"J")||field(9,"J")!=field(44,"J")||
       !field(35,"I")||field(35,"I")!=field(47,"I")||!field(76,"J")||field(76,"J")!=field(90,"J")||
       field(9,"J")==field(76,"J")||!field(93,"I")||!field(96,"I")||field(93,"I")==field(96,"I")||
       field(93,"I")!=field(100,"I")||field(93,"I")!=field(103,"I")||field(93,"I")!=field(108,"I"))return {};
    const auto* clock=wrapped_wait_method(cls,operand(6),nullptr,"()J",false);
    if(!clock||clock->class_id!=cid||clock->native||clock->flags!=9||clock->code.size()!=4||
       !clock->handlers.empty()||!frame_wait_bytes(*clock,0,{0xb8,cp,cp,0xad})||
       !frame_wait_member(cls,frame_wait_operand(*clock,0,0xb8),"java/lang/System","currentTimeMillis","()J"))return {};
    for(int pc:{29,52,73,87})if(operand(pc)!=operand(6))return {};
    const auto* paint=find_method(cid,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=cid||paint->native||paint->flags!=0x0011||paint->code.size()!=113||
       !frame_wait_bytes(*paint,97,{0x2a,0xb7,cp,cp}))return {};
    const auto* dispatch=wrapped_wait_method(cls,frame_wait_operand(*paint,98,0xb7),nullptr,"()V",false);
    if(!dispatch||dispatch->class_id!=cid||dispatch->native||
       !frame_wait_bytes(*dispatch,0,{0xb2,cp,cp,0xaa,0,0,0x0d,0x09,0,0,0,0,0,0,0,60})||
       !frame_wait_bytes(*dispatch,36,{0,0,0x0a,0xe5}))return {};
    const int scene=frame_wait_operand(*dispatch,0,0xb2);
    if(!wrapped_wait_field(cls,cid,scene,"I",true,true))return {};
    LongFrameSleepPattern proof;
    proof.kind=18;proof.repaint_pc=26;proof.sleep_pc=56;proof.period_ms=40;proof.step_ms=10;
    proof.anchor_field=operand(9);proof.period_field=operand(35);proof.guard_field=operand(0);
    proof.scene_field=scene;proof.scene_value=5;
    return proof;
}

static LongFrameSleepPattern repaint_deadline_sleep_pattern(const Method& method) {
    constexpr int cp_byte=-1;
    const auto& code=method.code;
    const bool update_elapsed=code.size()==105;
    if((!update_elapsed&&code.size()!=95)||method.flags!=0x0010||method.handlers.size()!=1)return {};
    const bool shape=update_elapsed?
        frame_wait_bytes(method,0,{
            0xb8,cp_byte,cp_byte,0x42,0xa7,0,47,
            0xb8,cp_byte,cp_byte,0x5c,0x40,0x21,0xb2,cp_byte,cp_byte,0x61,0x94,0x9e,0,19,
            0x2a,0x1f,0x21,0x65,0xb5,cp_byte,cp_byte,0x1f,0x42,0x2a,0xb6,cp_byte,cp_byte,0xa7,0,17,
            0xb2,cp_byte,cp_byte,0x1f,0x21,0x65,0x65,0xb8,cp_byte,cp_byte,0xa7,0,4,0x57,
            0x2a,0xb4,cp_byte,cp_byte,0x99,0xff,0xd0,
        }):
        frame_wait_bytes(method,0,{
            0x09,0x40,0x09,0x42,0xa7,0,40,
            0xb8,cp_byte,cp_byte,0x5c,0x40,0xb2,cp_byte,cp_byte,0x65,0x21,0x94,0x9e,0,12,
            0x1f,0x42,0x2a,0xb6,cp_byte,cp_byte,0xa7,0,17,
            0xb2,cp_byte,cp_byte,0x1f,0x21,0x65,0x65,0xb8,cp_byte,cp_byte,0xa7,0,4,0x57,
            0x2a,0xb4,cp_byte,cp_byte,0x99,0xff,0xd7,
        });
    if(!shape||code.back()!=0xb1)return {};
    const int repaint=update_elapsed?31:24,sleep=update_elapsed?44:37;
    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    const char* clock="java/lang/System";
    if(!call(7,clock,"currentTimeMillis","()J")||(update_elapsed&&!call(0,clock,"currentTimeMillis","()J"))||
       !call(repaint,canvas,"repaint","()V")||!call(sleep,"java/lang/Thread","sleep","(J)V"))return {};
    const auto& caught=method.handlers.front();
    const int period=cp(update_elapsed?13:12),stop=cp(sleep+8);
    if(caught.start!=sleep-7||caught.end!=sleep+3||caught.pc!=sleep+6||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/InterruptedException")||
       period!=cp(sleep-7)||period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=9)return {};
    const auto* guard=wrapped_wait_field(cls,cid,stop,"Z",false,true);
    if(!guard||(update_elapsed&&!wrapped_wait_field(cls,cid,cp(25),"J",false,true)))return {};
    LongFrameSleepPattern p;
    p.kind=4;p.repaint_pc=repaint;p.sleep_pc=sleep;p.period_field=period;p.guard_field=stop;p.period_ms=90;
    return p;
}

static LongFrameSleepPattern bracketed_paint_frame_pattern(const Method& method) {
    if(method.native||method.flags!=0x0011||method.name!="run"||method.desc!="()V"||
       method.code.size()!=95||method.max_stack!=6||method.max_locals!=3)return {};
    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto field=[&](int cp,const char* type) {
        return wrapped_wait_field(cls,cid,cp,type,true,true);
    };
    auto call=[&](int cp,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,cp,owner,name,desc);
    };
    auto constant=[&](int cp) {
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);
    };
    const auto binding=recognize_paint_bracket_loop(method.code,call,field,constant,method.handlers,
        [&](int cp,const char* name){return frame_wait_catch_is(cls,cp,name);});
    if(!binding.valid())return {};
    const auto* paint=find_method(cid,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
    constexpr int any=-1;
    if(!paint||paint->class_id!=cid||paint->native||paint->flags!=0x0014||paint->code.size()!=1123||
       paint->handlers.size()!=2||!frame_wait_bytes(*paint,0,{0x14,any,any,0xb8,any,any})||
       !frame_wait_bytes(*paint,1110,{0x14,any,any,0xb8,any,any,0xb1,0x59,0x4d,0xb6,any,any,0xb1}))return {};
    const auto& outer=paint->handlers.back();
    if(outer.start!=0||outer.end!=1116||outer.pc!=1117||
       constant(frame_wait_operand(*paint,0,0x14))!=5||
       frame_wait_operand(*paint,0,0x14)!=frame_wait_operand(*paint,1110,0x14)||
       frame_wait_operand(*paint,3,0xb8)!=frame_wait_operand(*paint,1113,0xb8)||
       !call(frame_wait_operand(*paint,3,0xb8),"java/lang/Thread","sleep","(J)V"))return {};
    LongFrameSleepPattern proof;
    proof.kind=6;proof.repaint_pc=28;proof.sleep_pc=50;proof.period_ms=50;
    proof.guard_field=binding.running;proof.exit_field=binding.paused;proof.anchor_field=binding.anchor;
    return proof;
}

// An inherited, asynchronous Canvas loop widens its live integer period and
// sleeps immediately after repaint. One build also logs the period after wake.
static LongFrameSleepPattern static_int_repaint_pattern(const Method& method) {
    const auto& code=method.code;
    constexpr int cp=-1;
    if(method.flags!=1||method.handlers.size()!=1||
       (code.size()!=18&&code.size()!=42)||
       !frame_wait_bytes(method,0,{0x2a,0xb7,cp,cp,0xb2,cp,cp,0x85,0xb8,cp,cp}))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto field=frame_wait_operand(method,4,0xb2);
    const auto* period=wrapped_wait_field(cls,method.class_id,field,"I",true,true);
    const auto& h=method.handlers.front();
    if(!period||(period->flags&0x0040)||h.start!=4||h.end!=11||h.pc!=14||
       !frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException")||
       !frame_wait_member(cls,frame_wait_operand(method,1,0xb7),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_member(cls,frame_wait_operand(method,8,0xb8),"java/lang/Thread","sleep","(J)V"))return {};
    if(code.size()==18) {
        if(!frame_wait_bytes(method,11,{0xa7,0xff,0xf5,0x57,0xa7,0xff,0xf1}))return {};
    } else {
        const int out=frame_wait_operand(method,15,0xb2);
        std::string owner,name,type;
        if(!frame_wait_bytes(method,11,{0xa7,0,4,0x57,0xb2,cp,cp,0xbb,cp,cp,0x59,0x12,cp,
            0xb7,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0xb6,cp,cp,0xb6,cp,cp,0xa7,0xff,0xd9})||
           frame_wait_operand(method,27,0xb2)!=field||
           out<=0||size_t(out)>=cls.cp.size()||cls.cp[out].tag!=9||
           !pacing_resolve_member(cls,out,owner,name,type)||owner!="java/lang/System"||name!="out"||type!="Ljava/io/PrintStream;"||
           !frame_wait_member(cls,frame_wait_operand(method,24,0xb7),"java/lang/StringBuffer","<init>","(Ljava/lang/String;)V")||
           !frame_wait_member(cls,frame_wait_operand(method,30,0xb6),"java/lang/StringBuffer","append","(I)Ljava/lang/StringBuffer;")||
           !frame_wait_member(cls,frame_wait_operand(method,33,0xb6),"java/lang/StringBuffer","toString","()Ljava/lang/String;")||
           !frame_wait_member(cls,frame_wait_operand(method,36,0xb6),"java/io/PrintStream","println","(Ljava/lang/String;)V"))return {};
    }
    LongFrameSleepPattern p;
    p.kind=8;p.repaint_pc=1;p.sleep_pc=8;p.period_field=field;p.period_ms=250;
    return p;
}

static LongFrameSleepPattern region_repaint_sleep_pattern(const Method& method) {
    constexpr int cp=-1;
    if(method.flags!=0x0011||method.code.size()!=150||method.handlers.size()!=3||
       !frame_wait_bytes(method,0,{0xa7,0,118,0xb2,cp,cp,0x9a,0,84,0x2a,0x59,0x4c,0xc2})||
       !frame_wait_bytes(method,43,{0x2a,0xb6,cp,cp,0x2b,0xc3,0xa7,0,6,0x2b,0xc3,0xbf,
            0x10,85,0x10,50,0xb2,cp,cp,0x05,0x2e,0x9e,0,20,0xb2,cp,cp,0x05,0x2e,0x04,
            0xa0,0,7,0x05,0xa7,0,8,0x04,0xa7,0,4,0x03,0x68,0x60,0xb3,cp,cp,
            0xb2,cp,cp,0xb2,cp,cp,0xa6,0,13,0xb2,cp,cp,0x85,0xb8,cp,cp,0xa7,0,9,
            0x14,cp,cp,0xb8,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0x9a,0xff,0x8a}))return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto operand=[&](int op,int bc){return frame_wait_operand(method,op,bc);};
    const auto& lock=method.handlers[1];
    const auto& outer=method.handlers[2];
    if(lock.start!=13||lock.end!=49||lock.pc!=52||lock.catch_cp||
       outer.start!=0||outer.end!=143||outer.pc!=144||!frame_wait_catch_is(cls,outer.catch_cp,"java/lang/Exception")||
       !frame_wait_member(cls,operand(103,0xb8),"java/lang/Thread","sleep","(J)V")||
       operand(103,0xb8)!=operand(112,0xb8)||
       !frame_wait_member(cls,operand(115,0xb8),"java/lang/Thread","yield","()V")||
       operand(59,0xb2)!=operand(67,0xb2)||operand(87,0xb3)!=operand(99,0xb2)||
       !wrapped_wait_field(cls,cid,operand(3,0xb2),"Z",true,true)||
       !wrapped_wait_field(cls,cid,operand(118,0xb2),"Z",true,true)||
       !wrapped_wait_field(cls,cid,operand(99,0xb2),"I",true,true))return {};
    const auto* helper=wrapped_wait_method(cls,operand(44,0xb6),nullptr,"()V",false);
    if(!helper||helper->native||helper->class_id!=cid||helper->flags!=0x0011||helper->code.size()!=13||
       !helper->handlers.empty()||!frame_wait_bytes(*helper,0,{0x2a,0x03,0x03,0xb2,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0xb1}))return {};
    const auto* wrapper=wrapped_wait_method(cls,frame_wait_operand(*helper,9,0xb6),"repaint","(IIII)V",true);
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(!wrapper||wrapper->native||wrapper->flags!=1||wrapper->code.size()!=52||!wrapper->handlers.empty()||
       VMS_CL(g_classes)[wrapper->class_id].name!=canvas||
       find_method(cid,"repaint","(IIII)V",true)!=wrapper||!frame_wait_canvas_native(cid,"repaint","()V",canvas)||
       !frame_wait_bytes(*wrapper,47,{0x2a,0xb6,cp,cp,0xb1})||
       !frame_wait_member(VMS_CL(g_classes)[wrapper->class_id],frame_wait_operand(*wrapper,48,0xb6),canvas,"repaint","()V"))return {};
    LongFrameSleepPattern p;
    p.kind=9;p.repaint_pc=44;p.sleep_pc=103;p.period_field=operand(99,0xb2);p.period_ms=185;
    p.guard_field=operand(118,0xb2);p.exit_field=operand(3,0xb2);
    p.anchor_field=operand(90,0xb2);p.sample_field=operand(93,0xb2);
    p.repaint_helper=helper;p.repaint_wrapper=wrapper;
    return p;
}

static int region_repaint_scene_ref(const Class& owner,int cid,int field_cp) {
    std::string c,n,d;
    if(!pacing_resolve_member(owner,field_cp,c,n,d)||d.size()<3||d.front()!='L'||d.back()!=';')return 0;
    const auto* field=wrapped_wait_field(owner,cid,field_cp,d.c_str(),true,false);
    if(!field)return 0;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    if(cls.init_state!=2||size_t(field->slot)>=cls.statics.size())return 0;
    return cls.statics[field->slot].ref;
}

static bool static_int_repaint_period(const Frame& fr,const LongFrameSleepPattern& p,int64_t& value) {
    const auto* field=pacing_loaded_static_integral(VMS_CL(g_classes)[fr.method->class_id],p.period_field);
    if(!field||field->owner!=fr.method->class_id||field->desc!="I")return false;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    const auto& v=cls.statics[field->slot];
    if(cls.init_state!=2||v.is_long||v.ref||v.i<=120||v.i>p.period_ms)return false;
    value=v.i;
    return true;
}

static bool static_int_repaint_scene(const Frame& fr,const LongFrameSleepPattern& p) {
    if(p.repaint_helper) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        int64_t paused=1,running=0;
        const int ref=region_repaint_scene_ref(cls,fr.method->class_id,p.anchor_field);
        return ref>0&&ref==region_repaint_scene_ref(cls,fr.method->class_id,p.sample_field)&&
            frame_wait_static_int(fr,p.guard_field,running,"Z")&&running==1&&
            frame_wait_static_int(fr,p.exit_field,paused,"Z")&&paused==0;
    }
    const int canvas=fr.locals[0].ref;
    const auto& object=VMS_HEAP(g_heap)[canvas];
    const auto* paint=find_method(object.cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    constexpr int cp=-1;
    if(!paint||paint->class_id!=object.cls||paint->native||paint->flags!=0x0011||
       VMS_CL(g_classes)[object.cls].super_id!=fr.method->class_id||
       !frame_wait_bytes(*paint,0,{0xb2,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x03,0x03,0x10,8,
            0xb8,cp,cp,0x4d,0x2b,0x2c,0xb6,cp,cp,0xb2,cp,cp,0x99,0,cp}))return false;
    const auto& cls=VMS_CL(g_classes)[paint->class_id];
    const auto* scene=wrapped_wait_field(cls,paint->class_id,frame_wait_operand(*paint,4,0xb4),"B",false,true);
    const auto* paused=pacing_loaded_static_integral(cls,frame_wait_operand(*paint,23,0xb2));
    return frame_wait_member(cls,frame_wait_operand(*paint,7,0xb6),"java/io/PrintStream","println","(I)V")&&
        scene&&scene->slot>=0&&size_t(scene->slot)<object.fields.size()&&object.fields[scene->slot].i==6&&
        paused&&paused->desc=="Z"&&VMS_CL(g_classes)[paused->owner].init_state==2&&
        VMS_CL(g_classes)[paused->owner].statics[paused->slot].i==0;
}

// Repaint followed by a scene switch, a countdown branch, and one
// active update branch with a field-backed delay. The countdown is a
// separate edge, even though it also repaints from the same loop head.
static LongFrameSleepPattern scene_frame_sleep_pattern(const Method& method) {
    constexpr int cp_byte=-1;
    constexpr int repaint=4, scene_switch=11, countdown=102, update=135, sleep=779, tail=792;
    if(method.flags!=0x0011||method.code.size()!=804||method.handlers.size()!=1||
       !frame_wait_bytes(method,0,{0xa7,3,0x18,0x2a,0xb6,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0xaa})||
       !frame_wait_bytes(method,countdown,{0x2a,0xb4,cp_byte,cp_byte,0x99,0,29,0x2a,0xb4,cp_byte,cp_byte,
                                    0x9e,2,0xa7,0x14,cp_byte,cp_byte,0xb8,cp_byte,cp_byte})||
       !frame_wait_bytes(method,update,{0x2a,0xb4,cp_byte,cp_byte,0x9a,2,0x8d})||
       !frame_wait_bytes(method,sleep-5,{0x2a,0xb4,cp_byte,cp_byte,0x85,0xb8,cp_byte,cp_byte,
                                    0x2a,0x59,0xb4,cp_byte,cp_byte,0x04,0x60,0xb5,cp_byte,cp_byte,
                                    0x2a,0xb4,cp_byte,cp_byte,0x9a,0xfc,0xe7,0xb1,0xb6,cp_byte,cp_byte,0xb1})||
       !frame_wait_control_flow(method,[&](int from,int to){
           if(from==scene_switch)return to==84||to==93||to==countdown||to==tail;
           if(from==106)return to==update;
           if(from<update)return to==tail;
           if(from<tail)return to>from&&to<=tail;
           return from==796&&to==3;
       }))return {};
    constexpr int scene_case=12;
    const auto& code=method.code;
    if(!frame_wait_bytes(method,16,{0,0,0,2,0,0,0,16})||
       !frame_wait_bytes(method,24+4*(scene_case-2),{0,0,0,countdown-scene_switch}))return {};

    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto cp=[&](int pc,int op){return frame_wait_operand(method,pc,op);};
    auto field=[&](int index,const char* desc){return wrapped_wait_field(cls,cid,index,desc,false,true);};
    const int scene=cp(8,0xb4), ready=cp(countdown+1,0xb4), period=cp(sleep-4,0xb4), running=cp(tail+1,0xb4);
    const int step=cp(sleep+5,0xb4);
    const auto& handler=method.handlers.front();
    if(!field(scene,"I")||!field(ready,"Z")||!field(period,"I")||!field(running,"Z")||
       !field(step,"I")||ready==running||scene==step||scene==period||period==step||
       ready!=cp(update+1,0xb4)||step!=cp(sleep+10,0xb5)||
       !frame_wait_member(cls,cp(repaint,0xb6),canvas,"repaint","()V")||
       !frame_wait_member(cls,cp(sleep,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cls,cp(800,0xb6),"java/lang/Throwable","printStackTrace","()V")||
       handler.start!=0||handler.end!=799||handler.pc!=800||
       !frame_wait_catch_is(cls,handler.catch_cp,"java/lang/Exception"))return {};

    for(int pc=update;pc<sleep;pc+=jvm_op_length(code,pc)) {
        const int op=code[pc];
        if(op==0xc2||op==0xc3||(op>=0xac&&op<=0xb1)||op==0xbf)return {};
        if(op<0xb6||op>0xb9)continue;
        std::string owner,name,desc;
        if(!pacing_resolve_member(cls,cp(pc,op),owner,name,desc)||
           owner=="java/lang/Thread"||owner=="java/lang/Object"||owner=="java/util/Timer"||
           name=="repaint"||name=="serviceRepaints"||name=="flushGraphics")return {};
    }
    LongFrameSleepPattern p;
    p.kind=10;p.repaint_pc=repaint;p.sleep_pc=sleep;
    p.scene_field=scene;p.scene_value=scene_case;p.guard_field=running;p.exit_field=ready;p.period_field=period;
    return p;
}

static LongFrameSleepPattern direct_canvas_sleep_pattern(const Method& method) {
    using Delay=LongFrameSleepPattern::CanvasDelay;
    constexpr int cp=-1;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto& code=method.code;
    const auto operand=[&](int pc){return int(ru16(code.data()+pc+1));};
    const auto handler=[&](size_t index,int start,int end,int target){
        const auto& h=method.handlers[index];
        return h.start==start&&h.end==end&&h.pc==target&&frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception");
    };
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(pc),owner,name,desc);
    };
    const auto field=[&](int pc,const char* type,bool stat){
        return wrapped_wait_field(cls,method.class_id,operand(pc),type,stat,true)!=nullptr;
    };
    LongFrameSleepPattern p;
    if(code.size()==43&&method.flags==0x0011&&method.handlers.size()==1&&handler(0,18,24,27)&&
       frame_wait_bytes(method,0,{0xb2,cp,cp,0x99,0,32,0xb8,cp,cp,0x58,0x2a,0xb6,cp,cp,
           0x2a,0xb6,cp,cp,0x14,cp,cp,0xb8,cp,cp,0xa7,0,8,0x59,0x4e,0xb6,cp,cp,
           0xa7,0xff,0xe0,0x2a,0xb4,cp,cp,0xb6,cp,cp,0xb1})) {
        const int period=operand(18);
        const auto* work=wrapped_wait_method(cls,operand(11),nullptr,"()V",true);
        if(!field(0,"Z",true)||!work||work->native||(work->flags&0x0028)||work->class_id!=method.class_id||
           !call(6,"java/lang/System","currentTimeMillis","()J")||
           !call(29,"java/lang/Throwable","printStackTrace","()V")||
           !call(39,"javax/microedition/midlet/MIDlet","notifyDestroyed","()V")||
           period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||
           cls.cp[period].l<=120||cls.cp[period].l>250)return {};
        p.canvas_delay=Delay::Fixed;p.repaint_pc=15;p.sleep_pc=21;p.guard_field=operand(0);
        p.base_ms=int(cls.cp[period].l);
    } else if(code.size()==21&&method.flags==1&&method.handlers.size()==1&&handler(0,0,15,15)&&
       frame_wait_bytes(method,0,{0x2a,0xb4,cp,cp,0x85,0xb8,cp,cp,0x2a,0xb6,cp,cp,
           0xa7,0xff,0xf4,0x4c,0x2b,0xb6,cp,cp,0xb1})) {
        if(!field(1,"I",false)||!call(17,"java/lang/Throwable","printStackTrace","()V"))return {};
        p.canvas_delay=Delay::Leading;p.repaint_pc=9;p.sleep_pc=5;p.period_field=operand(1);
    } else if(code.size()==78&&method.flags==0x0011&&method.handlers.size()==2&&
       handler(0,7,17,20)&&handler(1,53,67,70)&&frame_wait_bytes(method,0,{
           0x2a,0xb4,cp,cp,0x9a,0,37,0x2a,0xb4,cp,cp,0x12,cp,0xb6,cp,cp,0x57,
           0xa7,0,4,0x57,0x2a,0x04,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x04,0xb6,cp,cp,
           0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0x03,0x03,0xb2,cp,cp,0xb2,cp,cp,
           0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x10,50,0x60,0x85,0xb8,cp,cp,
           0xa7,0xff,0xbd,0x59,0x4c,0xb6,cp,cp,0xa7,0xff,0xb5})) {
        std::string owner,name,type;
        if(!pacing_resolve_member(cls,operand(54),owner,name,type)||type.size()<3||type.front()!='L'||
           !field(54,type.c_str(),false)||!field(1,"Z",false)||operand(1)!=operand(23)||
           !call(13,"javax/microedition/midlet/MIDlet","platformRequest","(Ljava/lang/String;)Z")||
           !call(38,"javax/microedition/midlet/MIDlet","notifyDestroyed","()V")||
           !call(72,"java/lang/Throwable","printStackTrace","()V"))return {};
        const auto* period=long_frame_field(method,operand(57));
        if(!period||period->desc!="I"||"L"+VMS_CL(g_classes)[period->owner].name+";"!=type)return {};
        p.canvas_delay=Delay::Rectangle;p.repaint_pc=50;p.sleep_pc=64;p.base_ms=50;
        p.guard_field=operand(1);p.holder_field=operand(54);p.period_field=operand(57);
    } else return {};
    const char* canvas="javax/microedition/lcdui/Canvas";
    const char* signature=p.canvas_delay==Delay::Rectangle?"(IIII)V":"()V";
    if(!call(p.sleep_pc,"java/lang/Thread","sleep","(J)V")||
       !call(p.repaint_pc,canvas,"repaint",signature)||
       !frame_wait_canvas_native(method.class_id,"repaint","()V",canvas))return {};
    if(p.canvas_delay==Delay::Rectangle) {
        const auto* region=wrapped_wait_method(cls,operand(p.repaint_pc),"repaint",signature,true);
        if(!region||region->native||region->flags!=1||!region->handlers.empty()||
           region->code.size()!=52||VMS_CL(g_classes)[region->class_id].name!=canvas||
           find_method(method.class_id,"repaint",signature,true)!=region||
           !frame_wait_bytes(*region,0,{0x1d,0x9e,0,45,0x15,4,0x9e,0,40,0x1b,0x2a,0xb6,cp,cp,
               0xa2,0,32,0x1c,0x2a,0xb6,cp,cp,0xa2,0,24,0x1b,0x85,0x1d,0x85,0x61,0x09,
               0x94,0x9e,0,14,0x1c,0x85,0x15,4,0x85,0x61,0x09,0x94,0x9d,0,4,0xb1,
               0x2a,0xb6,cp,cp,0xb1})||
           !wrapped_wait_canvas_call(VMS_CL(g_classes)[region->class_id],
               frame_wait_operand(*region,48,0xb6),"repaint","()V"))return {};
    }
    p.period_ms=250;
    return p;
}

static LongFrameSleepPattern prior_sync_canvas_sleep_pattern(const Method& method) {
    constexpr int cp=-1;
    if(method.code.size()!=98||method.flags!=0x0011||method.max_locals!=3||method.handlers.size()!=1||
       !frame_wait_bytes(method,0,{0x2a,0xb7,cp,cp,0xa7,0,83,
           0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x10,15,0x68,0x64,0x85,0x2a,0xb4,cp,cp,
           0x2a,0xb4,cp,cp,0x65,0x65,0x5c,0x40,0x09,0x94,0x9e,0,7,0x1f,0xa7,0,6,0x14,cp,cp,
           0x5c,0x40,0xb8,cp,cp,0xa7,0,4,0x57,0xb8,cp,cp,0x58,0x2a,0xb8,cp,cp,0xb5,cp,cp,
           0x2a,0x2a,0xb4,cp,cp,0xb5,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb8,cp,cp,
           0xb5,cp,cp,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x9a,0xff,0xa9,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto& code=method.code;
    const auto operand=[&](int pc){return int(ru16(code.data()+pc+1));};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(pc),owner,name,desc);
    };
    const auto field=[&](int pc,const char* desc) {
        return wrapped_wait_field(cls,method.class_id,operand(pc),desc,false,true);
    };
    const auto* base=field(8,"I");
    const auto* adjustment=field(12,"I");
    const auto* start=field(25,"J");
    const auto* end=field(21,"J");
    const auto* published=field(61,"J");
    const auto& h=method.handlers[0];
    const auto constant=operand(41);
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(!base||!adjustment||base==adjustment||!start||!end||!published||start==end||start==published||end==published||
       operand(25)!=operand(69)||operand(21)!=operand(84)||operand(61)!=operand(66)||
       h.start!=7||h.end!=49||h.pc!=52||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
       constant<=0||size_t(constant)>=cls.cp.size()||cls.cp[constant].tag!=5||cls.cp[constant].l!=10||
       !call(46,"java/lang/Thread","sleep","(J)V")||!call(53,"java/lang/System","currentTimeMillis","()J")||
       operand(53)!=operand(58)||operand(53)!=operand(81)||
       !call(73,canvas,"repaint","()V")||!call(77,canvas,"serviceRepaints","()V")||
       !frame_wait_canvas_native(method.class_id,"repaint","()V",canvas)||
       !frame_wait_canvas_native(method.class_id,"serviceRepaints","()V",canvas))return {};
    // In the story branch, only the arena's running update owns a short
    // cycle. The other branches also paint while loading map art or talking.
    const auto* paint=find_method(method.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=method.class_id||paint->native||paint->flags!=0x0011||
       !frame_wait_bytes(*paint,156,{0x2a,0xb4,cp,cp,0xab})||
       !frame_wait_bytes(*paint,10321,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x99,0,14,
           0x2a,0xb4,cp,cp,0xb4,cp,cp,0x05,0xa0,1,0xa5})||
       !frame_wait_bytes(*paint,10760,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x04,0xa0,0x3d,0xa3,
           0x2a,0xb7,cp,cp,0x2a,0xb7,cp,cp,0x2a,0xb7,cp,cp}))return {};
    const auto& draw=paint->code;
    if(ru32(draw.data()+168)!=56)return {};
    bool arena=false;
    for(int i=172;i<172+56*8;i+=8)
        if(ru32(draw.data()+i)==2001&&ru32(draw.data()+i+4)==10321-160)arena=true;
    const int holder_cp=frame_wait_operand(*paint,10322,0xb4);
    const int phase_cp=frame_wait_operand(*paint,10325,0xb4);
    const auto* scene=wrapped_wait_field(cls,method.class_id,frame_wait_operand(*paint,157,0xb4),"I",false,true);
    const auto* holder=long_frame_field(*paint,holder_cp);
    const auto* phase=long_frame_field(*paint,phase_cp);
    if(!arena||!scene||!holder||holder->owner!=method.class_id||!phase||phase->desc!="I"||
       holder->desc!="L"+VMS_CL(g_classes)[phase->owner].name+";"||
       frame_wait_operand(*paint,10332,0xb4)!=holder_cp||frame_wait_operand(*paint,10761,0xb4)!=holder_cp||
       frame_wait_operand(*paint,10335,0xb4)!=phase_cp||frame_wait_operand(*paint,10764,0xb4)!=phase_cp)return {};
    LongFrameSleepPattern p;
    p.kind=13;p.sleep_pc=46;p.start_pc=77;p.period_field=operand(8);
    p.guard_field=operand(12);p.anchor_field=operand(25);p.sample_field=operand(21);
    p.scene_slot=scene->slot;p.phase_holder_slot=holder->slot;p.phase_owner=phase->owner;p.phase_slot=phase->slot;
    return p;
}

static const LongFrameSleepPattern& long_frame_pattern(Method& method) {
    if(method.long_frame_scanned)return method.long_frame_pattern;
    method.long_frame_scanned=true;
    if(method.code.size()==95&&method.flags==0x0011) {
        method.long_frame_pattern=bracketed_paint_frame_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(!method.native&&method.desc=="()V"&&(method.code.size()==105||method.code.size()==95)) {
        method.long_frame_pattern=repaint_deadline_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    // Only the original Canvas Runnable entry, with no implicit monitor.
    if(method.native||method.name!="run"||method.desc!="()V"||(method.flags&0x0028)||!(method.flags&1))return method.long_frame_pattern;
    if(method.code.size()==804) {
        method.long_frame_pattern=scene_frame_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==18||method.code.size()==42) {
        method.long_frame_pattern=static_int_repaint_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==142) {
        method.long_frame_pattern=leading_remainder_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==150) {
        method.long_frame_pattern=region_repaint_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==108||method.code.size()==499) {
        method.long_frame_pattern=sync_remainder_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==81||method.code.size()==278||method.code.size()==4678) {
        method.long_frame_pattern=static_sync_deadline_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==21||method.code.size()==43||method.code.size()==78) {
        method.long_frame_pattern=direct_canvas_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==98) {
        method.long_frame_pattern=prior_sync_canvas_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    if(method.code.size()==92||method.code.size()==95) {
        method.long_frame_pattern=split_frame_sleep_pattern(method);
        if(method.long_frame_pattern.valid())return method.long_frame_pattern;
    }
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto call=[&](int cp,LongFrameCall kind){
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10)return false;
        std::string c,n,d;if(!pacing_resolve_member(cls,cp,c,n,d))return false;
        if(kind==LongFrameCall::Blocking)return (c=="java/lang/Thread"&&(n=="join"||n=="yield"||(n=="sleep"&&d!="(J)V")))||
            (c=="java/lang/Object"&&n=="wait")||c=="java/util/Timer"||c=="java/util/TimerTask"||
            (n=="serviceRepaints"&&d=="()V");
        if(kind==LongFrameCall::Clock)return c=="java/lang/System"&&n=="currentTimeMillis"&&d=="()J";
        if(kind==LongFrameCall::Sleep)return c=="java/lang/Thread"&&n=="sleep"&&d=="(J)V";
        if(kind==LongFrameCall::Trace)return (c=="java/lang/InterruptedException"||c=="java/lang/Exception"||c=="java/lang/Throwable")&&n=="printStackTrace"&&d=="()V";
        const auto it=VMS_CL(g_class_index).find(c);if(it==VMS_CL(g_class_index).end())return false;
        const auto* target=find_method(it->second,n,d,true);if(!target)return false;
        if(kind==LongFrameCall::Repaint)return n=="repaint"&&d=="()V"&&VMS_CL(g_classes)[target->class_id].name=="javax/microedition/lcdui/Canvas";
        return kind==LongFrameCall::Work&&d=="()V"&&!target->native&&!(target->flags&0x0028)&&n!="run";
    };
    auto field=[&](int cp){const auto* f=long_frame_field(method,cp);
        if(!f)return method.code.size()==2069&&static_repaint_deadline_field(method,cp)?4:0;
        if(f->desc=="J")return 1;if(f->desc=="Z")return 3;
        return f->desc=="B"||f->desc=="S"||f->desc=="C"||f->desc=="I"?2:0;};
    auto constant=[&](int cp,bool wide){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==(wide?5:3)?(wide?cls.cp[cp].l:int64_t(cls.cp[cp].a)):int64_t(0);};
    auto caught=[&](int cp){if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
        const auto name=cp_class(cls,cp);return name=="java/lang/InterruptedException"||name=="java/lang/Exception";};
    method.long_frame_pattern=recognize_long_frame_sleep(method.code,true,jvm_op_length,call,field,constant,method.handlers,caught);
    if(method.long_frame_pattern.static_repaint_deadline()){
        const auto& p=method.long_frame_pattern;
        const auto* anchor=static_repaint_deadline_field(method,p.anchor_field);
        const auto* sample=static_repaint_deadline_field(method,p.sample_field);
        const auto* period=static_repaint_deadline_field(method,p.period_field);
        if(!anchor||!sample||!period||anchor==sample||anchor==period||sample==period)method.long_frame_pattern={};
    }
    return method.long_frame_pattern;
}
static bool long_frame_environment(JavaThreadContext& t,bool sleeping=false) {
    TimerFrameTask task;
    return VMS_EXEC(g_exec_ctx).long_frame_repaint_serial<UINT64_MAX&&speed_period_us()&&!r4::state.active&&(sleeping||VMS_EXEC(g_can_suspend))&&!VMS_RS(g_paint_depth)&&
        t.state==(sleeping?ThreadState::Sleeping:ThreadState::Runnable)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_destroyed)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_game_clock).paused&&
        VMS_EXEC(g_game_clock).scale==1.0&&!t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&!timer_drawing_task(t,task);
}
static bool long_frame_entry(JavaThreadContext& t,const std::vector<Frame>& frames,size_t extra_frames) {
    if(t.ref<=0||size_t(t.ref)>=VMS_HEAP(g_heap).size()||frames.size()!=2+extra_frames)return false;
    const auto& caller=frames.front();const auto& fr=frames[1];
    if(!caller.method||caller.method->name!="run"||caller.method->desc!="()V"||
       VMS_CL(g_classes)[caller.method->class_id].name!="java/lang/Thread"||
       caller.locals.empty()||caller.locals[0].ref!=t.ref||fr.locals.empty())return false;
    const int canvas=fr.locals[0].ref;
    return canvas>0&&size_t(canvas)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[canvas].cls>=0&&
        type_compatible(canvas,"javax/microedition/lcdui/Canvas")&&
        thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==canvas&&
        find_method(VMS_HEAP(g_heap)[canvas].cls,"run","()V",true)==fr.method;
}
static bool long_frame_entry(JavaThreadContext& t,const std::vector<Frame>& frames) {
    return long_frame_entry(t,frames,0);
}
static bool long_frame_needs_canvas_entry(const LongFrameSleepPattern& p) {
    return !p.repaint_deadline()||p.static_repaint_deadline()||p.paint_bracket()||p.direct_canvas_sleep()||p.regular_repaint_sleep()||p.static_int_repaint()||p.leading_remainder();
}

static bool speed_long_sync_sleep_owned(JavaThreadContext& t,int64_t request) {
    if(VMS_EXEC(g_speed_cap)!=60||request<=120||request>250||!t.frame_due_us||
       VMS_EXEC(g_speed_budget_owner)!=&t||VMS_EXEC(g_active_stack)!=&t.frames||
       !long_frame_environment(t)||VMS_EXEC(g_lifecycle_busy)||startup_live()||g_timer_clock_owner||
       !long_frame_entry(t,t.frames)||t.interrupt_exception||thread_interrupted(t.ref))return false;
    const auto& fr=t.frames.back();
    const auto& stamp=t.fixed_step_paint;
    const int canvas=fr.locals[0].ref;
    const auto& receipt=VMS_DIAG(g_p1);
    if(!stamp.clean||stamp.method!=fr.method||stamp.draw!=t.owned_draws||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||VMS_RS(g_repaint)||
       !(receipt.draw_canvas==resource_key_of(canvas))||receipt.draw_id!=receipt.present_draw_id||
       fr.sync_acquired||fr.init_class>=0||!fr.stack.empty()||fr.locals.size()!=3||
       !fr.locals[1].is_long||fr.locals[1].l!=request)return false;
    const auto& p=long_frame_pattern(*fr.method);
    if(!p.synchronous_canvas_sleep()||fr.op_pc!=p.sleep_pc||fr.pc!=p.sleep_pc+3||stamp.service_pc!=p.start_pc)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& fields=heap[canvas].fields;
    if(size_t(p.scene_slot)>=fields.size()||size_t(p.phase_holder_slot)>=fields.size())return false;
    const auto& scene=fields[p.scene_slot];
    const auto& holder=fields[p.phase_holder_slot];
    if(scene.is_long||scene.ref||scene.i!=2001||holder.is_long||holder.ref<=0||size_t(holder.ref)>=heap.size())return false;
    const auto& controller=heap[holder.ref];
    if(controller.cls!=p.phase_owner||size_t(p.phase_slot)>=controller.fields.size())return false;
    const auto& phase=controller.fields[p.phase_slot];
    if(phase.is_long||phase.ref||phase.i!=1)return false;
    for(const auto& monitor:VMS_EXEC(g_monitors))
        if(monitor.second.owner==&t&&monitor.second.depth>0)return false;
    int64_t base=0,adjustment=0,start=0,end=0;
    if(!long_frame_value(fr,p.period_field,base)||!long_frame_value(fr,p.guard_field,adjustment)||
       !long_frame_value(fr,p.anchor_field,start)||!long_frame_value(fr,p.sample_field,end)||
       start<0||end<start||end-start>120)return false;
    const int64_t budget=int_bits(uint32_t(base)-uint32_t(adjustment)*15u);
    if(budget-(end-start)!=request)return false;
    if(wait_trace_on)log_line("LONG_SYNC_CANVAS_SLEEP request_ms="+std::to_string(request));
    return true;
}

static bool canvas_delay_period(const Frame& fr,const LongFrameSleepPattern& p,int64_t& result) {
    using Delay=LongFrameSleepPattern::CanvasDelay;
    if(p.canvas_delay==Delay::Fixed) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto* guard=wrapped_wait_field(cls,fr.method->class_id,p.guard_field,"Z",true,true);
        if(!guard||cls.init_state!=2||size_t(guard->slot)>=cls.statics.size())return false;
        const auto& live=cls.statics[guard->slot];
        if(live.is_long||live.ref||live.i!=1)return false;
        result=p.base_ms;
        return true;
    }
    if(p.canvas_delay==Delay::Leading)return long_frame_value(fr,p.period_field,result);
    int64_t live=0;
    if(!long_frame_value(fr,p.guard_field,live)||live!=1)return false;
    const auto* holder=long_frame_field(*fr.method,p.holder_field);
    const auto* period=long_frame_field(*fr.method,p.period_field);
    const auto& heap=VMS_HEAP(g_heap);
    if(!holder||!period||fr.locals.empty())return false;
    const int canvas=fr.locals[0].ref;
    if(canvas<=0||size_t(canvas)>=heap.size()||size_t(holder->slot)>=heap[canvas].fields.size())return false;
    const auto& state=heap[canvas].fields[holder->slot];
    if(state.is_long||state.ref<=0||size_t(state.ref)>=heap.size())return false;
    const auto& object=heap[state.ref];
    if(object.cls!=period->owner||size_t(period->slot)>=object.fields.size())return false;
    const auto& delay=object.fields[period->slot];
    if(delay.is_long||delay.ref)return false;
    result=int_bits(uint32_t(delay.i)+uint32_t(p.base_ms));
    return true;
}

static bool long_frame_identity(const Frame& fr,const LongFrameSleepState& s,size_t depth) {
    const int ref=s.canvas;const int64_t age=paint_clock_us()-s.start_us;
    return s.active&&s.epoch==resver::g_epoch&&s.cap==VMS_EXEC(g_speed_cap)&&s.depth==depth&&
        fr.method==s.method&&!fr.locals.empty()&&
        (s.pattern.static_sync_deadline()?static_sync_deadline_entry(fr,s.pattern,ref):fr.locals[0].ref==ref)&&
        ref>0&&size_t(ref)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[ref].cls>=0&&
        (!(s.pattern.split_sleep()||s.pattern.repaint_deadline())||s.clock_epoch==VMS_EXEC(g_game_clock).real_us)&&
        VMS_HEAP(g_heap)[ref].generation==s.generation&&ref==VMS_RS(g_current)&&ref==VMS_RS(g_shown)&&age>=0&&age<=250000;
}
static bool regular_sleep_guard(const Frame&,const LongFrameSleepPattern&);
static bool long_frame_guards(const Frame& fr,const LongFrameSleepPattern& p) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(p.repaint_deadline()&&switch_present_is_async())return false;
#endif
    if(p.regular_repaint_sleep())return VMS_EXEC(g_speed_cap)==60&&frame_wait_real_clock()&&!startup_live()&&
        !g_timer_clock_owner&&regular_sleep_guard(fr,p);
    if(p.sync_remainder())return VMS_EXEC(g_speed_cap)==60&&!startup_live()&&!g_timer_clock_owner&&
        frame_wait_real_clock()&&!VMS_EXEC(g_lifecycle_busy)&&!VMS_EXEC(g_midlet_resume)&&
        (p.static_sync_deadline()?static_sync_deadline_scene(fr,p):sync_remainder_scene(fr,p));
    if(p.leading_remainder()) {
        int64_t running=0,period=0,scene=0;
        const int canvas=fr.locals.empty()?0:fr.locals[0].ref;
        return VMS_EXEC(g_speed_cap)==60&&!startup_live()&&!g_timer_clock_owner&&frame_wait_real_clock()&&
            !VMS_EXEC(g_lifecycle_busy)&&!VMS_EXEC(g_midlet_resume)&&
            canvas>0&&size_t(canvas)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[canvas].cls==fr.method->class_id&&
            frame_wait_static_int(fr,p.guard_field,running,"Z")&&running==1&&
            frame_wait_static_int(fr,p.period_field,period,"I")&&period==p.period_ms&&
            frame_wait_static_int(fr,p.scene_field,scene,"I")&&scene==p.scene_value;
    }
    if(p.static_int_repaint()) {
        int64_t value=0;
        return VMS_EXEC(g_speed_cap)==60&&!startup_live()&&!g_timer_clock_owner&&frame_wait_real_clock()&&
            !VMS_EXEC(g_lifecycle_busy)&&!VMS_EXEC(g_midlet_resume)&&
            static_int_repaint_period(fr,p,value)&&static_int_repaint_scene(fr,p);
    }
    if(p.direct_canvas_sleep()) {
        if(VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_lifecycle_busy)||startup_live()||g_timer_clock_owner||
           !frame_wait_real_clock())return false;
        int64_t period=0;
        return canvas_delay_period(fr,p,period)&&period>120&&period<=p.period_ms;
    }
    if(p.paint_bracket()) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto* running=wrapped_wait_field(cls,fr.method->class_id,p.guard_field,"Z",true,true);
        const auto* paused=wrapped_wait_field(cls,fr.method->class_id,p.exit_field,"Z",true,true);
        return running&&paused&&running->slot>=0&&paused->slot>=0&&
            size_t(running->slot)<cls.statics.size()&&size_t(paused->slot)<cls.statics.size()&&
            cls.init_state==2&&cls.statics[running->slot].i==1&&cls.statics[paused->slot].i==0&&
            !startup_live()&&!g_timer_clock_owner&&frame_wait_real_clock();
    }
    if(p.static_repaint_deadline()) {
        int64_t running=0,period=0;
        return !startup_live()&&!g_timer_clock_owner&&frame_wait_real_clock()&&
            long_frame_value(fr,p.guard_field,running)&&running==1&&
            static_repaint_deadline_value(fr,p.period_field,period)&&period==p.period_ms;
    }
    if(p.repaint_deadline()) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto* period=pacing_loaded_static_long(cls,p.period_field);
        int64_t stopped=1;
        if(!period||(period->flags&0x0040)||!frame_wait_real_clock()||startup_live()||
           !long_frame_value(fr,p.guard_field,stopped)||stopped)return false;
        const auto& fields=VMS_CL(g_classes)[period->owner].statics;
        return fields[period->slot].is_long&&fields[period->slot].l==p.period_ms;
    }
    if(p.scene_sleep()) {
        int64_t scene=0,running=0,countdown=0;
        return VMS_EXEC(g_speed_cap)==60&&!startup_live()&&!g_timer_clock_owner&&frame_wait_real_clock()&&
            long_frame_value(fr,p.scene_field,scene)&&scene==p.scene_value&&
            long_frame_value(fr,p.guard_field,running)&&running==1&&
            long_frame_value(fr,p.exit_field,countdown)&&countdown==0;
    }
    if(p.split_sleep()) {
        const int canvas=fr.locals[0].ref;
        const auto& heap=VMS_HEAP(g_heap);
        if(startup_live()||!frame_wait_real_clock()||canvas<=0||size_t(canvas)>=heap.size()||
           heap[canvas].cls!=fr.method->class_id)return false;
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto& fields=heap[canvas].fields;
        auto equals=[](const auto& values,int slot,int expected) {
            return slot>=0&&size_t(slot)<values.size()&&!values[slot].is_long&&!values[slot].ref&&values[slot].i==expected;
        };
        return cls.init_state==2&&equals(cls.statics,p.running_slot,1)&&equals(fields,p.scene_slot,15)&&
            equals(fields,p.pause_slot,0)&&equals(fields,p.option_slot,p.base_ms)&&
            (!p.complement_sleep()||(VMS_EXEC(g_speed_cap)==60&&equals(fields,p.phase_slot,2)));
    }
    int64_t value=0;
    return (!p.guard_field||(long_frame_value(fr,p.guard_field,value)&&value==1))&&
        (!p.exit_field||(long_frame_value(fr,p.exit_field,value)&&value==0));
}
static void long_frame_begin(JavaThreadContext& t,const Frame& fr,const LongFrameSleepPattern& p,size_t depth,int canvas=0) {
    auto& s=t.long_frame_sleep;s.reset();s.method=fr.method;s.pattern=p;s.depth=depth;
    s.canvas=canvas?canvas:fr.locals[0].ref;s.cap=VMS_EXEC(g_speed_cap);s.epoch=resver::g_epoch;
    if(p.split_sleep()||p.repaint_deadline())s.clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.generation=VMS_HEAP(g_heap)[s.canvas].generation;s.start_us=paint_clock_us();s.draws=t.owned_draws;s.active=true;
}
#include "regular_repaint_sleep_runtime.inc"
static void speed_long_frame_clock(const Frame& fr,int64_t now) {
    if(!speed_period_us())return;
    // Reject unrelated clock sites through immutable metadata before touching
    // per-thread pacing or resolving any fields on their hot polling path.
    const auto& p=long_frame_pattern(*fr.method);if(!p.valid()||p.kind!=1)return;
    auto& t=current_context();
    if(!long_frame_environment(t)||fr.locals.empty()||fr.locals[0].ref!=VMS_RS(g_current)||VMS_RS(g_current)!=VMS_RS(g_shown))return;
    auto& s=t.long_frame_sleep;const auto* stack=VMS_EXEC(g_active_stack);if(!stack||stack!=&t.frames||!long_frame_entry(t,*stack))return;
    if(fr.op_pc==p.start_pc){long_frame_begin(t,fr,p,stack->size());s.start_ms=now;s.period_ms=p.period_ms;}
    else if(fr.op_pc==p.end_pc){int64_t anchor=0;
        s.complete=long_frame_identity(fr,s,stack->size())&&s.request&&
            long_frame_value(fr,p.anchor_field,anchor)&&anchor==s.start_ms&&now>=anchor&&now-anchor<=p.period_ms;
        if(s.complete)s.elapsed_ms=now-anchor;else s.reset();
    }
}
#include "wrapped_repaint_gate.inc"
#include "nested_split_repaint.inc"
static void speed_long_frame_repaint(int canvas) {
    auto& serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    // Saturation disables admission rather than allowing an old token to alias.
    if(serial==UINT64_MAX)return;++serial;
    auto& t=current_context();auto& s=t.long_frame_sleep;s.request=0;s.awaiting=false;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!speed_period_us()||!stack||stack->empty())return;
    if(stack==&t.frames&&(arm_regular_repaint_sleep(t,canvas,*stack,serial)||
       wrapped_repaint_gate_begin(t,canvas,serial)||speed_nested_split_repaint_requested(t,canvas,serial)))return;
    const auto& top=stack->back();
    const bool region=VMS_EXEC(g_speed_cap)==60&&stack->size()==3&&top.op_pc==48&&top.pc==51&&
        top.method->desc=="(IIII)V"&&top.method->name=="repaint"&&top.locals.size()>=5&&top.locals[0].ref==canvas&&
        VMS_CL(g_classes)[top.method->class_id].name=="javax/microedition/lcdui/Canvas"&&top.stack.empty();
    const bool nested=stack->size()==4&&top.method->code.size()==52&&top.op_pc==48&&(*stack)[1].op_pc==44;
    const bool nested_deadline=stack->size()==3&&top.op_pc==126&&(*stack)[1].op_pc==71&&
        (*stack)[1].method->code.size()==81;
    const auto& fr=(nested||region||nested_deadline)?(*stack)[1]:top;
    const auto& p=long_frame_pattern(*fr.method);
    if(!p.valid()||fr.op_pc!=p.repaint_pc)return;
    if(p.static_sync_deadline()) {
        int64_t anchor=0,period=p.period_ms;
        if(stack!=&t.frames||!long_frame_environment(t)||VMS_RS(g_repaint)||
           canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||!static_sync_worker(t,fr,p,canvas)||
           fr.pc!=p.repaint_pc+3||!fr.stack.empty()||!long_frame_guards(fr,p))return;
        if(p.repaint_helper) {
            if(!nested_deadline||fr.locals.size()<7||!fr.locals[1].is_long)return;
            anchor=fr.locals[1].l;
        } else if(!static_repaint_deadline_value(fr,p.anchor_field,anchor))return;
        if(anchor<0||(p.period_field&&!frame_wait_static_int(fr,p.period_field,period))||period<20||period>125)return;
        long_frame_begin(t,fr,p,p.repaint_helper?stack->size()-1:stack->size(),canvas);
        s.start_ms=anchor;s.period_ms=period;s.request=serial;
        if(p.holder_field) {
            const int scene=sync_deadline_scene_ref(fr,p);
            if(scene<=0||size_t(scene)>=VMS_HEAP(g_heap).size()){s.reset();return;}
            s.scene_ref=scene;s.scene_generation=VMS_HEAP(g_heap)[scene].generation;
        }
        return;
    }
    if(nested!=(p.repaint_helper!=nullptr))return;
    if(region&&(p.canvas_delay!=LongFrameSleepPattern::CanvasDelay::Rectangle||
       top.method!=find_method(fr.method->class_id,"repaint","(IIII)V",true)))return;
    if(nested) {
        const auto& helper=(*stack)[2];
        if(top.method!=p.repaint_wrapper||top.pc!=51||!top.stack.empty()||top.locals.empty()||top.locals[0].ref!=canvas||
           helper.method!=p.repaint_helper||helper.op_pc!=9||helper.pc!=12||!helper.stack.empty()||
           helper.locals.empty()||helper.locals[0].ref!=canvas)return;
    }
    if(stack!=&t.frames||(long_frame_needs_canvas_entry(p)&&
       !long_frame_entry(t,*stack,nested?2:region?1:0))||!long_frame_environment(t)||canvas<=0||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||fr.locals.empty()||fr.locals[0].ref!=canvas||!long_frame_guards(fr,p))return;
    int64_t value=0;
    if(p.direct_canvas_sleep()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||!fr.entry_checked||
           fr.sync_acquired||fr.init_class>=0||t.interrupt_exception||thread_interrupted(t.ref)||
           !canvas_delay_period(fr,p,value))return;
        for(const auto& monitor:VMS_EXEC(g_monitors))
            if(monitor.second.owner==&t&&monitor.second.depth>0)return;
        long_frame_begin(t,fr,p,region?stack->size()-1:stack->size());
        s.period_ms=value;
    }else if(p.kind==2){
        if(!long_frame_value(fr,p.period_field,value))return;
        const int64_t period=int64_t(p.base_ms)-int64_t(p.step_ms)*value;
        if(period<=120||period>250)return;
        long_frame_begin(t,fr,p,stack->size());s.period_ms=period;s.complete=true;
    }else if(p.sync_remainder()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||
           !long_frame_entry(t,*stack)||!long_frame_value(fr,p.anchor_field,value)||value<0)return;
        long_frame_begin(t,fr,p,stack->size());s.start_ms=value;
    }else if(p.static_int_repaint()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||
           !static_int_repaint_period(fr,p,value))return;
        long_frame_begin(t,fr,p,2);s.period_ms=value;
    }else if(p.scene_sleep()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3)return;
        long_frame_begin(t,fr,p,stack->size());
    }else if(p.leading_remainder()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||
           !static_repaint_deadline_value(fr,p.anchor_field,value)||value<0||value>INT64_MAX-p.period_ms)return;
        long_frame_begin(t,fr,p,stack->size());s.period_ms=p.period_ms;s.start_ms=value;
    }else if(p.static_repaint_deadline()||p.paint_bracket()) {
        if(VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||
           !static_repaint_deadline_value(fr,p.anchor_field,value)||value<0||value>INT64_MAX-p.period_ms)return;
        long_frame_begin(t,fr,p,stack->size());
        s.period_ms=p.period_ms;s.start_ms=value;
        if(p.paint_bracket())t.frame_due_us=0;
    }else if(p.repaint_deadline()) {
        if(t.ref<=0||VMS_RS(g_repaint)||!fr.stack.empty()||fr.pc!=p.repaint_pc+3||
           fr.locals.size()<5||!fr.locals[3].is_long||fr.locals[3].l<0)return;
        long_frame_begin(t,fr,p,stack->size());
        s.period_ms=p.period_ms;s.start_ms=fr.locals[3].l;
    }else if(p.split_sleep()) {
        if(!fr.stack.empty()||fr.pc!=p.repaint_pc+3||fr.locals.size()<4||!fr.locals[1].is_long)return;
        long_frame_begin(t,fr,p,stack->size());s.period_ms=p.period_ms;s.start_ms=fr.locals[1].l;
    }else if(!long_frame_identity(fr,s,stack->size())||!long_frame_value(fr,p.anchor_field,value)||value!=s.start_ms)return;
    s.request=serial;
}
static bool long_frame_expression(const JavaThreadContext& t,const Frame& fr,const LongFrameSleepState& s) {
    int64_t value=0;const auto& p=s.pattern;
    if(!long_frame_guards(fr,p))return false;
    if(p.regular_repaint_sleep())return regular_sleep_expression(fr,s);
    if(p.static_int_repaint()) {
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            static_int_repaint_period(fr,p,value)&&value==s.period_ms&&s.requested_ms==value&&
            std::none_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& m){
                return m.second.owner==&t&&m.second.depth>0;
            });
    }
    if(p.scene_sleep()) {
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            long_frame_value(fr,p.period_field,value)&&value==s.requested_ms;
    }
    if(p.direct_canvas_sleep())
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            canvas_delay_period(fr,p,value)&&value==s.period_ms&&value==s.requested_ms;
    if(p.paint_bracket()){
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            static_repaint_deadline_value(fr,p.anchor_field,value)&&value==s.start_ms&&
            fr.locals.size()==3&&fr.locals[1].is_long&&fr.locals[1].l==s.requested_ms&&
            s.requested_ms>0&&s.requested_ms<=p.period_ms;
    }
    if(p.static_repaint_deadline()){
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            s.requested_ms==p.period_ms&&static_repaint_deadline_value(fr,p.anchor_field,value)&&value==s.start_ms;
    }
    if(p.leading_remainder()) {
        // The leading sleep may already have used the preceding frame's slot.
        // Its live elapsed time, rather than the nominal 10 ms, bounds the remainder.
        return fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
            static_repaint_deadline_value(fr,p.anchor_field,value)&&value==s.start_ms&&
            s.requested_ms>0&&s.requested_ms<=p.period_ms&&
            std::none_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& lock) {
                return lock.second.owner==&t&&lock.second.depth>0;
            });
    }
    if(p.repaint_deadline()) {
        if(fr.op_pc!=p.sleep_pc||fr.pc!=p.sleep_pc+3||!fr.stack.empty()||fr.locals.size()<5||
           !fr.locals[1].is_long||!fr.locals[3].is_long||fr.locals[3].l!=s.start_ms||
           fr.locals[1].l<s.start_ms)return false;
        const int64_t elapsed=fr.locals[1].l-s.start_ms;
        return elapsed<p.period_ms&&s.requested_ms==p.period_ms-elapsed;
    }
    if(p.complement_sleep()&&fr.op_pc==44)
        return s.complete&&fr.pc==47&&fr.stack.empty()&&s.requested_ms==p.step_ms;
    if(p.split_sleep())return s.complete&&fr.op_pc==p.sleep_pc&&fr.pc==p.sleep_pc+3&&fr.stack.empty()&&
        fr.locals.size()>=4&&fr.locals[1].is_long&&fr.locals[1].l==s.start_ms&&
        fr.locals[3].is_long&&fr.locals[3].l==s.elapsed_ms&&s.elapsed_ms>=0&&s.elapsed_ms<p.period_ms&&
        s.requested_ms==p.period_ms-s.elapsed_ms;
    if(p.kind==1)return s.complete&&long_frame_value(fr,p.anchor_field,value)&&value==s.elapsed_ms&&
        s.elapsed_ms>=0&&s.elapsed_ms<=p.period_ms&&s.requested_ms==p.period_ms-s.elapsed_ms;
    return long_frame_value(fr,p.period_field,value)&&int64_t(p.base_ms)-int64_t(p.step_ms)*value==s.period_ms&&s.requested_ms==s.period_ms;
}
static bool sync_remainder_sleep_ready(JavaThreadContext& t,int64_t requested,bool sleeping) {
    const auto& s=t.long_frame_sleep;
    const auto& p=s.pattern;
    if(!p.sync_remainder()||!s.split_frame_due_us||!s.request||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||!long_frame_environment(t,sleeping)||
       t.frames.size()!=s.depth+unsigned(p.sleep_wrapper!=nullptr)||
       t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||VMS_RS(g_repaint)||
       t.interrupt_exception||thread_interrupted(t.ref))return false;
    const auto& loop=t.frames[1];
    if(!long_frame_identity(loop,s,s.depth)||!long_frame_guards(loop,p)||
       loop.op_pc!=p.sleep_pc||loop.pc!=p.sleep_pc+3||!loop.stack.empty())return false;
    if(p.static_sync_deadline()) {
        if(!(p.holder_field?static_sync_worker(t,loop,p,s.canvas):long_frame_entry(t,t.frames,true))||
           !static_sync_deadline_sample(loop,s,requested)||
           (p.holder_field&&(sync_deadline_scene_ref(loop,p)!=s.scene_ref||s.scene_ref<=0||
           size_t(s.scene_ref)>=VMS_HEAP(g_heap).size()||
           VMS_HEAP(g_heap)[s.scene_ref].generation!=s.scene_generation)))return false;
    } else if(!long_frame_entry(t,t.frames,p.sleep_wrapper!=nullptr)||!sync_remainder_operands(loop,s,requested))return false;
    if(p.sleep_wrapper) {
        const auto& child=t.frames.back();
        if(child.method!=p.sleep_wrapper||child.op_pc!=1||child.pc!=4||!child.stack.empty()||
           child.locals.empty()||!child.locals[0].is_long||child.locals[0].l!=requested)return false;
    }
    return std::none_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& l){
        return l.second.owner==&t&&l.second.depth>0;
    });
}

static bool speed_sync_remainder_original_sleep(JavaThreadContext& t,int64_t requested) {
    return VMS_EXEC(g_active_stack)==&t.frames&&t.frame_due_us>0&&
        t.frame_due_us==t.long_frame_sleep.split_frame_due_us&&sync_remainder_sleep_ready(t,requested,false);
}

static void pace_repaint_deadline_sleep(JavaThreadContext& t) {
    auto& s=t.long_frame_sleep;
    const int64_t now=paint_clock_us();
    const int64_t target=s.pattern.nested_split_remainder()?s.split_frame_due_us-2000:s.split_frame_due_us;
    const bool early=s.pattern.leading_remainder()||(s.pattern.nested_split_remainder()&&!s.elapsed_ms);
    const int64_t wake=early?now+1000:std::max(now+1000,target);
    if(wake/1000>=t.wake){s.reset();return;}
    if(s.pattern.regular_repaint_sleep()&&wait_trace_on)
        log_line("REGULAR_REPAINT_SLEEP bci="+std::to_string(s.pattern.sleep_pc)+
            " requested_ms="+std::to_string(s.requested_ms));
    s.awaiting=false;s.complete=true;
    s.split_wake_us=t.wake_us=wake;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)
        wait_trace_emit(t,"retime",s.pattern.scene_sleep()?"scene_frame_sleep":
            s.pattern.static_int_repaint()?"static_int_repaint_sleep":
            s.pattern.static_sync_deadline()?"static_sync_deadline_sleep":
            s.pattern.sync_remainder()?"sync_canvas_remainder_sleep":
            s.pattern.leading_remainder()?"leading_remainder_sleep":
            s.pattern.wrapped_repaint_gate()?"wrapped_repaint_gate_sleep":
            s.pattern.nested_split_remainder()?"nested_split_remainder_sleep":
            s.pattern.paint_bracket()?"paint_bracket_remainder":"repaint_deadline_sleep",now,0);
}

static void speed_long_frame_sleep(int64_t requested,bool join) {
    auto& t=current_context();auto& s=t.long_frame_sleep;const auto* stack=VMS_EXEC(g_active_stack);
    if(s.pattern.sync_remainder()) {
        if(join||!VMS_EXEC(g_can_suspend)||stack!=&t.frames||t.wake_us||t.wake<=monotonic_ms()||
           t.frame_due_us!=s.split_frame_due_us||!sync_remainder_sleep_ready(t,requested,true)){s.reset();return;}
        s.requested_ms=requested;
        t.frame_due_us=0;
        pace_repaint_deadline_sleep(t);
        return;
    }
    // The two post-paint sleeps spend one paint deadline. The first wake
    // retains only this receipt, so no unrelated sleep can consume the credit.
    if(s.pattern.complement_sleep()&&s.complete&&!s.split_wake_us&&s.split_frame_due_us) {
        if(join||!VMS_EXEC(g_can_suspend)||stack!=&t.frames||t.frames.empty()||
           !long_frame_environment(t,true)||!long_frame_entry(t,t.frames)||VMS_RS(g_repaint)||
           t.wake_us||t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||
           s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
           t.interrupt_exception||thread_interrupted(t.ref)||t.wake<=monotonic_ms()) {s.reset();return;}
        const auto& fr=t.frames.back();
        s.requested_ms=requested;
        if(fr.op_pc!=44||!long_frame_identity(fr,s,t.frames.size())||!long_frame_expression(t,fr,s)) {s.reset();return;}
        pace_repaint_deadline_sleep(t);
        return;
    }
    if(s.pattern.wrapped_repaint_gate()) {
        if(join||!VMS_EXEC(g_can_suspend)||stack!=&t.frames||requested<=0||requested>s.period_ms||
           !wrapped_repaint_gate_sleep_site(t,s,requested)||t.frame_due_us||t.wake_us||t.wake<=monotonic_ms()||
           t.owned_draws!=s.draws+unsigned(s.split_frame_due_us>0)) {s.reset();return;}
        s.requested_ms=requested;s.awaiting=true;
        if(s.split_frame_due_us&&VMS_EXEC(g_speed_budget_owner)==&t&&!VMS_RS(g_repaint))pace_repaint_deadline_sleep(t);
        return;
    }
    if(s.pattern.nested_split_remainder()) {
        if(join||!VMS_EXEC(g_can_suspend)||stack!=&t.frames||t.wake_us||t.wake<=monotonic_ms()||
           !nested_split_repaint_site(t,s,requested,true)) {s.reset();return;}
        if(!s.split_frame_due_us) {
            if(s.complete||t.frame_due_us||!VMS_RS(g_repaint)) {s.reset();return;}
            s.requested_ms=requested;s.awaiting=true;
            return;
        }
        if(s.complete) {
            if(stack->size()!=4||t.frame_due_us||
               !static_repaint_deadline_value(stack->back(),s.pattern.sample_field,s.elapsed_ms)) {s.reset();return;}
        } else {
            if(t.frame_due_us!=s.split_frame_due_us) {s.reset();return;}
            t.frame_due_us=0;
        }
        s.requested_ms=requested;
        pace_repaint_deadline_sleep(t);
        return;
    }
    const bool split=s.pattern.split_sleep();
    const bool deadline=s.pattern.repaint_deadline();
    const bool invalid_request=s.pattern.scene_sleep()?(requested<70||requested>160):
        s.pattern.regular_repaint_sleep()?
        (requested<=120||requested>2*s.period_ms):
        (split||deadline)?(requested<=0||requested>s.pattern.period_ms):(requested<=120||requested>250);
    if(join||invalid_request||(deadline&&s.split_frame_due_us&&VMS_RS(g_repaint))||
       (s.pattern.static_repaint_deadline()&&s.complete)||
       !s.request||!VMS_EXEC(g_can_suspend)||!stack||stack!=&t.frames||stack->empty()||
       (long_frame_needs_canvas_entry(s.pattern)&&!long_frame_entry(t,*stack))||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||!long_frame_environment(t,true)||
       !long_frame_identity(stack->back(),s,stack->size())||stack->back().op_pc!=s.pattern.sleep_pc||
       t.owned_draws!=s.draws+unsigned(deadline&&s.split_frame_due_us>0)||t.wake_us||
       t.wake<=monotonic_ms()||((split||deadline)&&t.frame_due_us)){s.reset();return;}
    if(split) {
        const auto& locals=stack->back().locals;
        if(locals.size()<4||!locals[3].is_long){s.reset();return;}
        s.elapsed_ms=locals[3].l;s.complete=true;
    }
    s.requested_ms=requested;
    if(!long_frame_expression(t,stack->back(),s)){s.reset();return;}
    s.awaiting=true; // Original Java sleep and deadline remain untouched here.
    if(deadline&&s.split_frame_due_us)pace_repaint_deadline_sleep(t);
}
static uint64_t speed_long_frame_paint_token(JavaThreadContext* owner,int canvas) {
    if(!owner)return 0;const auto& s=owner->long_frame_sleep;
    return s.active&&(s.awaiting||(s.pattern.repaint_deadline()&&!s.split_frame_due_us))&&
        s.canvas==canvas&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.request:0;
}
static void speed_long_frame_paint_failed(JavaThreadContext* owner,int canvas,uint64_t request) {
    if(!owner||!request)return;
    auto& s=owner->long_frame_sleep;
    if((s.awaiting||(s.pattern.repaint_deadline()&&!s.split_frame_due_us))&&s.request==request&&s.canvas==canvas)s.reset();
}
static void speed_long_frame_painted(JavaThreadContext* owner,int canvas,uint64_t request,
                                     bool independent=true,bool completed_budget_frame=false,bool bracket_complete=false,
                                     bool synchronous=false) {
    if(!owner||!request)return;auto& t=*owner;const auto s=t.long_frame_sleep;
    if(s.pattern.sync_remainder()) {
        if(!s.active||s.request!=request||s.canvas!=canvas||s.split_frame_due_us)return;
        const auto& p=s.pattern;
        if(!synchronous||!independent||!completed_budget_frame||!long_frame_environment(t)||t.frames.empty()||
           !(p.static_sync_deadline()?(t.frames.size()>=2&&static_sync_worker(t,t.frames[1],p,canvas)):long_frame_entry(t,t.frames))||
           VMS_RS(g_repaint)||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
           t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||t.frame_due_us<=0||
           t.interrupt_exception||thread_interrupted(t.ref)) {t.long_frame_sleep.reset();return;}
        const auto& fr=t.frames[1];
        const auto& leaf=t.frames.back();
        if(!long_frame_identity(fr,s,t.frames.size()-unsigned(p.repaint_helper!=nullptr))||!long_frame_guards(fr,p)||
           leaf.op_pc!=p.service_pc||leaf.pc!=p.service_pc+3||!leaf.stack.empty()) {
            t.long_frame_sleep.reset();return;
        }
        t.long_frame_sleep.split_frame_due_us=t.frame_due_us;
        return;
    }
    if(s.pattern.nested_split_remainder()) {
        auto& live=t.long_frame_sleep;
        if(!s.active||s.request!=request||s.canvas!=canvas||s.split_frame_due_us)return;
        if(!independent||!completed_budget_frame||VMS_RS(g_repaint)||!t.frame_due_us||
           &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||t.wake_us) {live.reset();return;}
        live.draws=t.owned_draws;live.split_frame_due_us=t.frame_due_us;
        if(s.awaiting) {
            if(!nested_split_repaint_site(t,live,s.requested_ms,true)) {live.reset();return;}
            t.frame_due_us=0;
            pace_repaint_deadline_sleep(t);
        } else if(!synchronous||!nested_split_repaint_live(t,live,false))live.reset();
        return;
    }
    if(s.pattern.wrapped_repaint_gate()) {
        if(!s.active||s.request!=request||s.canvas!=canvas||s.split_frame_due_us)return;
        const bool sleeping=s.awaiting;
        if(!independent||!completed_budget_frame||VMS_RS(g_repaint)||
           !(sleeping?wrapped_repaint_gate_sleep_site(t,s,s.requested_ms):wrapped_repaint_gate_live(t,s,false))||
           t.owned_draws!=s.draws+1||t.frame_due_us<=0||&t!=VMS_EXEC(g_speed_budget_owner)||t.wake_us) {
            t.long_frame_sleep.reset();return;
        }
        t.long_frame_sleep.split_frame_due_us=t.frame_due_us;
        t.frame_due_us=0;
        if(sleeping)pace_repaint_deadline_sleep(t);
        return;
    }
    if(s.pattern.repaint_deadline()&&s.active&&s.request==request&&s.canvas==canvas&&!s.split_frame_due_us) {
        const bool sleeping=s.awaiting;
        // The elapsed-publishing loop may yield inside paint. Its allowance
        // comes from one successful budgeted frame on the unchanged ticket.
        if(!completed_budget_frame||(s.pattern.paint_bracket()?!bracket_complete:(!independent&&s.pattern.repaint_pc!=31))||
           VMS_RS(g_repaint)||
           request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
           !long_frame_environment(t,sleeping)||t.frames.empty()||
           !long_frame_identity(t.frames.back(),s,t.frames.size())||!long_frame_guards(t.frames.back(),s.pattern)||
           (sleeping&&!long_frame_expression(t,t.frames.back(),s))||t.owned_draws!=s.draws+1||
           t.frame_due_us<=0||&t!=VMS_EXEC(g_speed_budget_owner)||t.wake_us||t.interrupt_exception||
           thread_interrupted(t.ref)) { t.long_frame_sleep.reset();return; }
        t.long_frame_sleep.split_frame_due_us=t.frame_due_us;
        t.frame_due_us=0;
        if(sleeping)pace_repaint_deadline_sleep(t);
        return;
    }
    if(!s.awaiting||s.request!=request||s.canvas!=canvas)return;
    t.long_frame_sleep.reset();
    if(request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||!long_frame_environment(t,true)||
       !long_frame_entry(t,t.frames)||!long_frame_identity(t.frames.back(),s,t.frames.size())||
       t.frames.back().op_pc!=s.pattern.sleep_pc||!long_frame_expression(t,t.frames.back(),s)||
       t.owned_draws!=s.draws+1||t.frame_due_us<=0||&t!=VMS_EXEC(g_speed_budget_owner)||
       t.wake_us||t.wake<=monotonic_ms()||t.interrupt_exception||thread_interrupted(t.ref))return;
    const int64_t now=paint_clock_us(),due=t.frame_due_us;
    if(s.pattern.scene_sleep()) {
        if(!independent||!completed_budget_frame||VMS_RS(g_repaint))return;
        t.long_frame_sleep=s;
        t.long_frame_sleep.split_frame_due_us=due;
        t.frame_due_us=0;
        pace_repaint_deadline_sleep(t);
        return;
    }
    if(s.pattern.split_sleep()) {
        if(!independent||VMS_RS(g_repaint))return;
        // Retain the ordinary wake as a fallback and the one paint credit for
        // the original second sleep. Reserve as much of its requested delay
        // as fits before that frame's existing host deadline.
        const int64_t wake=std::max(now+1000,due-int64_t(s.pattern.step_ms)*1000);
        if(wake>=due||wake/1000>=t.wake)return;
        t.long_frame_sleep=s;
        t.long_frame_sleep.awaiting=false;
        t.long_frame_sleep.split_wake_us=t.wake_us=wake;
        t.long_frame_sleep.split_frame_due_us=due;
        if(s.pattern.complement_sleep())t.frame_due_us=0;
        else VMS_EXEC(g_speed_cut_us)+=t.wake*1000-wake;
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::Frame);
        if(wait_trace_on&&t.wait_trace.id) {
            const auto extra=" original_deadline_ms="+std::to_string(t.wake)+" paced_deadline_us="+std::to_string(wake)+
                " frame_deadline_us="+std::to_string(due)+" bci="+std::to_string(s.pattern.sleep_pc);
            wait_trace_emit(t,"retime","split_frame_sleep",now,0,extra.c_str());
        }
        return;
    }
    const int64_t wake=speed_owned_frame_deadline(due,now,s.requested_ms,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    if(wake<=0)return;
    t.frame_due_us=0;t.sleep_paced=true;t.wake_us=wake;t.wake=thread_deadline(std::max<int64_t>(0,(wake-now+999)/1000));
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::LongFrame);
}

static void speed_split_frame_sleep_refresh(JavaThreadContext& t) {
    auto& s=t.long_frame_sleep;
    if(t.state!=ThreadState::Sleeping||t.wake_us!=s.split_wake_us){s.reset();return;}
    const bool deadline=s.pattern.repaint_deadline();
    const int64_t retained_credit=(deadline||s.pattern.scene_sleep()||s.pattern.complement_sleep())?0:s.split_frame_due_us;
    if(s.pattern.sync_remainder()) {
        if(!t.frame_due_us&&sync_remainder_sleep_ready(t,s.requested_ms,true))return;
    } else if(s.pattern.nested_split_remainder()) {
        if(!t.frame_due_us&&nested_split_repaint_site(t,s,s.requested_ms,true))return;
    } else if(s.pattern.wrapped_repaint_gate()) {
        if(!t.frame_due_us&&!VMS_RS(g_repaint)&&t.owned_draws==s.draws+1&&
           &t==VMS_EXEC(g_speed_budget_owner)&&wrapped_repaint_gate_sleep_site(t,s,s.requested_ms))return;
    } else if(long_frame_environment(t,true)&&!VMS_RS(g_repaint)&&!t.frames.empty()&&
       (!long_frame_needs_canvas_entry(s.pattern)||long_frame_entry(t,t.frames))&&
       long_frame_identity(t.frames.back(),s,t.frames.size())&&long_frame_expression(t,t.frames.back(),s)&&
       s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&t.owned_draws==s.draws+1&&
       &t==VMS_EXEC(g_speed_budget_owner)&&t.frame_due_us==retained_credit&&
       !t.interrupt_exception&&!thread_interrupted(t.ref))return;
    t.wake_us=0;
    s.reset();
    const auto now=paint_clock_us();
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,0,runtime_cause::Route::Unpaced);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","split_frame_sleep_restore",now,0);
}

// refresh_thread revalidates the receipt immediately before a deadline wake.
// Repay only the remaining part of this Java deadline. The retry still reads
// the shared clock and executes its original comparison and field stores.
static void static_sync_deadline_resume(const JavaThreadContext& t) {
    const auto& s=t.long_frame_sleep;
    auto& clock=VMS_EXEC(g_game_clock);
    const int64_t now=paint_clock_us(),target=(s.start_ms+s.period_ms)*1000;
    if(target>clock.value_us(now)) {
        clock.game_us=target;
        clock.real_us=now;
    }
}

// The nested form yields once after drawing, before its next remainder read.
// Keep the receipt across that original yield, then recheck it at sleep/wake.
static bool static_sync_deadline_tail_yield(const JavaThreadContext& t) {
    const auto& s=t.long_frame_sleep;
    if(s.pattern.kind!=16||t.frames.size()!=s.depth||VMS_EXEC(g_active_stack)!=&t.frames||
       !s.split_frame_due_us||s.split_frame_due_us!=t.frame_due_us||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint))return false;
    const auto& fr=t.frames.back();
    return fr.op_pc==74&&fr.pc==77&&fr.stack.empty()&&long_frame_identity(fr,s,t.frames.size());
}

// Only this loop's private comparison is changed. Java still writes its
// real sampled time and executes its original repaint and sleep calls.
static bool speed_repaint_deadline_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=current_context();
    auto& s=t.long_frame_sleep;
    if(!s.pattern.repaint_deadline()||s.pattern.regular_repaint_sleep()||s.pattern.static_int_repaint()||s.pattern.sync_remainder()||s.pattern.direct_canvas_sleep()||s.pattern.leading_remainder()||s.pattern.wrapped_repaint_gate()||s.pattern.nested_split_remainder()||!s.complete||s.split_wake_us||s.split_frame_due_us<=0||
       s.method!=fr.method||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||&fr!=&t.frames.back()||
       !long_frame_environment(t)||!long_frame_identity(fr,s,t.frames.size())||
       !long_frame_guards(fr,s.pattern)||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||VMS_RS(g_repaint)||
       paint_clock_us()<s.split_frame_due_us||!left.is_long||!right.is_long)return false;
    if(s.pattern.static_repaint_deadline()){
        int64_t anchor=0,sample=0;
        if(fr.op_pc!=s.pattern.end_pc||!long_frame_entry(t,t.frames)||t.interrupt_exception||thread_interrupted(t.ref)||
           !static_repaint_deadline_value(fr,s.pattern.anchor_field,anchor)||anchor!=s.start_ms||
           !static_repaint_deadline_value(fr,s.pattern.sample_field,sample)||sample<anchor||
           sample!=left.l||right.l!=anchor+s.period_ms)return false;
        s.reset();
        return true;
    }
    if(fr.locals.size()<5||!fr.locals[1].is_long||!fr.locals[3].is_long||fr.locals[3].l!=s.start_ms)return false;
    const int64_t now=fr.locals[1].l,last=s.start_ms,p=s.period_ms;
    if(now<last||last>INT64_MAX-p)return false;
    const bool elapsed=s.pattern.repaint_pc==31;
    if(left.l!=(elapsed?now:now-p)||right.l!=(elapsed?last+p:last))return false;
    s.reset();
    return true;
}
