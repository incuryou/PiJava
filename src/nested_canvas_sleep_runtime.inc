// One async Canvas paint can pay the child sleep and its parent's loop delay.
// Until the real paint completes, the child keeps its Java timeout.
static bool nested_canvas_sleep_bind(const Method& loop,const Method& child,int canvas_class,
                                     NestedCanvasSleep& s) {
    constexpr auto thread="java/lang/Thread";
    constexpr auto clock="java/lang/System";
    constexpr auto exception="java/lang/Exception";
    constexpr auto canvas="javax/microedition/lcdui/Canvas";
    constexpr int cp=-1;
    const auto& classes=VMS_CL(g_classes);
    const auto& owner=classes[loop.class_id];
    const auto& helper=classes[child.class_id];
    if(loop.native||loop.name!="run"||loop.desc!="()V"||loop.flags!=1||loop.code.size()!=226||
       loop.handlers.size()!=2||owner.super_id<0||classes[owner.super_id].name!="javax/microedition/midlet/MIDlet"||
       child.native||child.desc!="()I"||child.flags!=0x0011||child.class_id!=canvas_class||
       child.handlers.size()!=1||!frame_wait_bytes(loop,24,{0xb8,cp,cp,0xb3,cp,cp})||
       !frame_wait_bytes(loop,112,{4,0xb2,cp,cp,0xa0,0,10,0xb2,cp,cp,0xb6,cp,cp,0x57,
           5,0xb2,cp,cp,0xa0,0,9,0xb2,cp,cp,0xb6,cp,cp,0xb8,cp,cp,0xa7,0,16,
           4,0xb2,cp,cp,0xb6,cp,cp,0xa0,0,6,0xa7,0,58,
           0xb8,cp,cp,0xb2,cp,cp,0x14,cp,cp,0x61,0x94,0x9c,0,20,
           0xb2,cp,cp,0x14,cp,cp,0x61,0xb8,cp,cp,0x65,0xb8,cp,cp,0xa7,0,13,
           0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57,0xb8,cp,cp,0xb3,cp,cp,0xa7,0xff,0x51})||
       s.repaint_pc!=int(child.code.size())-19||
       !frame_wait_bytes(child,s.repaint_pc-1,{0x2a,0xb6,cp,cp,0x14,cp,cp,0xb8,cp,cp,
           0xa7,0,4,0x57,3,0xb3,cp,cp,3,0xac}))return false;

    auto handler=[&](const auto& h,const Class& c,int first,int last,int target) {
        return h.start==first&&h.end==last&&h.pc==target&&frame_wait_catch_is(c,h.catch_cp,exception);
    };
    if(!handler(loop.handlers[0],owner,158,195,198)||!handler(loop.handlers[1],owner,30,208,208)||
       !handler(child.handlers[0],helper,s.repaint_pc+3,s.repaint_pc+9,s.repaint_pc+12))return false;

    auto op=[&](int pc,int opcode){return frame_wait_operand(loop,pc,opcode);};
    const auto* bound_child=wrapped_wait_method(owner,op(122,0xb6),nullptr,"()I",false);
    const auto* flags=wrapped_wait_method(owner,op(139,0xb8),nullptr,"()V",false);
    // The post-child helper only checks input flags and publishes Java fields.
    if(bound_child!=&child||!flags||flags->native||flags->class_id!=child.class_id||flags->flags!=9||
       !flags->handlers.empty()||flags->code.size()!=33||
       !frame_wait_bytes(*flags,0,{6,0xb2,cp,cp,0x10,7,0x33,0xa0,0,11,4,0xb3,cp,cp,4,0xb3,cp,cp,
           6,0xb2,cp,cp,0x10,6,0x33,0xa0,0,7,4,0xb3,cp,cp,0xb1}))return false;
    const int mode_cp=op(113,0xb2);
    const int repaint_cp=frame_wait_operand(child,s.repaint_pc,0xb6);
    s.canvas_cp=op(119,0xb2);
    s.anchor_cp=op(161,0xb2);
    if(mode_cp!=op(127,0xb2)||!wrapped_wait_field(owner,loop.class_id,mode_cp,"I",true,true)||
       s.canvas_cp!=op(133,0xb2)||s.canvas_cp!=op(146,0xb2)||
       !wrapped_wait_field(owner,loop.class_id,s.canvas_cp,("L"+helper.name+";").c_str(),true,true)||
       s.anchor_cp!=op(172,0xb2)||s.anchor_cp!=op(27,0xb3)||s.anchor_cp!=op(202,0xb3)||
       !wrapped_wait_canvas_call(helper,repaint_cp,"repaint","()V")||
       !frame_wait_canvas_native(canvas_class,"repaint","()V",canvas))return false;
    const auto* anchor=wrapped_wait_field(owner,loop.class_id,s.anchor_cp,"J",true,true);
    if(!anchor||anchor->flags!=0x000a)return false;
    const int clock_cp=op(24,0xb8),sleep_cp=op(183,0xb8);
    if(clock_cp!=op(158,0xb8)||clock_cp!=op(179,0xb8)||clock_cp!=op(199,0xb8)||sleep_cp!=op(192,0xb8)||
       !frame_wait_member(owner,clock_cp,clock,"currentTimeMillis","()J")||
       !frame_wait_member(owner,sleep_cp,thread,"sleep","(J)V")||
       !frame_wait_member(helper,frame_wait_operand(child,s.repaint_pc+6,0xb8),thread,"sleep","(J)V"))return false;
    auto period=[](const Class& c,int index) {
        return index>0&&size_t(index)<c.cp.size()&&c.cp[index].tag==5&&c.cp[index].l>=17&&c.cp[index].l<=120?
            int(c.cp[index].l):0;
    };
    s.period_ms=period(owner,op(164,0x14));
    s.delay_ms=period(helper,frame_wait_operand(child,s.repaint_pc+3,0x14));
    return s.delay_ms>0&&s.delay_ms<=s.period_ms&&s.period_ms==period(owner,op(175,0x14))&&
           s.delay_ms==period(owner,op(189,0x14));
}

static bool nested_canvas_sleep_environment(const JavaThreadContext& t,int canvas) {
    return speed_period_us()==16667&&frame_wait_real_clock()&&t.ref>0&&canvas>0&&
        canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&!VMS_RS(g_paint_depth)&&!r4::state.active&&
        !g_timer_clock_owner&&!t.timer.queue_wait&&!t.auto_fps.verified_gate_seen&&!t.frame_sleep_bridge&&
        !startup_live()&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_lifecycle_busy)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        !t.interrupt_exception&&!thread_interrupted(t.ref);
}

static bool nested_canvas_sleep_fields(const NestedCanvasSleep& s,int64_t& anchor) {
    const auto& cls=VMS_CL(g_classes)[s.loop->class_id];
    const auto* canvas=wrapped_wait_field(cls,s.loop->class_id,s.canvas_cp,
        ("L"+VMS_CL(g_classes)[s.child->class_id].name+";").c_str(),true,true);
    const auto* field=pacing_loaded_static_long(cls,s.anchor_cp);
    if(cls.init_state!=2||!field||!canvas||cls.statics[canvas->slot].ref!=s.canvas)return false;
    const auto& value=cls.statics[field->slot];
    if(!value.is_long||value.l<=0)return false;
    anchor=value.l;
    return true;
}

static bool nested_canvas_sleep_live(const JavaThreadContext& t,int64_t now) {
    const auto& s=t.nested_canvas_sleep;
    const auto& heap=VMS_HEAP(g_heap);
    int64_t anchor=0;
    return nested_canvas_sleep_environment(t,s.canvas)&&size_t(s.canvas)<heap.size()&&
        heap[s.canvas].generation==s.generation&&s.epoch==resver::g_epoch&&
        s.clock_epoch==VMS_EXEC(g_game_clock).real_us&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        now>=s.requested_us&&now-s.requested_us<=120000&&nested_canvas_sleep_fields(s,anchor)&&anchor==s.anchor_ms;
}

static bool nested_canvas_sleep_child(const JavaThreadContext& t,int pc) {
    const auto& s=t.nested_canvas_sleep;
    if(t.frames.size()!=3)return false;
    const auto& loop=t.frames[1];
    const auto& child=t.frames[2];
    return loop.method==s.loop&&loop.op_pc==122&&loop.pc==125&&loop.stack.empty()&&
        !loop.locals.empty()&&loop.locals[0].ref==VMS_EXEC(g_midlet)&&
        child.method==s.child&&child.op_pc==pc&&child.pc==pc+3&&child.stack.empty()&&
        !child.locals.empty()&&child.locals[0].ref==s.canvas&&!child.sync_acquired;
}

static void speed_nested_canvas_sleep_cancel(JavaThreadContext& t) {
    auto& s=t.nested_canvas_sleep;
    if(s.phase==NestedCanvasSleep::Phase::Paced&&t.state==ThreadState::Sleeping) {
        t.wake_us=0;t.sleep_paced=false;t.frame_prep.reset();
        const auto now=paint_clock_us();
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,0,runtime_cause::Route::Unpaced);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","nested_canvas_revoked",now,0);
    }
    s={};
}

static void speed_nested_canvas_sleep_repaint(int canvas) {
    auto& t=current_context();
    if(t.nested_canvas_sleep.loop)speed_nested_canvas_sleep_cancel(t);
    const auto& stack=t.frames;
    if(stack.size()!=3||VMS_EXEC(g_active_stack)!=&stack||!VMS_EXEC(g_can_suspend)||
       VMS_RS(g_repaint)||!nested_canvas_sleep_environment(t,canvas))return;
    const auto& root=stack[0];
    const auto& loop=stack[1];
    const auto& child=stack[2];
    const auto& heap=VMS_HEAP(g_heap);
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!root.method||!loop.method||!child.method||size_t(canvas)>=heap.size()||
       loop.op_pc!=122||child.op_pc!=int(child.method->code.size())-19||
       !serial||serial==UINT64_MAX||root.locals.empty()||root.locals[0].ref!=t.ref||
       VMS_CL(g_classes)[root.method->class_id].name!="java/lang/Thread"||root.method->name!="run"||
       root.method->desc!="()V"||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=VMS_EXEC(g_midlet))return;
    NestedCanvasSleep proof;
    proof.loop=loop.method;proof.child=child.method;proof.canvas=canvas;proof.repaint_pc=child.op_pc;
    if(!nested_canvas_sleep_bind(*loop.method,*child.method,heap[canvas].cls,proof)||
       !nested_canvas_sleep_fields(proof,proof.anchor_ms))return;
    proof.request=serial;proof.draws=t.owned_draws;proof.epoch=resver::g_epoch;proof.generation=heap[canvas].generation;
    proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.requested_us=paint_clock_us();
    proof.phase=NestedCanvasSleep::Phase::Requested;
    t.nested_canvas_sleep=proof;
    if(!nested_canvas_sleep_child(t,proof.repaint_pc))t.nested_canvas_sleep={};
}

static NestedCanvasSleepSite speed_nested_canvas_sleep_site(JavaThreadContext& t,int64_t request,bool join) {
    using Phase=NestedCanvasSleep::Phase;
    auto& s=t.nested_canvas_sleep;
    if(!s.loop)return NestedCanvasSleepSite::Unmatched;
    const int64_t now=paint_clock_us();
    if(!join&&request>0&&VMS_EXEC(g_active_stack)==&t.frames&&VMS_EXEC(g_can_suspend)&&
       nested_canvas_sleep_live(t,now)) {
        if(s.phase==Phase::Requested&&request==s.delay_ms&&VMS_RS(g_repaint)&&
           VMS_EXEC(g_repaint_owner_ref)==t.ref&&VMS_EXEC(g_repaint_yield_canvas)==s.canvas&&
           t.owned_draws==s.draws&&nested_canvas_sleep_child(t,s.repaint_pc+6)) {
            s.phase=Phase::Sleeping;
            t.frame_due_us=0;
            return NestedCanvasSleepSite::AwaitPaint;
        }
        if(s.phase==Phase::Paid&&!VMS_RS(g_repaint)&&t.frames.size()==2&&t.owned_draws==s.draws+1&&
           VMS_EXEC(g_speed_budget_owner)==&t&&VMS_EXEC(g_speed_budget_frames)==s.budget) {
            const auto& loop=t.frames.back();
            const auto elapsed=VMS_EXEC(g_game_clock).value_us(now)/1000-s.anchor_ms;
            const auto accounted=s.period_ms-request;
            if(loop.method==s.loop&&loop.pc==loop.op_pc+3&&loop.stack.empty()&&
               !loop.locals.empty()&&loop.locals[0].ref==VMS_EXEC(g_midlet)&&
               ((loop.op_pc==183&&accounted>=0&&elapsed>=accounted&&elapsed-accounted<=8)||
                (loop.op_pc==192&&request==s.delay_ms&&elapsed>=s.period_ms))) {
                if(wait_trace_on)log_line("NESTED_CANVAS_SLEEP_OUTER request="+std::to_string(s.request)+
                    " bci="+std::to_string(loop.op_pc)+" original_ms="+std::to_string(request));
                s={};
                return NestedCanvasSleepSite::Paid;
            }
        }
    }
    speed_nested_canvas_sleep_cancel(t);
    return NestedCanvasSleepSite::Unmatched;
}

static uint64_t speed_nested_canvas_sleep_token(JavaThreadContext* owner,int canvas,bool synchronous) {
    if(!owner||synchronous)return 0;
    const auto& s=owner->nested_canvas_sleep;
    return s.phase==NestedCanvasSleep::Phase::Sleeping&&owner->state==ThreadState::Sleeping&&!owner->wake_us&&
        s.canvas==canvas&&VMS_EXEC(g_repaint_yield_canvas)==canvas&&VMS_EXEC(g_repaint_owner_ref)==owner->ref&&
        nested_canvas_sleep_live(*owner,paint_clock_us())&&nested_canvas_sleep_child(*owner,s.repaint_pc+6)?s.request:0;
}

static void speed_nested_canvas_sleep_painted(JavaThreadContext& t,uint64_t token,bool independent) {
    auto& s=t.nested_canvas_sleep;
    if(s.phase!=NestedCanvasSleep::Phase::Sleeping||s.request!=token)return;
    const auto now=paint_clock_us();
    if(!independent||VMS_RS(g_repaint)||&t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||
       !t.frame_due_us||t.state!=ThreadState::Sleeping||t.wake_us||!nested_canvas_sleep_live(t,now)||
       !nested_canvas_sleep_child(t,s.repaint_pc+6)) {s={};return;}
    auto prep=t.frame_prep;
    prep.arm(s.canvas,16667,s.child,s.repaint_pc+6);
    const auto wake=std::max(now+1000,prep.wake_deadline(t.frame_due_us,now,16667));
    if(!wrapped_wait_earlier(wake,now,t.wake)){s={};return;}
    s.budget=VMS_EXEC(g_speed_budget_frames);s.due_us=t.frame_due_us;
    s.phase=NestedCanvasSleep::Phase::Paced;s.wake_us=t.wake_us=wake;
    t.frame_due_us=0;t.frame_prep=prep;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,wake,runtime_cause::Route::Frame);
    if(wait_trace_on) {
        log_line("NESTED_CANVAS_SLEEP_PAINT request="+std::to_string(token)+" owner="+std::to_string(t.ref)+
            " due_us="+std::to_string(s.due_us)+" wake_us="+std::to_string(wake));
        wait_trace_emit(t,"retime","nested_canvas_paint",now,0);
    }
}

static void speed_nested_canvas_sleep_refresh(JavaThreadContext& t) {
    const auto& s=t.nested_canvas_sleep;
    if(s.phase==NestedCanvasSleep::Phase::Paced&&(t.wake_us!=s.wake_us||VMS_RS(g_repaint)||
       !nested_canvas_sleep_live(t,paint_clock_us())||!nested_canvas_sleep_child(t,s.repaint_pc+6)||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_frames)!=s.budget))
        speed_nested_canvas_sleep_cancel(t);
}

static int64_t speed_nested_canvas_sleep_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.nested_canvas_sleep;
    if(s.phase==NestedCanvasSleep::Phase::Paced&&deadline&&t.wake_us==s.wake_us) {
        s.phase=NestedCanvasSleep::Phase::Paid;
        t.sleep_paced=true;
        VMS_EXEC(g_speed_cut_us)+=t.wake*1000-t.wake_us;
        return t.wake_us;
    }
    if(s.loop)speed_nested_canvas_sleep_cancel(t);
    return 0;
}
