using ForwardedCanvasPoll=JavaThreadContext::ForwardedCanvasPoll;

static bool forwarded_canvas_serial_slots(ForwardedCanvasPoll& s) {
    const auto& run=*s.run;
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    const auto cp=[&](int pc){return frame_wait_operand(run,pc,run.code[pc]);};
    constexpr int any=-1;
    if(run.handlers.size()!=3||!frame_wait_bytes(run,0,{0xb2,any,any,0x9a,0,166})||
       !frame_wait_bytes(run,18,{0xb2,any,any,0x59,0x4b,0xc2,0xb8,any,any,0x2a,0xc3,0xa7,0,8,0x4c,0x2a,0xc3,0x2b,0xbf})||
       !frame_wait_bytes(run,99,{
           0xb8,any,any,0x14,any,any,0xb8,any,any,0xa7,0,4,0x57,0xb8,any,any,0xb3,any,any,0xb2,any,any,
           0xc6,0,29,0xb2,any,any,0xb2,any,any,0x65,0x09,0x94,0x9e,0,17,0xb2,any,any,0xb2,any,any,
           0x65,0x10,50,0x85,0x94,0x9b,0xff,0xd3,0xb8,any,any,0xb3,any,any,0xb2,any,any,0xb8,any,any,0xb2,any,any,0xb6,any,any,0xb1})||
       wrapped_wait_method(cls,cp(99),nullptr,"()V",false)!=s.helper||
       !frame_wait_member(cls,cp(105),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cls,cp(112),"java/lang/System","currentTimeMillis","()J")||cp(112)!=cp(150)||
       !frame_wait_member(cls,cp(159),"javax/microedition/lcdui/Display","getDisplay",
                          "(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;")||
       !frame_wait_member(cls,cp(165),"javax/microedition/lcdui/Display","callSerially","(Ljava/lang/Runnable;)V")||
       cp(0)!=frame_wait_operand(run,76,0xb2)||cp(18)!=cp(162)||cp(115)!=cp(124)||cp(115)!=cp(136)||
       cp(127)!=cp(139)||cp(127)!=cp(153))return false;
    const auto& handler=run.handlers.back();
    if(handler.start!=102||handler.end!=108||handler.pc!=111||!frame_wait_catch_is(cls,handler.catch_cp,"java/lang/Exception")||
       run.handlers[0].start!=24||run.handlers[0].end!=29||run.handlers[0].pc!=32||run.handlers[0].catch_cp||
       run.handlers[1].start!=32||run.handlers[1].end!=35||run.handlers[1].pc!=32||run.handlers[1].catch_cp)return false;
    const int ten=cp(102);
    if(ten<=0||size_t(ten)>=cls.cp.size()||cls.cp[ten].tag!=5||cls.cp[ten].l!=10)return false;
    const auto field=[&](int pc,const char* desc){return wrapped_wait_field(cls,s.helper->class_id,cp(pc),desc,true,true);};
    std::string owner,name,desc;
    if(!pacing_resolve_member(cls,cp(118),owner,name,desc)||desc.size()<3||desc.front()!='L'||desc.back()!=';')return false;
    const auto* now=field(115,"J");
    const auto* anchor=field(127,"J");
    const auto* mode=field(118,desc.c_str());
    const auto* exit=field(0,"Z");
    const auto* runnable=field(18,"Ljava/lang/Runnable;");
    if(!now||!anchor||now==anchor||!mode||!exit||!runnable)return false;
    s.sample_slot=now->slot;s.anchor_slot=anchor->slot;s.state_slot=mode->slot;s.exit_slot=exit->slot;
    s.runnable_slot=runnable->slot;
    return true;
}

static bool forwarded_canvas_slots(ForwardedCanvasPoll& s,int canvas_class) {
    const auto& run=*s.run;
    const auto& helper=*s.helper;
    const auto& classes=VMS_CL(g_classes);
    const auto& runnable=classes[run.class_id];
    const auto& state=classes[helper.class_id];
    constexpr char canvas_type[]="javax/microedition/lcdui/Canvas";
    constexpr int cp=-1;
    const auto operand=[](const Method& m,int at){return frame_wait_operand(m,at,m.code[at]);};
    if(run.native||run.flags!=0x0011||run.name!="run"||run.desc!="()V"||run.code.size()!=(s.task?189u:526u)||
       helper.native||(helper.flags&0x0028)!=8||helper.desc!="()V"||helper.code.size()!=19||
       helper.max_locals||!helper.handlers.empty()||
       !frame_wait_bytes(helper,0,{0xb2,cp,cp,0xc0,cp,cp,0xb6,cp,cp,0xb2,cp,cp,0xc0,cp,cp,0xb6,cp,cp,0xb1})||
       operand(helper,0)!=operand(helper,9)||operand(helper,3)!=operand(helper,12)||
       !wrapped_wait_canvas_call(state,operand(helper,6),"repaint","()V")||
       !wrapped_wait_canvas_call(state,operand(helper,15),"serviceRepaints","()V")||
       !frame_wait_canvas_native(canvas_class,"repaint","()V",canvas_type)||
       !frame_wait_canvas_native(canvas_class,"serviceRepaints","()V",canvas_type))return false;
    const int cast=operand(helper,3);
    if(cast<=0||size_t(cast)>=state.cp.size()||state.cp[cast].tag!=7||
       cp_class(state,cast)!=classes[canvas_class].name)return false;
    const auto* canvas_field=wrapped_wait_field(state,helper.class_id,operand(helper,0),"Ljavax/microedition/lcdui/Canvas;",true,true);
    if(!canvas_field||state.init_state!=2||size_t(canvas_field->slot)>=state.statics.size())return false;
    s.canvas_slot=canvas_field->slot;
    if(s.task)return forwarded_canvas_serial_slots(s)&&
        size_t(std::max({s.sample_slot,s.anchor_slot,s.state_slot,s.exit_slot,s.runnable_slot}))<state.statics.size();
    if(!frame_wait_bytes(run,443,{
        0xb8,cp,cp,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57,0xb8,cp,cp,0xb8,cp,cp,0xb8,cp,cp,
        0xc6,0,29,0xb8,cp,cp,0xb8,cp,cp,0x65,0x09,0x94,0x9e,0,17,0xb8,cp,cp,0xb8,cp,cp,
        0x65,0x10,76,0x85,0x94,0x9b,0xff,0xd3,0xb8,cp,cp,0xb8,cp,cp,0xb8,cp,cp,0x99,0xfe,0x5d})||
       wrapped_wait_method(runnable,operand(run,443),nullptr,"()V",false)!=&helper||
       !frame_wait_member(runnable,operand(run,449),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(runnable,operand(run,456),"java/lang/System","currentTimeMillis","()J")||
       operand(run,456)!=operand(run,494)||operand(run,468)!=operand(run,480)||operand(run,471)!=operand(run,483))return false;
    const int ten=operand(run,446);
    if(ten<=0||size_t(ten)>=runnable.cp.size()||runnable.cp[ten].tag!=5||runnable.cp[ten].l!=10||run.handlers.size()!=3)return false;
    const auto& sleep=run.handlers.back();
    if(sleep.start!=446||sleep.end!=452||sleep.pc!=455||!frame_wait_catch_is(runnable,sleep.catch_cp,"java/lang/Exception"))return false;
    for(size_t i=0;i+1<run.handlers.size();++i)if(run.handlers[i].end>443)return false;
    const auto access=[&](int pc,const char* desc,std::initializer_list<int> bytes)->const Method* {
        const auto* m=wrapped_wait_method(runnable,operand(run,pc),nullptr,desc,false);
        return m&&m->class_id==helper.class_id&&!m->native&&(m->flags&0x0028)==8&&m->handlers.empty()&&
            m->code.size()==bytes.size()&&frame_wait_bytes(*m,0,bytes)?m:nullptr;
    };
    const auto* now_read=access(468,"()J",{0xb2,cp,cp,0xad});
    const auto* anchor_read=access(471,"()J",{0xb2,cp,cp,0xad});
    const auto* now_write=access(459,"(J)V",{0x1e,0xb3,cp,cp,0xb1});
    const auto* anchor_write=access(497,"(J)V",{0x1e,0xb3,cp,cp,0xb1});
    const auto* exit_read=access(500,"()Z",{0xb2,cp,cp,0xac});
    std::string owner,name,desc;
    if(!pacing_resolve_member(runnable,operand(run,462),owner,name,desc)||desc.size()<5||
       desc.compare(0,3,"()L")||desc.back()!=';')return false;
    const auto* state_read=access(462,desc.c_str(),{0xb2,cp,cp,0xb0});
    if(!now_read||!anchor_read||!now_write||!anchor_write||!exit_read||!state_read||
       operand(*now_read,0)!=operand(*now_write,1)||operand(*anchor_read,0)!=operand(*anchor_write,1))return false;
    const auto field=[&](const Method& reader,const char* type){
        return wrapped_wait_field(state,helper.class_id,operand(reader,0),type,true,true);
    };
    const auto* now=field(*now_read,"J");
    const auto* anchor=field(*anchor_read,"J");
    const auto* mode=field(*state_read,desc.c_str()+2);
    const auto* exit=field(*exit_read,"Z");
    if(!now||!anchor||now==anchor||!mode||!exit||state.init_state!=2||
       size_t(std::max({canvas_field->slot,now->slot,anchor->slot,mode->slot,exit->slot}))>=state.statics.size())return false;
    s.sample_slot=now->slot;s.anchor_slot=anchor->slot;
    s.state_slot=mode->slot;s.exit_slot=exit->slot;
    return true;
}

static const Continuation* forwarded_canvas_serial_context(const JavaThreadContext& t) {
    if(&t!=&VMS_EXEC(g_main_thread)||&t!=&current_context()||VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_exec_ctx).event_callback_owner!=&t||VMS_EXEC(g_run_depth)!=1||VMS_EXEC(g_pump_depth)||
       !VMS_EXEC(g_lifecycle_busy)||g_cont.running.size()!=1)return nullptr;
    const auto* task=g_cont.running.back();
    return task&&task->kind==ContKind::SerialRun&&task->phase==ContPhase::Running&&task->taskId&&task->enqueueSeq&&
        task->suiteEpoch==g_cont.epoch&&!task->ownerThreadRef?task:nullptr;
}

static bool forwarded_canvas_live(const JavaThreadContext& t,const ForwardedCanvasPoll& s,const Frame& run,int64_t host) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& heap=VMS_HEAP(g_heap);
    if(!s.run||run.method!=s.run||!run.entry_checked||run.sync_acquired||run.init_class>=0||
       run.locals.empty()||!t.ref||
       VMS_EXEC(g_speed_cap)!=60||r4::state.active||startup_live()||VMS_RS(g_paint_depth)||
       !frame_wait_real_clock()||s.clock_offset!=sync_canvas_poll_clock_offset()||owned_clock_timer_conflict(t)||
       t.auto_fps.verified_gate_seen||t.unhandled||t.interrupt_exception||thread_interrupted(t.ref)||t.service_repaints_deferred||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||s.epoch!=resver::g_epoch||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||host<s.began_us||host-s.began_us>120000||
       s.canvas<=0||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||size_t(s.canvas)>=heap.size()||
       heap[s.canvas].generation!=s.canvas_generation||s.runnable<=0||size_t(s.runnable)>=heap.size()||
       heap[s.runnable].generation!=s.runnable_generation||heap[s.runnable].cls!=s.run->class_id)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner==&t&&lock.second.depth>0)return false;
    const auto& owner=VMS_CL(g_classes)[s.helper->class_id];
    const auto& statics=owner.statics;
    if(s.task) {
        const auto* task=forwarded_canvas_serial_context(t);
        const auto* active=VMS_EXEC(g_active_stack);
        if(!task||task->taskId!=s.task||task->enqueueSeq!=s.sequence||task->suiteEpoch!=s.suite_epoch||
           task->runnableRef!=s.runnable||statics[s.runnable_slot].ref!=s.runnable||
           !active||active->empty()||&active->front()!=&run)return false;
    } else {
        if(t.frames.size()<2||&t.frames[1]!=&run||run.locals[0].ref!=s.runnable||
           thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.runnable)return false;
        const auto& root=t.frames.front();
        if(!root.method||root.method->name!="run"||root.method->desc!="()V"||root.locals.empty()||root.locals[0].ref!=t.ref||
           VMS_CL(g_classes)[root.method->class_id].name!="java/lang/Thread")return false;
    }
    const auto& anchor=statics[s.anchor_slot];
    const auto& exit=statics[s.exit_slot];
    return owner.init_state==2&&statics[s.canvas_slot].ref==s.canvas&&s.state>0&&statics[s.state_slot].ref==s.state&&
        size_t(s.state)<heap.size()&&heap[s.state].generation==s.state_generation&&
        !exit.is_long&&!exit.ref&&!exit.i&&anchor.is_long&&!anchor.ref&&s.anchor_ms>=0&&anchor.l==s.anchor_ms;
}

static bool forwarded_canvas_presented(const JavaThreadContext&,const ForwardedCanvasPoll&);

static void forwarded_canvas_repaint(int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60||VMS_RS(g_paint_depth))return;
    auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    const bool worker=VMS_EXEC(g_can_suspend);
    if(!stack||stack->size()!=(worker?3u:2u)||(worker&&stack!=&t.frames))return;
    const int helper_call=worker?443:99;
    const auto& helper=stack->back();
    const auto& run=(*stack)[stack->size()-2];
    if(!helper.method||helper.method->code.size()!=19||helper.op_pc!=6||helper.pc!=9||!helper.stack.empty()||
       !run.method||run.op_pc!=helper_call||run.pc!=helper_call+3||!run.stack.empty()||run.locals.empty())return;
    const auto prior=t.forwarded_canvas_poll;
    t.forwarded_canvas_poll={};
    const auto& heap=VMS_HEAP(g_heap);
    const auto& p1=VMS_DIAG(g_p1);
    const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto* task=worker?nullptr:forwarded_canvas_serial_context(t);
    if(!worker&&(!task||!g_cont.pending_seq.empty()||!VMS_EXEC(g_serial_calls).empty()))return;
    const int runnable=task?task->runnableRef:run.locals[0].ref;
    if(VMS_RS(g_repaint)||p1.pending_first_id||p1.request_id==UINT64_MAX||!request||request==UINT64_MAX||
       canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0||runnable<=0||size_t(runnable)>=heap.size())return;
    ForwardedCanvasPoll s;
    s.run=run.method;s.helper=helper.method;
    if(task){s.task=task->taskId;s.sequence=task->enqueueSeq;s.suite_epoch=task->suiteEpoch;}
    if(!forwarded_canvas_slots(s,heap[canvas].cls))return;
    const auto& values=VMS_CL(g_classes)[s.helper->class_id].statics;
    s.canvas=canvas;s.runnable=runnable;s.state=values[s.state_slot].ref;
    if(s.state<=0||size_t(s.state)>=heap.size())return;
    s.canvas_generation=heap[canvas].generation;s.runnable_generation=heap[runnable].generation;
    s.state_generation=heap[s.state].generation;
    s.epoch=resver::g_epoch;s.request=request;s.paint=p1.request_id+1;s.owned_draws=t.owned_draws;
    s.clock_offset=sync_canvas_poll_clock_offset();s.began_us=paint_clock_us();s.anchor_ms=values[s.anchor_slot].l;
    if(!forwarded_canvas_live(t,s,run,s.began_us))return;
    if(s.task&&prior.serial_returned&&s.task>prior.task&&prior.successor==s.sequence&&prior.suite_epoch==s.suite_epoch&&
       prior.epoch==s.epoch&&prior.run==s.run&&prior.helper==s.helper&&prior.canvas==s.canvas&&
       prior.canvas_generation==s.canvas_generation&&prior.runnable==s.runnable&&prior.runnable_generation==s.runnable_generation&&
       prior.state==s.state&&prior.state_generation==s.state_generation&&prior.anchor_ms==s.anchor_ms&&
       prior.clock_offset==s.clock_offset&&prior.request+1==s.request&&prior.began_us<=s.began_us&&
       s.began_us-prior.began_us<=120000&&forwarded_canvas_presented(t,prior)) {
        s.prior_task=prior.task;s.prior_request=prior.request;s.prior_paint=prior.paint;s.prior_draw=prior.draw;
    }
    t.forwarded_canvas_poll=s;
}

static void forwarded_canvas_drawn(JavaThreadContext& t,int canvas) {
    auto& s=t.forwarded_canvas_poll;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!s.run||s.due_us||s.canvas!=canvas||!t.frame_due_us||t.owned_draws!=s.owned_draws+1||
       VMS_EXEC(g_speed_budget_owner)!=&t||!stack||stack->size()!=(s.task?2u:3u)||(!s.task&&stack!=&t.frames))return;
    const auto& run=(*stack)[stack->size()-2];
    const auto& helper=stack->back();
    const int helper_call=s.task?99:443;
    const auto& p1=VMS_DIAG(g_p1);
    if(helper.method!=s.helper||helper.op_pc!=15||helper.pc!=18||!helper.stack.empty()||run.op_pc!=helper_call||run.pc!=helper_call+3||
       !forwarded_canvas_live(t,s,run,paint_clock_us())||p1.draw_id==UINT64_MAX||
       p1.completed_first_id!=s.paint||p1.completed_id!=s.paint)return;
    s.draw=p1.draw_id+1;s.due_us=t.frame_due_us;
}

static bool forwarded_canvas_presented(const JavaThreadContext& t,const ForwardedCanvasPoll& s) {
    const auto& p1=VMS_DIAG(g_p1);
    return s.draw&&s.paint==p1.request_id&&s.paint==p1.completed_id&&s.paint==p1.present_id&&s.paint==p1.presented_first_id&&
        s.draw==p1.draw_id&&s.draw==p1.present_draw_id&&p1.draw_canvas==resource_key_of(s.canvas)&&
        t.owned_draws==s.owned_draws+1&&VMS_EXEC(g_speed_budget_owner)==&t&&!VMS_RS(g_repaint)&&!VMS_RS(g_fb_dirty);
}

static bool forwarded_canvas_serial_draw(const JavaThreadContext& t,const ForwardedCanvasPoll& s) {
    const auto& p1=VMS_DIAG(g_p1);
    return s.draw&&s.paint==p1.request_id&&s.paint==p1.completed_id&&s.draw==p1.draw_id&&
        s.paint>p1.present_id&&s.draw>p1.present_draw_id&&p1.draw_canvas==resource_key_of(s.canvas)&&
        t.owned_draws==s.owned_draws+1&&VMS_EXEC(g_speed_budget_owner)==&t&&!VMS_RS(g_repaint)&&VMS_RS(g_fb_dirty)&&
        (!s.prior_task||(s.prior_paint==p1.present_id&&s.prior_draw==p1.present_draw_id));
}

static void forwarded_canvas_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.forwarded_canvas_poll;
    const auto* stack=s.task?VMS_EXEC(g_active_stack):&t.frames;
    const int sleep=s.task?105:449;
    const auto host=paint_clock_us();
    if(!deadline||!s.due_us||t.state!=ThreadState::Sleeping||!stack||stack->size()!=(s.task?1u:2u)||
       stack->back().op_pc!=sleep||stack->back().pc!=sleep+3||!forwarded_canvas_live(t,s,stack->back(),host)||
       !(s.task?forwarded_canvas_serial_draw(t,s):forwarded_canvas_presented(t,s))){s={};return;}
    if(s.task&&s.woke_us)return; // The original retry can continue after a failed first gate.
    const auto& prep=t.frame_prep;
    if(!t.sleep_paced||t.frame_due_us||!prep.awaiting_wake||!prep.awaiting_draw||prep.period!=16667||
       prep.sleep_method!=s.run||prep.sleep_pc!=sleep||prep.canvas!=s.canvas||prep.sleep_draws!=t.owned_draws||host<s.due_us-16667){
        s={};return;
    }
    s.woke_us=host;
}

static bool forwarded_canvas_parent(const Frame& fr,const JavaThreadContext& t,const ForwardedCanvasPoll& s) {
    const auto* stack=VMS_EXEC(g_active_stack);
    return stack&&stack->size()==(s.task?1u:2u)&&&stack->back()==&fr&&
        (s.task||(VMS_EXEC(g_can_suspend)&&stack==&t.frames));
}

static void forwarded_canvas_clock(const Frame& fr,int64_t sample) {
    auto& t=current_context();
    auto& s=t.forwarded_canvas_poll;
    if(s.run!=fr.method||fr.op_pc!=(s.task?112:456)||!s.woke_us)return;
    const auto host=paint_clock_us();
    if(host<s.woke_us||host-s.woke_us>4000||!forwarded_canvas_parent(fr,t,s)||
       sample!=VMS_EXEC(g_game_clock).value_us(host)/1000||!forwarded_canvas_live(t,s,fr,host))return;
    s.sample_ms=sample;
}

static void forwarded_canvas_enqueued(int display,int runnable) {
    auto& t=current_context();
    auto& s=t.forwarded_canvas_poll;
    if(!s.task||s.serial_returned)return;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!s.woke_us||!stack||stack->size()!=1||stack->back().op_pc!=165||stack->back().pc!=168||
       display<=0||display!=VMS_RS(g_display)||runnable!=s.runnable||g_cont.pending_seq.size()!=1||
       g_cont.pending_seq.front().first<=s.sequence||!serial_prepaint_queued(g_cont.pending_seq.front().first,s.runnable)||
       !forwarded_canvas_serial_draw(t,s)){s={};return;}
    const auto host=paint_clock_us();
    const auto& anchor=VMS_CL(g_classes)[s.helper->class_id].statics[s.anchor_slot];
    if(!anchor.is_long||anchor.ref||anchor.l<s.anchor_ms||anchor.l<s.sample_ms||
       anchor.l>VMS_EXEC(g_game_clock).value_us(host)/1000){s={};return;}
    s.anchor_ms=anchor.l;
    if(!forwarded_canvas_live(t,s,stack->back(),host)){s={};return;}
    s.successor=g_cont.pending_seq.front().first;
}

static void forwarded_canvas_done(uint64_t epoch,uint64_t task,bool completed) {
    auto& s=VMS_EXEC(g_main_thread).forwarded_canvas_poll;
    if(s.task!=task||s.suite_epoch!=epoch)return;
    if(!completed||!s.successor){s={};return;}
    s.serial_returned=true;
}

static bool forwarded_canvas_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=current_context();
    if(t.forwarded_canvas_poll.run!=fr.method||fr.op_pc!=(t.forwarded_canvas_poll.task?146:490))return false;
    const auto s=t.forwarded_canvas_poll;
    if(!s.task)t.forwarded_canvas_poll={};
    const auto host=paint_clock_us();
    if(!s.woke_us||host<s.woke_us||host-s.woke_us>4000||!t.sleep_paced||t.frame_due_us||
       !forwarded_canvas_parent(fr,t,s)||fr.pc!=fr.op_pc+1||!fr.stack.empty()||!forwarded_canvas_live(t,s,fr,host)||
       !(s.task?s.prior_task&&g_cont.pending_seq.empty()&&VMS_EXEC(g_serial_calls).empty()&&forwarded_canvas_serial_draw(t,s):
                forwarded_canvas_presented(t,s))||s.sample_ms<=s.anchor_ms||
       !left.is_long||left.ref||!right.is_long||right.ref||right.l!=(s.task?50:76)||left.l>=right.l||left.l!=s.sample_ms-s.anchor_ms)return false;
    const auto& published=VMS_CL(g_classes)[s.helper->class_id].statics[s.sample_slot];
    if(!published.is_long||published.ref||published.l!=s.sample_ms)return false;
    // The original sleep spent this draw's credit. A suspended worker already
    // presented it. A synchronous serial turn has presented its predecessor
    // and will present this draw after the original enqueue and return.
    if(wait_trace_on)log_line("FORWARDED_CANVAS_POLL compare_bci="+std::to_string(fr.op_pc)+" sleep_bci="+
        std::to_string(s.task?105:449)+" request="+std::to_string(s.request)+" completed="+std::to_string(s.paint)+
        " draw="+std::to_string(s.draw)+" task="+std::to_string(s.task)+" prior_task="+std::to_string(s.prior_task)+
        " prior_request="+std::to_string(s.prior_request)+" prior_present="+std::to_string(s.prior_paint)+
        " prior_draw="+std::to_string(s.prior_draw)+" elapsed_ms="+std::to_string(left.l));
    t.auto_fps.reset();
    return true;
}
