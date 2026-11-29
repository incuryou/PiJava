static FrameWaitPattern forwarded_flush_wait_bind(const Method& loop,int submit_pc,
    const Method& draw,int flush_pc,int canvas_class,const Method*& wait) {
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[loop.class_id];
    const auto& helper=classes[draw.class_id];
    const char* game_canvas="javax/microedition/lcdui/game/GameCanvas";
    if(cls.super_id<0||classes[cls.super_id].name!=game_canvas||!class_assignable(canvas_class,loop.class_id)||
       loop.flags!=0x0011||loop.desc!="()V"||loop.code.size()!=187||
       draw.flags!=0x0011||draw.desc!="()V"||!draw.handlers.empty()||
       !frame_wait_bytes(loop,36,{0x2a,0xb6,-1,-1,0x99,0xff,0xfc,0x2a,0xb8,-1,-1,0xb5,-1,-1})||
       !frame_wait_bytes(loop,submit_pc-3,{0xb2,-1,-1,0xb6,-1,-1,0x2a,0xb7,-1,-1}))return {};
    const bool restart=submit_pc==147&&frame_wait_bytes(loop,154,{0x2a,0xb6,-1,-1,0xa7,0xff,0x78});
    const bool repeat=submit_pc==164&&frame_wait_bytes(loop,171,{0xa7,0xff,0x79});
    if(!restart&&!repeat)return {};
    for(const auto& handler:loop.handlers)
        if(handler.pc>submit_pc&&handler.pc<submit_pc+7)return {};
    const auto* bound_draw=wrapped_wait_method(cls,frame_wait_operand(loop,submit_pc,0xb6),nullptr,"()V",false);
    const auto* helper_field=wrapped_wait_field(cls,loop.class_id,frame_wait_operand(loop,submit_pc-3,0xb2),
        ("L"+helper.name+";").c_str(),true,true);
    if(bound_draw!=&draw||!helper_field)return {};

    // Both full and clipped buffer submissions have a side-effect-only tail.
    // The receipt is issued by the actual native call, after clipping/copying.
    const int end=int(draw.code.size()),cleanup=end-11;
    const bool partial=flush_pc==cleanup-13&&frame_wait_bytes(draw,flush_pc+3,{0xa7,0x00,0x0a});
    if((!partial&&flush_pc!=cleanup-3)||
       !frame_wait_bytes(draw,cleanup,{0x2b,0x03,0xb5,-1,-1,0x2a,0x03,0xb5,-1,-1,0xb1}))return {};
    const char* flush_desc=partial?"(IIII)V":"()V";
    const auto* flush=wrapped_wait_method(helper,frame_wait_operand(draw,flush_pc,0xb6),"flushGraphics",flush_desc,true);
    const auto* first_flag=wrapped_wait_field(helper,draw.class_id,frame_wait_operand(draw,cleanup+2,0xb5),"Z",false,true);
    const auto* second_flag=wrapped_wait_field(helper,draw.class_id,frame_wait_operand(draw,cleanup+7,0xb5),"Z",false,true);
    if(!flush||!flush->native||classes[flush->class_id].name!=game_canvas||!first_flag||!second_flag||
       !frame_wait_canvas_native(canvas_class,"flushGraphics",flush_desc,game_canvas))return {};

    const auto* delay=wrapped_wait_method(cls,frame_wait_operand(loop,submit_pc+4,0xb7),nullptr,"()V",false);
    if(!delay||delay->class_id!=loop.class_id||delay->flags!=0x0002||delay->code.size()!=43||delay->handlers.size()!=3||
       !frame_wait_bytes(*delay,0,{
        0x2a,0xb4,-1,-1,0xb8,-1,-1,0x65,0xb2,-1,-1,0x85,0x61,0x5c,0x40,0x09,0x94,0x9e,0,22,
        0x2a,0x59,0x4e,0xc2,0x2a,0x1f,0xb6,-1,-1,0x2d,0xc3,0xb1,
        0x4c,0x2d,0xc3,0x2b,0xbf,0x57,0xb1,0xb8,-1,-1,0xb1
       }))return {};
    const auto& cleanup_handler=delay->handlers[0];
    const auto& rethrow=delay->handlers[1];
    const auto& caught=delay->handlers[2];
    if(cleanup_handler.start!=24||cleanup_handler.end!=31||cleanup_handler.pc!=32||cleanup_handler.catch_cp||
       rethrow.start!=32||rethrow.end!=35||rethrow.pc!=32||rethrow.catch_cp||
       caught.start!=20||caught.end!=37||caught.pc!=37||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception"))return {};
    const int clock=frame_wait_operand(*delay,4,0xb8);
    const int start_cp=frame_wait_operand(*delay,1,0xb4),period_cp=frame_wait_operand(*delay,8,0xb2);
    const auto* start=wrapped_wait_field(cls,loop.class_id,start_cp,"J",false,true);
    const auto* period=wrapped_wait_field(cls,loop.class_id,period_cp,"I",true,true);
    if(!start||start->flags!=0x0002||start_cp!=frame_wait_operand(loop,47,0xb5)||
       !period||period->flags!=0x000a||
       clock!=frame_wait_operand(loop,44,0xb8)||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(*delay,26,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(*delay,39,0xb8),"java/lang/Thread","yield","()V"))return {};
    wait=delay;
    FrameWaitPattern pattern;
    pattern.wait_pc=26;
    pattern.static_period_cp=period_cp;
    pattern.forwarded_flush={&loop,submit_pc+4,start->slot};
    return pattern;
}

static bool forwarded_flush_wait_environment(const JavaThreadContext& t,int canvas) {
    return speed_period_us()==16667&&t.ref>0&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        &t==VMS_EXEC(g_speed_budget_owner)&&frame_wait_real_clock()&&!VMS_RS(g_repaint)&&!VMS_RS(g_paint_depth)&&
        !r4::state.active&&!g_timer_clock_owner&&!t.timer.queue_wait&&!t.auto_fps.verified_gate_seen&&
        !startup_live()&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&
        !VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        !t.interrupt_exception&&!thread_interrupted(t.ref);
}

static void speed_frame_wait_forwarded_flushed(JavaThreadContext& t,int canvas) {
    const auto* stack=VMS_EXEC(g_active_stack);
    auto& s=t.wait_frame;
    if(stack!=&t.frames||stack->size()<2||!VMS_EXEC(g_can_suspend)||!t.frame_due_us||s.active||s.paced)return;
    const auto& draw=stack->back();
    const auto& loop=(*stack)[stack->size()-2];
    if(!loop.method||loop.method->code.size()!=187||(loop.op_pc!=147&&loop.op_pc!=164)||
       loop.pc!=loop.op_pc+3||loop.locals.empty()||loop.locals[0].ref!=canvas||!loop.stack.empty()||
       !draw.method||draw.pc!=draw.op_pc+3||!draw.stack.empty()||!forwarded_flush_wait_environment(t,canvas))return;
    const auto& heap=VMS_HEAP(g_heap);
    if(size_t(canvas)>=heap.size()||heap[canvas].cls<0)return;
    const Method* wait=nullptr;
    auto pattern=forwarded_flush_wait_bind(*loop.method,loop.op_pc,*draw.method,draw.op_pc,heap[canvas].cls,wait);
    if(!wait)return;
    const auto& fields=heap[canvas].fields;
    const int slot=pattern.forwarded_flush.start_slot;
    const auto& cls=VMS_CL(g_classes)[wait->class_id];
    const auto* period=pacing_loaded_static_integral(cls,pattern.static_period_cp);
    if(!period||cls.init_state!=2||size_t(slot)>=fields.size()||!fields[slot].is_long||fields[slot].l<=0)return;
    const auto& value=cls.statics[period->slot];
    if(value.is_long||value.ref||value.i<17||value.i>120)return;
    pattern.period_ms=value.i;
    s.reset();
    s.method=wait;s.pattern=pattern;s.canvas=canvas;s.depth=stack->size();s.draws=t.owned_draws;
    s.started_ms=fields[slot].l;s.started_us=paint_clock_us();s.cap_period=16667;
    s.wrapped_canvas_generation=heap[canvas].generation;s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.forwarded_flush_due_us=t.frame_due_us;s.active=true;
}

static bool forwarded_flush_wait_live(const JavaThreadContext& t,const Frame& delay) {
    const auto& s=t.wait_frame;
    const auto& proof=s.pattern.forwarded_flush;
    const auto& heap=VMS_HEAP(g_heap);
    if(!forwarded_flush_wait_environment(t,s.canvas)||t.frames.size()!=s.depth||s.depth<2||
       delay.method!=s.method||delay.op_pc!=s.pattern.wait_pc||delay.pc!=delay.op_pc+3||
       !delay.stack.empty()||delay.locals.size()<4||delay.locals[0].ref!=s.canvas||delay.locals[3].ref!=s.canvas||
       !delay.locals[1].is_long||(s.paced&&delay.locals[1].l!=s.elapsed_ms)||
       size_t(s.canvas)>=heap.size()||heap[s.canvas].generation!=s.wrapped_canvas_generation||
       t.owned_draws!=s.draws||s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)))return false;
    const auto& loop=t.frames[t.frames.size()-2];
    const auto& fields=heap[s.canvas].fields;
    int64_t period=0;
    return loop.method==proof.loop&&loop.op_pc==proof.wait_call_pc&&loop.pc==loop.op_pc+3&&
        !loop.locals.empty()&&loop.locals[0].ref==s.canvas&&loop.stack.empty()&&
        size_t(proof.start_slot)<fields.size()&&fields[proof.start_slot].is_long&&fields[proof.start_slot].l==s.started_ms&&
        frame_wait_static_int(delay,s.pattern.static_period_cp,period)&&period==s.pattern.period_ms;
}

static int64_t forwarded_flush_wait_wake(JavaThreadContext& t,const Frame* delay,int ref,int64_t requested) {
    auto& s=t.wait_frame;
    s.active=false;
    const auto now=paint_clock_us();
    if(!delay||ref!=s.canvas||VMS_EXEC(g_active_stack)!=&t.frames||!VMS_EXEC(g_can_suspend)||
       !t.frame_due_us||t.frame_due_us!=s.forwarded_flush_due_us||now<s.started_us||now-s.started_us>8000||
       !forwarded_flush_wait_live(t,*delay)||delay->locals[1].l!=requested||requested>s.pattern.period_ms||
       !frame_wait_unshared_monitor(ref,t)||!guarded_flush_wait_no_contender(ref,t))return 0;
    const int64_t elapsed=s.pattern.period_ms-requested;
    const int64_t since_start=VMS_EXEC(g_game_clock).value_us(now)/1000-s.started_ms;
    if(since_start<elapsed||since_start-elapsed>8)return 0;
    TimerFrameTask timer;
    if(timer_drawing_task(t,timer))return 0;
    auto prep=t.frame_prep;
    prep.arm(s.canvas,s.cap_period,s.method,s.pattern.wait_pc);
    const int64_t wake=prep.wake_deadline(t.frame_due_us,now,s.cap_period);
    if(!wrapped_wait_earlier(wake,now,thread_deadline(requested)))return 0;
    t.frame_prep=prep;t.frame_due_us=0;t.sleep_paced=false;s.elapsed_ms=requested;s.paced=true;
    if(wait_trace_on)log_line("FORWARDED_FLUSH_FRAME_WAIT submit_bci="+std::to_string(s.pattern.forwarded_flush.wait_call_pc-4)+
        " wait_bci="+std::to_string(delay->op_pc)+" requested_ms="+std::to_string(requested));
    return speed_owned_frame_deadline(wake,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
