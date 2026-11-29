// Called only at a genuine native clock read inside the verified static getter.
// A passive preview sets the nap bound; the interpreter then takes its single
// normal Java time sample, even on the path that actually slept.
static uint8_t guarded_yield_getter(Frame& fr) {
    const Method& m=*fr.method;
    if(m.native || (m.flags&0x0528)!=0x0008 || m.desc!="()J" || !m.handlers.empty() ||
       !guarded_yield::getter(m.code,fr.op_pc))return 1;
    const Class& owner=VMS_CL(g_classes)[m.class_id];
    const auto* guard=pacing_loaded_static_integral(owner,guarded_yield::u2(m.code,1));
    if(!guard || guard->desc!="I")return 1;
    return VMS_CL(g_classes)[guard->owner].init_state==2 ? 2 : 0;
}
static uint8_t guarded_yield_resolve(Method& method,int call) {
    if(method.native || (method.flags&0x0020))return 1;
    const auto loop=guarded_yield::caller(method.code,call,method.max_locals);
    if(loop.begin<0)return 1;
    for(const auto& h:method.handlers)if(h.pc>=loop.begin && h.pc<loop.exit)return 1;
    const Class& owner=VMS_CL(g_classes)[method.class_id];
    if(loop.period<=0 || size_t(loop.period)>=owner.cp.size() || owner.cp[loop.period].tag!=5)return 1;
    const int64_t period=owner.cp[loop.period].l;
    if(period<=6 || period>120)return 1;
    const auto* anchor=pacing_loaded_static_long(owner,loop.anchor);
    bool retry=false,wrapped=false;
    if(!anchor){
        pure_wait_field(owner,loop.anchor,&retry);
        return retry ? 0 : 1;
    }
    if(anchor->flags&0x0040)return 1;
    if(VMS_CL(g_classes)[anchor->owner].init_state!=2)return 0;
    if(!pure_wait_yield_identity(owner,loop.yield,&retry,&wrapped))return retry ? 0 : 1;
    if(wrapped || method.guarded_yields.size()>=4)return 1;
    method.guarded_yields.emplace_back();
    auto& v=method.guarded_yields.back().pattern;
    v.anchor_owner=anchor->owner;v.anchor_field=anchor->slot;v.period_ms=period;
    return uint8_t(1+method.guarded_yields.size());
}
static void guarded_yield_clock(Frame& fr,QuickSite& site,bool worker,int64_t slice_ms) {
    if(!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 ||
       r4::state.active || VMS_DIAG(g_p1_profile).active || VMS_EXEC(g_exec_ctx).native_call_depth ||
       VMS_RS(g_paint_depth) || jit236::active_code_calls())return;
    if(!site.guarded_yield)site.guarded_yield=guarded_yield_getter(fr);
    if(site.guarded_yield!=2 || fr.cooperative_poll.frame_paced)return;
    auto* stack=VMS_EXEC(g_active_stack);
    if(!stack || stack->size()<2 || &stack->back()!=&fr || !fr.stack.empty())return;
    Frame& parent=(*stack)[stack->size()-2];
    Method* m=parent.method;
    if(!m || parent.pc!=parent.op_pc+3 || parent.op_pc<0 ||
       size_t(parent.op_pc)>=m->quick.size() || !parent.stack.empty())return;
    auto& call=m->quick[parent.op_pc];
    // A quickened invokestatic identifies this exact live getter; indices are
    // derived class metadata and are rebuilt with the ordinary method cache.
    if(call.kind!=3 || call.a!=fr.method->class_id || call.b<0 ||
       size_t(call.b)>=VMS_CL(g_classes)[call.a].methods.size() ||
       &VMS_CL(g_classes)[call.a].methods[call.b]!=fr.method)return;
    if(!call.guarded_yield)call.guarded_yield=guarded_yield_resolve(*m,parent.op_pc);
    if(call.guarded_yield<2 || parent.cooperative_poll.frame_paced)return;
    auto& binding=m->guarded_yields[size_t(call.guarded_yield-2)];
    const auto& v=binding.pattern;
    if(!parent.pure_cfg)parent.pure_cfg=std::make_shared<PureCfgFrameState>();
    else if(!parent.pure_cfg.unique())parent.pure_cfg=std::make_shared<PureCfgFrameState>(*parent.pure_cfg);
    auto& obs=parent.pure_cfg->guarded_yield;
    auto& ctx=current_context();const auto& clock=VMS_EXEC(g_game_clock);
    const bool paced=J2ME_OPT_GUARDED_CLOCK_YIELD60 && VMS_EXEC(g_speed_cap)==60;
#if J2ME_OPT_GUARDED_CLOCK_YIELD && J2ME_OPT_GUARDED_CLOCK_YIELD60
    auto& fuse=paced ? binding.paced_fuse : binding.pattern;
#else
    auto& fuse=binding.pattern;
#endif
    auto pacing_ok=[&]() {
        if(clock.scale!=1.0)return false;
        if(!paced)return true;
        // A 1x drawing cycle may use the stock sleep path and reset the
        // learner. Actual polling samples are required whenever it is active.
        return !startup_live() && !VMS_EXEC(g_lifecycle_busy) && !VMS_EXEC(g_speed_frame_open) &&
            !ctx.owned_clock_wait.active && VMS_EXEC(g_speed_budget_owner)==&ctx &&
            (!ctx.auto_fps.started || ctx.auto_fps.polls>=32);
    };
    if(!clock.initialized || clock.paused || !pacing_ok() ||
       VMS_EXEC(g_game_clock_mode)!=VMS_EXEC(g_speed_cap) || ctx.owned_clock_wait.origin ||
       ctx.auto_fps.verified_gate_seen || !VMS_EXEC(g_exec_ctx).startup.inputs.empty()){obs.reset();return;}
    const auto& anchor=VMS_CL(g_classes)[v.anchor_owner].statics[v.anchor_field];
    if(!anchor.is_long || anchor.l<0){obs.reset();return;}
    auto quiet=[&](int64_t& bound){
        // The 60-cap candidate uses the existing audio snapshot.
        if(paced && p7audio::g_enabled && !p7audio::fast_ends_ok())return false;
        if(!pure_wait_quiet(ctx,true,bound))return false;
        for(const auto& t:VMS_EXEC(g_threads))
            if(&t!=&ctx && t.state==ThreadState::Runnable)return false;
        const auto& main=VMS_EXEC(g_main_thread);
        return &ctx==&main || main.frames.empty() || main.state!=ThreadState::Runnable;
    };
    auto sampled_ms=[&](int64_t us){
        return !speed_period_us()&&!VMS_EXEC(g_game_clock_inherited)?now_ms():clock.value_us(us)/1000;
    };
    const int64_t now_us=paint_clock_us(),now=sampled_ms(now_us);
    if(now<anchor.l || now-anchor.l>=v.period_ms){obs.reset();return;}
    if(obs.site!=parent.op_pc || obs.generation!=resver::g_epoch || obs.receiver!=ctx.ref || obs.draws!=ctx.owned_draws || obs.anchor!=anchor.l ||
       obs.cap!=VMS_EXEC(g_speed_cap) || obs.epoch!=clock.real_us || obs.scale!=clock.scale ||
       obs.canvas!=VMS_RS(g_current) || now<obs.last_ms) {
        obs.reset();obs.site=parent.op_pc;obs.generation=resver::g_epoch;obs.receiver=ctx.ref;obs.draws=ctx.owned_draws;obs.anchor=anchor.l;
        obs.cap=VMS_EXEC(g_speed_cap);obs.epoch=clock.real_us;obs.scale=clock.scale;obs.canvas=VMS_RS(g_current);
    }
    obs.last_ms=now;
    if(obs.reads<4){++obs.reads;return;}
    if(cooperative_poll_nap_backoff(fuse,now_us))return;
    auto budget=[&](int64_t us){
        const int64_t host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
        return host>us && host-us>2000 && slice_ms>us/1000+2;
    };
    auto allowance=[&](int64_t& authorized_us)->int64_t {
        const int64_t checked=paint_clock_us();
        if(!budget(checked) || (paced && (!pacing_ok() || obs.epoch!=clock.real_us || obs.scale!=clock.scale)))return 0;
        int64_t peer=0;
        if(!quiet(peer)){obs.reset();return 0;}
        const int64_t tick=paint_clock_us(),sample=sampled_ms(tick);
        if(tick<checked || !budget(tick) || peer<=1000 || tick-checked>=peer-1000 ||
           sample<now || sample<anchor.l || sample-anchor.l>=v.period_ms)return 0;
        // Leave the truncated clock tick, the awake tail and host wakeup jitter.
        const int64_t available=(v.period_ms-(sample-anchor.l)-1)*1000-5000-fuse.overrun_ewma_us;
        authorized_us=tick;
        if(paced){
            const int64_t host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
            return std::min<int64_t>({500,available,peer-1000-(tick-checked),host-tick-2000,
                                      (slice_ms-tick/1000-2)*1000-(tick%1000)});
        }
        return std::min<int64_t>({500,available,peer-1000-(tick-checked)});
    };
    if(v.period_ms-(now-anchor.l)<=6)return;
    int64_t authorized_us=0;
    if(!paced){
        if(allowance(authorized_us)<50)return;
        audio_pump(); // Preserve the existing Native path.
    }
    int64_t nap=allowance(authorized_us);
    if(nap<50)return;
    const int64_t before=paint_clock_us();
#if J2ME_OPT_GUARDED_CLOCK_YIELD60
    if(paced){
        if(before<authorized_us || before-authorized_us>=nap-49 || authorized_us>INT64_MAX-nap)return;
        const int64_t end=authorized_us+nap;
        nap=end-before;
        if(pure_wait_sleep<true>(ctx,true,end)<=0)return;
    }else
#endif
    pure_wait_sleep(ctx,true,nap);
    const int64_t after=paint_clock_us();
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    ++VMS_EXEC(g_poll_waits);
    cooperative_poll_nap_feedback(fuse,before,after,nap,after);
    if(paced && (after<before || after-before>5000))
        fuse.backoff_until_us=std::max(fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_GUARDED_YIELD_OBSERVER
    J2ME_GUARDED_YIELD_OBSERVER(nap,after-before);
#endif
}
