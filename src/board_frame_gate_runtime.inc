// The original loop paints a live board only after bb+80, then requests its
// ordinary 20-ms sleep. A completed owned paint can supply one earlier (or
// cap-aligned) retry of the same original repaint branch.
// Screen-sized worker variant. The game reads its own current time, checks
// the 80-ms repaint deadline, and rewrites the original timestamp in Java.
static bool board_screen_gate_bind(BoardFrameGate& s,const Method& m) {
    constexpr int cp=-1;
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    if(m.native||m.flags!=1||m.name!="run"||m.desc!="()V"||m.code.size()!=127||m.handlers.size()!=1||
       cl.super_id<0||VMS_CL(g_classes)[cl.super_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_bytes(m,0,{0xb8,cp,cp,0xb3,cp,cp,0xb2,cp,cp,0x9a,0,108,0x2a,0xb6,cp,cp,0x11,0,240,
        0xa0,0,13,0x2a,0xb6,cp,cp,0x11,1,64,0x9f,0,11,0x2a,4,0xb5,cp,cp,0xa7,0,8,0x2a,3,0xb5,cp,cp,
        0xb2,cp,cp,0xb2,cp,cp,0x14,cp,cp,0x61,0x94,0x9c,0,13,0xb2,cp,cp,0xb2,cp,cp,0x94,0x9c,0,38,
        0xb2,cp,cp,0x10,9,0xa0,0,20,0xb8,cp,cp,0x14,cp,cp,0x61,0x14,cp,cp,0x65,0xb3,cp,cp,0xa7,0,9,
        0xb8,cp,cp,0xb3,cp,cp,0x2a,0xb6,cp,cp,0x14,cp,cp,0xb8,cp,cp,0xa7,255,146,0x4c,0xa7,255,142,
        0xb8,cp,cp,0x2a,0xb6,cp,cp,0xa7,255,132}))return false;
    const auto& h=m.handlers[0];
    if(h.start!=104||h.end!=110||h.pc!=113||
       !(frame_wait_catch_is(cl,h.catch_cp,"java/lang/Exception")||frame_wait_catch_is(cl,h.catch_cp,"java/lang/InterruptedException")))return false;
    auto call=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cl,frame_wait_operand(m,pc,m.code[pc]),owner,name,desc);
    };
    auto same=[&](int a,int b){return frame_wait_operand(m,a,m.code[a])==frame_wait_operand(m,b,m.code[b]);};
    auto field=[&](int pc,const char* desc){return wrapped_wait_field(cl,m.class_id,frame_wait_operand(m,pc,m.code[pc]),desc,true,true);};
    auto constant=[&](int pc,int64_t value) {
        const int k=frame_wait_operand(m,pc,0x14);
        return k>0&&size_t(k)<cl.cp.size()&&cl.cp[k].tag==5&&cl.cp[k].l==value;
    };
    if(!same(3,45)||!same(3,59)||!same(48,62)||!same(48,88)||!same(48,97)||!same(0,77)||!same(0,94)||
       !same(34,42)||!same(51,84)||!constant(51,80)||!constant(80,5)||!constant(104,20)||
       !call(0,"java/lang/System","currentTimeMillis","()J")||!call(13,"javax/microedition/lcdui/Canvas","getWidth","()I")||
       !call(23,"javax/microedition/lcdui/Canvas","getHeight","()I")||!call(101,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_canvas_native(m.class_id,"repaint","()V","javax/microedition/lcdui/Canvas")||
       !call(107,"java/lang/Thread","sleep","(J)V"))return false;
    const auto *now=field(3,"J"),*last=field(48,"J"),*scene=field(69,"I"),*exit=field(6,"Z");
    if(!now||!last||!scene||!exit||last==now||cl.init_state!=2||cl.statics[scene->slot].i==9)return false;
    s.method=&m;s.now_slot=now->slot;s.last_slot=last->slot;s.scene_slot=scene->slot;s.exit_slot=exit->slot;
    s.scene_value=cl.statics[scene->slot].i;s.repaint_pc=101;s.compare_pc=56;
    return true;
}


static bool board_frame_gate_bind(BoardFrameGate& s,const Method& method) {
    constexpr int cp=-1;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[method.class_id];
    const char* canvas="javax/microedition/lcdui/Canvas";
    const char* system="java/lang/System";
    if(method.native||method.name!="run"||method.desc!="()V"||method.flags!=0x0011||
       method.code.size()!=279||method.handlers.size()!=1||cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_bytes(method,167,{
           0xb8,cp,cp,0xb3,cp,cp,0xb2,cp,cp,0x9a,0,0x5a,0x2a,0xb6,cp,cp,0x11,0,0xf0,0xa0,0,8,
           0x2a,0xb6,cp,cp,0x57,0xb2,cp,cp,0xb2,cp,cp,0x14,cp,cp,0x61,0x94,0x9c,0,0x0d,
           0xb2,cp,cp,0xb2,cp,cp,0x94,0x9c,0,0x26,0xb2,cp,cp,0x10,9,0xa0,0,0x14,
           0xb8,cp,cp,0x14,cp,cp,0x61,0x14,cp,cp,0x65,0xb3,cp,cp,0xa7,0,9,
           0xb8,cp,cp,0xb3,cp,cp,0x2a,0xb6,cp,cp,0x14,cp,cp,0xb8,cp,cp,0xa7,0xfe,0xfd,
           0x57,0xa7,0xfe,0xf9}))return false;
    const auto& handler=method.handlers.front();
    if(handler.start!=253||handler.end!=259||handler.pc!=262||
       !frame_wait_catch_is(cls,handler.catch_cp,"java/lang/InterruptedException"))return false;
    auto call=[&](int pc,int op,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,frame_wait_operand(method,pc,op),owner,name,desc);
    };
    auto constant=[&](int pc,int64_t value) {
        const int index=frame_wait_operand(method,pc,0x14);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    auto field=[&](const Method& m,int pc,int op,const char* desc) {
        return wrapped_wait_field(cls,method.class_id,frame_wait_operand(m,pc,op),desc,true,true);
    };
    for(const int pc:{167,226,243})if(!call(pc,0xb8,system,"currentTimeMillis","()J"))return false;
    if(!call(180,0xb6,"javax/microedition/lcdui/Displayable","getWidth","()I")||
       !call(190,0xb6,"javax/microedition/lcdui/Displayable","getHeight","()I")||
       !call(250,0xb6,canvas,"repaint","()V")||!frame_wait_canvas_native(method.class_id,"repaint","()V",canvas)||
       !call(256,0xb8,"java/lang/Thread","sleep","(J)V")||!constant(200,80)||!constant(229,5)||
       !constant(233,80)||!constant(253,20))return false;
    const auto* now=field(method,170,0xb3,"J");
    const auto* last=field(method,197,0xb2,"J");
    const auto* scene=field(method,218,0xb2,"I");
    const auto* exit=field(method,173,0xb2,"Z");
    const auto* paint=find_method(method.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
    if(!now||!last||now==last||!scene||!exit||field(method,194,0xb2,"J")!=now||
       field(method,208,0xb2,"J")!=now||field(method,211,0xb2,"J")!=last||
       field(method,237,0xb3,"J")!=last||field(method,246,0xb3,"J")!=last||
       !paint||paint->class_id!=method.class_id||paint->native||paint->flags!=0x0014||paint->code.size()!=7133||
       field(*paint,141,0xb2,"I")!=scene||!frame_wait_bytes(*paint,144,{0xab,0,0,0,0,0,0x1b,0x1b,0,0,0,37}))return false;
    // Match the board case in the original paint dispatch. Other scenes run
    // the same outer loop but cannot earn the earlier comparison.
    bool board_case=false;
    for(int at=156;at<156+37*8;at+=8)
        if(frame_wait_bytes(*paint,at,{0,0,0,10,0,0,0x0e,0x22})){board_case=true;break;}
    if(!board_case||field(*paint,3796,0xb2,"I")!=scene||
       !frame_wait_bytes(*paint,3799,{0x10,10}))return false;
    s.method=&method;s.now_slot=now->slot;s.last_slot=last->slot;s.scene_slot=scene->slot;s.exit_slot=exit->slot;
    return true;
}

#include "board_post_request_gate.inc"
#include "board_elapsed_gate.inc"

static bool board_frame_gate_owns_wake(const JavaThreadContext& t) {
    const auto& s=t.board_frame_gate;
    return s.phase==BoardFrameGate::Paced&&t.state==ThreadState::Sleeping&&t.wake==s.original_wake&&t.wake_us==s.wake_us;
}

static void board_frame_gate_cancel(JavaThreadContext& t) {
    if(board_frame_gate_owns_wake(t)){t.wake_us=0;t.frame_prep.reset();}
    t.board_frame_gate.reset();
}

static bool board_frame_gate_live(const JavaThreadContext& t,const BoardFrameGate& s) {
    if(s.clock_cycle&&!board_elapsed_presentation_supported())return false;
    const auto& heap=VMS_HEAP(g_heap);
    const int64_t age=paint_clock_us()-s.started_us;
    const auto& clock=VMS_EXEC(g_game_clock);
    const bool clock_valid=(s.clock_cycle||s.post_request()||s.awaited_sleep_pc>=0)?clock.initialized&&!clock.paused&&clock.scale==s.clock_scale&&
        (clock.scale==1||VMS_EXEC(g_speed_budget_owner)==&t):frame_wait_real_clock();
    if(!speed_period_us()||s.cap!=speed_period_us()||r4::state.active||!clock_valid||startup_live()||g_timer_clock_owner||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_RS(g_paint_depth)||
       s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||s.epoch!=resver::g_epoch||age<0||age>120000||
       s.repaint!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||
       s.canvas<=0||size_t(s.canvas)>=heap.size()||t.ref<=0||size_t(t.ref)>=heap.size()||
       heap[s.canvas].generation!=s.canvas_generation||heap[t.ref].generation!=s.thread_generation||
       t.interrupt_exception||thread_interrupted(t.ref))return false;
    if(s.awaited_sleep_pc>=0)
        return !t.frames.empty()&&t.frames.back().method==s.method&&t.frames.back().op_pc==s.awaited_sleep_pc&&
            alternating_render_sleep_site(t,s.canvas,s.sleep_ms());
    if(heap[s.canvas].cls!=s.method->class_id||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.canvas)return false;
    const auto& cls=VMS_CL(g_classes)[s.method->class_id];
    if(s.clock_cycle==1) {
        const auto& f=heap[s.canvas].fields;
        return cls.init_state==2&&size_t(s.visible_slot)<cls.statics.size()&&cls.statics[s.visible_slot].ref==s.canvas&&
            size_t(s.scene_slot)<f.size()&&size_t(s.last_slot)<f.size()&&f[s.scene_slot].i==s.scene_value&&
            f[s.last_slot].is_long&&f[s.last_slot].l==s.last_ms;
    }
    if(s.clock_cycle==3) {
        const auto& state=cls.statics[s.scene_slot];
        const auto& anchor=cls.statics[s.last_slot];
        return cls.init_state==2&&!state.is_long&&!state.ref&&state.i==s.scene_value&&
            anchor.is_long&&!anchor.ref&&anchor.l==s.last_ms;
    }
    if(cls.init_state!=2||cls.statics[s.exit_slot].i||!cls.statics[s.last_slot].is_long||
       cls.statics[s.last_slot].l!=s.last_ms)return false;
    if(!s.post_request())return cls.statics[s.scene_slot].i==s.scene_value;
    const auto& fields=heap[s.canvas].fields;
    const auto& timer=VMS_CL(g_classes)[s.period_owner];
    return s.cap==16667&&size_t(s.scene_slot)<fields.size()&&size_t(s.worker_slot)<fields.size()&&
        fields[s.scene_slot].i==s.scene_value&&fields[s.worker_slot].ref==t.ref&&timer.init_state==2&&
        size_t(s.period_slot)<timer.statics.size()&&timer.statics[s.period_slot].i==s.period_ms;
}

static bool board_frame_gate_site(const JavaThreadContext& t,const BoardFrameGate& s,int pc,int next) {
    if(t.frames.size()!=2)return false;
    const auto& f=t.frames.back();
    return f.method==s.method&&f.op_pc==pc&&f.pc==next&&!f.sync_acquired&&
        !f.locals.empty()&&f.locals[0].ref==s.canvas&&f.stack.empty();
}

static void speed_board_frame_gate_repaint(int canvas) {
    auto& t=current_context();
    if(t.board_frame_gate.phase!=BoardFrameGate::None)board_frame_gate_cancel(t);
    if(!speed_period_us()||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=2||
       !VMS_EXEC(g_can_suspend)||t.state!=ThreadState::Runnable||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return;
    const auto& thread=t.frames.front();const auto& frame=t.frames.back();
    const bool published=frame.op_pc==15||frame.op_pc==36||frame.op_pc==50;
    if(VMS_RS(g_repaint)&&(!published||VMS_EXEC(g_repaint_owner_ref)!=t.ref||
       VMS_EXEC(g_repaint_yield_canvas)!=canvas))return;
    const auto& heap=VMS_HEAP(g_heap);
    if(t.ref<=0||size_t(t.ref)>=heap.size()||size_t(canvas)>=heap.size()||!thread.method||
       thread.method->name!="run"||thread.method->desc!="()V"||VMS_CL(g_classes)[thread.method->class_id].name!="java/lang/Thread"||
       thread.locals.empty()||thread.locals[0].ref!=t.ref||!frame.method||heap[canvas].cls!=frame.method->class_id||
       (!published&&frame.op_pc!=250&&frame.op_pc!=101&&frame.op_pc!=1287&&frame.op_pc!=57&&frame.op_pc!=58))return;
    BoardFrameGate proof;
    if(published||frame.op_pc==57||frame.op_pc==58) {
        if(VMS_EXEC(g_speed_cap)!=60||!board_elapsed_gate_bind(proof,*frame.method,frame.op_pc,canvas))return;
    } else if(frame.op_pc==1287) {
        if(VMS_EXEC(g_speed_cap)!=60||!board_post_request_gate_bind(proof,*frame.method,canvas))return;
    } else if(frame.op_pc==101) {
        if(speed_period_us()!=16667||!board_screen_gate_bind(proof,*frame.method))return;
    } else if(!board_frame_gate_bind(proof,*frame.method))return;
    proof.canvas=canvas;proof.cap=speed_period_us();proof.epoch=resver::g_epoch;
    proof.canvas_generation=heap[canvas].generation;proof.thread_generation=heap[t.ref].generation;
    proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.clock_scale=VMS_EXEC(g_game_clock).scale;
    proof.started_us=paint_clock_us();
    proof.repaint=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;proof.draws=t.owned_draws;
    if(!proof.clock_cycle)proof.last_ms=VMS_CL(g_classes)[proof.method->class_id].statics[proof.last_slot].l;
    if(!proof.repaint||proof.repaint==UINT64_MAX||!board_frame_gate_site(t,proof,proof.repaint_pc,proof.repaint_pc+3)||!board_frame_gate_live(t,proof))return;
    proof.phase=BoardFrameGate::Requested;t.board_frame_gate=proof;
}

static bool board_post_request_original_sleep(const JavaThreadContext& t,int64_t request) {
    const auto& s=t.board_frame_gate;
    return s.post_request()&&s.phase==BoardFrameGate::Requested&&request==s.sleep_ms()&&
        VMS_EXEC(g_active_stack)==&t.frames&&VMS_RS(g_repaint)&&
        board_frame_gate_site(t,s,s.sleep_site(),s.sleep_site()+3);
}

static bool arm_board_pending_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    const int canvas=VMS_RS(g_current);
    const auto& heap=VMS_HEAP(g_heap);
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(join||requested!=25||VMS_EXEC(g_speed_cap)!=60||
       t.wake_us||t.frame_due_us||t.state!=ThreadState::Sleeping||t.wake<=monotonic_ms()||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||
       canvas<=0||canvas!=VMS_RS(g_shown)||t.ref<=0||size_t(t.ref)>=heap.size()||size_t(canvas)>=heap.size()||
       !serial||serial==UINT64_MAX||!VMS_RS(g_repaint)||VMS_EXEC(g_repaint_yield_canvas)!=canvas||
       VMS_EXEC(g_repaint_owner_ref)!=t.ref||t.long_frame_sleep.awaiting||t.wait_frame.paced||
       !alternating_render_sleep_site(t,canvas,requested))return false;

    const auto& fr=t.frames.back();
    BoardFrameGate proof;
    proof.phase=BoardFrameGate::Sleeping;proof.method=fr.method;proof.canvas=canvas;
    proof.cap=16667;proof.awaited_sleep_pc=fr.op_pc;
    proof.compare_pc=-1;proof.epoch=resver::g_epoch;
    proof.canvas_generation=heap[canvas].generation;proof.thread_generation=heap[t.ref].generation;
    proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.clock_scale=VMS_EXEC(g_game_clock).scale;
    proof.started_us=paint_clock_us();proof.original_wake=t.wake;
    proof.repaint=serial;proof.draws=t.owned_draws;
    if(!board_frame_gate_live(t,proof))return false;
    t.board_frame_gate=proof;
    return true;
}

static void speed_board_frame_gate_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=t.board_frame_gate;
    if(s.clock_cycle) {
        if(join||s.clock_cycle!=2||requested!=10)board_frame_gate_cancel(t);
        return;
    }
    if(s.phase==BoardFrameGate::None||s.awaited_sleep_pc>=0) {
        if(s.awaited_sleep_pc>=0)board_frame_gate_cancel(t);
        arm_board_pending_sleep(t,requested,join);
        return;
    }
    if(s.phase==BoardFrameGate::Requested&&s.post_request()) {
        const auto& last=VMS_CL(g_classes)[s.method->class_id].statics[s.last_slot];
        const auto now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
        if(!last.is_long||last.l<s.last_ms||last.l>now||now-last.l>50) {
            board_frame_gate_cancel(t);return;
        }
        s.last_ms=last.l;
    }
    if(s.phase!=BoardFrameGate::Requested||join||requested!=s.sleep_ms()||t.state!=ThreadState::Sleeping||t.wake_us||
       t.wake<=monotonic_ms()||t.owned_draws!=s.draws||
       !board_frame_gate_site(t,s,s.sleep_site(),s.sleep_site()+3)||!board_frame_gate_live(t,s)) {
        board_frame_gate_cancel(t);return;
    }
    s.original_wake=t.wake;s.phase=BoardFrameGate::Sleeping;
}

static uint64_t speed_board_frame_gate_paint_token(JavaThreadContext* owner,int canvas) {
    if(!owner)return 0;
    const auto& s=owner->board_frame_gate;
    const auto phase=s.clock_cycle?BoardFrameGate::Requested:BoardFrameGate::Sleeping;
    return s.phase==phase&&s.canvas==canvas&&VMS_EXEC(g_repaint_owner_ref)==owner->ref&&
        VMS_EXEC(g_repaint_yield_canvas)==canvas&&s.repaint==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.repaint:0;
}

static void speed_board_frame_gate_painted(JavaThreadContext* owner,uint64_t token,bool success) {
    if(!owner||!token)return;
    auto& t=*owner;auto& s=t.board_frame_gate;
    const auto phase=s.clock_cycle?BoardFrameGate::Requested:BoardFrameGate::Sleeping;
    if(s.phase!=phase||s.repaint!=token)return;
    if(s.clock_cycle) {
        if(!success||VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||
           VMS_EXEC(g_speed_budget_owner)!=&t||!t.frame_due_us||!board_frame_gate_live(t,s)){s.reset();return;}
        s.wake_us=t.frame_due_us;s.phase=BoardFrameGate::Ready;
        return;
    }
    const auto now=paint_clock_us();
    if(!success||VMS_RS(g_repaint)||t.wake_us||t.state!=ThreadState::Sleeping||t.wake!=s.original_wake||
       t.wake<=monotonic_ms()||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||
       t.frame_due_us<=now||!board_frame_gate_live(t,s)) {s.reset();return;}
    const int64_t due=t.frame_due_us;
    if(s.cap>20000) {
        // Waking early here can request the next paint more than one original
        // sleep before its host slot. Keep the single earned cap deadline.
        if(due-now>s.cap){s.reset();return;}
        t.frame_prep.reset();
        s.wake_us=due;
    } else {
        auto prep=t.frame_prep;
        prep.arm(s.canvas,s.cap,s.method,s.sleep_site());prep.sleep_draws=t.owned_draws;
        const auto wake=prep.wake_deadline(due,now,s.cap);
        if(s.awaited_sleep_pc>=0&&wake/1000>=t.wake){s.reset();return;}
        s.wake_us=wake;t.frame_prep=prep;
    }
    t.wake_us=s.wake_us;t.frame_due_us=0;
    s.phase=BoardFrameGate::Paced;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","board_frame_deadline",now,0);
}

static void speed_board_frame_gate_refresh(JavaThreadContext& t) {
    const auto& s=t.board_frame_gate;
    if(s.phase!=BoardFrameGate::Paced)return;
    const bool owned=board_frame_gate_owns_wake(t);
    if(owned&&board_frame_gate_live(t,s)&&!VMS_RS(g_repaint)&&
       VMS_EXEC(g_speed_budget_owner)==&t&&t.owned_draws==s.draws+1)return;
    board_frame_gate_cancel(t);
    if(owned) {
        const auto now=paint_clock_us();
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,0,runtime_cause::Route::Unpaced);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","board_frame_restore",now,0);
    }
}

static int64_t speed_board_frame_gate_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.board_frame_gate;
    if(s.phase!=BoardFrameGate::Paced)return 0;
    if(!deadline||!board_frame_gate_owns_wake(t)){s.reset();return 0;}
    s.phase=BoardFrameGate::Ready;t.sleep_paced=true;
    const auto delta=s.original_wake*1000-s.wake_us;
    if(delta>0)VMS_EXEC(g_speed_cut_us)+=delta;
    else VMS_EXEC(g_speed_add_us)-=delta;
    return s.wake_us;
}

static bool speed_board_frame_gate_edge(const Frame& frame) {
    const auto& s=current_context().board_frame_gate;
    return frame.pc==s.compare_pc&&s.phase==BoardFrameGate::Ready&&frame.method==s.method;
}

static bool speed_board_frame_gate_compare(Frame& frame,int comparison) {
    auto& t=current_context();auto& s=t.board_frame_gate;
    if(s.phase!=BoardFrameGate::Ready||s.method!=frame.method||s.compare_pc!=frame.op_pc)return false;
    if(s.clock_cycle) {
        if(comparison>=0||VMS_EXEC(g_active_stack)!=&t.frames||t.state!=ThreadState::Runnable||
           VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||
           !board_frame_gate_site(t,s,s.compare_pc,s.compare_pc+3)||!board_frame_gate_live(t,s)){s.reset();return false;}
        const auto& p1=VMS_DIAG(g_p1);
        if(paint_clock_us()<s.wake_us||!p1.draw_id||p1.draw_id!=p1.present_draw_id||
           !(p1.draw_canvas==resource_key_of(s.canvas)))return false;
        if(s.clock_cycle==1&&frame.locals.size()<3){s.reset();return false;}
        const auto& elapsed=s.clock_cycle==1?frame.locals[2]:
            VMS_CL(g_classes)[s.method->class_id].statics[s.now_slot];
        const bool valid=elapsed.is_long&&elapsed.l>=0&&elapsed.l<s.period_ms&&
            (s.clock_cycle!=3||(!elapsed.ref&&elapsed.l>0&&t.frame_due_us==s.wake_us));
        if(valid&&s.clock_cycle==3&&wait_trace_on)
            log_line("PUBLISHED_ELAPSED_FRAME request="+std::to_string(s.repaint)+
                " elapsed_ms="+std::to_string(elapsed.l)+" period_ms="+std::to_string(s.period_ms));
        if(valid&&t.frame_due_us==s.wake_us)t.frame_due_us=0;
        s.reset();return valid;
    }
    const auto proof=s;s.reset();
    if(comparison>=0)return false;
    if(frame.pc!=proof.compare_pc+3||VMS_EXEC(g_active_stack)!=&t.frames||t.state!=ThreadState::Runnable||VMS_RS(g_repaint)||
       t.owned_draws!=proof.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||paint_clock_us()<proof.wake_us||
       !board_frame_gate_site(t,proof,proof.compare_pc,proof.compare_pc+3)||!board_frame_gate_live(t,proof))return false;
    const auto& values=VMS_CL(g_classes)[proof.method->class_id].statics;
    if(proof.post_request()&&frame.locals.size()<2)return false;
    const auto& now=proof.post_request()?frame.locals[1]:values[proof.now_slot];
    // Preserve the original backwards-clock edge and its Java timestamp write.
    return now.is_long&&proof.last_ms>=0&&proof.last_ms<=INT64_MAX-proof.period_ms&&
        now.l>=proof.last_ms&&now.l<proof.last_ms+proof.period_ms;
}
