#include "rts_sync_wait.h"

// Both wait routes use the same Thread.run -> visible Runnable Canvas boundary.
static bool long_frame_entry(JavaThreadContext& t,const std::vector<Frame>& frames);

static FrameWaitPattern frame_wait_bind_rts(const Method& method,bool& dependency_retry) {
    using namespace rts_sync_wait;
    if(method.native||method.flags!=0x0001||method.name!="run"||method.desc!="()V"||
       method.max_stack!=6||method.max_locals!=8)return {};
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[method.class_id];
    auto tag=[&](int cp,int wanted){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==wanted;};
    if(!matches(method.code,method.handlers,[&](int cp){
        return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");
    }))return {};
    auto cp=[&](int pc){return operand(method.code,pc);};
    auto class_id=[&](const std::string& name){
        const auto it=VMS_CL(g_class_index).find(name);
        if(it!=VMS_CL(g_class_index).end())return it->second;
        dependency_retry=true;
        return -1;
    };
    auto symbol=[&](int pc,int wanted,std::string& owner,std::string& name,std::string& desc){
        return tag(cp(pc),wanted)&&pacing_resolve_member(cls,cp(pc),owner,name,desc);
    };
    auto field=[&](int pc,int declaring,const char* desc,uint16_t flags)->const Field* {
        std::string owner,name,type;
        if(declaring<0||!symbol(pc,9,owner,name,type)||owner!=classes[declaring].name||(desc&&type!=desc))return nullptr;
        const auto* result=find_field(declaring,name,type);
        return result&&result->owner==declaring&&result->slot>=0&&result->flags==flags&&
            result->is_static==bool(flags&0x0008)?result:nullptr;
    };
    auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    auto builtin=[&](const char* owner,const char* name,const char* desc,uint16_t flags){
        const int id=class_id(owner);
        const auto* resolved=id<0?nullptr:find_method(id,name,desc,false);
        return resolved&&resolved->class_id==id&&resolved->native&&resolved->flags==flags;
    };
    const int full_canvas=class_id("com/nokia/mid/ui/FullCanvas"),runnable=class_id("java/lang/Runnable");
    if(full_canvas<0||runnable<0||cls.super_id!=full_canvas||
       std::find(cls.interfaces.begin(),cls.interfaces.end(),runnable)==cls.interfaces.end())return {};
    for(int pc:{18,22,47,54,72,79,93,100,118,125,131})
        if(!call(pc,"java/lang/System","currentTimeMillis","()J"))return {};
    if(!call(6,"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !call(wait_pc,"java/lang/Object","wait","(J)V")||
       !builtin("java/lang/System","currentTimeMillis","()J",0x0109)||
       !builtin("java/lang/Thread","currentThread","()Ljava/lang/Thread;",0x0109)||
       !builtin("java/lang/Object","wait","(J)V",0x0111)||
       !call(28,cls.name.c_str(),"isShown","()Z")||
       !call(repaint_pc,cls.name.c_str(),"repaint","()V")||
       !call(service_pc,cls.name.c_str(),"serviceRepaints","()V")||
       !frame_wait_canvas_native(method.class_id,"isShown","()Z","javax/microedition/lcdui/Displayable")||
       !frame_wait_canvas_native(method.class_id,"repaint","()V","javax/microedition/lcdui/Canvas")||
       !frame_wait_canvas_native(method.class_id,"serviceRepaints","()V","javax/microedition/lcdui/Canvas"))return {};
    for(int pc:{143,156})if(!tag(cp(pc),5)||cls.cp[cp(pc)].l!=period_ms)return {};

    const int id=method.class_id;
    const auto* thread=field(12,id,"Ljava/lang/Thread;",0x0001);
    const auto* elapsed=field(136,id,"J",0x0001);
    const auto* profile=field(114,id,"[J",0x0002);
    if(!thread||!elapsed||!profile||field(140,id,"J",0x0001)!=elapsed||field(160,id,"J",0x0001)!=elapsed)return {};
    for(int pc:{43,68,89})if(field(pc,id,"[J",0x0002)!=profile)return {};
    auto private_work=[&](int pc,const std::string& desc){
        std::string owner,name,type;
        if(!symbol(pc,10,owner,name,type)||owner!=cls.name||type!=desc)return false;
        const auto* work=find_method(id,name,type,false);
        return work&&work->class_id==id&&!work->native&&work->flags==0x0002;
    };
    const auto* input=field(36,id,nullptr,0x0001);
    const auto* releases=field(61,id,nullptr,0x0001);
    if(!input||!releases||input==releases||input->desc!=releases->desc||
       input->desc.size()<3||input->desc.front()!='L'||input->desc.back()!=';'||
       !private_work(39,"("+input->desc+")V")||!private_work(64,"("+releases->desc+")V")||
       !private_work(85,"()V"))return {};

    std::string owner,name,desc;
    if(!symbol(0,9,owner,name,desc)||desc!="Z")return {};
    const int midlet=class_id(owner),midlet_api=class_id("javax/microedition/midlet/MIDlet");
    const auto* stopped=field(0,midlet,"Z",0x0009);
    if(!stopped||midlet_api<0||classes[midlet].super_id!=midlet_api||
       !symbol(181,10,owner,name,desc)||owner!=classes[midlet].name||desc!="()V")return {};
    const auto* finish=find_method(midlet,name,desc,false);
    if(!finish||finish->class_id!=midlet||finish->native||finish->flags!=0x0009)return {};

    FrameWaitPattern proof;
    proof.start_pc=start_pc;proof.end_pc=elapsed_pc;proof.wait_pc=wait_pc;
    proof.start.local=start_local;proof.elapsed.field=cp(136);proof.period_ms=period_ms;
    proof.visible_service_pc=service_pc;proof.visible_thread_slot=thread->slot;
    proof.rts_repaint_pc=repaint_pc;proof.rts_elapsed_slot=elapsed->slot;
    proof.rts_midlet_class=midlet;proof.rts_stop_slot=stopped->slot;
    return proof;
}

static bool frame_wait_rts_live(const Frame& fr,JavaThreadContext& t,int canvas,bool continuation) {
    const auto& s=t.wait_frame;
    const auto& p=s.pattern;
    if(!frame_wait_owner_live(fr,t,canvas)||!long_frame_entry(t,t.frames)||
       &fr!=&t.frames.back()||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_lifecycle_busy)||
       VMS_EXEC(g_midlet_resume)||!fr.entry_checked||fr.sync_monitor||fr.init_class>=0||
       t.interrupt_exception||thread_interrupted(t.ref)||g_timer_clock_owner)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& current=heap[canvas];
    if(current.cls!=fr.method->class_id||(continuation&&current.generation!=s.rts_canvas_generation))return false;
    const int midlet=VMS_EXEC(g_midlet);
    if(midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls!=p.rts_midlet_class)return false;
    const auto& cls=VMS_CL(g_classes)[p.rts_midlet_class];
    if(cls.init_state!=2||size_t(p.rts_stop_slot)>=cls.statics.size())return false;
    const auto& stopped=cls.statics[p.rts_stop_slot];
    return !stopped.is_long&&!stopped.ref&&stopped.i==0;
}
