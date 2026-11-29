// An update of this shape publishes its real clock sample before drawing.
// Only the next update may spend the immediately following owned presentation.
static void bind_preupdate_clock(const Frame& fr,JavaThreadContext::PreupdateClockGate& proof) {
    constexpr int cp=-1;
    const auto& m=*fr.method;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const int pc=fr.op_pc;
    auto operand=[&](int at,int op){return frame_wait_operand(m,at,op);};
    auto clock=[&](int at){return frame_wait_member(cls,operand(at,0xb8),"java/lang/System","currentTimeMillis","()J");};
    if(m.native||m.desc!="()V"||!clock(pc))return;
    int load=-1,store=-1,stamp=pc,period_slot=-1,canvas_slot=-1;
    int64_t fixed_period=0;
    if((m.flags&0x0028)==0x0008) {
        if(!frame_wait_bytes(m,pc,{0xb8,cp,cp,0x5c,0x40,0xb2,cp,cp,0x65,0x5c,0x42,0x14,cp,cp,
             0x94,0x9b,0xff,0xf1,0x1f,0xb3,cp,cp})||
           !frame_wait_bytes(m,0,{0xb8,cp,cp,0x4b,0xb2,cp,cp,0x59,0x4c,0xc2,0xb2,cp,cp,0xc6,cp,cp})||
           !frame_wait_member(cls,operand(0,0xb8),"java/lang/Thread","currentThread","()Ljava/lang/Thread;"))return;
        const int delay=operand(pc+11,0x14), receiver=operand(4,0xb2);
        if(delay<=0||size_t(delay)>=cls.cp.size()||cls.cp[delay].tag!=5)return;
        fixed_period=cls.cp[delay].l;
        if(fixed_period<=17||fixed_period>120)return;
        std::string owner,name,type;
        if(receiver<=0||size_t(receiver)>=cls.cp.size()||cls.cp[receiver].tag!=9||
           !pacing_resolve_member(cls,receiver,owner,name,type)||owner!=cls.name||type.empty()||type[0]!='L')return;
        const auto* canvas=wrapped_wait_field(cls,m.class_id,receiver,type.c_str(),true,true);
        if(!canvas)return;
        canvas_slot=canvas->slot;load=pc+5;store=pc+19;
        for(const auto& h:m.handlers)if(h.start<pc+22&&h.end>pc)return;
    } else {
        const int end=int(m.code.size());
        if((m.flags&0x0028)||m.name!="run"||pc<7||
           !frame_wait_bytes(m,pc-7,{0x2a,0xb4,cp,cp,0x9a,0,27,0xb8,cp,cp,0xb2,cp,cp,0x65,
              0xb2,cp,cp,0x85,0x94,0x9c,0,6,0xa7,cp,cp,0xb8,cp,cp,0xb3,cp,cp})||
           !frame_wait_bytes(m,end-30,{0x14,cp,cp,0xb8,cp,cp,0x2a,0xb6,cp,cp,0xa7,0,12,
               0x4d,0x2a,0x2c,0xb6,cp,cp,0xb7,cp,cp,0x2a,0xb4,cp,cp,0x9a,cp,cp,0xb1})||
           pc+15+pure_wait_detail::s2(m.code,pc+15)!=end-8||
           end-4+pure_wait_detail::s2(m.code,end-4)!=pc-7||!clock(pc+18)||
           !frame_wait_member(cls,operand(end-27,0xb8),"java/lang/Thread","sleep","(J)V")||
           !wrapped_wait_canvas_call(cls,operand(end-23,0xb6),"repaint","()V"))return;
        const int delay=operand(end-30,0x14);
        if(delay<=0||size_t(delay)>=cls.cp.size()||cls.cp[delay].tag!=5||cls.cp[delay].l!=50)return;
        const auto* period=pacing_loaded_static_integral(cls,operand(pc+7,0xb2));
        if(!period||period->desc!="I"||period->owner!=m.class_id)return;
        period_slot=period->slot;load=pc+3;stamp=pc+18;store=pc+21;
    }
    const auto* anchor=pacing_loaded_static_long(cls,operand(load,0xb2));
    if(!anchor||anchor->owner!=m.class_id||(anchor->flags&0x0050)||operand(load,0xb2)!=operand(store,0xb3))return;
    proof.gate_pc=pc;proof.stamp_pc=stamp;proof.anchor_slot=anchor->slot;
    proof.period_slot=period_slot;proof.canvas_slot=canvas_slot;proof.fixed_period=fixed_period;
}

static JavaThreadContext::PreupdateClockGate* preupdate_clock_before(const Frame& fr) {
    auto& t=current_context();
    auto& p=t.preupdate_clock;
    const auto& m=*fr.method;
    const auto& code=m.code;
    const auto& exec=VMS_EXEC(g_exec_ctx);
    if(!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||VMS_EXEC(g_running_thread)!=&t||
       VMS_EXEC(g_run_depth)!=1||exec.native_call_depth||exec.event_callback_owner||VMS_RS(g_paint_depth)||
       fr.sync_acquired||fr.init_class>=0||!fr.stack.empty()||fr.pc!=fr.op_pc+3||
       VMS_EXEC(g_game_clock_mode)!=60||r4::state.active||startup_live()||!frame_wait_real_clock())return nullptr;
    const bool direct=code[fr.pc]==0xb2&&size_t(fr.pc)+4<code.size()&&code[fr.pc+3]==0x65&&code[fr.pc+4]==0xb2;
    const bool shared=code[fr.pc]==0x5c&&code[fr.pc+1]==0x40;
    if((!direct&&!shared)&&(p.method!=&m||p.stamp_pc!=fr.op_pc))return nullptr;
    if(p.method!=&m||p.epoch!=resver::g_epoch) {
        p={};p.method=&m;p.epoch=resver::g_epoch;bind_preupdate_clock(fr,p);
    }
    if(p.gate_pc!=fr.op_pc&&p.stamp_pc!=fr.op_pc)return nullptr;
    const int canvas=VMS_RS(g_current);
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    if(canvas<=0||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||t.ref<=0||size_t(t.ref)>=heap.size()||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas||cls.init_state!=2||
       (p.canvas_slot>=0?(size_t(p.canvas_slot)>=cls.statics.size()||cls.statics[p.canvas_slot].ref!=canvas):
          (fr.locals.empty()||fr.locals[0].ref!=canvas||heap[canvas].cls!=m.class_id)))return nullptr;
    if(fr.op_pc!=p.gate_pc)return &p;

    const auto& stamp=cls.statics[p.anchor_slot];
    const auto period=p.period_slot>=0?cls.statics[p.period_slot].i:p.fixed_period;
    auto& clock=VMS_EXEC(g_game_clock);
    const auto& presentation=VMS_DIAG(g_p1);
    const auto last=VMS_EXEC(g_speed_last_paint_us),next=VMS_EXEC(g_speed_next_us),host=paint_clock_us();
    // A proved prepaint sleep and asynchronous repaint need time inside the
    // 14-ms worker slice. Actual paint still waits at the ordinary cap slot.
    const int64_t lead=p.period_slot>=0?16667*3/4:2000;
    const int64_t current=clock.value_us(host)/1000;
    if(!p.draw_id||p.draw_id>=UINT64_MAX-1||presentation.draw_id!=p.draw_id+1||t.owned_draws!=p.draws+1||
       presentation.present_draw_id!=presentation.draw_id||presentation.completed_id!=presentation.present_id||
       !(p.canvas==resource_key_of(canvas))||!(p.canvas==presentation.draw_canvas)||
       p.clock_epoch!=clock.real_us||!stamp.is_long||stamp.ref||stamp.l!=p.stamp||
       period<=17||period>120||stamp.l<0||stamp.l>INT64_MAX/1000-period||current<stamp.l||current>=stamp.l+period||
       !last||next<=last||host<last||host-last>120000||host<speed_paint_wait_deadline(16667,next,last)-lead||
       VMS_EXEC(g_speed_budget_owner)!=&t||t.state!=ThreadState::Runnable||VMS_RS(g_repaint)||
       VMS_EXEC(g_speed_frame_open)||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_thrown)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||!VMS_EXEC(g_serial_calls).empty()||
       g_timer_clock_owner||t.timer.queue_wait||t.owned_clock_wait.origin||t.auto_fps.verified_gate_seen||
       t.unhandled||t.interrupt_exception||thread_interrupted(t.ref)||startup_worker_holds_monitor(t))return &p;
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return &p;
#endif
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&t&&peer.state==ThreadState::Runnable)return &p;
    if(p7_pending_ends())return &p;
    const int64_t committed=paint_clock_us(),target=(stamp.l+period)*1000;
    if(committed<host||clock.value_us(committed)>=target)return &p;
    if(p.period_slot<0) {
        auto& prep=t.frame_prep;
        const bool already_paid=!t.frame_due_us&&prep.canvas==canvas&&prep.period==16667&&
            prep.sleep_draws==t.owned_draws&&prep.awaiting_draw&&!prep.awaiting_wake&&
            prep.woke_us>=last&&prep.woke_us<=committed;
        if(t.frame_due_us!=next&&!already_paid)return &p;
        // A native wait may have paid this exact interval already. Reuse its
        // completed receipt or consume the still-live deadline once.
        t.frame_due_us=0;
        prep.sleep_draws=0;
    }
    // The original clock read, all local/field writes and both Java branches
    // still run. No old picture is submitted to meet the host cap.
    p.draw_id=0;
    clock.game_us=target;clock.real_us=committed;
    if(p.period_slot>=0)p.paid_us=committed;
    if(t.owned_draws%60==0)
        log_line("PREUPDATE_CLOCK_FRAME pc="+std::to_string(fr.op_pc)+" period_ms="+std::to_string(period));
    return &p;
}

static void preupdate_clock_sample(const Frame& fr,JavaThreadContext::PreupdateClockGate& p,int64_t now) {
    if(fr.op_pc!=p.stamp_pc)return;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    if(p.gate_pc==p.stamp_pc) {
        const auto& anchor=cls.statics[p.anchor_slot];
        if(!anchor.is_long||anchor.ref||now<anchor.l||now-anchor.l<p.fixed_period)return;
    }
    auto& t=current_context();
    p.stamp=now;p.draws=t.owned_draws;p.draw_id=VMS_DIAG(g_p1).draw_id;
    p.canvas=resource_key_of(VMS_RS(g_current));p.clock_epoch=VMS_EXEC(g_game_clock).real_us;
}

// This authored sleep precedes the repaint in the same guarded update. Its
// cap interval has already been earned by passing the owned clock gate.
// Return through Thread.sleep's normal cooperative-yield path.
static bool preupdate_clock_sleep_paid(JavaThreadContext& t,int64_t requested) {
    auto& p=t.preupdate_clock;
    const auto paid=p.paid_us;
    p.paid_us=0;
    if(!paid||requested!=50||speed_period_us()!=16667||p.period_slot<0||
       p.epoch!=resver::g_epoch||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||
       VMS_EXEC(g_speed_budget_owner)!=&t||!t.frame_due_us||t.frame_due_us!=VMS_EXEC(g_speed_next_us)||
       t.owned_draws!=p.draws||VMS_DIAG(g_p1).draw_id!=p.draw_id||VMS_RS(g_repaint)||VMS_RS(g_paint_depth)||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_lifecycle_busy)||VMS_PLAT(g_host_paused)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_PLAT(g_host_frozen236)||r4::state.active||g_timer_clock_owner||startup_worker_holds_monitor(t))return false;
    const auto& fr=t.frames.back();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t now=paint_clock_us();
    const int canvas=VMS_RS(g_current);
    if(fr.method!=p.method||fr.op_pc!=int(fr.method->code.size())-27||fr.pc!=fr.op_pc+3||
       fr.sync_acquired||!fr.stack.empty()||fr.locals.empty()||fr.locals[0].ref!=canvas||canvas<=0||
       canvas!=VMS_RS(g_shown)||!(p.canvas==resource_key_of(canvas))||now<paid||now-paid>8000||
       p.clock_epoch!=paid||clock.real_us!=paid||!frame_wait_real_clock())return false;
    const auto& stamp=VMS_CL(g_classes)[fr.method->class_id].statics[p.anchor_slot];
    if(!stamp.is_long||stamp.ref||stamp.l!=p.stamp)return false;
    t.frame_due_us=0;t.frame_prep.reset();t.sleep_paced=true;
    VMS_EXEC(g_speed_cut_us)+=requested*1000;
    ++g_frame_sleep_stats.owned;
    return true;
}
