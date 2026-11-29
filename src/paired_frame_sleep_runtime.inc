// Bind the original two-update loop and its sleep helper before reserving a
// single owned frame deadline. None of the Java calls or fields are rewritten.
static bool paired_frame_bind(PairedFrameSleep& s,const Frame& loop,const Method& wrapper,const Method& request) {
    constexpr int cp=-1;
    const auto& method=*loop.method;
    const auto& classes=VMS_CL(g_classes);
    const int midlet=method.class_id,canvas=request.class_id;
    const auto& owner=classes[midlet];
    const auto& display=classes[canvas];
    const char* canvas_base="javax/microedition/lcdui/Canvas";
    const char* graphics="(Ljavax/microedition/lcdui/Graphics;)V";
    const bool extended=method.code.size()==131;
    if((!extended&&method.code.size()!=108)||method.flags!=0x0010||!method.handlers.empty()||
       owner.super_id<0||classes[owner.super_id].name!="javax/microedition/midlet/MIDlet"||
       display.super_id<0||classes[display.super_id].name!=canvas_base||
       !frame_wait_bytes(method,0,{3,0x3c,0x2a,0xb4,cp,cp,0x9a,0,extended?0x70:0x59,
           0x2a,0xb4,cp,cp,0xb6,cp,cp,0x57,0x2a,0xb4,cp,cp,0x59,0xb4,cp,cp,4,0x64,0xb5,cp,cp,
           0x2a,0xb4,cp,cp,0x9a,0,0x2f,0x2a,0xb4,cp,cp,0x9a,0,0x2f,0x2a,0xb4,cp,cp,0xb6,cp,cp,
           0x84,1,1,0x1b,5,0x9f,0,0x0d,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x9e,0,0x16,0x2a,0xb4,cp,cp,
           0xb6,cp,cp,3,0x3c,0xa7,0,0x0a,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb6,cp,cp}))return false;
    if(extended?!frame_wait_bytes(method,92,{0xb2,cp,cp,0x99,0xff,0xa3,0x2a,0xb4,cp,cp,0xb6,cp,cp,
            0x99,0xff,0x99,0x2a,0xb4,cp,cp,0xb6,cp,cp,0xa7,0xff,0x8f,0x2a,0xb4,cp,cp,0xb6,cp,cp,
            0x57,0x2a,0xb6,cp,cp,0xb1}):
       !frame_wait_bytes(method,92,{0xa7,0xff,0xa6,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x57,0x2a,0xb6,cp,cp,0xb1}))return false;

    auto field=[&](const Method& m,int pc,int opcode,int type,const char* desc) {
        return wrapped_wait_field(classes[m.class_id],type,frame_wait_operand(m,pc,opcode),desc,false,true);
    };
    auto called=[&](const Method& m,int pc,int opcode,const char* desc) {
        return wrapped_wait_method(classes[m.class_id],frame_wait_operand(m,pc,opcode),nullptr,desc,false);
    };
    auto call=[&](const Method& m,int pc,int opcode,const char* type,const char* name,const char* desc) {
        return frame_wait_member(classes[m.class_id],frame_wait_operand(m,pc,opcode),type,name,desc);
    };
    const auto* screen=field(method,10,0xb4,midlet,("L"+display.name+";").c_str());
    const auto* stop=field(method,3,0xb4,midlet,"Z");
    const auto* pause=field(method,31,0xb4,midlet,"Z");
    const auto* state=field(method,38,0xb4,midlet,"I");
    const auto* counter=field(method,22,0xb4,canvas,"I");
    if(!screen||!stop||!pause||stop==pause||!state||!counter||field(method,27,0xb5,canvas,"I")!=counter||
       field(method,63,0xb4,canvas,"I")!=counter)return false;
    for(const int pc:{18,45,60,70,82})
        if(field(method,pc,0xb4,midlet,screen->desc.c_str())!=screen)return false;
    if(called(method,73,0xb6,"()V")!=&wrapper||wrapper.class_id!=canvas||wrapper.flags!=0x0010||
       wrapper.code.size()!=5||!wrapper.handlers.empty()||!frame_wait_bytes(wrapper,0,{0x2a,0xb6,cp,cp,0xb1})||
       called(wrapper,1,0xb6,"()V")!=&request||request.flags!=0x0010||request.code.size()!=10||
       !request.handlers.empty()||!frame_wait_bytes(request,0,{0x2a,4,0xb5,cp,cp,0x2a,0xb6,cp,cp,0xb1})||
       !call(request,6,0xb6,canvas_base,"repaint","()V")||!frame_wait_canvas_native(canvas,"repaint","()V",canvas_base))return false;

    const auto* update=called(method,13,0xb6,"()Z");
    const auto* paint=find_method(canvas,"paint",graphics,false);
    if(!update||update->class_id!=canvas||update->flags!=0x0010||update->code.size()!=(extended?219:174)||
       !update->handlers.empty()||!frame_wait_bytes(*update,38,{0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x9f,0,0x1a})||
       !frame_wait_bytes(*update,72,{0x2a,0x59,0xb4,cp,cp,0x10,58,0x60,0xb5,cp,cp})||
       !paint||paint->class_id!=canvas||paint->flags!=0x0014||paint->code.size()!=261||!paint->handlers.empty()||
       !frame_wait_bytes(*paint,22,{0x2a,0xb4,cp,cp,4,0x9f,0,4,0xb1})||
       !frame_wait_bytes(*paint,249,{0x2a,3,0xb5,cp,cp,0xb1,0x2a,3,0xb5,cp,cp,0xb1}))return false;
    const auto* scene=field(*update,39,0xb4,canvas,"I");
    const auto* next_scene=field(*update,43,0xb4,canvas,"I");
    const auto* latch=field(request,2,0xb5,canvas,"I");
    const auto* message=field(*paint,45,0xb4,canvas,"Ljava/lang/String;");
    const auto* world=called(*paint,231,0xb7,graphics);
    if(!scene||!next_scene||scene==next_scene||!latch||!message||field(*paint,23,0xb4,canvas,"I")!=latch||
       field(*paint,251,0xb5,canvas,"I")!=latch||field(*paint,257,0xb5,canvas,"I")!=latch||
       !world||world->class_id!=canvas||!frame_wait_bytes(*world,39,{0x1c,6,0xa0,0,0x35})||
       field(*world,1,0xb4,canvas,"I")!=counter||field(*world,8,0xb4,canvas,"I")!=scene||
       field(*world,12,0xb4,canvas,"I")!=next_scene)return false;

    const auto* delay=called(method,89,0xb6,"()V");
    const char* system="java/lang/System";
    const char* thread="java/lang/Thread";
    if(!delay||delay->class_id!=midlet||delay->flags!=0x0010||delay->code.size()!=84||delay->handlers.size()!=1||
       !frame_wait_bytes(*delay,0,{0x2a,0x2a,0xb4,cp,cp,0x14,cp,cp,0x61,0xb5,cp,cp,0x2a,0x2a,0xb4,cp,cp,
           0xb8,cp,cp,0x65,0xb5,cp,cp,0x2a,0xb4,cp,cp,9,0x94,0x9e,0,0x2a,0x2a,0xb4,cp,cp,0x14,cp,cp,
           0x94,0x9e,0,0x0a,0x2a,0x14,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0xb8,cp,cp,0xa7,0,0x0e,
           0x4c,0xb2,cp,cp,0x2b,0xb6,cp,cp,0xb6,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb8,cp,cp,0xb5,cp,cp,0xb1})||
       !call(*delay,17,0xb8,system,"currentTimeMillis","()J")||!call(*delay,77,0xb8,system,"currentTimeMillis","()J")||
       !call(*delay,55,0xb8,thread,"sleep","(J)V"))return false;
    const auto& handler=delay->handlers.front();
    if(handler.start!=51||handler.end!=58||handler.pc!=61||!frame_wait_catch_is(owner,handler.catch_cp,"java/lang/Exception"))return false;
    for(const int pc:{5,37,45}) {
        const int index=frame_wait_operand(*delay,pc,0x14);
        if(index<=0||size_t(index)>=owner.cp.size()||owner.cp[index].tag!=5||owner.cp[index].l!=(pc==5?58:1000))return false;
    }
    const auto* anchor=field(*delay,2,0xb4,midlet,"J");
    const auto* deadline=field(*delay,9,0xb5,midlet,"J");
    const auto* remaining=field(*delay,21,0xb5,midlet,"J");
    const auto* yield=called(*delay,73,0xb6,"()V");
    if(!anchor||!deadline||!remaining||anchor==deadline||anchor==remaining||deadline==remaining||
       field(*delay,80,0xb5,midlet,"J")!=anchor||field(*delay,14,0xb4,midlet,"J")!=deadline||
       field(*delay,25,0xb4,midlet,"J")!=remaining||field(*delay,34,0xb4,midlet,"J")!=remaining||
       field(*delay,48,0xb5,midlet,"J")!=remaining||field(*delay,52,0xb4,midlet,"J")!=remaining||
       !yield||yield->class_id!=midlet||yield->flags!=0x0010||yield->code.size()!=4||!yield->handlers.empty()||
       !frame_wait_bytes(*yield,0,{0xb8,cp,cp,0xb1})||!call(*yield,0,0xb8,thread,"yield","()V"))return false;
    s.loop=&method;s.delay=delay;
    s.canvas_slot=screen->slot;s.stop_slot=stop->slot;s.pause_slot=pause->slot;s.state_slot=state->slot;
    s.counter_slot=counter->slot;s.scene_slot=scene->slot;s.next_scene_slot=next_scene->slot;
    s.latch_slot=latch->slot;s.message_slot=message->slot;
    s.anchor_slot=anchor->slot;s.deadline_slot=deadline->slot;s.remainder_slot=remaining->slot;
    return true;
}

static bool paired_frame_owns_wake(const JavaThreadContext& t) {
    const auto& s=t.paired_frame_sleep;
    return s.phase==PairedFrameSleep::Paced&&t.state==ThreadState::Sleeping&&
        t.wake==s.original_wake&&t.wake_us==s.wake_us;
}

static void paired_frame_cancel(JavaThreadContext& t) {
    if(paired_frame_owns_wake(t))t.wake_us=0;
    t.paired_frame_sleep.reset();
}

static bool paired_frame_environment() {
    return speed_period_us()&&!r4::state.active&&frame_wait_real_clock()&&!startup_live()&&!g_timer_clock_owner&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_RS(g_paint_depth);
}

static bool paired_frame_live(const JavaThreadContext& t,const PairedFrameSleep& s,int latch) {
    const auto& heap=VMS_HEAP(g_heap);
    const int64_t age=paint_clock_us()-s.started_us;
    if(!paired_frame_environment()||s.cap!=speed_period_us()||s.epoch!=resver::g_epoch||
       s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       age<0||age>120000||s.midlet!=VMS_EXEC(g_midlet)||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||
       t.ref<=0||size_t(t.ref)>=heap.size()||s.midlet<=0||size_t(s.midlet)>=heap.size()||s.canvas<=0||size_t(s.canvas)>=heap.size()||
       heap[t.ref].generation!=s.worker_generation||heap[s.midlet].generation!=s.midlet_generation||
       heap[s.canvas].generation!=s.canvas_generation||t.interrupt_exception||thread_interrupted(t.ref)||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.midlet)return false;
    const auto& midlet=heap[s.midlet].fields;
    const auto& canvas=heap[s.canvas].fields;
    return midlet[s.canvas_slot].ref==s.canvas&&!midlet[s.stop_slot].i&&!midlet[s.pause_slot].i&&!midlet[s.state_slot].i&&
        canvas[s.counter_slot].i<=0&&canvas[s.scene_slot].i==3&&canvas[s.next_scene_slot].i==3&&
        canvas[s.latch_slot].i==latch&&!canvas[s.message_slot].ref;
}

static bool paired_frame_wait_site(const JavaThreadContext& t,int tick,int64_t requested) {
    const auto& s=t.paired_frame_sleep;
    if(t.frames.size()!=4)return false;
    const auto& loop=t.frames[2];
    const auto& delay=t.frames.back();
    if(loop.method!=s.loop||loop.op_pc!=89||loop.pc!=92||loop.locals.size()<2||
       loop.locals[0].ref!=s.midlet||loop.locals[1].is_long||loop.locals[1].ref||loop.locals[1].i!=tick||
       delay.method!=s.delay||delay.op_pc!=55||delay.pc!=58||!delay.stack.empty()||
       delay.locals.empty()||delay.locals[0].ref!=s.midlet||requested<=0||requested>58)return false;
    const auto& fields=VMS_HEAP(g_heap)[s.midlet].fields;
    const auto& anchor=fields[s.anchor_slot];
    const auto& deadline=fields[s.deadline_slot];
    const auto& remainder=fields[s.remainder_slot];
    return anchor.is_long&&anchor.l>=0&&anchor.l<=INT64_MAX-58&&deadline.is_long&&deadline.l==anchor.l+58&&
        remainder.is_long&&remainder.l==requested;
}

static void speed_paired_frame_repaint(int canvas) {
    auto& t=current_context();
    auto& s=t.paired_frame_sleep;
    if(s.phase!=PairedFrameSleep::None)paired_frame_cancel(t);
    if(!speed_period_us()||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=5||VMS_RS(g_repaint)||
       !VMS_EXEC(g_can_suspend)||!paired_frame_environment()||t.state!=ThreadState::Runnable||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& thread=t.frames[0];const auto& runner=t.frames[1];const auto& loop=t.frames[2];
    const auto& wrapper=t.frames[3];const auto& request=t.frames[4];
    const int midlet=VMS_EXEC(g_midlet);
    if(t.ref<=0||size_t(t.ref)>=heap.size()||midlet<=0||size_t(midlet)>=heap.size()||size_t(canvas)>=heap.size()||
       !thread.method||thread.method->name!="run"||thread.method->desc!="()V"||
       VMS_CL(g_classes)[thread.method->class_id].name!="java/lang/Thread"||
       thread.locals.empty()||thread.locals[0].ref!=t.ref||!runner.method||runner.method->flags!=1||runner.method->name!="run"||
       runner.method->desc!="()V"||runner.method->class_id!=heap[midlet].cls||runner.method->code.size()!=5||
       !runner.method->handlers.empty()||!frame_wait_bytes(*runner.method,0,{0x2a,0xb6,-1,-1,0xb1})||
       runner.op_pc!=1||runner.pc!=4||runner.locals.empty()||runner.locals[0].ref!=midlet||
       !loop.method||loop.method->class_id!=heap[midlet].cls||loop.op_pc!=73||loop.pc!=76||loop.locals.size()<2||
       loop.locals[0].ref!=midlet||loop.locals[1].i!=2||
       wrapped_wait_method(VMS_CL(g_classes)[heap[midlet].cls],frame_wait_operand(*runner.method,1,0xb6),nullptr,"()V",false)!=loop.method||
       !wrapper.method||wrapper.op_pc!=1||wrapper.pc!=4||wrapper.locals.empty()||wrapper.locals[0].ref!=canvas||
       !request.method||request.method->class_id!=heap[canvas].cls||request.op_pc!=6||request.pc!=9||
       request.locals.empty()||request.locals[0].ref!=canvas||!request.stack.empty())return;
    PairedFrameSleep proof;
    if(!paired_frame_bind(proof,loop,*wrapper.method,*request.method))return;
    proof.midlet=midlet;proof.canvas=canvas;proof.cap=speed_period_us();
    proof.midlet_generation=heap[midlet].generation;proof.canvas_generation=heap[canvas].generation;
    proof.worker_generation=heap[t.ref].generation;
    proof.epoch=resver::g_epoch;proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.started_us=paint_clock_us();
    proof.request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;proof.draws=t.owned_draws;
    if(!proof.request||proof.request==UINT64_MAX||!paired_frame_live(t,proof,1))return;
    proof.phase=PairedFrameSleep::Requested;
    s=proof;
}

static void speed_paired_frame_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=t.paired_frame_sleep;
    if(s.phase==PairedFrameSleep::None)return;
    if(s.phase!=PairedFrameSleep::Requested||join||t.state!=ThreadState::Sleeping||t.wake_us||t.frame_due_us||
       t.wake<=monotonic_ms()||t.owned_draws!=s.draws||!paired_frame_live(t,s,1)||!paired_frame_wait_site(t,0,requested)) {
        paired_frame_cancel(t);return;
    }
    s.original_wake=t.wake;s.phase=PairedFrameSleep::Sleeping;
}

static uint64_t speed_paired_frame_paint_token(JavaThreadContext* owner,int canvas) {
    if(!owner)return 0;
    const auto& s=owner->paired_frame_sleep;
    return s.phase==PairedFrameSleep::Sleeping&&s.canvas==canvas&&VMS_EXEC(g_repaint_owner_ref)==owner->ref&&
        VMS_EXEC(g_repaint_yield_canvas)==canvas&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.request:0;
}

static void speed_paired_frame_painted(JavaThreadContext* owner,uint64_t request,bool completed) {
    if(!owner||!request)return;
    auto& t=*owner;auto& s=t.paired_frame_sleep;
    if(s.phase!=PairedFrameSleep::Sleeping||s.request!=request)return;
    const int64_t now=paint_clock_us(),wake=now+1000;
    if(!completed||VMS_RS(g_repaint)||t.state!=ThreadState::Sleeping||t.wake_us||t.wake!=s.original_wake||
       wake/1000>=t.wake||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||
       t.frame_due_us<=wake||!paired_frame_live(t,s,0)) {s.reset();return;}
    s.frame_due_us=t.frame_due_us;t.frame_due_us=0;
    s.wake_us=t.wake_us=wake;s.phase=PairedFrameSleep::Paced;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,t.wake_us,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","paired_frame_first_sleep",now,0);
}

static void speed_paired_frame_refresh(JavaThreadContext& t) {
    const auto& s=t.paired_frame_sleep;
    if(s.phase!=PairedFrameSleep::Paced)return;
    if(paired_frame_owns_wake(t)&&paired_frame_live(t,s,0)&&!VMS_RS(g_repaint)&&
       VMS_EXEC(g_speed_budget_owner)==&t&&t.owned_draws==s.draws+1)return;
    paired_frame_cancel(t);
    if(t.state==ThreadState::Sleeping&&!t.wake_us) {
        const int64_t now=paint_clock_us();
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,0,runtime_cause::Route::Unpaced);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","paired_frame_restore",now,0);
    }
}

static int64_t speed_paired_frame_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.paired_frame_sleep;
    if(s.phase!=PairedFrameSleep::Paced)return 0;
    if(!deadline||!paired_frame_owns_wake(t)) {s.reset();return 0;}
    s.phase=PairedFrameSleep::Followup;
    VMS_EXEC(g_speed_cut_us)+=s.original_wake*1000-s.wake_us;
    return s.wake_us;
}

static void speed_paired_frame_second(JavaThreadContext& t,int64_t requested) {
    auto& s=t.paired_frame_sleep;
    if(s.phase!=PairedFrameSleep::Followup)return;
    if(requested>=8&&!t.frame_due_us&&s.frame_due_us>paint_clock_us()&&VMS_EXEC(g_active_stack)==&t.frames&&
       t.state==ThreadState::Runnable&&!VMS_RS(g_repaint)&&VMS_EXEC(g_speed_budget_owner)==&t&&
       t.owned_draws==s.draws+1&&paired_frame_live(t,s,0)&&paired_frame_wait_site(t,1,requested))t.frame_due_us=s.frame_due_us;
    s.reset();
}
