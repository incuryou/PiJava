#include "published_paint60.inc"

static bool published_clock_slot(const Class& pool,int operand,const std::string& type,bool stat,int declaring,
                                 PublishedClock60Proof::Slot& resolved,bool writable=false) {
    std::string cls,name,desc;
    if(operand<=0||size_t(operand)>=pool.cp.size()||pool.cp[operand].tag!=9||
       !pacing_resolve_member(pool,operand,cls,name,desc)||desc!=type)return false;
    const auto symbol=VMS_CL(g_class_index).find(cls);
    if(symbol==VMS_CL(g_class_index).end()||symbol->second!=declaring)return false;
    const auto* field=find_field(declaring,name,desc);
    if(!field||field->owner!=declaring||field->is_static!=stat||(field->flags&0x0040)||
       (writable&&(field->flags&0x0010))||field->slot<0)return false;
    resolved={field->owner,field->slot};
    return true;
}

static bool published_truncated_prove(const Frame& fr,PublishedClock60Proof& proof) {
    const auto& m=*fr.method;
    const auto& code=m.code;
    if(m.desc!="()V"||m.name!="run"||(m.flags&0x0028)||fr.op_pc!=16)return false;
    const auto& owner=VMS_CL(g_classes)[m.class_id];
    auto op=[&](int pc,int byte){return pc>=0&&size_t(pc)<code.size()&&code[pc]==byte;};
    auto cp=[&](int pc){return pc>=0&&size_t(pc+2)<code.size()?pure_wait_detail::u2(code,pc):-1;};
    auto target=[&](int pc){return cp(pc)>=0?pc+pure_wait_detail::s2(code,pc):-1;};
    const int stopped=target(3);
    if(!op(0,0xb2)||!op(3,0x99)||!op(6,0xb8)||!op(9,0xb4)||
       !op(12,0x99)||target(12)!=25||!op(15,0x2a)||!op(19,0xb5)||!op(22,0xa7))return false;
    const int join=target(22);
    const int written=cp(19);
    if(join<=25||!op(join,0x2a)||!op(join+1,0xb4)||cp(join+1)!=written||
       !op(join+4,0x2a)||!op(join+5,0xb4)||!op(join+8,0x65)||!op(join+9,0x88)||
       !op(join+10,0x3c)||!op(join+11,0x1b)||!op(join+12,0x85)||!op(join+13,0x14)||
       !op(join+16,0x94)||!op(join+17,0x9c)||!op(join+20,0xa7)||target(join+20)!=0)return false;
    const int end=join+23;
    if(size_t(end)>=code.size()||target(join+17)!=end||stopped<end||m.max_locals<2||
       (!op(stopped,0xb1)&&(!op(stopped,0xa7)||target(stopped)<=stopped||!op(target(stopped),0xb1))))return false;
    for(const auto& h:m.handlers) {
        if(h.pc>=0&&h.pc<end)return false;
        if(h.start<end&&h.end>0&&(h.start!=0||h.end<end))return false;
    }
    const int period=cp(join+13);
    if(period<=0||size_t(period)>=owner.cp.size()||owner.cp[period].tag!=5)return false;
    const int64_t interval=owner.cp[period].l;
    if(interval<=6||interval>160||!published_clock_slot(owner,written,"J",false,m.class_id,proof.written,true)||
       !published_clock_slot(owner,cp(join+5),"J",false,m.class_id,proof.anchor)||proof.written.index==proof.anchor.index)
        return false;
    // Admit only the non-null path of a resolved lazy singleton getter.
    // Its original allocation path and the callback's Date path are untouched.
    std::string cls,name,desc;
    const int getter_cp=cp(6);
    if(getter_cp<=0||size_t(getter_cp)>=owner.cp.size()||owner.cp[getter_cp].tag!=10||
       !pacing_resolve_member(owner,getter_cp,cls,name,desc))return false;
    const auto loaded=VMS_CL(g_class_index).find(cls);
    if(loaded==VMS_CL(g_class_index).end()||desc!="()L"+cls+";")return false;
    const int config_class=loaded->second;
    if(!published_clock_slot(owner,cp(0),"Z",true,config_class,proof.run_flag)||
       !published_clock_slot(owner,cp(9),"Z",false,config_class,proof.direct_clock))return false;
    const auto* getter=find_method(config_class,name,desc,false);
    if(!getter||getter->native||getter->class_id!=config_class||(getter->flags&0x0028)!=0x0008||
       !getter->handlers.empty()||getter->code.size()!=20)return false;
    const auto& get=getter->code;
    const int singleton=pure_wait_detail::u2(get,0);
    if(get[0]!=0xb2||get[3]!=0xc7||3+pure_wait_detail::s2(get,3)!=16||
       get[16]!=0xb2||pure_wait_detail::u2(get,16)!=singleton||get[19]!=0xb0||
       !published_clock_slot(VMS_CL(g_classes)[config_class],singleton,"L"+cls+";",true,config_class,proof.config))return false;
    proof.interval=interval;
    proof.kind=PublishedClock60Proof::Truncated;
    return true;
}

static const Value* published_clock_static(PublishedClock60Proof::Slot slot) {
    const auto& classes=VMS_CL(g_classes);
    if(slot.owner<0||size_t(slot.owner)>=classes.size())return nullptr;
    const auto& c=classes[size_t(slot.owner)];
    return c.init_state==2&&slot.index>=0&&size_t(slot.index)<c.statics.size()?&c.statics[size_t(slot.index)]:nullptr;
}

#include "published_wrapper60.inc"

static bool published_truncated_deadline(const Frame& fr,const PublishedClock60Proof& proof,
                                        const Obj& canvas,int64_t now,int64_t& deadline) {
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    if(fr.stack.size()!=1||fr.stack[0].ref!=fr.locals[0].ref||fr.stack[0].is_long||
       !class_assignable(canvas.cls,proof.anchor.owner)||size_t(proof.anchor.index)>=canvas.fields.size()||
       size_t(proof.written.index)>=canvas.fields.size())return false;
    const auto& anchor=canvas.fields[size_t(proof.anchor.index)];
    const auto& written=canvas.fields[size_t(proof.written.index)];
    if(!anchor.is_long||anchor.ref||!written.is_long||written.ref||anchor.l<0||now<anchor.l||
       anchor.l>INT64_MAX-proof.interval||now-anchor.l>=proof.interval)return false;
    // This live interval fits in a signed int. An edge involving truncation
    // wraparound is left to the original long subtract and l2i instructions.
    const auto* running=published_clock_static(proof.run_flag);
    const auto* config=published_clock_static(proof.config);
    if(!running||running->ref||running->is_long||running->i!=1||!config||config->is_long||
       config->ref<=0||size_t(config->ref)>=heap.size())return false;
    const auto& setting=heap[size_t(config->ref)];
    if(setting.is_array||setting.cls<0||size_t(setting.cls)>=classes.size()||
       !class_assignable(setting.cls,proof.direct_clock.owner)||size_t(proof.direct_clock.index)>=setting.fields.size())
        return false;
    const auto& standard_clock=setting.fields[size_t(proof.direct_clock.index)];
    if(standard_clock.ref||standard_clock.is_long||standard_clock.i!=1)return false;
    deadline=anchor.l+proof.interval;
    return true;
}

static bool published_service_paint(const Frame& fr,JavaThreadContext& ctx) {
    const auto& exec=VMS_EXEC(g_exec_ctx);
    const auto& roots=VMS_HEAP(g_root_stacks);
    if(exec.g_run_depth!=2||exec.native_call_depth!=1||exec.g_pump_depth!=1||
       exec.g_running_thread!=&ctx||ctx.ref<=0||roots.size()!=2||roots[0].first!=&ctx.frames||
       roots[0].second!=&ctx||roots[1].second!=&ctx||roots[1].first!=exec.g_active_stack||
       !roots[1].first||roots[1].first->size()!=1||&roots[1].first->back()!=&fr||
       !roots[0].first||roots[0].first->empty()||VMS_EXEC(g_can_suspend))return false;
    const auto& parent=roots[0].first->back();
    if(!parent.method||parent.op_pc<0||parent.pc!=parent.op_pc+3||
       size_t(parent.op_pc)>=parent.method->quick.size())return false;
    const auto& site=parent.method->quick[size_t(parent.op_pc)];
    const Method* native=nullptr;
    if(site.kind==4)native=method_at((uint32_t(site.va)<<16)|uint32_t(site.vb));
    else if(site.kind==3)native=method_at((uint32_t(site.a)<<16)|uint32_t(site.b));
    return native&&native->native&&!(native->flags&0x0028)&&native->name=="serviceRepaints"&&
        native->desc=="()V"&&VMS_CL(g_classes)[native->class_id].name=="javax/microedition/lcdui/Canvas";
}

#include "published_paint_frame.inc"

static bool published_clock60_before_read(const Frame& fr,bool worker,bool paint,const Frame* caller,int64_t slice_ms) {
    const auto& exec=VMS_EXEC(g_exec_ctx);
    const int cap=VMS_EXEC(g_speed_cap);
    const bool paced_paint=paint&&exec.published_paint_frame&&(cap==30||cap==60);
    const Frame& site=caller?*caller:fr;
    if(!fr.entry_checked||fr.init_class>=0||!site.entry_checked||site.init_class>=0||
       site.locals.empty()||fr.pc!=fr.op_pc+3||site.pc!=site.op_pc+3||
       r4::state.active||startup_live()||
       VMS_DIAG(g_p1_profile).active||jit236::active_code_calls()||VMS_EXEC(g_game_clock_mode)!=cap||
       (cap!=60&&!paced_paint)||
       fr.cooperative_poll.frame_paced||site.cooperative_poll.frame_paced||!exec.startup.inputs.empty())return false;
    auto& ctx=current_context();
    const bool service=paint&&exec.g_run_depth==2&&published_service_paint(fr,ctx);
    if(!service&&(exec.g_run_depth!=1||exec.native_call_depth))return false;
    const int canvas=VMS_RS(g_current);
    if(canvas<=0||canvas!=VMS_RS(g_shown)||site.locals[0].ref!=canvas||site.locals[0].is_long)return false;
    if(paint) {
        if(worker||VMS_RS(g_paint_depth)!=1||exec.active_paint_canvas!=canvas)return false;
    } else if(!worker||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||fr.sync_acquired||site.sync_acquired||
              VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_speed_frame_open))return false;
    const auto& clock=VMS_EXEC(g_game_clock);
    if(ctx.state!=ThreadState::Runnable||ctx.owned_clock_wait.origin||ctx.cached_elapsed.active||
       ctx.auto_fps.verified_gate_seen||(ctx.auto_fps.started&&ctx.auto_fps.polls<32&&
       (!paint||ctx.auto_fps.polls!=0))||!clock.initialized||clock.paused||
       !std::isfinite(clock.scale)||clock.scale<1.0||clock.scale>8.0)return false;
    if(worker&&(ctx.ref<=0||!ctx.owned_draws||VMS_EXEC(g_running_thread)!=&ctx||
               VMS_EXEC(g_active_stack)!=&ctx.frames))return false;
    auto& proof=ctx.published_clock60;
    if(proof.method!=site.method||proof.pc!=site.op_pc||proof.suite_epoch!=resver::g_epoch) {
        proof={};
        proof.method=site.method;proof.pc=site.op_pc;proof.suite_epoch=resver::g_epoch;
        const bool proved=paint?published_paint_prove(fr,proof):
            (caller?published_wrapped_prove(fr,*caller,proof):published_truncated_prove(fr,proof));
        if(!proved)
            proof.kind=PublishedClock60Proof::None;
    }
    if(proof.kind==PublishedClock60Proof::None||bool(caller)!=(proof.kind==PublishedClock60Proof::Wrapped)||
       paint!=(proof.kind==PublishedClock60Proof::PaintFields||proof.kind==PublishedClock60Proof::PaintArray))return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    static const std::string canvas_class="javax/microedition/lcdui/Canvas";
    const auto base=VMS_CL(g_class_index).find(canvas_class);
    if(size_t(canvas)>=heap.size()||heap[size_t(canvas)].is_array||heap[size_t(canvas)].cls<0||
       size_t(heap[size_t(canvas)].cls)>=classes.size()||base==VMS_CL(g_class_index).end()||
       !class_assignable(heap[size_t(canvas)].cls,base->second))return false;
    int monitor=0;
    if(fr.sync_acquired) {
        if(!paint||fr.sync_monitor!=canvas||(fr.method->flags&0x0028)!=0x0020)return false;
        const auto& monitors=VMS_EXEC(g_monitors);
        const auto lock=monitors.find(canvas);
        if(lock==monitors.end()||lock->second.owner!=&ctx||lock->second.depth!=1||
           !lock->second.waiters.empty())return false;
        monitor=canvas;
    }
    if((fr.method->flags&0x0020)&&!monitor)return false;
    if(paced_paint&&service&&published_paint_frame_arm(fr,proof,ctx,monitor))return true;
    if(cap!=60)return false;
    // serviceRepaints already runs to completion inside its native call.
    // In this verified non-pumping region only the local paint slice can
    // yield host service, so use that budget and the original Java deadline.
    const int64_t start=paint_clock_us(),outer=exec.native_poll_host_deadline_us;
    const int64_t host=service&&outer<=start?0:outer;
    if(start<clock.real_us||start-clock.real_us<500000||slice_ms<=start/1000+2||
       ((!paint||host>0)&&(host<=start||host-start<=2000))||cooperative_poll_nap_backoff(proof.fuse,start)||
       (p7audio::g_enabled&&!p7audio::fast_ends_ok()))return false;
    int64_t peer=INT64_MAX;
    if(paint) {
        if(VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
           VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||ctx.interrupt_exception||
           (ctx.ref>0&&thread_interrupted(ctx.ref))||p7_pending_ends()||!VMS_EXEC(g_serial_calls).empty())return false;
        for(const auto& entry:VMS_EXEC(g_monitors))
            if(entry.second.owner==&ctx&&entry.second.depth>0&&entry.first!=monitor)return false;
        auto peer_ok=[&](const JavaThreadContext& t) {
            // The certified paint loop cannot dispatch a Java peer. A ready
            // peer already waits for the same original paint completion.
            if(t.state==ThreadState::Runnable)return !t.executing&&!t.interrupt_exception&&
                (t.ref<=0||!thread_interrupted(t.ref));
            return pure_wait_peer_ok(t,peer);
        };
        for(const auto& t:VMS_EXEC(g_threads))
            if(&t!=&ctx&&t.state!=ThreadState::Terminated&&!peer_ok(t))return false;
        const auto& main=VMS_EXEC(g_main_thread);
        if(&main!=&ctx&&!main.frames.empty()&&main.state!=ThreadState::Terminated&&!peer_ok(main))return false;
    } else if(!pure_wait_quiet(ctx,true,peer))return false;
    const int64_t checked=paint_clock_us(),now=clock.value_us(checked)/1000;
    if(checked<start||now<0||peer<=1000||checked-start>=peer-1000||slice_ms<=checked/1000+2||
       (host>0&&(host<=checked||host-checked<=2000)))return false;
    int64_t deadline=0;
    const auto& object=heap[size_t(canvas)];
    const bool valid=paint?published_paint_deadline(fr,proof,object,now,deadline):
        (caller?published_wrapped_deadline(fr,*caller,proof,object,ctx,now,deadline):
                published_truncated_deadline(fr,proof,object,now,deadline));
    if(!valid||deadline<=now||deadline-now>160)return false;
    const int64_t room=int64_t(double(deadline-now-1)*1000/clock.scale)-5000-proof.fuse.overrun_ewma_us;
    const int64_t host_room=host>0?host-checked-2000:INT64_MAX;
    const int64_t nap=std::min<int64_t>({500,room,host_room,peer-1000-(checked-start),
                                      (slice_ms-checked/1000-2)*1000-checked%1000});
    if(nap<50||checked>INT64_MAX-nap)return false;
    const int64_t awake=checked+nap,before=paint_clock_us();
    if(before<checked||before>=awake-49)return false;
    {
        RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
        P7_SCOPE(Idle);
        std::this_thread::sleep_for(std::chrono::microseconds(awake-before));
    }
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(proof.fuse,before,after,awake-before,after);
    if(after<before||after-before>5000)
        proof.fuse.backoff_until_us=std::max(proof.fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_PUBLISHED_CLOCK60_OBSERVER
    J2ME_PUBLISHED_CLOCK60_OBSERVER(proof.kind,awake-before,after-before);
#endif
    return true;
}
