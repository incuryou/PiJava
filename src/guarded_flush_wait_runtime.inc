static const Field* guarded_flush_wait_field(const Class& cls,int cp,int declaring_class,
                                              const std::string& type,int flags) {
    std::string owner,name,desc;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,desc)||desc!=type||owner!=VMS_CL(g_classes)[declaring_class].name)return nullptr;
    const auto* field=find_field(declaring_class,name,desc);
    return field&&field->slot>=0&&(flags<0||(field->flags==flags&&field->owner==declaring_class))?field:nullptr;
}

static FrameWaitPattern guarded_flush_wait_bind(const Method& loop,const Method& wrapper) {
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[loop.class_id];
    if(loop.native||loop.name!="run"||loop.desc!="()V"||cls.super_id<0||
       classes[cls.super_id].name!="javax/microedition/lcdui/game/GameCanvas")return {};
    const auto proof=recognize_guarded_flush_wait(loop.code,loop.flags,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        loop.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception");});
    if(!proof.valid()||wrapped_wait_method(cls,proof.wrapper_cp,nullptr,"()V",false)!=&wrapper||
       wrapper.native||!wrapper.handlers.empty())return {};
    const auto* start=guarded_flush_wait_field(cls,proof.start_cp,loop.class_id,"J",2);
    const auto* gate=guarded_flush_wait_field(cls,proof.gate_cp,loop.class_id,"I",2);
    const auto* period=guarded_flush_wait_field(cls,proof.period_cp,loop.class_id,"I",10);
    const auto calls=recognize_guarded_flush_wrapper(wrapper.code,wrapper.flags);
    if(!start||!gate||!period||!calls.valid())return {};
    const auto& helper=classes[wrapper.class_id];
    const auto* shown=wrapped_wait_method(helper,calls.shown_cp,"isShown","()Z",true);
    const auto* flush=wrapped_wait_method(helper,calls.flush_cp,"flushGraphics","()V",true);
    const auto* dirty=guarded_flush_wait_field(helper,calls.dirty_cp,wrapper.class_id,"Z",8);
    const auto* receiver=guarded_flush_wait_field(helper,calls.canvas_cp,wrapper.class_id,"L"+cls.name+";",-1);
    if(!shown||!shown->native||classes[shown->class_id].name!="javax/microedition/lcdui/Displayable"||
       !flush||!flush->native||classes[flush->class_id].name!="javax/microedition/lcdui/game/GameCanvas"||!dirty||
       !receiver||!receiver->is_static||(receiver->flags&0x0040)||
       !frame_wait_canvas_native(loop.class_id,"isShown","()Z","javax/microedition/lcdui/Displayable")||
       !frame_wait_canvas_native(loop.class_id,"flushGraphics","()V","javax/microedition/lcdui/game/GameCanvas"))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=GuardedFlushWaitProof::wait_pc;
    pattern.period_ms=GuardedFlushWaitProof::period_ms;
    pattern.guarded_flush={&wrapper,start->slot,gate->slot,proof.period_cp};
    return pattern;
}

// The same Canvas runs the loop and submits through a private draw helper.
// Recognize the owner check, active branch, and original monitor cleanup. Work
// may vary, but must preserve the sampled local and enter the tail at its clock.
static FrameWaitPattern local_flush_wait_bind(const Method& loop,const Method& draw,int call_pc) {
    const auto& cls=VMS_CL(g_classes)[loop.class_id];
    const int flush_pc=int(draw.code.size())-4,elapsed_pc=int(loop.code.size())-48;
    if(loop.native||loop.name!="run"||loop.desc!="()V"||(loop.flags&0x0028)||
       draw.class_id!=loop.class_id||!draw.handlers.empty()||call_pc<=23||call_pc>=elapsed_pc||
       frame_wait_private_method(loop.class_id,frame_wait_operand(loop,call_pc,0xb7),"()V",false)!=&draw||
       !frame_wait_bytes(loop,call_pc-1,{0x2a,0xb7,-1,-1})||
       !frame_wait_bytes(draw,flush_pc-1,{0x2a,0xb6,-1,-1,0xb1})||
       !frame_wait_bytes(loop,0,{0xb8,-1,-1,0x4c,0x2b,0x2a,0xb4,-1,-1,0xa6,-1,-1,
                                0xb8,-1,-1,0x41,0x2a,0xb4,-1,-1,0x9a,-1,-1}))return {};
    const auto* submit=wrapped_wait_method(cls,frame_wait_operand(draw,flush_pc,0xb6),"flushGraphics","()V",true);
    if(!submit||!submit->native||VMS_CL(g_classes)[submit->class_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       !frame_wait_canvas_native(loop.class_id,"flushGraphics","()V","javax/microedition/lcdui/game/GameCanvas")||
       !frame_wait_canvas_native(loop.class_id,"wait","(J)V","java/lang/Object")||
       !frame_wait_member(cls,frame_wait_operand(loop,0,0xb8),"java/lang/Thread","currentThread","()Ljava/lang/Thread;"))return {};
    const auto* worker=guarded_flush_wait_field(cls,frame_wait_operand(loop,6,0xb4),loop.class_id,"Ljava/lang/Thread;",2);
    const auto* inactive=guarded_flush_wait_field(cls,frame_wait_operand(loop,17,0xb4),loop.class_id,"Z",2);
    const int clock=frame_wait_operand(loop,12,0xb8);
    if(!worker||!inactive||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_bytes(loop,elapsed_pc,{0xb8,-1,-1,0x20,0x65,0x5c,0x37,4,0x14,-1,-1,0x94,0x9c,0,27,
                                       0x2a,0x59,0x4d,0xc2,0x2a,0x14,-1,-1,0x16,4,0x65,0xb6,-1,-1,
                                       0x2c,0xc3,0xa7,0,11,0x4c,0x2c,0xc3,0x2b,0xbf,
                                       0xb8,-1,-1,0xa7,-1,-1,0xb1,0x57,0xb1})||
       frame_wait_operand(loop,elapsed_pc,0xb8)!=clock||
       !frame_wait_member(cls,frame_wait_operand(loop,elapsed_pc+26,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(loop,elapsed_pc+39,0xb8),"java/lang/Thread","yield","()V"))return {};
    const int period_cp=frame_wait_operand(loop,elapsed_pc+8,0x14);
    if(period_cp<=0||size_t(period_cp)>=cls.cp.size()||cls.cp[period_cp].tag!=5||cls.cp[period_cp].l!=30||
       frame_wait_operand(loop,elapsed_pc+20,0x14)!=period_cp)return {};
    const auto target=[&](int pc) {return pc+int16_t((int(loop.code[pc+1])<<8)|loop.code[pc+2]);};
    if(target(9)!=elapsed_pc+45||target(20)!=elapsed_pc||target(elapsed_pc+42)!=4||loop.handlers.size()!=3)return {};
    const auto exact_handler=[&](int idx,int start,int end,int dest) {
        const auto& h=loop.handlers[idx];
        return h.start==start&&h.end==end&&h.pc==dest&&
            (idx<2?h.catch_cp==0:frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception"));
    };
    if(!exact_handler(0,elapsed_pc+19,elapsed_pc+31,elapsed_pc+34)||
       !exact_handler(1,elapsed_pc+34,elapsed_pc+37,elapsed_pc+34)||
       !exact_handler(2,4,elapsed_pc+45,elapsed_pc+46))return {};

    std::vector<bool> boundaries(size_t(elapsed_pc)+1);
    std::vector<int> targets;
    for(int pc=23;pc<elapsed_pc;) {
        boundaries[size_t(pc)]=true;
        const int op=loop.code[pc],width=jvm_op_length(loop.code,size_t(pc));
        if(width<=0||pc+width>elapsed_pc||op==0xaa||op==0xab||op==0xa8||op==0xa9||
           (op>=0xac&&op<=0xb1)||op==0xbf||(op>=0xc2&&op<=0xc4)||op>=0xc8)return {};
        if(op>=0x36&&op<=0x3a) {
            const int slot=loop.code[pc+1];
            if(slot==2||slot==3||((op==0x37||op==0x39)&&slot==1))return {};
        }
        if(op>=0x3b&&op<=0x4e) {
            const int slot=(op-0x3b)%4;
            const bool wide_value=(op>=0x3f&&op<=0x42)||(op>=0x47&&op<=0x4a);
            if(slot>=2||(wide_value&&slot==1))return {};
        }
        if(op==0x84&&(loop.code[pc+1]==2||loop.code[pc+1]==3))return {};
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            const int to=target(pc);
            if(to<=pc||to>elapsed_pc)return {};
            targets.push_back(to);
        }
        pc+=width;
    }
    boundaries[size_t(elapsed_pc)]=true;
    if(!boundaries[size_t(call_pc-1)]||!boundaries[size_t(call_pc)]||
       !std::all_of(targets.begin(),targets.end(),[&](int to){return boundaries[size_t(to)];}))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=elapsed_pc+26;pattern.period_ms=30;pattern.start.local=2;pattern.elapsed.local=4;
    pattern.guarded_flush={&draw,-1,inactive->slot,0,worker->slot,call_pc};
    return pattern;
}

// Inline full-buffer submission followed immediately by a static-clock
// remainder. The dirty branch can skip the submission and retain its wait.
static FrameWaitPattern inline_flush_wait_bind(const Method& loop,int flush_pc) {
    const auto& cls=VMS_CL(g_classes)[loop.class_id];
    if(loop.native||loop.name!="run"||loop.desc!="()V"||(loop.flags&0x0028)||
       flush_pc<32||size_t(flush_pc+61)!=loop.code.size()||
       !frame_wait_bytes(loop,0,{0x2a,0xb4,-1,-1,0xb8,-1,-1,0xa6,-1,-1,0xb8,-1,-1,0xb3,-1,-1,
                                0xb2,-1,-1,0x0a,0x61,0xb3,-1,-1,0xb2,-1,-1,0xaa})||
       !frame_wait_bytes(loop,flush_pc-1,{0x2a,0xb6,-1,-1,0xb8,-1,-1,0xb2,-1,-1,0x65,0x5c,0xb3,-1,-1,
                            0x14,-1,-1,0x94,0x9c,0,28,0x2a,0x59,0x4c,0xc2,0x2a,0x14,-1,-1,0xb2,-1,-1,
                            0x65,0xb6,-1,-1,0x2b,0xc3,0xa7,-1,-1,0x4d,0x2b,0xc3,0x2c,0xbf,0xb8,-1,-1,
                            0xa7,-1,-1,0xb1,0x59,0x4c,0xb6,-1,-1,0xb1,0x57,0xb1}))return {};
    const int clock_cp=frame_wait_operand(loop,10,0xb8);
    const int start_cp=frame_wait_operand(loop,13,0xb3),elapsed_cp=frame_wait_operand(loop,flush_pc+11,0xb3);
    const int period_cp=frame_wait_operand(loop,flush_pc+14,0x14);
    const auto* worker=guarded_flush_wait_field(cls,frame_wait_operand(loop,1,0xb4),loop.class_id,"Ljava/lang/Thread;",0x42);
    const auto* mode=guarded_flush_wait_field(cls,frame_wait_operand(loop,24,0xb2),loop.class_id,"B",0x0a);
    const auto* start=guarded_flush_wait_field(cls,start_cp,loop.class_id,"J",0x0a);
    const auto* elapsed=guarded_flush_wait_field(cls,elapsed_cp,loop.class_id,"J",0x0a);
    const auto* flush=wrapped_wait_method(cls,frame_wait_operand(loop,flush_pc,0xb6),"flushGraphics","()V",true);
    if(!worker||!mode||!start||!elapsed||start->slot==elapsed->slot||!flush||!flush->native||
       VMS_CL(g_classes)[flush->class_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       !frame_wait_canvas_native(loop.class_id,"flushGraphics","()V","javax/microedition/lcdui/game/GameCanvas")||
       !frame_wait_canvas_native(loop.class_id,"wait","(J)V","java/lang/Object")||
       !frame_wait_member(cls,frame_wait_operand(loop,4,0xb8),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !frame_wait_member(cls,clock_cp,"java/lang/System","currentTimeMillis","()J")||
       frame_wait_operand(loop,flush_pc+3,0xb8)!=clock_cp||frame_wait_operand(loop,flush_pc+6,0xb2)!=start_cp||
       frame_wait_operand(loop,flush_pc+29,0xb2)!=elapsed_cp||frame_wait_operand(loop,flush_pc+26,0x14)!=period_cp||
       period_cp<=0||size_t(period_cp)>=cls.cp.size()||cls.cp[period_cp].tag!=5||cls.cp[period_cp].l!=25||
       !frame_wait_member(cls,frame_wait_operand(loop,flush_pc+33,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(loop,flush_pc+46,0xb8),"java/lang/Thread","yield","()V"))return {};
    const auto target=[&](int pc) {return pc+int16_t((int(loop.code[pc+1])<<8)|loop.code[pc+2]);};
    if(target(7)!=flush_pc+52||target(flush_pc+38)!=0||target(flush_pc+49)!=0||
       !frame_wait_safe_handlers(loop,flush_pc,flush_pc+53,flush_pc+24,flush_pc+37,1))return {};

    FrameWaitPattern pattern;
    pattern.wait_pc=flush_pc+33;pattern.period_ms=25;
    pattern.start.static_field=start_cp;pattern.elapsed.static_field=elapsed_cp;
    pattern.guarded_flush={&loop,-1,mode->slot,0,worker->slot,-1,flush_pc};
    return pattern;
}

static bool guarded_flush_wait_no_contender(int ref,const JavaThreadContext& owner) {
    const auto waiting=[&](const JavaThreadContext& t){return &t!=&owner&&t.state==ThreadState::Blocked&&t.monitor==ref;};
    const auto& threads=VMS_EXEC(g_threads);
    return !waiting(VMS_EXEC(g_main_thread))&&std::none_of(threads.begin(),threads.end(),waiting);
}

static bool guarded_flush_wait_live(const JavaThreadContext& t,const Frame& frame,bool waiting) {
    const auto& s=t.wait_frame;
    const auto& proof=s.pattern.guarded_flush;
    const int canvas=s.canvas;
    const auto& heap=VMS_HEAP(g_heap);
    const int lock_slot=proof.inline_elapsed()?1:2;
    if(!proof.valid()||!t.ref||frame.method!=s.method||frame.locals.empty()||frame.locals[0].ref!=canvas||
       (waiting&&(t.frames.size()!=s.depth||frame.op_pc!=s.pattern.wait_pc||frame.pc!=s.pattern.wait_pc+3||
                  frame.locals.size()<=size_t(lock_slot)||frame.locals[lock_slot].ref!=canvas))||
       canvas<=0||size_t(canvas)>=heap.size()||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||VMS_RS(g_repaint)||
       heap[canvas].cls!=frame.method->class_id||heap[canvas].generation!=s.wrapped_canvas_generation||
       VMS_EXEC(g_speed_budget_owner)!=&t||t.owned_draws!=s.draws||t.auto_fps.verified_gate_seen||t.timer.queue_wait||
       !frame_wait_real_clock()||s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       startup_live()||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       thread_interrupted(t.ref)||t.interrupt_exception)return false;
    const auto& fields=heap[canvas].fields;
    if(proof.inline_elapsed()) {
        int64_t start=0,elapsed=0;
        const auto& cls=VMS_CL(g_classes)[frame.method->class_id];
        return cls.init_state==2&&size_t(proof.owner_thread_slot)<fields.size()&&fields[proof.owner_thread_slot].ref==t.ref&&
            size_t(proof.gate_slot)<cls.statics.size()&&!cls.statics[proof.gate_slot].is_long&&
            !cls.statics[proof.gate_slot].ref&&!cls.statics[proof.gate_slot].i&&
            frame_wait_value(frame,s.pattern.start,start)&&start==s.started_ms&&
            (!waiting||(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)&&
                         frame_wait_value(frame,s.pattern.elapsed,elapsed)&&elapsed>=0&&elapsed<s.pattern.period_ms&&
                         (!s.paced||s.pattern.period_ms-elapsed==s.elapsed_ms)));
    }
    if(proof.local_elapsed()) {
        int64_t sample=0;
        if(frame.locals.size()<3||frame.locals[1].ref!=t.ref||
           size_t(proof.owner_thread_slot)>=fields.size()||fields[proof.owner_thread_slot].ref!=t.ref||
           size_t(proof.gate_slot)>=fields.size())return false;
        const auto& inactive=fields[proof.gate_slot];
        return !inactive.is_long&&!inactive.ref&&!inactive.i&&
            (!waiting||(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)&&
                         frame_wait_value(frame,s.pattern.elapsed,sample)&&sample>=0&&sample<s.pattern.period_ms&&
                         (!s.paced||s.pattern.period_ms-sample==s.elapsed_ms)));
    }
    if(waiting&&(frame.locals.size()<=GuardedFlushWaitProof::remaining_local||frame.locals[1].ref!=canvas))return false;
    if(size_t(proof.start_slot)>=fields.size()||size_t(proof.gate_slot)>=fields.size())return false;
    const auto& start=fields[proof.start_slot];
    const auto& gate=fields[proof.gate_slot];
    int64_t period=0;
    return start.is_long&&start.l==s.started_ms&&!gate.is_long&&!gate.ref&&gate.i==1&&
        frame_wait_static_int(frame,proof.period_cp,period)&&period==s.pattern.period_ms&&
        (!s.paced||(frame.locals[GuardedFlushWaitProof::remaining_local].is_long&&
                    frame.locals[GuardedFlushWaitProof::remaining_local].l==s.elapsed_ms));
}

// Only a successful full-buffer submission from the bound Java wrapper can
// arm this certificate. No repaint token or host-only redraw can provide it.
static void speed_frame_wait_guarded_flushed(JavaThreadContext& t,int canvas) {
    const int period=speed_period_us();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(period!=16667||r4::state.active||VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend)||
       stack!=&t.frames||stack->empty()||!t.frame_due_us)return;
    const auto& wrapper=stack->back();
    if(!wrapper.method||wrapper.pc!=wrapper.op_pc+3)return;
    const bool inlined=wrapper.op_pc>=32&&size_t(wrapper.op_pc+61)==wrapper.method->code.size()&&wrapper.method->name=="run";
    if(!inlined&&stack->size()<2)return;
    const size_t depth=stack->size()-size_t(!inlined);
    const auto& frame=(*stack)[depth-1];
    if(!frame.method||frame.pc!=frame.op_pc+3)return;
    const bool original=wrapper.method->code.size()==26&&wrapper.op_pc==GuardedFlushWaitProof::native_flush_pc&&
        frame.method->code.size()==618&&frame.op_pc==GuardedFlushWaitProof::wrapper_pc;
    const bool local=!original&&!inlined&&wrapper.method->class_id==frame.method->class_id;
    if(local) {
        if(wrapper.op_pc!=int(wrapper.method->code.size())-4||wrapper.locals.empty()||
           wrapper.locals[0].ref!=canvas||frame.op_pc<23)return;
    } else if(!original&&!inlined)return;
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls!=frame.method->class_id)return;
    auto& s=t.wait_frame;
    const auto pattern=s.method==frame.method&&s.pattern.guarded_flush.wrapper==wrapper.method?
        s.pattern:(inlined?inline_flush_wait_bind(*frame.method,frame.op_pc):local?
                           local_flush_wait_bind(*frame.method,*wrapper.method,frame.op_pc):
                           guarded_flush_wait_bind(*frame.method,*wrapper.method));
    if(!pattern.guarded_flush.valid())return;
    int64_t stamp=0;
    if(inlined) {
        if(pattern.guarded_flush.inline_flush_pc!=frame.op_pc||!frame_wait_value(frame,pattern.start,stamp))return;
    } else if(local) {
        if(pattern.guarded_flush.loop_call_pc!=frame.op_pc||!frame_wait_value(frame,pattern.start,stamp))return;
    } else {
        const int slot=pattern.guarded_flush.start_slot;
        const auto& fields=heap[canvas].fields;
        if(size_t(slot)>=fields.size()||!fields[slot].is_long)return;
        stamp=fields[slot].l;
    }
    TimerFrameTask timer;
    if(stamp<0||timer_drawing_task(t,timer))return;
    speed_frame_wait_cancel_request(t);
    s.reset();s.pattern=pattern;s.method=frame.method;s.depth=depth;s.canvas=canvas;s.cap_period=period;
    s.wrapped_canvas_generation=heap[canvas].generation;s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.started_ms=stamp;s.started_us=paint_clock_us();s.draws=t.owned_draws;s.guarded_flush_due_us=t.frame_due_us;
    s.active=guarded_flush_wait_live(t,frame,false);
}

static int64_t guarded_flush_wait_wake(JavaThreadContext& t,const Frame* frame,int ref,int64_t requested) {
    auto& s=t.wait_frame;
    const int period=speed_period_us();
    const int64_t now=paint_clock_us();
    TimerFrameTask timer;
    int64_t elapsed=0;
    const auto& proof=s.pattern.guarded_flush;
    const bool local=proof.local_elapsed(),inlined=proof.inline_elapsed(),remainder=local||inlined;
    const bool matches=frame&&frame_wait_value(*frame,remainder?s.pattern.elapsed:FrameWaitValue{GuardedFlushWaitProof::remaining_local},elapsed)&&
        (remainder?elapsed>=0&&elapsed<s.pattern.period_ms&&s.pattern.period_ms-elapsed==requested:elapsed==requested);
    const bool valid=frame&&VMS_EXEC(g_active_stack)==&t.frames&&VMS_EXEC(g_can_suspend)&&
        !r4::state.active&&!VMS_RS(g_paint_depth)&&period&&period==s.cap_period&&ref==s.canvas&&
        now>=s.started_us&&now-s.started_us<=120000&&t.frame_due_us>0&&t.frame_due_us==s.guarded_flush_due_us&&
        requested>0&&requested<=s.pattern.period_ms&&guarded_flush_wait_live(t,*frame,true)&&
        matches&&frame_wait_unshared_monitor(ref,t)&&
        guarded_flush_wait_no_contender(ref,t)&&!timer_drawing_task(t,timer);
    speed_frame_wait_cancel_request(t);
    if(!valid)return 0;
    auto prep=t.frame_prep;
    prep.arm(ref,period,s.method,s.pattern.wait_pc);
    const int64_t wake=prep.wake_deadline(t.frame_due_us,now,period);
    if(!wrapped_wait_earlier(wake,now,thread_deadline(requested)))return 0;
    t.frame_prep=prep;t.frame_due_us=0;t.sleep_paced=false;s.elapsed_ms=requested;s.paced=true;
    if(wait_trace_on)log_line(std::string(inlined?"INLINE_FLUSH_FRAME_WAIT":local?"LOCAL_FLUSH_FRAME_WAIT":"GUARDED_FLUSH_FRAME_WAIT")+
        " wait_bci="+std::to_string(frame->op_pc)+" flush_bci="+
        std::to_string(inlined?proof.inline_flush_pc:local?int(static_cast<const Method*>(proof.wrapper)->code.size())-4:GuardedFlushWaitProof::native_flush_pc)+
        " requested_ms="+std::to_string(requested));
    return speed_owned_frame_deadline(wake,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
