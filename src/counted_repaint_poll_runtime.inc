// An update and an asynchronous repaint precede a private counted sleep loop.
// Only its original wait comparison may consume a completed paint and sleep.
static bool counted_repaint_environment(int canvas) {
    const auto& clock=VMS_EXEC(g_game_clock);
    return VMS_EXEC(g_speed_cap)==60&&!r4::state.active&&!startup_live()&&!g_timer_clock_owner&&
        clock.initialized&&!clock.paused&&std::isfinite(clock.scale)&&clock.scale>=1&&clock.scale<=8&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_lifecycle_busy)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&!VMS_RS(g_paint_depth)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&canvas>0&&canvas==VMS_RS(g_current)&&
        canvas==VMS_RS(g_shown)&&size_t(canvas)<VMS_HEAP(g_heap).size();
}

static bool counted_repaint_frame(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.counted_repaint_poll;
    return s.method==fr.method&&s.depth==t.frames.size()&&!t.frames.empty()&&&t.frames.back()==&fr&&
        fr.locals.size()>=7&&fr.locals[0].ref==s.canvas&&fr.locals[1].is_long&&fr.locals[1].l==s.anchor_ms;
}

static bool counted_repaint_live(const JavaThreadContext& t) {
    const auto& s=t.counted_repaint_poll;
    return s.method&&s.epoch==resver::g_epoch&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        counted_repaint_environment(s.canvas)&&VMS_HEAP(g_heap)[s.canvas].generation==s.generation&&
        !t.interrupt_exception&&!thread_interrupted(t.ref);
}

static void speed_counted_repaint_request(int canvas) {
    auto& t=current_context();
    auto& s=t.counted_repaint_poll;
    s={};
    if(VMS_EXEC(g_speed_cap)!=60||!t.ref||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       t.frames.empty()||VMS_RS(g_repaint))return;
    const auto& fr=t.frames.back();
    if(fr.op_pc!=11||fr.pc!=14||!fr.stack.empty()||fr.locals.size()<7||fr.locals[0].ref!=canvas||
       !fr.locals[1].is_long||fr.locals[1].l<0||!counted_repaint_environment(canvas))return;
    const auto& m=*fr.method;
    if(m.code.size()!=77||m.flags!=0x0011||m.native||m.name!="run"||m.desc!="()V"||m.handlers.size()!=1||
       !frame_wait_bytes(m,0,{0xa7,0,70,0xb8,-1,-1,0x40,0xb8,-1,-1,0x2a,0xb6,-1,-1,
           0x03,0x3e,0xb8,-1,-1,0x37,4,0xa7,0,34,0xb8,-1,-1,0x37,4,0x1d,0x10,15,
           0x7e,0x9a,0,19,0x14,-1,-1,0xb8,-1,-1,0xa7,0,10,0x3a,6,0x19,6,0xb6,-1,-1,
           0x84,3,1,0x16,4,0x1f,0x65,0xb2,-1,-1,0x85,0x94,0x9b,255,216,0xb8,-1,-1,
           0xb2,-1,-1,0x9a,255,186,0xb1}))return;
    const int cid=VMS_HEAP(g_heap)[canvas].cls;
    if(cid!=m.class_id||find_method(cid,"run","()V",true)!=&m)return;
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& h=m.handlers.front();
    const int clock=frame_wait_operand(m,3,0xb8);
    const int sleep=frame_wait_operand(m,36,0x14);
    const int update_cp=frame_wait_operand(m,7,0xb8);
    const auto* period=pacing_loaded_static_integral(cls,frame_wait_operand(m,59,0xb2));
    const auto* running=pacing_loaded_static_integral(cls,frame_wait_operand(m,70,0xb2));
    std::string update_owner,update_name,update_desc;
    if(h.start!=36||h.end!=42||h.pc!=45||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException")||
       !frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       frame_wait_operand(m,16,0xb8)!=clock||frame_wait_operand(m,24,0xb8)!=clock||
       !frame_wait_member(cls,frame_wait_operand(m,11,0xb6),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_canvas_native(cid,"repaint","()V","javax/microedition/lcdui/Canvas")||
       sleep<=0||size_t(sleep)>=cls.cp.size()||cls.cp[sleep].tag!=5||cls.cp[sleep].l!=10||
       !frame_wait_member(cls,frame_wait_operand(m,39,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(m,49,0xb6),"java/lang/Throwable","printStackTrace","()V")||
       !frame_wait_member(cls,frame_wait_operand(m,67,0xb8),"java/lang/Thread","yield","()V")||
       !pure_wait_native_static("java/lang/System","currentTimeMillis","()J",nullptr)||
       !pure_wait_native_static("java/lang/Thread","sleep","(J)V",nullptr)||
       !pure_wait_native_static("java/lang/Thread","yield","()V",nullptr)||
       update_cp<=0||size_t(update_cp)>=cls.cp.size()||cls.cp[update_cp].tag!=10||
       !pacing_resolve_member(cls,update_cp,update_owner,update_name,update_desc)||
       update_owner!=cls.name||update_desc!="()V"||cls.init_state!=2||!period||!running||
       period->owner!=cid||period->desc!="I"||running->owner!=cid||running->desc!="Z")return;
    const auto* update=find_method(cid,update_name,update_desc,false);
    if(!update||update->class_id!=cid||update->native||(update->flags&0x0428)!=0x0008)return;
    const auto& value=cls.statics[period->slot];
    const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(value.is_long||value.ref||value.i<17||value.i>120||!request||request==UINT64_MAX)return;
    s={&m,canvas,period->slot,VMS_HEAP(g_heap)[canvas].generation,t.frames.size(),t.owned_draws,
       resver::g_epoch,request,fr.locals[1].l,value.i,0,0};
}

static void speed_counted_repaint_drawn(JavaThreadContext& t,int canvas) {
    auto& s=t.counted_repaint_poll;
    if(s.canvas!=canvas||s.draw_due_us||!counted_repaint_live(t)||VMS_RS(g_repaint)||
       t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||!t.frame_due_us||t.frames.empty()||
       !counted_repaint_frame(t,t.frames.back())||t.frames.back().pc<14||t.frames.back().pc>67)return;
    s.draw_due_us=t.frame_due_us;
    s.clock_epoch=VMS_EXEC(g_game_clock).real_us;
}

static void speed_counted_repaint_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.counted_repaint_poll;
    if(t.frames.empty()||!counted_repaint_frame(t,t.frames.back())){s={};return;}
    const auto& fr=t.frames.back();
    if(!deadline||t.state!=ThreadState::Sleeping||fr.op_pc!=39||fr.pc!=42||!fr.stack.empty()||
       fr.locals[3].is_long||fr.locals[3].ref||fr.locals[3].i!=0){s={};return;}
    s.woke_us=paint_clock_us();
}

static bool speed_counted_repaint_compare(const Frame& fr,const Value& elapsed,const Value& period) {
    auto& t=current_context();
    auto& s=t.counted_repaint_poll;
    if(!s.woke_us||s.method!=fr.method||!s.draw_due_us||!counted_repaint_live(t)||VMS_RS(g_repaint)||
       s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||!counted_repaint_frame(t,fr)||
       t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||
       (t.frame_due_us&&t.frame_due_us!=s.draw_due_us)||fr.pc!=64||!fr.stack.empty()||
       !elapsed.is_long||!period.is_long||elapsed.l<0||period.l!=s.period_ms||elapsed.l>=period.l||
       fr.locals[3].is_long||fr.locals[3].ref||fr.locals[3].i!=1||!fr.locals[4].is_long||
       fr.locals[4].l<s.anchor_ms||fr.locals[4].l-s.anchor_ms!=elapsed.l)return false;
    const int64_t now=paint_clock_us();
    if(now<s.woke_us||now-s.woke_us>4000||now<s.draw_due_us-speed_period_us()||now-s.draw_due_us>35000)return false;
    for(const auto& item:VMS_EXEC(g_monitors))if(item.second.owner==&t&&item.second.depth>0)return false;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    const auto& value=cls.statics[s.period_slot];
    if(value.is_long||value.ref||value.i!=period.l)return false;
    // The next original repaint is still subject to the normal paint cap.
    // A shortened comparison is not a sample for the game clock learner.
    t.frame_due_us=0;
    t.frame_prep.reset();
    t.auto_fps.reset();
    t.sleep_paced=false;
    if(wait_trace_on)log_line("COUNTED_REPAINT_POLL request="+std::to_string(s.request)+
        " draws="+std::to_string(t.owned_draws)+" elapsed="+std::to_string(elapsed.l)+
        " configured="+std::to_string(period.l)+" woke_us="+std::to_string(s.woke_us)+
        " draw_due_us="+std::to_string(s.draw_due_us));
    s={};
    return true;
}
