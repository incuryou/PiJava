// The bytecode publishes now - anchor into a nonvolatile field on every
// iteration. The optional wait occurs before the real clock read, so the
// store, comparisons and native yield are all left to their original paths.
static void elapsed_yield_prove(const Frame& fr,ElapsedYieldIdle& proof) {
    const auto& method=*fr.method;
    const auto& code=method.code;
    if(method.native || (method.flags&0x0028) || method.desc!="()V")return;
    const auto& owner=VMS_CL(g_classes)[method.class_id];
    int p=fr.pc;
    auto op=[&](int pc,uint8_t value){return pc>=0&&size_t(pc)<code.size()&&code[pc]==value;};
    auto operand=[&](int pc){return pc>=0&&size_t(pc+2)<code.size()
        ? pure_wait_detail::u2(code,pc) : -1;};
    auto branch=[&](int pc){return operand(pc)>=0?pc+pure_wait_detail::s2(code,pc):-1;};
    auto native_yield=[&](int pc) {
        bool wrapped=false;
        return op(pc,0xb8) && pure_wait_yield_identity(owner,operand(pc),nullptr,&wrapped) && !wrapped;
    };
    const int anchor_cp=operand(p);
    p+=4; // The clock's quick-site prefilter checks getstatic and lsub.
    const bool duplicated=op(p,0x5c);
    if(duplicated)++p;
    if(!op(p,0xb3))return;
    const int elapsed_cp=operand(p);
    p+=3;
    if(!duplicated) {
        if(!op(p,0xb2) || operand(p)!=elapsed_cp)return;
        p+=3;
    }
    if(!op(p++,0x09) || !op(p++,0x94) || !op(p,0x9e))return;
    const int exit=branch(p);
    p+=3;
    if(!op(p,0xb2) || operand(p)!=elapsed_cp)return;
    p+=3;
    if(!op(p,0x14))return;
    const int constant=operand(p);
    if(constant<=0||size_t(constant)>=owner.cp.size()||owner.cp[constant].tag!=5)return;
    const auto period=owner.cp[constant].l;
    if(period<=6||period>120)return;
    p+=3;
    if(!op(p++,0x94))return;
    int begin=fr.op_pc,end;
    if(op(p,0x9c) && branch(p)==exit && native_yield(p+3) &&
       op(p+6,0xa7) && branch(p+6)==begin) {
        end=p+9;
    } else if(op(p,0x9b) && branch(p)==begin-3 && native_yield(begin-3) &&
              exit==p+3) {
        begin-=3;
        end=p+3;
    } else return;
    if(exit<0 || size_t(exit)>=code.size() || (exit>=begin&&exit<end))return;
    for(const auto& h:method.handlers)
        if((h.pc>=begin&&h.pc<end)||(h.start<end&&h.end>begin))return;
    const auto* anchor=pacing_loaded_static_long(owner,anchor_cp);
    const auto* elapsed=pacing_loaded_static_long(owner,elapsed_cp);
    if(!anchor || !elapsed || ((anchor->flags|elapsed->flags)&(0x0010|0x0040)) ||
       (anchor->owner==elapsed->owner&&anchor->slot==elapsed->slot))return;
    proof.anchor_owner=anchor->owner;
    proof.anchor_slot=anchor->slot;
    proof.elapsed_owner=elapsed->owner;
    proof.period=period;
}

static void elapsed_yield_before_clock(const Frame& fr,bool worker,int64_t slice_ms) {
    if(!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 ||
       VMS_EXEC(g_exec_ctx).native_call_depth || VMS_RS(g_paint_depth) || r4::state.active ||
       startup_live() || VMS_EXEC(g_lifecycle_busy) || VMS_EXEC(g_speed_frame_open) ||
       VMS_DIAG(g_p1_profile).active || jit236::active_code_calls() || fr.sync_acquired ||
       fr.init_class>=0 || fr.cooperative_poll.frame_paced || fr.pc!=fr.op_pc+3 ||
       !fr.stack.empty() || fr.locals.empty())return;
    auto& ctx=current_context();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int canvas=VMS_RS(g_current);
    if(canvas<=0 || canvas!=VMS_RS(g_shown) || fr.locals[0].ref!=canvas ||
       ctx.ref<=0 || !ctx.owned_draws || ctx.state!=ThreadState::Runnable ||
       VMS_EXEC(g_running_thread)!=&ctx || VMS_EXEC(g_active_stack)!=&ctx.frames ||
       ctx.owned_clock_wait.origin || ctx.cached_elapsed.active || ctx.auto_fps.verified_gate_seen ||
       (ctx.auto_fps.started&&ctx.auto_fps.polls<32) || VMS_EXEC(g_game_clock_mode)!=60 ||
       !clock.initialized || clock.paused || !std::isfinite(clock.scale) ||
       clock.scale<1.0 || clock.scale>8.0 || !VMS_EXEC(g_exec_ctx).startup.inputs.empty())return;
    auto& proof=ctx.elapsed_yield_idle;
    if(proof.method!=fr.method || proof.pc!=fr.op_pc || proof.suite_epoch!=resver::g_epoch) {
        proof={};
        proof.method=fr.method;proof.pc=fr.op_pc;proof.suite_epoch=resver::g_epoch;
        elapsed_yield_prove(fr,proof);
    }
    if(!proof.period)return;
    const int64_t start=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
    if(start<clock.real_us || start-clock.real_us<500000 || host<=start || host-start<=2000 ||
       slice_ms<=start/1000+2 || (p7audio::g_enabled&&!p7audio::fast_ends_ok()) ||
       cooperative_poll_nap_backoff(proof.fuse,start))return;
    int64_t peer=0;
    if(!pure_wait_quiet(ctx,true,peer))return;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    static const std::string canvas_type="javax/microedition/lcdui/Canvas";
    const auto type=VMS_CL(g_class_index).find(canvas_type);
    if(size_t(canvas)>=heap.size() || type==VMS_CL(g_class_index).end() ||
       heap[size_t(canvas)].is_array || heap[size_t(canvas)].cls<0 ||
       size_t(heap[size_t(canvas)].cls)>=classes.size() ||
       !class_assignable(heap[size_t(canvas)].cls,type->second) ||
       classes[proof.anchor_owner].init_state!=2 || classes[proof.elapsed_owner].init_state!=2)
        return;
    const auto& anchor=classes[proof.anchor_owner].statics[proof.anchor_slot];
    const int64_t checked=paint_clock_us(),now=clock.value_us(checked)/1000;
    if(!anchor.is_long || anchor.ref || anchor.l<0 || now<=anchor.l ||
       now-anchor.l>=proof.period || checked<start || host<=checked || host-checked<=2000 ||
       slice_ms<=checked/1000+2 || peer<=1000 || checked-start>=peer-1000)return;
    const int64_t room=int64_t(double(proof.period-(now-anchor.l)-1)*1000/clock.scale)
        -5000-proof.fuse.overrun_ewma_us;
    const int64_t nap=std::min<int64_t>({500,room,peer-1000-(checked-start),host-checked-2000,
                                        (slice_ms-checked/1000-2)*1000-checked%1000});
    if(nap<50 || checked>INT64_MAX-nap)return;
    const int64_t deadline=checked+nap,before=paint_clock_us();
    if(before<checked || before>=deadline-49 || pure_wait_sleep<true>(ctx,true,deadline)<=0)return;
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(proof.fuse,before,after,deadline-before,after);
    if(after<before || after-before>5000)
        proof.fuse.backoff_until_us=std::max(proof.fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_ELAPSED_YIELD_OBSERVER
    J2ME_ELAPSED_YIELD_OBSERVER(deadline-before,after-before);
#endif
}
