#include "alternating_frame_followup.inc"

// The visible Canvas loop first waits on its elapsed-time floor, then runs
// one update and sleeps again before synchronous repaint. The second sleep
// can share the previous paint's deadline when the first already used it.
static bool prepaint_sleep_loop(const Method& loop) {
    constexpr int cp=-1;
    if(loop.native||loop.name!="run"||loop.desc!="()V"||loop.flags!=0x0011||
       loop.code.size()!=626||loop.handlers.size()!=4||
       !frame_wait_bytes(loop,373,{0x2a,0xb6,cp,cp,0x99,0,0xe3,1,0x3a,5,9,0x37,6,1,0x3a,8,
           0x19,8,0x57,0xb8,cp,cp,0x37,6,0x16,6,0x40})||
       !frame_wait_bytes(loop,423,{0x1f,0x2a,0xb4,cp,cp,0x65,0x88,0x59,0x3e,0x2a,0xb4,cp,cp,
           0xa3,0,7,0x1d,0x9c,0,8,0x2a,0xb4,cp,cp,0x3e,0x2a,0x1d,0xb5,cp,cp,0x2a,0xb4,cp,cp,
           0x2a,0xb4,cp,cp,0xa2,0,0x3b,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x64,0x59,0x3e,
           0x10,10,0xa2,0,6,0x10,10,0x3e,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x64,0x36,4,
           0x2a,0x59,0xb4,cp,cp,0x15,4,0x60,0xb5,cp,cp,0x1f,0x15,4,0x85,0x61,0x40,0x1d,0x85,
           0xb8,cp,cp,0xa7,0,4,0x57})||
       !frame_wait_bytes(loop,520,{0x2a,0x1f,0xb5,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb4,cp,cp,
           0x99,0,4,0xb1,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57,0x2a,0xb4,cp,cp,0x99,0,4,0xb1,
           0x2a,0xb6,cp,cp,0x99,0,0x2a,0x2a,0x2a,0xb4,cp,cp,0xb5,cp,cp,0x2a,3,0xb5,cp,cp,0x2a,0x4c,
           0xb2,cp,cp,0x99,0,0x0d,0x2b,0xb2,cp,cp,0xb6,cp,cp,0xb6,cp,cp,0x2b,
           0xb6,cp,cp,0x2b,0xb6,cp,cp,0xa7,0,0x12,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57,
           0x2a,4,0xb5,cp,cp,0xb8,cp,cp,0xa7,0xfd,0xa7,0xb1}))return false;

    const auto& classes=VMS_CL(g_classes);
    const auto& owner=classes[loop.class_id];
    constexpr auto thread="java/lang/Thread";
    constexpr auto canvas="javax/microedition/lcdui/Canvas";
    constexpr auto displayable="javax/microedition/lcdui/Displayable";
    auto call=[&](int pc,int op,const char* type,const char* name,const char* signature) {
        return frame_wait_member(owner,frame_wait_operand(loop,pc,op),type,name,signature);
    };
    auto field=[&](int pc,int op,const char* type) {
        return wrapped_wait_field(owner,loop.class_id,frame_wait_operand(loop,pc,op),type,false,true);
    };
    const auto* anchor=field(425,0xb4,"J");
    const int stop=frame_wait_operand(loop,530,0xb4);
    std::string stop_owner,stop_name,stop_type;
    if(stop<=0||size_t(stop)>=owner.cp.size()||owner.cp[stop].tag!=9||
       stop!=frame_wait_operand(loop,548,0xb4)||
       !pacing_resolve_member(owner,stop,stop_owner,stop_name,stop_type)||
       stop_owner!=owner.name||stop_type!="Z")return false;
    const auto* stopped=find_field(loop.class_id,stop_name,stop_type);
    const int delay=frame_wait_operand(loop,537,0x14);
    const auto* update=wrapped_wait_method(owner,frame_wait_operand(loop,526,0xb6),nullptr,"()V",false);
    const auto* clock=wrapped_wait_method(owner,frame_wait_operand(loop,392,0xb8),nullptr,"()J",false);
    if(!anchor||field(522,0xb5,"J")!=anchor||
       !stopped||stopped->owner!=loop.class_id||stopped->flags!=0x0042||
       !update||update->class_id!=loop.class_id||update->flags!=0x0401||update->native||
       !clock||clock->native||clock->flags!=9||clock->code.size()!=13||!clock->handlers.empty()||
       !frame_wait_bytes(*clock,0,{0xb2,cp,cp,4,0xa1,0,7,0xb8,cp,cp,0xad,9,0xad})||
       !frame_wait_member(classes[clock->class_id],frame_wait_operand(*clock,7,0xb8),
                          "java/lang/System","currentTimeMillis","()J")||
       delay<=0||size_t(delay)>=owner.cp.size()||owner.cp[delay].tag!=5||owner.cp[delay].l!=20||
       !call(374,0xb6,displayable,"isShown","()Z")||!call(556,0xb6,displayable,"isShown","()Z")||
       !call(513,0xb8,thread,"sleep","(J)V")||!call(540,0xb8,thread,"sleep","(J)V")||
       !call(594,0xb6,canvas,"repaint","()V")||!call(598,0xb6,canvas,"serviceRepaints","()V")||
       !call(619,0xb8,thread,"yield","()V"))return false;

    constexpr int handlers[][3]={{177,186,189},{511,516,519},{537,543,546},{604,610,613}};
    for(size_t i=0;i<loop.handlers.size();++i) {
        const auto& h=loop.handlers[i];
        if(h.start!=handlers[i][0]||h.end!=handlers[i][1]||h.pc!=handlers[i][2]||
           !frame_wait_catch_is(owner,h.catch_cp,"java/lang/Exception"))return false;
    }
    return true;
}

static bool rechecked_frame_present_live(const JavaThreadContext&,const RecheckedDeadlineState&);

static bool rechecked_frame_preparation_paid(JavaThreadContext& t,int64_t requested) {
    const auto& prep=t.frame_prep;
    auto& gate=t.rechecked_deadline;
    if(requested!=50||!board_elapsed_presentation_supported()||speed_period_us()!=16667||
       gate.pattern.period_local<0||!gate.have_ready||!gate.preparation_paid||gate.active||
       !rechecked_frame_present_live(t,gate)||prep.sleep_method!=gate.method||
       prep.sleep_pc!=gate.pattern.sleep_pc||!prep.sleep_draws||prep.sleep_draws!=t.owned_draws||
       gate.ready_draws!=t.owned_draws||t.frames.size()<4)return false;
    const int canvas=prep.canvas;
    const auto& outer=t.frames[1];
    const auto& parent=t.frames[t.frames.size()-2];
    const auto& current=t.frames.back();
    if(canvas<=0||gate.canvas!=canvas||outer.method!=gate.method||outer.op_pc!=152||outer.pc!=155||
       outer.locals.empty()||outer.locals[0].ref!=canvas||!parent.method||!current.method||
       parent.method->class_id!=current.method->class_id||parent.method->code.size()!=474||
       parent.op_pc!=455||parent.pc!=458||parent.locals.empty()||parent.locals[0].ref!=canvas||
       current.op_pc!=3||current.pc!=6||current.locals.empty()||current.locals[0].ref!=canvas||
       current.method->flags!=0x0012||current.method->desc!="(I)V"||current.method->code.size()!=3451||
       current.sync_acquired||!current.stack.empty()||current.init_class>=0)return false;
    const auto& update=t.frames[2];
    const auto* method=update.method;
    constexpr int cp=-1;
    const auto& outer_class=VMS_CL(g_classes)[outer.method->class_id];
    if(!method||method->flags!=0x0022||method->desc!="(I)V"||method->code.size()!=6||
       update.op_pc!=2||update.pc!=5||!update.sync_acquired||update.locals.empty()||
       update.locals[0].ref!=canvas||!frame_wait_unshared_monitor(canvas,t)||!frame_wait_floor_uncontended(canvas,t)||
       !VMS_EXEC(g_serial_calls).empty()||VMS_EXEC(g_thrown)||
       wrapped_wait_method(outer_class,frame_wait_operand(*outer.method,152,0xb7),nullptr,"(I)V",false)!=method||
       !frame_wait_bytes(*method,0,{0x2a,0x1b,0xb6,cp,cp,0xb1}))return false;
    const int64_t now_us=paint_clock_us(),now_ms=monotonic_ms();
    const auto peer_cannot_run=[&](const JavaThreadContext& peer) {
        return &peer==&t||peer.state==ThreadState::Terminated||
            (peer.state==ThreadState::Sleeping&&!peer.interrupt_exception&&!thread_interrupted(peer.ref)&&
             (peer.wake_us?peer.wake_us-now_us>requested*1000:peer.wake-now_ms>requested));
    };
    const auto& main=VMS_EXEC(g_main_thread);
    if((!main.frames.empty()&&!peer_cannot_run(main))||
       !std::all_of(VMS_EXEC(g_threads).begin(),VMS_EXEC(g_threads).end(),peer_cannot_run))return false;

    const auto& cls=VMS_CL(g_classes)[current.method->class_id];
    const int literal=frame_wait_operand(*current.method,0,0x14);
    const bool matched=frame_wait_bytes(*current.method,0,{0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x4d})&&
        literal>0&&size_t(literal)<cls.cp.size()&&cls.cp[literal].tag==5&&cls.cp[literal].l==requested&&
        frame_wait_member(cls,frame_wait_operand(*current.method,3,0xb8),"java/lang/Thread","sleep","(J)V")&&
        wrapped_wait_method(cls,frame_wait_operand(*parent.method,455,0xb7),nullptr,"(I)V",false)==current.method;
    if(matched)gate.preparation_paid=false;
    return matched;
}

static bool speed_prepaint_sleep_paid(JavaThreadContext& t,int64_t requested) {
    if(alternating_frame_followup_paid(t,requested))return true;
    const auto& prep=t.frame_prep;
    constexpr int period=16667;
    if((requested!=20&&requested!=50)||speed_period_us()!=period||prep.period!=period||
       !prep.sleep_draws||prep.sleep_draws!=t.owned_draws||
       prep.awaiting_wake||!prep.awaiting_draw||prep.woke_us<=0||!t.sleep_paced||t.frame_due_us)return false;

    const int canvas=VMS_RS(g_current);
    if(canvas<=0||prep.canvas!=canvas||canvas!=VMS_RS(g_shown)||
       !t.ref||&t!=VMS_EXEC(g_speed_budget_owner)||t.state!=ThreadState::Runnable||
       VMS_EXEC(g_active_stack)!=&t.frames||!VMS_EXEC(g_can_suspend)||
       g_timer_clock_owner||!frame_wait_real_clock()||startup_live()||VMS_EXEC(g_lifecycle_busy)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       t.interrupt_exception||thread_interrupted(t.ref))return false;

    const int64_t now=paint_clock_us();
    if(now<prep.woke_us||now-prep.woke_us>period)return false;
    if(requested==50) {
        return thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==canvas&&
            rechecked_frame_preparation_paid(t,requested);
    }
    if(t.frames.size()!=2||prep.sleep_pc!=513)return false;
    const auto& frame=t.frames.back();
    return frame.method&&frame.method==prep.sleep_method&&frame.op_pc==540&&frame.pc==543&&
        !frame.sync_acquired&&frame.stack.empty()&&!frame.locals.empty()&&frame.locals[0].ref==canvas&&
        VMS_EXEC(g_speed_next_us)>0&&frame_wait_visible_receiver(frame,canvas)&&
        VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)&&
        thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==canvas&&
        !startup_worker_holds_monitor(t)&&prepaint_sleep_loop(*frame.method);
}
