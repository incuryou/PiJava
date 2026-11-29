// The repeating thread dispatches a numbered repaint for the active scene.
// A completed frame can fund one earlier retry of its Java wait comparison.
static bool delegated_repaint_bind(DelegatedRepaintPoll& proof,const Frame& loop,
                                    const Frame& dispatch,const Frame& helper,int worker_class,int canvas_class) {
    constexpr int c=-1;
    const auto& classes=VMS_CL(g_classes);
    const auto& worker=classes[worker_class];
    const auto& canvas=classes[canvas_class];
    const auto* run=loop.method;
    const auto* invoke=dispatch.method;
    const auto* repaint=helper.method;
    if(!run||!invoke||!repaint||run->native||invoke->native||repaint->native||
       run->class_id!=worker_class||invoke->class_id!=canvas_class||repaint->class_id!=canvas_class||
       run->name!="run"||run->desc!="()V"||invoke->desc!="(I)V"||repaint->desc!="()V"||
       run->flags!=0x0011||invoke->flags!=0x0011||repaint->flags!=0x0011||
       run->code.size()!=86||invoke->code.size()!=135||repaint->code.size()!=23||
       run->handlers.size()!=1||!invoke->handlers.empty()||!repaint->handlers.empty()||
       worker.super_id<0||classes[worker.super_id].name!="java/lang/Thread"||
       !frame_wait_bytes(*run,0,{
           0x2a,0xb4,c,c,0x9a,0,0x14,0x2a,0xb4,c,c,0x2a,0xb4,c,c,0xb6,c,c,0x2a,1,0xb5,c,c,0xb1,
           0x2a,0xb4,c,c,0x99,0,4,0xb1,0xb8,c,c,0x2a,0xb4,c,c,0x65,0x2a,0xb4,c,c,0x85,0x94,0x9c,0,0x13,
           0x14,c,c,0xb8,c,c,0xa7,0,4,0x57,0xb8,c,c,0xa7,0xff,0xda,0x2a,0xb8,c,c,0xb5,c,c,
           0x2a,0xb4,c,c,0x2a,0xb4,c,c,0xb6,c,c,0xa7,0xff,0xc5})||
       !frame_wait_bytes(*invoke,0,{
           0x1b,0xab,0,0,0,0,0,0x80,0,0,0,3,0,0,0,7,0,0,0,0x7b,0,0,0,8,0,0,0,0x28,0,0,0,12,0,0,0,0x23})||
       !frame_wait_bytes(*invoke,124,{0x2a,0xb6,c,c,0xb1})||
       !frame_wait_bytes(*repaint,0,{
           0xb2,c,c,0x99,0,4,0xb1,0xb8,c,c,0xb2,c,c,0xa6,0,9,0xb2,c,c,0xb6,c,c,0xb1}))return false;
    const auto& h=run->handlers.front();
    const char* thread="java/lang/Thread";
    const auto cp=[](const Method& m,int pc){return int(ru16(m.code.data()+pc+1));};
    const int delay=cp(*run,49);
    if(h.start!=49||h.end!=55||h.pc!=58||!frame_wait_catch_is(worker,h.catch_cp,"java/lang/Exception")||
       delay<=0||size_t(delay)>=worker.cp.size()||worker.cp[delay].tag!=5||worker.cp[delay].l!=20||
       !frame_wait_member(worker,cp(*run,32),"java/lang/System","currentTimeMillis","()J")||
       cp(*run,32)!=cp(*run,66)||!frame_wait_member(worker,cp(*run,52),thread,"sleep","(J)V")||
       !frame_wait_member(worker,cp(*run,59),thread,"yield","()V")||
       wrapped_wait_method(worker,cp(*run,80),nullptr,"(I)V",false)!=invoke||
       wrapped_wait_method(canvas,cp(*invoke,125),nullptr,"()V",false)!=repaint||
       !frame_wait_member(canvas,cp(*repaint,19),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_canvas_native(canvas_class,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    auto worker_field=[&](int pc,const char* type){return wrapped_wait_field(worker,worker_class,cp(*run,pc),type,false,true);};
    std::string canvas_type="L"+canvas.name+";";
    const auto* repeat=worker_field(1,"Z");
    const auto* exit=worker_field(25,"Z");
    const auto* stamp=worker_field(36,"J");
    const auto* period=worker_field(41,"I");
    const auto* event=worker_field(77,"I");
    const auto* receiver=worker_field(73,canvas_type.c_str());
    if(!repeat||!exit||repeat==exit||!stamp||!period||!event||period==event||!receiver||
       ((repeat->flags|exit->flags|stamp->flags|period->flags|event->flags|receiver->flags)&0x0040)||
       worker_field(69,"J")!=stamp||worker_field(8,canvas_type.c_str())!=receiver||
       worker_field(20,canvas_type.c_str())!=receiver||worker_field(12,"I")!=event||cp(*run,15)!=cp(*run,80))return false;
    const auto* lookup=wrapped_wait_method(canvas,cp(*repaint,7),nullptr,"()Ljava/lang/Object;",false);
    if(!lookup||lookup->class_id!=canvas_class||lookup->native||lookup->flags!=0x0019||!lookup->handlers.empty()||
       lookup->code.size()!=23||!frame_wait_bytes(*lookup,0,{
           0xb2,c,c,0xb6,c,c,0xb2,c,c,0xa6,0,7,0xb2,c,c,0xb0,0xb2,c,c,0xb6,c,c,0xb0})||
       cp(*lookup,3)!=cp(*lookup,19)||cp(*lookup,0)!=cp(*lookup,16)||
       cp(*lookup,6)!=cp(*repaint,16)||cp(*lookup,12)!=cp(*repaint,10)||
       !frame_wait_member(canvas,cp(*lookup,3),"javax/microedition/lcdui/Display","getCurrent","()Ljavax/microedition/lcdui/Displayable;"))return false;
    const auto* blocked=wrapped_wait_field(canvas,canvas_class,cp(*repaint,0),"Z",true,true);
    const auto* scene=wrapped_wait_field(canvas,canvas_class,cp(*repaint,10),canvas_type.c_str(),true,true);
    const auto* show=wrapped_wait_field(canvas,canvas_class,cp(*repaint,16),canvas_type.c_str(),true,false);
    const auto* display=wrapped_wait_field(canvas,canvas_class,cp(*lookup,0),"Ljavax/microedition/lcdui/Display;",true,false);
    if(!blocked||!scene||!show||!display||show->owner==canvas_class||display->owner!=show->owner||
       ((blocked->flags|scene->flags|show->flags|display->flags)&0x0040))return false;
    proof.loop=run;proof.canvas_owner=canvas_class;proof.display_owner=show->owner;
    proof.display_slot=display->slot;proof.scene_slot=scene->slot;proof.show_slot=show->slot;proof.blocked_slot=blocked->slot;
    proof.receiver_slot=receiver->slot;proof.stamp_slot=stamp->slot;proof.period_slot=period->slot;
    proof.event_slot=event->slot;proof.repeat_slot=repeat->slot;proof.exit_slot=exit->slot;
    return true;
}

static bool delegated_repaint_owns_wake(const JavaThreadContext& t) {
    const auto& s=t.delegated_repaint_poll;
    return s.phase==DelegatedRepaintPoll::Paced&&t.state==ThreadState::Sleeping&&
        t.wake==s.original_wake&&t.wake_us==s.due_us;
}

static void delegated_repaint_cancel(JavaThreadContext& t) {
    if(!t.delegated_repaint_poll.existing_wake&&delegated_repaint_owns_wake(t))t.wake_us=0;
    t.delegated_repaint_poll={};
}

static bool delegated_repaint_frame(const Frame& f,int pc,int ref) {
    return f.op_pc==pc&&f.pc==pc+3&&!f.sync_acquired&&f.entry_checked&&f.init_class<0&&
        !f.init_super_pending&&!f.locals.empty()&&f.locals[0].ref==ref&&f.stack.empty();
}

static bool delegated_repaint_live(const JavaThreadContext& t,const DelegatedRepaintPoll& s) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& heap=VMS_HEAP(g_heap);
    const auto& clock=VMS_EXEC(g_game_clock);
    const auto now=paint_clock_us();
    if(!s.loop||VMS_EXEC(g_speed_cap)!=60||r4::state.active||!clock.initialized||clock.paused||startup_live()||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_RS(g_paint_depth)||g_timer_clock_owner||
       t.timer.queue_wait||t.interrupt_exception||t.unhandled||t.service_repaints_deferred||
       s.epoch!=resver::g_epoch||!std::isfinite(clock.scale)||clock.scale<1.0||clock.scale>8.0||
       clock.scale!=s.clock_scale||clock.real_us!=s.clock_real_us||clock.game_us!=s.clock_game_us||
       now<s.started_us||now-s.started_us>120000||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       t.ref<=0||size_t(t.ref)>=heap.size()||heap[t.ref].generation!=s.worker_generation||
       heap[t.ref].cls!=s.loop->class_id||thread_interrupted(t.ref)||
       s.canvas<=0||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||size_t(s.canvas)>=heap.size()||
       heap[s.canvas].cls!=s.canvas_owner||heap[s.canvas].generation!=s.canvas_generation||
       s.scene<=0||size_t(s.scene)>=heap.size()||heap[s.scene].cls<0||heap[s.scene].generation!=s.scene_generation)return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& canvas=classes[s.canvas_owner];
    const auto& display=classes[s.display_owner];
    if(canvas.init_state!=2||display.init_state!=2||canvas.statics[s.blocked_slot].i!=0||
       canvas.statics[s.scene_slot].ref!=s.scene||display.statics[s.show_slot].ref!=s.canvas||
       display.statics[s.display_slot].ref!=s.display)return false;
    const auto& fields=heap[t.ref].fields;
    if(fields[s.receiver_slot].ref!=s.canvas||!fields[s.stamp_slot].is_long||fields[s.stamp_slot].l!=s.stamp||
       fields[s.period_slot].i!=s.period||fields[s.event_slot].i!=7||fields[s.repeat_slot].i!=1||fields[s.exit_slot].i!=0)return false;
    for(const auto& monitor:VMS_EXEC(g_monitors))
        if(monitor.second.owner==&t&&monitor.second.depth>0)return false;
    return true;
}

static void delegated_repaint_request(int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint))return;
    auto& t=current_context();
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto& p1=VMS_DIAG(g_p1);
    const auto& heap=VMS_HEAP(g_heap);
    if(VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=3||t.state!=ThreadState::Runnable||
       !request||request==UINT64_MAX||p1.pending_first_id||p1.request_id==UINT64_MAX||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||
       t.ref<=0||size_t(t.ref)>=heap.size()||heap[t.ref].cls<0||heap[canvas].cls<0)return;
    const auto& loop=t.frames[0];
    const auto& dispatch=t.frames[1];
    const auto& helper=t.frames[2];
    if(!delegated_repaint_frame(loop,80,t.ref)||!delegated_repaint_frame(dispatch,125,canvas)||
       !delegated_repaint_frame(helper,19,canvas)||dispatch.locals.size()<2||dispatch.locals[1].i!=7||
       dispatch.locals[1].is_long||dispatch.locals[1].ref)return;
    DelegatedRepaintPoll proof;
    if(!delegated_repaint_bind(proof,loop,dispatch,helper,heap[t.ref].cls,heap[canvas].cls))return;
    const auto& classes=VMS_CL(g_classes);
    const auto& fields=heap[t.ref].fields;
    if(size_t(std::max({proof.receiver_slot,proof.stamp_slot,proof.period_slot,proof.event_slot,proof.repeat_slot,proof.exit_slot}))>=fields.size()||
       size_t(std::max(proof.scene_slot,proof.blocked_slot))>=classes[proof.canvas_owner].statics.size()||
       size_t(std::max(proof.display_slot,proof.show_slot))>=classes[proof.display_owner].statics.size())return;
    const auto& scene=classes[proof.canvas_owner].statics[proof.scene_slot];
    const auto& display=classes[proof.display_owner].statics[proof.display_slot];
    if(scene.ref<=0||size_t(scene.ref)>=heap.size()||display.ref<=0||size_t(display.ref)>=heap.size()||
       !type_compatible(display.ref,"javax/microedition/lcdui/Display"))return;
    proof.canvas=canvas;proof.scene=scene.ref;proof.display=display.ref;
    proof.worker_generation=heap[t.ref].generation;proof.canvas_generation=heap[canvas].generation;
    proof.scene_generation=heap[proof.scene].generation;proof.started_us=paint_clock_us();
    const auto& clock=VMS_EXEC(g_game_clock);
    proof.epoch=resver::g_epoch;proof.request=request;
    proof.clock_real_us=clock.real_us;proof.clock_game_us=clock.game_us;proof.clock_scale=clock.scale;
    proof.paint_id=p1.request_id+1;proof.draws=t.owned_draws;
    proof.stamp=fields[proof.stamp_slot].l;proof.period=fields[proof.period_slot].i;
    const auto now=VMS_EXEC(g_game_clock).value_us(proof.started_us)/1000;
    if(proof.period<=20||proof.period>120||proof.stamp<0||now<proof.stamp||now-proof.stamp>proof.period||
       !delegated_repaint_live(t,proof))return;
    proof.phase=DelegatedRepaintPoll::Requested;
    t.delegated_repaint_poll=proof;
}

static void delegated_repaint_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=t.delegated_repaint_poll;
    if(s.phase==DelegatedRepaintPoll::None)return;
    if(join||requested!=20||t.state!=ThreadState::Sleeping||t.frames.size()!=1||t.frames.front().method!=s.loop||
       !delegated_repaint_frame(t.frames.front(),52,t.ref)||!delegated_repaint_live(t,s)) {
        delegated_repaint_cancel(t);
        return;
    }
    if(s.phase==DelegatedRepaintPoll::Requested&&!t.wake_us&&t.wake>monotonic_ms()&&t.owned_draws==s.draws) {
        s.original_wake=t.wake;
        s.phase=DelegatedRepaintPoll::Sleeping;
        return;
    }
    // A host turn can finish the requested frame before Java reaches sleep.
    // In that case borrow only the scheduler's already earned normal wake.
    if(s.phase==DelegatedRepaintPoll::Drawn&&t.wake_us&&t.sleep_paced&&!t.frame_due_us&&
       t.owned_draws==s.draws+1&&VMS_EXEC(g_speed_budget_owner)==&t&&
       t.frame_prep.awaiting_wake&&t.frame_prep.canvas==s.canvas&&t.frame_prep.period==speed_period_us()&&
       t.frame_prep.sleep_method==s.loop&&t.frame_prep.sleep_pc==52&&t.frame_prep.sleep_draws==t.owned_draws) {
        s.original_wake=t.wake;
        s.due_us=t.wake_us;
        s.existing_wake=true;
        s.phase=DelegatedRepaintPoll::Paced;
        return;
    }
    delegated_repaint_cancel(t);
}

static uint64_t delegated_repaint_token(JavaThreadContext* owner,int canvas) {
    if(!owner)return 0;
    const auto& s=owner->delegated_repaint_poll;
    return (s.phase==DelegatedRepaintPoll::Requested||s.phase==DelegatedRepaintPoll::Sleeping)&&s.canvas==canvas&&
        VMS_EXEC(g_repaint_owner_ref)==owner->ref&&VMS_EXEC(g_repaint_yield_canvas)==canvas&&
        s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.request:0;
}

static void delegated_repaint_painted(JavaThreadContext& t,uint64_t request,bool success) {
    auto& s=t.delegated_repaint_poll;
    if(s.request!=request)return;
    const auto& p1=VMS_DIAG(g_p1);
    const auto now=paint_clock_us();
    if(!success||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||
       VMS_RS(g_repaint)||!delegated_repaint_live(t,s)||p1.draw_id==UINT64_MAX||
       p1.completed_id!=s.paint_id||p1.completed_first_id!=s.paint_id||!t.frame_due_us) {
        delegated_repaint_cancel(t);
        return;
    }
    s.draw_id=p1.draw_id+1;
    if(s.phase==DelegatedRepaintPoll::Requested&&t.state==ThreadState::Runnable) {
        s.phase=DelegatedRepaintPoll::Drawn;
        return;
    }
    if(s.phase!=DelegatedRepaintPoll::Sleeping||t.state!=ThreadState::Sleeping||t.wake_us||
       t.wake!=s.original_wake||t.frame_due_us<=now||t.frame_due_us>=t.wake*1000) {
        delegated_repaint_cancel(t);
        return;
    }
    s.due_us=t.frame_due_us;
    t.wake_us=s.due_us;
    s.phase=DelegatedRepaintPoll::Paced;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","delegated_repaint_poll",now,0);
}

static bool delegated_repaint_presented(const JavaThreadContext& t,const DelegatedRepaintPoll& s) {
    const auto& p1=VMS_DIAG(g_p1);
    return VMS_EXEC(g_speed_budget_owner)==&t&&t.owned_draws==s.draws+1&&t.frame_due_us==(s.existing_wake?0:s.due_us)&&
        p1.draw_id==s.draw_id&&p1.present_draw_id==s.draw_id&&p1.draw_canvas==resource_key_of(s.canvas)&&
        p1.request_id==s.paint_id&&p1.completed_id==s.paint_id&&p1.present_id==s.paint_id&&
        !VMS_RS(g_repaint)&&!VMS_RS(g_fb_dirty);
}

static void delegated_repaint_refresh(JavaThreadContext& t) {
    const auto& s=t.delegated_repaint_poll;
    if(s.phase!=DelegatedRepaintPoll::Paced)return;
    if(delegated_repaint_owns_wake(t)&&delegated_repaint_live(t,s)&&
       (paint_clock_us()<s.due_us||delegated_repaint_presented(t,s)))return;
    delegated_repaint_cancel(t);
}

static int64_t delegated_repaint_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.delegated_repaint_poll;
    if(s.phase!=DelegatedRepaintPoll::Paced)return 0;
    if(!deadline||!delegated_repaint_owns_wake(t)) {
        delegated_repaint_cancel(t);
        return 0;
    }
    s.phase=DelegatedRepaintPoll::Ready;
    if(s.existing_wake)return 0;
    t.sleep_paced=true;
    VMS_EXEC(g_speed_cut_us)+=s.original_wake*1000-s.due_us;
    return s.due_us;
}

static bool delegated_repaint_edge(const Frame& f) {
    const auto& s=current_context().delegated_repaint_poll;
    return f.pc==45&&s.phase==DelegatedRepaintPoll::Ready&&f.method==s.loop;
}

static void delegated_repaint_clock(const Frame& f,int64_t sample) {
    if(f.op_pc!=32)return;
    auto& s=current_context().delegated_repaint_poll;
    if(s.phase==DelegatedRepaintPoll::Ready&&f.method==s.loop)s.sample=sample;
}

static bool delegated_repaint_compare(const Frame& f,const Value& left,const Value& right) {
    auto& t=current_context();
    auto& s=t.delegated_repaint_poll;
    if(f.op_pc!=45||s.phase!=DelegatedRepaintPoll::Ready||f.method!=s.loop)return false;
    const auto proof=s;s={};
    const int64_t now=paint_clock_us(),elapsed=proof.sample-proof.stamp;
    if(!left.is_long||left.ref||!right.is_long||right.ref||elapsed<0||elapsed>=proof.period||
       left.l!=elapsed||right.l!=proof.period||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       t.state!=ThreadState::Runnable||t.frames.size()!=1||&t.frames.front()!=&f||f.pc!=46||
       f.locals.empty()||f.locals[0].ref!=t.ref||!f.stack.empty()||now<proof.due_us||
       proof.sample>VMS_EXEC(g_game_clock).value_us(now)/1000||
       !delegated_repaint_live(t,proof)||!delegated_repaint_presented(t,proof))return false;
    t.frame_due_us=0;
    if(wait_trace_on)log_line("DELEGATED_REPAINT_POLL thread="+std::to_string(t.ref)+
        " canvas="+std::to_string(proof.canvas)+" request="+std::to_string(proof.paint_id)+
        " draw="+std::to_string(proof.draw_id)+" original_period_ms="+std::to_string(proof.period)+
        " elapsed_ms="+std::to_string(elapsed));
    return true;
}
