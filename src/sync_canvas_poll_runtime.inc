static void sync_canvas_poll_cancel(JavaThreadContext& t) {
    auto& s=t.sync_canvas_poll;
    if(s.wake_us&&t.state==ThreadState::Sleeping&&t.wake_us==s.wake_us)t.wake_us=0;
    s={};
}

static const SyncCanvasPollPattern& sync_canvas_poll_pattern(Method& method) {
    auto& cached=method.sync_canvas_poll_pattern;
    if(method.sync_canvas_poll_scanned)return cached;
    method.sync_canvas_poll_scanned=true;
    if(method.native||method.name!="run"||method.desc!="()V")return cached;
    auto p=sync_canvas_poll_shape(method.code,method.flags);
    if(!p.valid())p=sync_canvas_update_poll_shape(method.code,method.flags,jvm_op_length);
    if(!p.valid())return cached;
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto cp=[&](int pc){return int(ru16(method.code.data()+pc+1));};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    const auto canvas_call=[&](int pc,const char* name) {
        return (call(pc,"javax/microedition/lcdui/Canvas",name,"()V")||
                call(pc,cls.name.c_str(),name,"()V"))&&
            frame_wait_canvas_native(cid,name,"()V","javax/microedition/lcdui/Canvas");
    };
    const auto constant=[&](int pc)->int64_t {
        const int idx=cp(pc);
        return idx>0&&size_t(idx)<cls.cp.size()&&cls.cp[idx].tag==5?cls.cp[idx].l:-1;
    };
    const auto handler=[&](size_t i,int start,int end,int target,const char* caught) {
        if(i>=method.handlers.size())return false;
        const auto& h=method.handlers[i];
        return h.start==start&&h.end==end&&h.pc==target&&frame_wait_catch_is(cls,h.catch_cp,caught);
    };
    using Kind=SyncCanvasPollPattern::Kind;
    const bool prior_sleep=p.kind==Kind::PriorSleepElapsed;
    if(!call(p.anchor_pc,"java/lang/System","currentTimeMillis","()J")||cp(p.anchor_pc)!=cp(p.poll_pc)||
       !canvas_call(p.repaint_pc,"repaint")||!canvas_call(p.service_pc,"serviceRepaints"))return cached;
    if(p.sleep_pc>=0&&(!call(p.sleep_pc,"java/lang/Thread","sleep","(J)V")||
       constant(p.sleep_pc-3)!=(prior_sleep?20:10)))return cached;
    const char* exception="java/lang/Exception";
    if(p.kind==Kind::FieldPeriodYield) {
        std::string owner,name,desc;
        if(method.max_locals!=3||method.handlers.size()!=1||!handler(0,0,34,34,exception)||
           !call(25,"java/lang/Thread","yield","()V")||p.period_cp<=0||size_t(p.period_cp)>=cls.cp.size()||
           cls.cp[p.period_cp].tag!=9||!pacing_resolve_member(cls,p.period_cp,owner,name,desc)||desc!="I")return cached;
    } else if(prior_sleep) {
        const auto* rate=wrapped_wait_field(cls,cid,cp(46),"I",true,true);
        const auto* exit=wrapped_wait_field(cls,cid,cp(15),"Z",true,true);
        const auto* restart=wrapped_wait_field(cls,cid,cp(30),"Z",true,true);
        if(method.max_locals!=5||method.handlers.size()!=2||!handler(0,87,93,96,exception)||
           !handler(1,111,117,120,exception)||cp(25)!=cp(30)||cp(90)!=cp(114)||constant(111)!=50||
           !call(97,"java/lang/Thread","yield","()V")||!rate||!exit||!restart||exit==restart)return cached;
        p.period_slot=rate->slot;
        p.exit_slot=exit->slot;
        p.restart_slot=restart->slot;
    } else if(p.kind==Kind::YieldWithTail) {
        const auto& handlers=method.handlers;
        if(method.max_locals<4||handlers.size()!=3||handlers[0].start!=19||handlers[0].end!=26||
           handlers[0].pc!=29||handlers[0].catch_cp||handlers[1].start!=29||handlers[1].end!=32||
           handlers[1].pc!=29||handlers[1].catch_cp||!(handler(2,57,173,176,exception)||
           handler(2,57,173,176,"java/lang/Throwable"))||constant(167)!=20||cp(113)!=cp(57)||
           !call(79,"java/lang/Thread","yield","()V")||cp(79)!=cp(94)||
           !call(164,"java/lang/System","gc","()V")||cp(76)!=cp(170))return cached;
        p.period_ms=constant(87);
    } else if(p.kind==Kind::YieldThenSleep) {
        const auto* stamp=wrapped_wait_field(cls,cid,cp(17),"J",true,true);
        const auto* published=wrapped_wait_field(cls,cid,cp(23),"J",true,true);
        const auto* running=wrapped_wait_field(cls,cid,cp(1),"Z",false,true);
        const auto* paused=wrapped_wait_field(cls,cid,cp(8),"Z",false,true);
        if(method.max_locals!=2||method.handlers.size()!=1||!handler(0,54,60,63,exception)||
           !call(48,"java/lang/Thread","yield","()V")||!stamp||!published||stamp==published||
           cp(17)!=cp(20)||cp(17)!=cp(37)||!running||!paused||running==paused)return cached;
        p.stamp_slot=stamp->slot;
        p.period_ms=constant(41);
    } else if(p.kind==Kind::LocalDeadline) {
        if(method.max_locals<4)return cached;
        if(p.strict_exit) {
            if(method.handlers.size()!=3||!handler(0,691,699,702,"javax/microedition/media/MediaException")||
               !handler(1,57,1658,1661,exception)||!handler(2,3,1727,1730,exception))return cached;
        } else if(method.handlers.size()!=2||!handler(0,30,36,39,exception)||
                  !handler(1,0,50,53,exception)||!call(41,exception,"printStackTrace","()V"))return cached;
        p.period_ms=constant(p.anchor_pc+3);
    } else if(p.kind==Kind::LocalElapsed) {
        const auto* rate=wrapped_wait_field(cls,cid,cp(63),"I",false,true);
        if(method.max_locals<4||method.handlers.size()!=2||!handler(0,12,18,21,exception)||
           !handler(1,78,84,87,"java/lang/InterruptedException")||
           cp(15)!=cp(p.sleep_pc)||constant(12)!=p.outer_sleep_ms||!rate||(rate->flags&0x0040))return cached;
        p.period_slot=rate->slot;
    } else {
        const auto* stamp=wrapped_wait_field(cls,cid,cp(30),"J",true,true);
        if(method.handlers.size()!=1||!handler(0,47,53,56,exception)||cp(30)!=cp(36)||
           !stamp||(stamp->flags&0x0040))return cached;
        p.stamp_slot=stamp->slot;
        p.period_ms=constant(40);
    }
    if(!p.period_cp&&p.period_slot<0&&(p.period_ms<17||p.period_ms>120))return cached;
    cached=p;
    return cached;
}

static uint64_t sync_canvas_poll_clock_offset() {
    const auto& clock=VMS_EXEC(g_game_clock);
    return uint64_t(clock.game_us)-uint64_t(clock.real_us);
}

static bool sync_canvas_poll_live(const JavaThreadContext& t,const Frame& fr,int canvas) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& heap=VMS_HEAP(g_heap);
    if(VMS_EXEC(g_speed_cap)!=60||r4::state.active||!frame_wait_real_clock()||startup_live()||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_RS(g_paint_depth)||!t.ref||
       t.interrupt_exception||thread_interrupted(t.ref)||owned_clock_timer_conflict(t)||t.auto_fps.verified_gate_seen||
       t.unhandled||t.service_repaints_deferred||t.frames.size()!=2||&t.frames.back()!=&fr||
       !fr.entry_checked||fr.init_class>=0||fr.init_super_pending||fr.locals.empty()||fr.locals[0].ref!=canvas||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||
       heap[canvas].cls!=fr.method->class_id)return false;
    const auto& caller=t.frames.front();
    if(!caller.method||caller.method->name!="run"||caller.method->desc!="()V"||
       VMS_CL(g_classes)[caller.method->class_id].name!="java/lang/Thread"||
       caller.locals.empty()||caller.locals[0].ref!=t.ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return false;
    const bool synchronized=(fr.method->flags&0x0020)!=0;
    if(synchronized)return local_sleep_lock(t,fr,canvas);
    if(fr.sync_acquired)return false;
    for(const auto& monitor:VMS_EXEC(g_monitors))
        if(monitor.second.owner==&t&&monitor.second.depth>0)return false;
    const auto& pattern=fr.method->sync_canvas_poll_pattern;
    if(pattern.kind==SyncCanvasPollPattern::Kind::PriorSleepElapsed) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        if(cls.init_state!=2||size_t(pattern.exit_slot)>=cls.statics.size()||
           size_t(pattern.restart_slot)>=cls.statics.size())return false;
        const auto stopped=[](const Value& v){ return v.is_long||v.ref||v.i; };
        if(stopped(cls.statics[pattern.exit_slot])||stopped(cls.statics[pattern.restart_slot]))return false;
    }
    return true;
}

static bool sync_canvas_poll_identity(const JavaThreadContext& t,const Frame& fr,int64_t host) {
    const auto& s=t.sync_canvas_poll;
    return fr.method==s.method&&s.epoch==resver::g_epoch&&t.frames.size()==s.depth&&
        host>=s.started_us&&host-s.started_us<=240000&&s.clock_offset==sync_canvas_poll_clock_offset()&&
        sync_canvas_poll_live(t,fr,s.canvas)&&VMS_HEAP(g_heap)[s.canvas].generation==s.generation;
}

static bool sync_canvas_poll_presented(const JavaThreadContext& t,bool spent=false) {
    const auto& s=t.sync_canvas_poll;
    const auto& p1=VMS_DIAG(g_p1);
    return s.due_us&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        s.paint_id==p1.request_id&&s.paint_id==p1.completed_id&&s.paint_id==p1.present_id&&
        s.draw_id==p1.draw_id&&s.draw_id==p1.present_draw_id&&p1.draw_canvas==resource_key_of(s.canvas)&&
        t.owned_draws==s.draws+1&&t.frame_due_us==(spent?0:s.due_us)&&VMS_EXEC(g_speed_budget_owner)==&t&&
        !VMS_RS(g_repaint)&&!VMS_RS(g_fb_dirty);
}

static bool sync_canvas_poll_owns_yield(const JavaThreadContext& t,const Frame& fr) {
    const auto& p=fr.method->sync_canvas_poll_pattern;
    const auto& s=t.sync_canvas_poll;
    return p.kind==SyncCanvasPollPattern::Kind::YieldThenSleep&&fr.op_pc==p.poll_pc&&
        s.anchor_ms>=0&&sync_canvas_poll_identity(t,fr,paint_clock_us())&&sync_canvas_poll_presented(t)&&
        owned_clock_wait_field(fr.method->class_id,p.stamp_slot,true,s.anchor_ms);
}

static bool sync_canvas_prior_sleep_finished(const JavaThreadContext& t,int64_t host) {
    const auto& s=t.sync_canvas_poll;
    const auto& prep=t.frame_prep;
    return t.sleep_paced&&prep.period==16667&&prep.canvas==s.canvas&&
        prep.sleep_method==s.method&&prep.sleep_pc==90&&prep.sleep_draws==s.draws+1&&
        !prep.awaiting_wake&&prep.awaiting_draw&&prep.woke_us>=s.started_us&&
        host>=prep.woke_us&&host-prep.woke_us<=4000&&host>=s.due_us-16667&&
        sync_canvas_poll_presented(t,true);
}

static void sync_canvas_poll_arm(JavaThreadContext& t,const Frame& fr,int canvas,int64_t host) {
    t.sync_canvas_poll={fr.method,t.frames.size(),canvas,VMS_HEAP(g_heap)[canvas].generation,
        resver::g_epoch,t.owned_draws,0,0,0,sync_canvas_poll_clock_offset(),host};
}

static void sync_canvas_poll_clock(Frame& fr,int64_t sample) {
    if(VMS_EXEC(g_speed_cap)!=60||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
       !sync_canvas_poll_candidate_size(fr.method->code.size()))return;
    const auto& p=sync_canvas_poll_pattern(*fr.method);
    if(!p.valid()||(fr.op_pc!=p.anchor_pc&&fr.op_pc!=p.poll_pc))return;
    auto& t=current_context();
    auto& s=t.sync_canvas_poll;
    const int64_t host=paint_clock_us();
    if(VMS_EXEC(g_active_stack)!=&t.frames||sample<0||sample!=VMS_EXEC(g_game_clock).value_us(host)/1000) {
        sync_canvas_poll_cancel(t);
        return;
    }
    using Kind=SyncCanvasPollPattern::Kind;
    if(p.kind==Kind::PriorSleepElapsed&&sync_canvas_poll_identity(t,fr,host)&&
       sync_canvas_prior_sleep_finished(t,host)) {
        s.sample_ms=sample;
        return;
    }
    if(fr.op_pc==p.anchor_pc) {
        if(p.kind==Kind::StaticElapsed) {
            if(!sync_canvas_poll_identity(t,fr,host)||!sync_canvas_poll_presented(t))return;
        } else {
            sync_canvas_poll_cancel(t);
            const int canvas=VMS_RS(g_current);
            if(!sync_canvas_poll_live(t,fr,canvas))return;
            sync_canvas_poll_arm(t,fr,canvas,host);
        }
        s.anchor_ms=sample;
        return;
    }
    if(sync_canvas_poll_identity(t,fr,host)&&s.anchor_ms>=0&&sample>=s.anchor_ms)s.sample_ms=sample;
}

static void sync_canvas_poll_repaint(int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth))return;
    auto& t=current_context();
    if(VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty())return;
    const auto& fr=t.frames.back();
    if(!sync_canvas_poll_candidate_size(fr.method->code.size()))return;
    const auto& p=sync_canvas_poll_pattern(*fr.method);
    if(!p.valid()||fr.op_pc!=p.repaint_pc||fr.pc!=p.repaint_pc+3||!fr.stack.empty())return;
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto& p1=VMS_DIAG(g_p1);
    if(!request||request==UINT64_MAX||VMS_RS(g_repaint)||p1.pending_first_id||p1.request_id==UINT64_MAX)return;
    auto& s=t.sync_canvas_poll;
    const int64_t host=paint_clock_us();
    if(p.kind==SyncCanvasPollPattern::Kind::StaticElapsed) {
        if(!sync_canvas_poll_live(t,fr,canvas))return;
        sync_canvas_poll_arm(t,fr,canvas,host);
    } else if(!sync_canvas_poll_identity(t,fr,host)||s.anchor_ms<0||s.request)return;
    else if(p.kind==SyncCanvasPollPattern::Kind::YieldThenSleep) {
        if(!owned_clock_wait_field(fr.method->class_id,p.stamp_slot,true,s.anchor_ms))return;
    } else if(!local_sleep_value(fr,1,s.anchor_ms+(p.kind==SyncCanvasPollPattern::Kind::LocalDeadline?p.period_ms:0)))return;
    s.request=request;
    s.paint_id=p1.request_id+1;
}

static int64_t sync_canvas_poll_threshold(const JavaThreadContext& t,const Frame& fr);

static void sync_canvas_poll_drawn(JavaThreadContext& t,int canvas) {
    auto& s=t.sync_canvas_poll;
    if(!s.request||s.canvas!=canvas||s.due_us||t.frames.empty()||t.owned_draws!=s.draws+1||
       VMS_EXEC(g_speed_budget_owner)!=&t||!t.frame_due_us||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)return;
    const auto& fr=t.frames.back();
    const auto& p=fr.method->sync_canvas_poll_pattern;
    const auto& p1=VMS_DIAG(g_p1);
    if(fr.op_pc!=p.service_pc||fr.pc!=p.service_pc+3||!fr.stack.empty()||
       !sync_canvas_poll_identity(t,fr,paint_clock_us())||p1.draw_id==UINT64_MAX||
       s.paint_id!=p1.completed_id||s.paint_id!=p1.completed_first_id)return;
    // draw_end publishes this exact completion after the independent-frame
    // checks in repaint_current; the poll must also observe its presentation.
    s.draw_id=p1.draw_id+1;
    s.due_us=t.frame_due_us;
    if(p.kind==SyncCanvasPollPattern::Kind::YieldWithTail)s.at_sleep=true;
    if(p.kind==SyncCanvasPollPattern::Kind::PriorSleepElapsed)
        s.period_ms=sync_canvas_poll_threshold(t,fr);
}

static int64_t sync_canvas_poll_threshold(const JavaThreadContext& t,const Frame& fr) {
    const auto& p=fr.method->sync_canvas_poll_pattern;
    if(p.kind==SyncCanvasPollPattern::Kind::FieldPeriodYield) {
        const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
        const auto* field=pacing_loaded_static_integral(owner,p.period_cp);
        if(!field||field->desc!="I"||(field->flags&0x0040))return 0;
        const auto& cls=VMS_CL(g_classes)[field->owner];
        if(cls.init_state!=2)return 0;
        const auto& value=cls.statics[field->slot];
        return value.is_long||value.ref?0:value.i;
    }
    if(p.period_slot<0)return p.period_ms;
    if(p.kind==SyncCanvasPollPattern::Kind::PriorSleepElapsed) {
        const auto& values=VMS_CL(g_classes)[fr.method->class_id].statics;
        if(size_t(p.period_slot)>=values.size())return 0;
        const auto& rate=values[p.period_slot];
        return rate.is_long||rate.ref||rate.i<=0?0:1000/rate.i;
    }
    const auto& fields=VMS_HEAP(g_heap)[t.sync_canvas_poll.canvas].fields;
    if(size_t(p.period_slot)>=fields.size())return 0;
    const auto& rate=fields[size_t(p.period_slot)];
    if(rate.is_long||rate.ref)return 0;
    // Match Java's 32-bit multiply and positive integer division exactly.
    return int_bits(uint32_t(rate.i)*1000u)/15;
}

static bool sync_canvas_prior_sleep_compare(JavaThreadContext& t,const Frame& fr,
                                            const Value& left,const Value& right,int64_t host) {
    const auto saved=t.sync_canvas_poll;
    const bool live=VMS_EXEC(g_can_suspend)&&VMS_EXEC(g_active_stack)==&t.frames&&
        sync_canvas_poll_identity(t,fr,host)&&local_sleep_value(fr,3,saved.sample_ms);
    const auto period=sync_canvas_poll_threshold(t,fr);
    const bool admitted=live&&sync_canvas_prior_sleep_finished(t,host)&&
        left.is_long&&right.is_long&&!left.ref&&!right.ref&&saved.anchor_ms>=0&&saved.sample_ms>=saved.anchor_ms&&
        left.l==saved.sample_ms-saved.anchor_ms&&right.l==period&&left.l<=right.l&&
        period==saved.period_ms&&period>17&&period<=120&&local_sleep_value(fr,1,saved.anchor_ms);
    sync_canvas_poll_cancel(t);
    if(live) {
        sync_canvas_poll_arm(t,fr,saved.canvas,host);
        t.sync_canvas_poll.anchor_ms=saved.sample_ms;
    }
    if(admitted) {
        if(wait_trace_on)log_line("SYNC_CANVAS_PRIOR_SLEEP compare_bci=51 sleep_bci=90 request="+
            std::to_string(saved.paint_id)+" draw="+std::to_string(saved.draw_id)+
            " actual_period_ms="+std::to_string(period)+" elapsed_ms="+std::to_string(left.l));
        t.auto_fps.reset();
    }
    return admitted;
}

static bool sync_canvas_poll_compare(const Frame& fr,int pc,const Value& left,const Value& right) {
    auto& t=current_context();
    auto& s=t.sync_canvas_poll;
    const auto& p=fr.method->sync_canvas_poll_pattern;
    if(!s.due_us||s.method!=fr.method||pc!=p.compare_pc)return false;
    s.at_sleep=false;
    const int64_t host=paint_clock_us();
    if(p.kind==SyncCanvasPollPattern::Kind::PriorSleepElapsed)
        return sync_canvas_prior_sleep_compare(t,fr,left,right,host);
    if(!left.is_long||!right.is_long||left.ref||right.ref||s.sample_ms<s.anchor_ms||
       s.anchor_ms<0||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       !sync_canvas_poll_identity(t,fr,host)||!sync_canvas_poll_presented(t))return false;
    const int64_t period=sync_canvas_poll_threshold(t,fr);
    using Kind=SyncCanvasPollPattern::Kind;
    const bool field_period=p.kind==Kind::FieldPeriodYield;
    if(period<17||period>(field_period?250:120))return false;
    if(p.kind==Kind::LocalDeadline) {
        if(left.l!=s.anchor_ms+period||right.l!=s.sample_ms||left.l<right.l||(!p.strict_exit&&left.l==right.l)||
           !local_sleep_value(fr,1,left.l))return false;
    } else {
        if(left.l!=s.sample_ms-s.anchor_ms||right.l!=period||left.l>=right.l)return false;
        if((p.kind==Kind::LocalElapsed||p.kind==Kind::YieldWithTail||field_period)&&!local_sleep_value(fr,1,s.anchor_ms))return false;
        if((p.kind==Kind::StaticElapsed||p.kind==Kind::YieldThenSleep)&&
           !owned_clock_wait_field(fr.method->class_id,p.stamp_slot,true,s.anchor_ms))return false;
    }
    // The first Java sleep and yield precede this comparison. Its original
    // 20-ms tail, after gameplay accounting and GC, still pays the deadline.
    if(p.kind==Kind::YieldWithTail&&(!s.first_sleep_us||host<s.first_sleep_us||
       host-s.first_sleep_us<10000||host-s.first_sleep_us>40000))return false;
    if(host<s.due_us-int64_t(p.outer_sleep_ms)*1000) {
        s.at_sleep=p.sleep_pc>=0&&p.kind!=Kind::YieldThenSleep;
        return false;
    }
    if(host-s.due_us>20000)return false;
    if(wait_trace_on)log_line("SYNC_CANVAS_POLL compare_bci="+std::to_string(pc)+
        " sleep_bci="+std::to_string(p.sleep_pc)+" request="+std::to_string(s.paint_id)+
        " draw="+std::to_string(s.draw_id)+" actual_period_ms="+std::to_string(period)+
        " elapsed_ms="+std::to_string(s.sample_ms-s.anchor_ms));
    // The trailing native sleep spends this draw's credit through the
    // existing frame-owned wake path, including its interrupted case.
    if(p.kind!=Kind::YieldWithTail&&p.kind!=Kind::YieldThenSleep)t.frame_due_us=0;
    t.auto_fps.reset();
    s={};
    // lcmp's result is used only by the certified loop-exit branch.
    return true;
}

static bool sync_canvas_poll_sleep(JavaThreadContext& t,int64_t ms) {
    auto& s=t.sync_canvas_poll;
    if(!s.at_sleep)return false;
    s.at_sleep=false;
    if(ms!=10||t.frames.empty()||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames)return false;
    const auto& fr=t.frames.back();
    const auto& p=fr.method->sync_canvas_poll_pattern;
    const int64_t host=paint_clock_us();
    if(fr.op_pc!=p.sleep_pc||fr.pc!=p.sleep_pc+3||!fr.stack.empty()||
       !sync_canvas_poll_identity(t,fr,host)||!sync_canvas_poll_presented(t))return false;
    if(p.kind==SyncCanvasPollPattern::Kind::YieldWithTail){s.first_sleep_us=host;return true;}
    const int64_t due=s.due_us-int64_t(p.outer_sleep_ms)*1000;
    // Keep the original scheduler path and interruption contract. Only
    // shorten this exact VM sleep when the paid frame boundary is closer.
    if(due>host&&due-host<ms*1000)s.wake_us=t.wake_us=due;
    return true;
}

static void sync_canvas_poll_refresh(JavaThreadContext& t) {
    const auto& s=t.sync_canvas_poll;
    if(!s.wake_us)return;
    if(t.state!=ThreadState::Sleeping||t.wake_us!=s.wake_us||t.frames.empty()||
       !sync_canvas_poll_identity(t,t.frames.back(),paint_clock_us())||!sync_canvas_poll_presented(t))sync_canvas_poll_cancel(t);
}
