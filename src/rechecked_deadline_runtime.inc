// This protocol changes one certified waiting branch, never Java time, fields,
// callbacks or arbitrary sleeps. Structural results live in QuickSite.
static RecheckedDeadlinePattern rechecked_frame_time_local(const Frame& fr) {
    const auto& m=*fr.method;
    constexpr int cp=-1;
    if(fr.op_pc!=182||m.name!="run"||m.desc!="()V"||m.flags!=0x0011||m.code.size()!=350||
       !frame_wait_bytes(m,140,{0xb6,cp,cp,0x2a,0xb6,cp,cp,0x36,4,0x2a,0x15,4,0xb7,cp,cp,0x2a,0xb6,cp,cp})||
       !frame_wait_bytes(m,182,{0xb8,cp,cp,0x37,5,0x16,5,0x2a,0xb4,cp,cp,0x65,0x37,9,0x15,4,0x85,0x16,9,
          0x65,0x88,0x36,7,0x15,8,0x99,0,14,0x04,0x15,7,0xb8,cp,cp,0x36,7,0x03,0x36,8,0x15,7,0x9d,0,6,
          0xa7,0,17,0x15,7,0x85,0xb8,cp,cp,0xa7,0,5,0x3a,11,0xa7,255,198,0x2a,0x16,5,0xb5,cp,cp}))return {};
    const auto& c=VMS_CL(g_classes)[m.class_id];
    const auto member=[&](int at,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(c,frame_wait_operand(m,at,m.code[at]),owner,name,desc);
    };
    const int anchor=frame_wait_operand(m,190,0xb4);
    const auto* field=long_frame_field(m,anchor);
    const auto* repaint=wrapped_wait_method(c,frame_wait_operand(m,156,0xb6),nullptr,"()V",true);
    const auto* update=wrapped_wait_method(c,frame_wait_operand(m,152,0xb7),nullptr,"(I)V",false);
    if(!field||field->desc!="J"||field->owner!=m.class_id||anchor!=frame_wait_operand(m,246,0xb5)||
       !update||update->class_id!=m.class_id||update->native||
       !repaint||repaint->code.size()!=9||repaint->flags!=0x0011||
       !frame_wait_bytes(*repaint,0,{0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0xb1})||
       !member(182,"java/lang/System","currentTimeMillis","()J")||
       !member(213,"java/lang/Math","max","(II)I")||!member(232,"java/lang/Thread","sleep","(J)V"))return {};
    const auto& leaf=VMS_CL(g_classes)[repaint->class_id];
    if(!frame_wait_member(leaf,frame_wait_operand(*repaint,1,0xb6),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_member(leaf,frame_wait_operand(*repaint,5,0xb6),"javax/microedition/lcdui/Canvas","serviceRepaints","()V"))return {};
    return {182,223,232,anchor,5,7,50,true,4};
}
static bool rechecked_frame_time_current(const Frame& f,const RecheckedDeadlinePattern& p) {
    return p.period_local<0||(size_t(p.period_local)<f.locals.size()&&
        !f.locals[p.period_local].is_long&&!f.locals[p.period_local].ref&&f.locals[p.period_local].i==p.period_ms);
}

static bool rechecked_frame_present_live(const JavaThreadContext& t,const RecheckedDeadlineState& s) {
    const auto& p1=VMS_DIAG(g_p1);
    return board_elapsed_presentation_supported()&&speed_period_us()==16667&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_EXEC(g_lifecycle_busy)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_RS(g_repaint)&&!VMS_RS(g_paint_depth)&&s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&
        s.presented_draw&&s.presented_draw==p1.draw_id&&s.presented_draw==p1.present_draw_id&&
        s.presented_canvas==p1.draw_canvas&&s.presented_canvas==resource_key_of(s.canvas)&&
        s.repaint_request&&s.repaint_request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        &t==VMS_EXEC(g_speed_budget_owner)&&s.cycle_draws==t.owned_draws;
}

static void speed_rechecked_clock(const Frame& fr,int64_t now,QuickSite& site) {
    auto& t=current_context();auto& s=t.rechecked_deadline;
    if(site.rechecked_deadline<0) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        auto member=[&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);};
        auto p=recognize_rechecked_deadline(fr.method->code,fr.op_pc,jvm_op_length,
            [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
            [&](int cp){return member(cp,"java/lang/Thread","sleep","(J)V");},
            [&](int cp){return member(cp,"java/lang/Math","max","(II)I");},
            [&](int cp){std::string c,n,d;return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==9&&pacing_resolve_member(cls,cp,c,n,d)&&d=="J";},
            [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);});
        if(!p.valid())p=rechecked_frame_time_local(fr);
        site.rechecked_deadline=0;
        if(p.valid()){fr.method->has_rechecked_deadline=true;fr.method->rechecked_deadlines.push_back(p);site.rechecked_deadline=int(fr.method->rechecked_deadlines.size());}
    }
    if(!site.rechecked_deadline)return;
    const auto p=fr.method->rechecked_deadlines[site.rechecked_deadline-1];
    if(s.method!=fr.method||s.pattern.clock_pc!=fr.op_pc){s.reset();s.method=fr.method;s.pattern=p;}
    const auto* stack=VMS_EXEC(g_active_stack);TimerFrameTask task;
    const int cap=speed_period_us();int64_t anchor=0;
    FrameWaitValue source;source.field=p.anchor_field;
    const bool valid=cap&&(!p.split_elapsed||cap==16667)&&int64_t(cap)<p.period_ms*1000&&!r4::state.active&&!VMS_RS(g_paint_depth)&&VMS_EXEC(g_can_suspend)&&
        stack&&!fr.locals.empty()&&fr.locals[0].ref==VMS_RS(g_current)&&VMS_RS(g_current)==VMS_RS(g_shown)&&
        !t.timer.queue_wait&&!timer_drawing_task(t,task)&&!t.auto_fps.verified_gate_seen&&VMS_EXEC(g_game_clock).scale<=1.01&&
        frame_wait_value(fr,source,anchor)&&now>=anchor&&now-anchor<=120;
    if(!valid||!rechecked_frame_time_current(fr,p)||
       (p.period_local>=0&&!board_elapsed_presentation_supported())){s.cancel();return;}
    const size_t depth=stack->size();const int canvas=VMS_RS(g_current);
    if(s.canvas!=canvas||s.depth!=depth){s.cancel();s.canvas=canvas;s.depth=depth;}
    s.sample_now=now;s.sampled=true;
    if(p.period_local>=0) {
        const auto& present=VMS_DIAG(g_p1);
        if(!present.draw_id||present.draw_id!=present.present_draw_id||
           !(present.draw_canvas==resource_key_of(canvas))||VMS_RS(g_repaint)||
           !frame_wait_visible_receiver(fr,canvas)||startup_worker_holds_monitor(t)){s.cancel();return;}
    }
    if(s.active) {
        if(t.owned_draws!=s.cycle_draws||anchor!=s.anchor||&t!=VMS_EXEC(g_speed_budget_owner)||
           paint_clock_us()-s.started_us>120000||(p.period_local>=0&&!rechecked_frame_present_live(t,s)))s.cancel();
        return;
    }
    if(s.have_ready&&anchor==s.ready_now&&t.owned_draws==s.ready_draws+1&&t.frame_due_us>0&&&t==VMS_EXEC(g_speed_budget_owner)) {
        s.active=true;s.anchor=anchor;s.cycle_draws=t.owned_draws;s.due_us=t.frame_due_us;s.started_us=paint_clock_us();
        if(p.period_local>=0) {
            s.presented_draw=VMS_DIAG(g_p1).present_draw_id;
            s.presented_canvas=VMS_DIAG(g_p1).draw_canvas;
            s.repaint_request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
            s.preparation_paid=false;
            if(!rechecked_frame_present_live(t,s))s.cancel();
        }
    }
}
static int speed_rechecked_branch(Frame& fr,int pc,int remainder) {
    auto& t=current_context();auto& s=t.rechecked_deadline;
    if(s.method!=fr.method||s.pattern.branch_pc!=pc)return remainder;
    const auto* stack=VMS_EXEC(g_active_stack);
    const auto& p=s.pattern;FrameWaitValue source;source.field=p.anchor_field;int64_t anchor=0;
    const bool sample=s.sampled&&rechecked_frame_time_current(fr,p)&&stack&&stack->size()==s.depth&&!fr.locals.empty()&&fr.locals[0].ref==s.canvas&&
        p.now_local>=0&&size_t(p.now_local)<fr.locals.size()&&fr.locals[p.now_local].is_long&&fr.locals[p.now_local].l==s.sample_now&&
        p.remainder_local>=0&&size_t(p.remainder_local)<fr.locals.size()&&fr.locals[p.remainder_local].i==remainder&&
        frame_wait_value(fr,source,anchor)&&s.sample_now>=anchor&&s.sample_now-anchor<=120;
    if(!sample){s.cancel();return remainder;}
    // Preserve Thread.sleep's interrupt delivery point, even after a frame's
    // cap deadline. t.ref cannot allocate Java objects inside the fast batch.
    if(thread_interrupted(t.ref)){s.cancel();return remainder;}
    const bool usable=s.active&&remainder==p.period_ms-(s.sample_now-anchor)&&anchor==s.anchor&&speed_period_us()&&!r4::state.active&&!VMS_RS(g_paint_depth)&&
        s.canvas==VMS_RS(g_current)&&VMS_RS(g_current)==VMS_RS(g_shown)&&s.cycle_draws==t.owned_draws&&
        &t==VMS_EXEC(g_speed_budget_owner)&&VMS_EXEC(g_game_clock).scale<=1.01;
    if(usable&&remainder>0&&paint_clock_us()>=s.due_us&&
       (p.period_local<0||rechecked_frame_present_live(t,s))) {
        s.preparation_paid=p.period_local>=0;
        remainder=0;t.frame_due_us=0;
    }
    if(remainder<=0){s.active=false;s.sampled=false;s.have_ready=true;s.ready_now=s.sample_now;s.ready_draws=t.owned_draws;s.due_us=0;}
    return remainder;
}
static bool speed_rechecked_pending(const JavaThreadContext& t,const OwnedClockWait& proof) {
    const auto& s=t.rechecked_deadline;
    if(!s.active||!s.pattern.split_elapsed||speed_period_us()!=16667||
       (s.pattern.period_local>=0&&!rechecked_frame_present_live(t,s))||s.canvas!=proof.canvas||s.cycle_draws!=proof.draws||t.frames.size()!=s.depth||t.frames.empty())return false;
    const auto& fr=t.frames.back();
    FrameWaitValue source;source.field=s.pattern.anchor_field;int64_t anchor=0;
    return fr.method==s.method&&rechecked_frame_time_current(fr,s.pattern)&&fr.op_pc==s.pattern.sleep_pc&&fr.pc==fr.op_pc+3&&
        fr.stack.empty()&&!fr.locals.empty()&&fr.locals[0].ref==s.canvas&&
        frame_wait_value(fr,source,anchor)&&anchor==s.anchor;
}
static int64_t speed_rechecked_sleep_wake_us(int64_t requested_ms) {
    auto& t=current_context();auto& s=t.rechecked_deadline;
    const auto* stack=VMS_EXEC(g_active_stack);const Frame* caller=stack&&!stack->empty()?&stack->back():nullptr;
    const int cap=speed_period_us();TimerFrameTask task;
    if(!s.active||!cap||!caller||caller->method!=s.method||caller->op_pc!=s.pattern.sleep_pc||stack->size()!=s.depth||
       !rechecked_frame_time_current(*caller,s.pattern)||requested_ms<=0||requested_ms>120||requested_ms!=s.pattern.period_ms-(s.sample_now-s.anchor)||
       s.canvas!=VMS_RS(g_current)||VMS_RS(g_current)!=VMS_RS(g_shown)||t.owned_draws!=s.cycle_draws||
       &t!=VMS_EXEC(g_speed_budget_owner)||r4::state.active||VMS_RS(g_paint_depth)||VMS_EXEC(g_game_clock).scale>1.01||
       timer_drawing_task(t,task)||paint_clock_us()-s.started_us>120000)return 0;
    if(s.pattern.period_local>=0&&!rechecked_frame_present_live(t,s)){s.cancel();return 0;}
    const int64_t now=paint_clock_us();
    OwnedClockWait proof;
    if(s.pattern.split_elapsed) {
        const auto game=VMS_EXEC(g_game_clock).value_us(now);
        const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
        if(game<=INT64_MAX-requested_ms*1000&&request&&request!=UINT64_MAX)
            proof=speed_owned_clock_prepare(game+requested_ms*1000);
        if(!proof.active){s.cancel();return 0;}
        proof.rechecked_deadline=true;
        proof.deadline_request=request;
    }
    auto prep=t.frame_prep;
    int64_t due=s.due_us;
    if(t.frame_due_us) {
        prep.arm(s.canvas,cap,caller->method,caller->op_pc);
        if(s.pattern.period_local>=0)prep.sleep_draws=t.owned_draws;
        due=prep.wake_deadline(t.frame_due_us,now,cap);
    }
    if(s.pattern.split_elapsed&&(due>now?due-now:int64_t(1000))>=requested_ms*1000) {
        s.cancel();return 0;
    }
    if(t.frame_due_us) {t.frame_prep=prep;s.due_us=due;t.frame_due_us=0;}
    t.sleep_paced=true;
    const auto wake=speed_owned_frame_deadline(s.due_us,now,requested_ms,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    if(proof.active) {
        proof.wake_due_us=wake;
        t.owned_clock_wait=proof;
    }
    return wake;
}
