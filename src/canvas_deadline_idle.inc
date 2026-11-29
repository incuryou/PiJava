// This branch's first comparison may enter at lload, then subsequent ones
// reach it by executing yield. The rest of the guard has a single entry.
static void canvas_cache_yield_first_local(const Frame& fr,QuickSite& site) {
    site.canvas_yield_first=1;
    const auto& code=fr.method->code;
    const int load=fr.op_pc-1, begin=load-3, branch=fr.pc+1, end=branch+3;
    if(begin<0 || size_t(end)>=code.size() || code[begin]!=0xb8 ||
       code[load]<0x1e || code[load]>0x21 || code[fr.op_pc]!=0xb8 || code[branch]!=0x9d ||
       branch+int16_t((int(code[branch+1])<<8)|code[branch+2])!=begin)return;
    const int local=code[load]-0x1e;
    if(local+1>=fr.method->max_locals)return;
    for(const auto& h:fr.method->handlers) {
        if(h.pc>=begin&&h.pc<end)return;
        if(std::max(begin,h.start)<std::min(end,h.end) && (h.start>begin||h.end<end))return;
    }
    if(!native_deadline_flow_safe(code,load,end,false,[&](int pc){return jvm_op_length(code,pc);}))return;
    bool retry=false, wrapped=false;
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    const int cp=(int(code[begin+1])<<8)|code[begin+2];
    if(pure_wait_yield_identity(owner,cp,&retry,&wrapped) && !wrapped)
        site.canvas_yield_first=uint8_t(local+2);
    else if(retry)site.canvas_yield_first=0;
}

// A certified direct local deadline can idle while this thread still owns
// its uncontended, non-reentrant Canvas monitor. The original bytecode and
// lock ownership are unchanged.
static void canvas_deadline_before_clock(Frame& fr,QuickSite& site,bool worker,int64_t slice_ms) {
    if(!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 ||
       VMS_EXEC(g_exec_ctx).native_call_depth || jit236::active_code_calls() ||
       r4::state.active || VMS_DIAG(g_p1_profile).active || startup_live() ||
       VMS_EXEC(g_lifecycle_busy) || VMS_EXEC(g_speed_frame_open) ||
       VMS_EXEC(g_game_clock_mode)!=60 || site.time_gate!=0 || site.bounded_deadline>1 ||
       fr.method->native || (fr.method->flags&0x0028)!=0x0020 ||
       !fr.sync_acquired || !fr.entry_checked || fr.init_class>=0)
        return;
    if(fr.pc!=fr.op_pc+3 || size_t(fr.pc)>=fr.method->code.size() ||
       fr.method->code[fr.pc]!=0x94 || fr.stack.size()!=1 || !fr.stack.back().is_long ||
       fr.stack.back().ref || fr.locals.empty())return;

    int deadline_local=-1;
    const auto& patterns=fr.method->cooperative_polls;
    if(site.cooperative_poll>0 && size_t(site.cooperative_poll)<=patterns.size()) {
        const auto& pattern=patterns[size_t(site.cooperative_poll-1)];
        if(pattern.kind==7 && pattern.clock==fr.op_pc)deadline_local=pattern.deadline_local;
    }
    if(deadline_local<0) {
        if(!site.canvas_yield_first)canvas_cache_yield_first_local(fr,site);
        if(site.canvas_yield_first<=1)return;
        deadline_local=site.canvas_yield_first-2;
    }
    if(size_t(deadline_local+1)>=fr.locals.size())return;

    auto& ctx=current_context();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int canvas=VMS_RS(g_current);
    if(!clock.initialized || clock.paused || !std::isfinite(clock.scale) ||
       clock.scale<1.0 || clock.scale>8.0 || ctx.state!=ThreadState::Runnable ||
       VMS_EXEC(g_running_thread)!=&ctx || VMS_EXEC(g_active_stack)!=&ctx.frames ||
       VMS_EXEC(g_speed_budget_owner)!=&ctx || ctx.owned_clock_wait.active ||
       ctx.auto_fps.verified_gate_seen || (ctx.auto_fps.started && ctx.auto_fps.polls<32) ||
       fr.cooperative_poll.frame_paced || canvas<=0 || fr.sync_monitor!=canvas ||
       fr.locals[0].ref!=canvas || VMS_RS(g_shown)!=canvas ||
       !VMS_EXEC(g_exec_ctx).startup.inputs.empty())return;

    const auto& monitors=VMS_EXEC(g_monitors);
    const auto it=monitors.find(canvas);
    if(it==monitors.end() || it->second.owner!=&ctx || it->second.depth!=1 ||
       !it->second.waiters.empty())return;
    const Value& local=fr.locals[size_t(deadline_local)];
    const int64_t deadline=fr.stack.back().l;
    if(!local.is_long || local.ref || local.l!=deadline)return;

    const int64_t started=paint_clock_us();
    const int64_t host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
    // Let the existing frame learner own rate transitions. A new rate (or
    // a resynchronized clock) must settle before this optional idle wait.
    if(host<=started || host-started<=2000 || slice_ms<=started/1000+2 ||
       started<clock.real_us || started-clock.real_us<500000)return;
    const int64_t first=clock.value_us(started)/1000;
    if(first<0 || deadline<=first || deadline-first>120)return;

    auto& idle=ctx.canvas_deadline_idle;
    if(idle.method!=fr.method || idle.pc!=fr.op_pc || idle.suite_epoch!=resver::g_epoch) {
        idle={};
        idle.method=fr.method;
        idle.pc=fr.op_pc;
        idle.suite_epoch=resver::g_epoch;
    }
    auto& fuse=idle.fuse;
    if(cooperative_poll_nap_backoff(fuse,started))return;
    int64_t peer=0;
    if(!pure_wait_quiet(ctx,true,peer,canvas))return;
    static const std::string canvas_type="javax/microedition/lcdui/Canvas";
    const auto& heap=VMS_HEAP(g_heap);
    const auto cls=VMS_CL(g_class_index).find(canvas_type);
    if(size_t(canvas)>=heap.size() || heap[canvas].cls<0 || heap[canvas].is_array ||
       cls==VMS_CL(g_class_index).end() || !class_assignable(heap[canvas].cls,cls->second))
        return;
    const int64_t checked=paint_clock_us(), now=clock.value_us(checked)/1000;
    if(checked<started || now<first || deadline<=now ||
       host<=checked || host-checked<=2000 || slice_ms<=checked/1000+2 ||
       peer<=1000 || checked-started>=peer-1000)return;

    // The clock read truncates to whole game milliseconds. Budget one such
    // tick, the awake tail and host overrun before translating to a host nap.
    const auto game_left=(deadline-now-1)*1000;
    const int64_t room=int64_t(double(game_left)/clock.scale)-5000-fuse.overrun_ewma_us;
    const int64_t nap=std::min<int64_t>({500,room,host-checked-2000,
                                      (slice_ms-checked/1000-2)*1000-(checked%1000),
                                      peer-1000-(checked-started)});
    if(nap<50 || checked>INT64_MAX-nap)return;
    const int64_t end=checked+nap;
    const int64_t before=paint_clock_us();
    if(before<checked || before>=end-49 || pure_wait_sleep<true>(ctx,true,end,canvas)<=0)return;

    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(fuse,before,after,end-before,after);
    if(after<before || after-before>5000)
        fuse.backoff_until_us=std::max(fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_CANVAS_DEADLINE_OBSERVER
    J2ME_CANVAS_DEADLINE_OBSERVER(end-before,after-before);
#endif
}
