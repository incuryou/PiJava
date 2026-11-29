#include "sync_repaint_wait.h"

static bool sync_repaint_native(const Class& caller,int cp,const char* owner,const char* name,
                                const char* desc,bool is_static) {
    std::string declared,member,type;
    if(cp<=0 || size_t(cp)>=caller.cp.size() || caller.cp[cp].tag!=10 ||
       !pacing_resolve_member(caller,cp,declared,member,type) ||
       declared!=owner || member!=name || type!=desc)return false;
    const auto loaded=VMS_CL(g_class_index).find(declared);
    if(loaded==VMS_CL(g_class_index).end() || loaded->second<0 ||
       size_t(loaded->second)>=VMS_CL(g_classes).size())return false;
    const int cid=loaded->second;
    if(VMS_CL(g_classes)[cid].init_state!=2)return false;
    const Method* method=find_method(cid,name,desc,false);
    return method && method->class_id==cid && method->native &&
        (method->flags&0x0028)==(is_static?0x0008:0);
}

static const Value* sync_repaint_static(const Class& cls,int cid,int cp,const char* desc) {
    std::string owner,name,type;
    if(cp<=0 || size_t(cp)>=cls.cp.size() || cls.cp[cp].tag!=9 ||
       !pacing_resolve_member(cls,cp,owner,name,type) || owner!=cls.name || type!=desc)return nullptr;
    const Field* field=find_field(cid,name,type);
    if(!field || !field->is_static || (field->flags&0x0040) || field->owner!=cid ||
       field->slot<0 || size_t(field->slot)>=cls.statics.size())return nullptr;
    return &cls.statics[field->slot];
}

static bool sync_repaint_can_continue(int canvas,const JavaThreadContext& owner) {
    const auto& exec=VMS_EXEC(g_exec_ctx);
    if(!canvas || VMS_EXEC(g_speed_cap)!=60 || !VMS_EXEC(g_can_suspend) || r4::state.active ||
       VMS_PLAT(g_host_paused) || VMS_PLAT(g_host_frozen236) || VMS_EXEC(g_game_clock).paused ||
       VMS_EXEC(g_midlet_state)!=MidletState::Active || VMS_EXEC(g_lifecycle_busy) ||
       VMS_EXEC(g_midlet_resume) || VMS_EXEC(g_notify_paused) || VMS_EXEC(g_notify_destroyed) ||
       startup_live() || !exec.startup.inputs.empty() || exec.event_callback_owner ||
       VMS_RS(g_paint_depth) || VMS_RS(g_repaint) || VMS_RS(g_current)!=canvas || VMS_RS(g_shown)!=canvas ||
       VMS_EXEC(g_speed_budget_owner)!=&owner || !VMS_EXEC(g_serial_calls).empty() ||
       exec.native_call_depth!=1 || exec.g_run_depth!=1 || exec.g_pump_depth!=1 ||
       exec.g_running_thread!=&owner || exec.g_yield || exec.g_thrown ||
       !owner.executing || owner.state!=ThreadState::Runnable || !owner.ref || owner.interrupt_exception ||
       owner.unhandled || owner.service_repaints_deferred || owner.monitor || thread_interrupted(owner.ref) ||
       exec.g_active_stack!=&owner.frames || owner.frames.empty())return false;

    const auto& main=VMS_EXEC(g_main_thread);
    if(main.executing || !main.frames.empty())return false;
    for(const auto& peer:VMS_EXEC(g_threads)) {
        if(&peer!=&owner && peer.state!=ThreadState::Terminated)return false;
    }
    for(const auto& monitor:VMS_EXEC(g_monitors)) {
        if(monitor.second.owner==&owner && monitor.second.depth>0)return false;
    }

    const auto& frame=owner.frames.back();
    if(!frame.method || !frame.entry_checked || frame.sync_monitor || frame.init_class>=0 ||
       frame.init_super_pending || frame.op_pc<0 || frame.pc<0 || !frame.stack.empty() ||
       frame.locals.empty() || frame.locals[0].ref!=canvas)return false;
    const auto& bytes=frame.method->code;
    const auto call=size_t(frame.op_pc), resume=size_t(frame.pc);
    if(call>=bytes.size() || bytes.size()-call<3 || resume!=call+3 || bytes[call]!=0xb6)return false;
    sync_repaint_wait::Suffix suffix;
    if(!sync_repaint_wait::scan(bytes.data(),bytes.size(),resume,suffix) ||
       size_t(suffix.delta_local)+1>=frame.locals.size() ||
       size_t(suffix.anchor_local)+1>=frame.locals.size() ||
       suffix.delta_local==0 || suffix.anchor_local==0)return false;

    const int cid=frame.method->class_id;
    const auto& classes=VMS_CL(g_classes);
    if(cid<0 || size_t(cid)>=classes.size())return false;
    const auto& cls=classes[cid];
    if(cls.init_state!=2 || size_t(suffix.limit_cp)>=cls.cp.size() || cls.cp[suffix.limit_cp].tag!=5)return false;
    const auto* state=sync_repaint_static(cls,cid,suffix.state_cp,"I");
    const auto* current=sync_repaint_static(cls,cid,suffix.current_cp,"J");
    const auto* previous=sync_repaint_static(cls,cid,suffix.previous_cp,"J");
    if(!state || state->ref || state->is_long || !current || current->ref || !current->is_long ||
       !previous || previous->ref || !previous->is_long ||
       !sync_repaint_wait::will_yield(suffix,state->i,current->l,previous->l,cls.cp[suffix.limit_cp].l))return false;

    // Leave initial clock learning alone. Require the full Java limit
    // to fit within two host frame periods at the settled clock rate
    // before changing the dispatch timing.
    const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t host=paint_clock_us();
    if(!clock.initialized || !std::isfinite(clock.scale) || host<clock.real_us ||
       host-clock.real_us<500000 ||
       double(cls.cp[suffix.limit_cp].l)*1000.0>2.0*speed_period_us()*clock.scale)return false;
    return sync_repaint_native(cls,(int(bytes[call+1])<<8)|bytes[call+2],
                               "javax/microedition/lcdui/Canvas","serviceRepaints","()V",false) &&
        sync_repaint_native(cls,suffix.clock_cp,"java/lang/System","currentTimeMillis","()J",true) &&
        sync_repaint_native(cls,suffix.yield_cp,"java/lang/Thread","yield","()V",true) &&
        (!p7audio::g_enabled || p7audio::fast_ends_ok()) && !p7_pending_ends();
}
