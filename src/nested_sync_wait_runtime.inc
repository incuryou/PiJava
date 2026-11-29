// A Thread.run can paint through controller and Canvas forwarding methods.
// The receipt still belongs to that exact run invocation and its self monitor.
static int64_t nested_sync_wait_period(const Method& loop) {
    if(loop.name!="run"||loop.desc!="()V"||loop.flags!=0x0011||
       loop.native||loop.code.size()!=155||loop.handlers.size()!=3)return 0;
    if(!frame_wait_bytes(loop,25,{
        0x2a,0xb4,-1,-1,0x9a,0,117,0xb8,-1,-1,0x5c,0x40,0x16,7,0x65,0x37,9,0x1f,0x37,7,
        0x16,9,0x14,-1,-1,0x94,0x9e,0,8,0x14,-1,-1,0x37,9,
        0x2a,0xb4,-1,-1,0x16,9,0x88,0xb6,-1,-1,0x2a,0xb4,-1,-1,0x9a,0,73,
        0x2a,0xb4,-1,-1,0xb6,-1,-1,0x2a,0x59,0xb4,-1,-1,0x04,0x60,0xb5,-1,-1,
        0xb8,-1,-1,0x1f,0x65,0x88,0x85,0x37,5,0x14,-1,-1,0x5c,0x42,0x16,5,0x65,0x42,0x21,
        0x09,0x94,0x9e,0,22,0x2a,0x59,0x4c,0xc2,0x2a,0x21,0xb6,-1,-1,
        0x2b,0xc3,0xa7,0,11,0x4d,0x2b,0xc3,0x2c,0xbf,0xb8,-1,-1,0xa7,0xff,0x8e,
        0x57,0xa7,0xff,0x8a
    }))return 0;
    const auto& cls=VMS_CL(g_classes)[loop.class_id];
    const auto& cleanup=loop.handlers[0];const auto& rethrow=loop.handlers[1];const auto& caught=loop.handlers[2];
    if(cleanup.start!=121||cleanup.end!=128||cleanup.pc!=131||cleanup.catch_cp||
       rethrow.start!=131||rethrow.end!=134||rethrow.pc!=131||rethrow.catch_cp||
       caught.start!=111||caught.end!=139||caught.pc!=142||
       (!frame_wait_catch_is(cls,caught.catch_cp,"java/lang/InterruptedException")&&
        !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception")))return 0;
    const int clock=frame_wait_operand(loop,32,0xb8);
    const int timeout=frame_wait_operand(loop,102,0x14);
    if(clock!=frame_wait_operand(loop,93,0xb8)||
       !frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(loop,123,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(loop,136,0xb8),"java/lang/Thread","yield","()V")||
       timeout<=0||size_t(timeout)>=cls.cp.size()||cls.cp[timeout].tag!=5)return 0;
    const int64_t ms=cls.cp[timeout].l;
    return ms>=8&&ms<=120?ms:0;
}

static bool nested_sync_wait_forwards(const Frame& from,int load_pc,const Frame& to) {
    if(!from.method||!to.method||from.locals.empty()||to.locals.empty()||from.op_pc!=load_pc+3||
       from.pc!=from.op_pc+3||from.sync_monitor||from.init_class>=0)return false;
    const auto& cls=VMS_CL(g_classes)[from.method->class_id];
    if(wrapped_wait_method(cls,frame_wait_operand(*from.method,from.op_pc,0xb6),nullptr,"()V",true)!=to.method)
        return false;
    std::string owner,name,desc;
    const int field=frame_wait_operand(*from.method,load_pc,0xb4);
    if(field<=0||size_t(field)>=cls.cp.size()||cls.cp[field].tag!=9||
       !pacing_resolve_member(cls,field,owner,name,desc)||desc.empty()||desc[0]!='L')return false;
    const auto* bound=wrapped_wait_field(cls,from.method->class_id,field,desc.c_str(),false,true);
    const auto& heap=VMS_HEAP(g_heap);
    const int ref=from.locals[0].ref,target=to.locals[0].ref;
    return bound&&ref>0&&size_t(ref)<heap.size()&&type_compatible(ref,cls.name)&&
        target>0&&size_t(target)<heap.size()&&type_compatible(target,VMS_CL(g_classes)[to.method->class_id].name)&&
        size_t(bound->slot)<heap[ref].fields.size()&&heap[ref].fields[bound->slot].ref==target;
}

static bool nested_sync_wait_environment(int canvas) {
    return speed_period_us()&&frame_wait_real_clock()&&!r4::state.active&&!g_timer_clock_owner&&
        canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&!VMS_RS(g_repaint)&&
        !VMS_RS(g_paint_depth)&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!startup_live();
}

static void speed_nested_sync_wait_painted(JavaThreadContext& t,int canvas) {
    if(t.frames.size()!=3||!t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||
       (t.wait_frame.active&&!t.wait_frame.pattern.nested_sync)||t.wait_frame.paced||!nested_sync_wait_environment(canvas)||
       VMS_EXEC(g_active_stack)!=&t.frames||!VMS_EXEC(g_can_suspend)||t.auto_fps.verified_gate_seen)return;
    const auto& loop=t.frames[0];const auto& forward=t.frames[1];const auto& draw=t.frames[2];
    if(loop.op_pc!=80||!loop.method||loop.locals.size()<7||loop.locals[0].ref!=t.ref||
       !loop.locals[1].is_long||!forward.method||forward.method->code.size()!=8||forward.method->flags!=0x0011||
       !forward.method->handlers.empty()||!frame_wait_bytes(*forward.method,0,{0x2a,0xb4,-1,-1,0xb6,-1,-1,0xb1})||
       !draw.method||draw.method->code.size()!=9||draw.method->flags!=0x0011||draw.op_pc!=5||
       !draw.method->handlers.empty()||!frame_wait_bytes(*draw.method,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1})||
       draw.locals.empty()||draw.locals[0].ref!=canvas||!nested_sync_wait_forwards(loop,77,forward)||
       !nested_sync_wait_forwards(forward,1,draw))return;
    const auto& cls=VMS_CL(g_classes)[draw.method->class_id];
    if(!wrapped_wait_canvas_call(cls,frame_wait_operand(*draw.method,1,0xb6),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(*draw.method,5,0xb6),"serviceRepaints","()V"))return;
    const int64_t ms=nested_sync_wait_period(*loop.method);
    const int period=speed_period_us();
    if(ms*1000<=period)return;

    const auto& heap=VMS_HEAP(g_heap);
    auto& s=t.wait_frame;
    s.reset();
    s.method=loop.method;s.pattern.nested_sync=true;s.pattern.wait_pc=123;s.pattern.period_ms=ms;
    s.depth=1;s.canvas=canvas;s.worker_ref=t.ref;s.worker_generation=heap[t.ref].generation;
    s.wrapped_canvas_generation=heap[canvas].generation;s.cap_period=period;s.draws=t.owned_draws;
    s.started_ms=loop.locals[1].l;s.started_us=paint_clock_us();
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;s.worker_draw_due_us=t.frame_due_us;
    s.active=true;
}

static bool nested_sync_wait_live(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.wait_frame;
    const auto& heap=VMS_HEAP(g_heap);
    TimerFrameTask timer;
    return nested_sync_wait_environment(s.canvas)&&s.cap_period==speed_period_us()&&
        s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us&&t.owned_draws==s.draws&&
        &t==VMS_EXEC(g_speed_budget_owner)&&!t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&
        !t.interrupt_exception&&!thread_interrupted(t.ref)&&!timer_drawing_task(t,timer)&&
        t.frames.size()==s.depth&&fr.method==s.method&&fr.op_pc==s.pattern.wait_pc&&fr.pc==s.pattern.wait_pc+3&&
        fr.locals.size()>=7&&fr.locals[0].ref==s.worker_ref&&s.worker_ref==t.ref&&
        t.ref>0&&size_t(t.ref)<heap.size()&&heap[t.ref].generation==s.worker_generation&&
        size_t(s.canvas)<heap.size()&&heap[s.canvas].generation==s.wrapped_canvas_generation&&
        VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)&&
        // The monitor entry reuses the anchor slot for its lock receiver.
        !fr.locals[1].is_long&&fr.locals[1].ref==s.worker_ref;
}

static int64_t nested_sync_wait_wake(JavaThreadContext& t,const Frame& fr,int ref,int64_t requested) {
    auto& s=t.wait_frame;
    s.active=false;
    if(ref!=s.worker_ref||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       !nested_sync_wait_live(t,fr)||!frame_wait_unshared_monitor(ref,t)||!frame_wait_floor_uncontended(ref,t)||
       !fr.locals[3].is_long||fr.locals[3].l!=requested||!fr.locals[5].is_long||
       fr.locals[5].l<0||fr.locals[5].l>=s.pattern.period_ms||requested!=s.pattern.period_ms-fr.locals[5].l||
       !t.frame_due_us||t.frame_due_us!=s.worker_draw_due_us)return 0;
    const int64_t now=paint_clock_us();
    const int64_t game_ms=VMS_EXEC(g_game_clock).value_us(now)/1000;
    if(now<s.started_us||now-s.started_us>120000||s.started_ms<=0||game_ms<s.started_ms||
       game_ms-s.started_ms<fr.locals[5].l||game_ms-s.started_ms>fr.locals[5].l+8)return 0;
    auto prep=t.frame_prep;
    prep.arm(s.canvas,s.cap_period,fr.method,fr.op_pc);
    const auto wake=prep.wake_deadline(t.frame_due_us,now,s.cap_period);
    if(!wrapped_wait_earlier(wake,now,thread_deadline(requested)))return 0;
    t.frame_prep=prep;t.frame_due_us=0;
    s.paced=true;
    if(wait_trace_on)log_line("NESTED_SYNC_FRAME_WAIT requested_ms="+std::to_string(requested));
    return speed_owned_frame_deadline(wake,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
