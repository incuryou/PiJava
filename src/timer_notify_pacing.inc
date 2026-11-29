// A fixed-rate callback that only notifies its canvas can earn pacing after
// that canvas returns to the same wait and presents the resulting real draw.
static bool timer_notify_live(const JavaThreadContext& timer,const TimerNotifyPacing& s) {
    if(!s.loop||s.epoch!=resver::g_epoch||VMS_EXEC(g_speed_cap)!=60||r4::state.active||
       startup_live()||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_game_clock).paused||
       !VMS_EXEC(g_main_thread).frames.empty()||!VMS_EXEC(g_serial_calls).empty()||
       !async_timer_isolated(s.task,timer)||timer.interrupt_exception||thread_interrupted(timer.ref))return false;
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& heap=VMS_HEAP(g_heap);
    const auto* worker=thread_context(s.worker);
    if(!worker||worker->state==ThreadState::Terminated||worker->interrupt_exception||
       thread_interrupted(s.worker)||s.worker<=0||size_t(s.worker)>=heap.size()||
       heap[s.worker].generation!=s.worker_generation||
       thread_field(s.worker,"target","Ljava/lang/Runnable;").ref!=s.task.async_canvas)return false;
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&timer&&&peer!=worker&&peer.state!=ThreadState::Terminated)return false;
    const auto& fields=heap[s.task.async_canvas].fields;
    const auto& task_fields=heap[s.task.task].fields;
    if(s.target_slot<0||size_t(s.target_slot)>=task_fields.size()||
       task_fields[s.target_slot].is_long||task_fields[s.target_slot].ref!=s.task.async_canvas)return false;
    const auto valid=[&](int slot) {
        return slot>=0&&size_t(slot)<fields.size()&&!fields[slot].ref&&!fields[slot].is_long;
    };
    int64_t period=0;
    return valid(s.running)&&fields[s.running].i==1&&valid(s.paused)&&!fields[s.paused].i&&
        valid(s.enabled)&&fields[s.enabled].i!=0&&(s.mode<0||(valid(s.mode)&&!fields[s.mode].i))&&
        timer_field_long(s.task.task,"period",period,true)&&period==s.task.period_ms;
}

static const Frame* timer_notify_wait_frame(const JavaThreadContext& worker,int canvas) {
    if(worker.frames.size()!=3)return nullptr;
    const auto& wrapper=worker.frames.back();
    const auto* method=wrapper.method;
    if(!method||method->native||method->name!="wait"||method->desc!="()V"||
       !method->handlers.empty()||method->code.size()!=6||wrapper.op_pc!=2||wrapper.pc!=5||
       wrapper.locals.empty()||wrapper.locals[0].ref!=canvas||!wrapper.stack.empty())return nullptr;
    const auto& cls=VMS_CL(g_classes)[method->class_id];
    if(cls.name!="java/lang/Object"||!frame_wait_bytes(*method,0,{0x2a,0x09,0xb6,-1,-1,0xb1})||
       !frame_wait_member(cls,frame_wait_operand(*method,2,0xb6),"java/lang/Object","wait","(J)V"))return nullptr;
    return &worker.frames[1];
}

static bool timer_notify_waiting(const JavaThreadContext& worker,const TimerNotifyPacing& s) {
    if(worker.state!=ThreadState::Waiting||worker.monitor!=s.task.async_canvas||worker.wake||
       worker.wake_us||worker.restore_depth!=1)return false;
    const auto* frame=timer_notify_wait_frame(worker,s.task.async_canvas);
    if(!frame)return false;
    const auto& fr=*frame;
    return fr.method==s.loop&&fr.op_pc==s.wait_pc&&fr.pc==s.wait_pc+3&&fr.stack.empty()&&
        !fr.sync_acquired&&!fr.locals.empty()&&fr.locals[0].ref==s.task.async_canvas;
}

static TimerNotifyPacing timer_notify_bind(JavaThreadContext& timer,JavaThreadContext& worker,int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60||timer.frames.empty()||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return {};
    TimerNotifyPacing proof;
    auto& task=proof.task;
    if(!timer_drawing_task(timer,task,true)||(task.period_ms!=41&&task.period_ms!=45)||task.scheduled_ms<=0)return {};
    int64_t signed_period=0,due=0;
    if(!timer_field_long(task.task,"period",signed_period,true)||signed_period!=task.period_ms||
       !timer_task_queued(task,due,true)||due-task.period_ms!=task.scheduled_ms)return {};
    const auto& heap=VMS_HEAP(g_heap);
    const auto& fr=timer.frames.back();
    const auto* callback=fr.method;
    constexpr int cp=-1;
    if(!callback||callback->native||callback->name!="run"||callback->desc!="()V"||(callback->flags&0x28)||
       (callback->code.size()!=25&&callback->code.size()!=22)||callback->handlers.size()!=2||fr.op_pc!=11||fr.pc!=14||
       fr.locals.size()<2||fr.locals[0].ref!=task.task||fr.locals[1].ref!=canvas||
       !fr.stack.empty()||!frame_wait_bytes(*callback,0,{0x2a,0xb4,cp,cp,0x59,0x4c,0xc2,0x2a,0xb4,cp,cp,
          0xb6,cp,cp,0x2b,0xc3}))return {};
    const bool inline_return=callback->code.size()==22;
    if(inline_return?!frame_wait_bytes(*callback,16,{0xb1,0x4d,0x2b,0xc3,0x2c,0xbf}):
       !frame_wait_bytes(*callback,16,{0xa7,0,8,0x4d,0x2b,0xc3,0x2c,0xbf,0xb1}))return {};
    const auto& owner=VMS_CL(g_classes)[callback->class_id];
    const auto holder=frame_wait_operand(*callback,1,0xb4);
    std::string cls,name,type;
    if(holder!=frame_wait_operand(*callback,8,0xb4)||!pacing_resolve_member(owner,holder,cls,name,type)||
       !frame_wait_member(owner,frame_wait_operand(*callback,11,0xb6),"java/lang/Object","notify","()V"))return {};
    const auto* field=wrapped_wait_field(owner,callback->class_id,holder,type.c_str(),false,true);
    if(!field||size_t(field->slot)>=heap[task.task].fields.size()||heap[task.task].fields[field->slot].ref!=canvas)return {};
    proof.target_slot=field->slot;
    const auto& first=callback->handlers[0];
    const auto& second=callback->handlers[1];
    const int finally_pc=inline_return?17:19;
    if(first.start!=7||first.end!=16||first.pc!=finally_pc||first.catch_cp||
       second.start!=finally_pc||second.end!=finally_pc+3||second.pc!=finally_pc||second.catch_cp)return {};

    const auto* wf=timer_notify_wait_frame(worker,canvas);
    const auto* loop=wf?wf->method:nullptr;
    if(!loop||loop->native||loop->name!="run"||loop->desc!="()V"||loop->flags!=0x11||
       !frame_wait_canvas_native(heap[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas"))return {};
    const bool compact=loop->code.size()==220;
    if(compact) {
        if(!frame_wait_bytes(*loop,118,{0x2a,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x99,0,68,
            0x2a,0xb4,cp,cp,0x9a,0,25,0x2a,0x59,0x4c,0xc2,0x2a,0xb6,cp,cp,0xa7,0,4,0x4d,0x2b,0xc3}))return {};
    } else if(loop->code.size()!=372||
       !frame_wait_bytes(*loop,313,{0x2a,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x99,0,25,
           0x2a,0x59,0x4c,0xc2,0x2a,0xb6,cp,cp,0xa7,0,4,0x57,0x2b,0xc3}))return {};
    const auto& view=VMS_CL(g_classes)[loop->class_id];
    const auto slot=[&](int at,const char* desc) {
        const auto* f=wrapped_wait_field(view,loop->class_id,frame_wait_operand(*loop,at,0xb4),desc,false,true);
        return f?f->slot:-1;
    };
    proof.running=slot(compact?1:8,"Z");proof.paused=slot(compact?61:256,"Z");
    proof.enabled=slot(compact?123:318,"I");proof.mode=compact?slot(130,"I"):-1;
    proof.wait_pc=compact?141:329;
    if((compact&&proof.mode<0)||!frame_wait_member(view,frame_wait_operand(*loop,proof.wait_pc,0xb6),
         "java/lang/Object","wait","()V"))return {};
    proof.loop=loop;proof.worker=worker.ref;proof.epoch=resver::g_epoch;
    if(worker.ref<=0||size_t(worker.ref)>=heap.size())return {};
    proof.worker_generation=heap[worker.ref].generation;
    task.async_canvas=canvas;task.canvas_generation=heap[canvas].generation;
    return proof;
}

static void speed_timer_notify_capture(JavaThreadContext& timer,JavaThreadContext& worker,int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60)return;
    auto& prior=timer.timer.notified;
    auto next=timer_notify_bind(timer,worker,canvas);
    const auto& p1=VMS_DIAG(g_p1);
    if(!next.loop||!timer_notify_live(timer,next)||!timer_notify_waiting(worker,next)||prior.awaiting||
       VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||!p1.draw_id||p1.draw_id!=p1.present_draw_id||
       p1.request_id!=p1.completed_id||p1.completed_id!=p1.present_id||p1.pending_first_id||
       !(p1.draw_canvas==resource_key_of(canvas))) {
        if(prior.paced)speed_timer_release(timer);
        prior={};
        return;
    }
    if(prior.task.same_task(next.task)&&prior.worker_generation==next.worker_generation&&
       prior.worker==next.worker&&next.task.scheduled_ms-next.task.period_ms==prior.task.scheduled_ms) {
        next.confirmed=prior.confirmed;next.paced=prior.paced;
    } else if(prior.paced)speed_timer_release(timer);
    next.request=p1.request_id;next.draw=p1.draw_id;next.worker_draws=worker.owned_draws;
    next.started_us=paint_clock_us();next.awaiting=true;
    prior=next;
}

static bool speed_timer_notify_paint(const JavaThreadContext& timer,const JavaThreadContext* owner) {
    const auto& s=timer.timer.notified;
    return s.paced&&s.awaiting&&owner&&owner->ref==s.worker&&owner->owned_draws==s.worker_draws&&
        VMS_DIAG(g_p1).request_id==s.request+1&&
        timer_notify_live(timer,s);
}

static void speed_timer_notify_refresh(JavaThreadContext& timer) {
    auto& s=timer.timer.notified;
    const int64_t now=paint_clock_us();
    if(!timer_notify_live(timer,s)||now<s.started_us||now-s.started_us>120000||
       (s.paced&&g_timer_clock_owner!=&timer)) {
        if(s.paced)speed_timer_release(timer);
        s={};
        return;
    }
    if(!s.awaiting)return;
    const auto* worker=thread_context(s.worker);
    const auto& p1=VMS_DIAG(g_p1);
    if(!worker||worker->owned_draws>s.worker_draws+1||p1.request_id>s.request+1||p1.draw_id>s.draw+1||
       (p1.draw_id==s.draw+1&&!(p1.draw_canvas==resource_key_of(s.task.async_canvas)))||
       (worker->state==ThreadState::Waiting&&!timer_notify_waiting(*worker,s))) {
        if(s.paced)speed_timer_release(timer);
        s={};
        return;
    }
    if(VMS_EXEC(g_run_depth)||timer.state!=ThreadState::Waiting||
       timer.monitor!=s.task.queue||timer.wake<=monotonic_ms()||VMS_RS(g_repaint)||VMS_RS(g_fb_dirty))return;
    if(!worker||!timer_notify_waiting(*worker,s)||worker->owned_draws!=s.worker_draws+1||
       p1.request_id!=s.request+1||p1.completed_id!=p1.request_id||p1.present_id!=p1.request_id||
       p1.draw_id!=s.draw+1||p1.present_draw_id!=p1.draw_id||
       !(p1.draw_canvas==resource_key_of(s.task.async_canvas)))return;
    const auto* queue=timer.frames.empty()?nullptr:&timer.frames.back();
    int64_t due=0;
    if(!queue||!queue->method||queue->method->name!="run"||queue->method->desc!="()V"||
       VMS_CL(g_classes)[queue->method->class_id].name!="java/util/TimerQueue"||
       queue->pc!=queue->op_pc+3||queue->locals.empty()||queue->locals[0].ref!=s.task.queue||
       !queue->stack.empty()||!frame_wait_member(VMS_CL(g_classes)[queue->method->class_id],
           frame_wait_operand(*queue->method,queue->op_pc,0xb6),"java/lang/Object","wait","(J)V")||
       !timer_task_queued(s.task,due,true)||due<=0||due>INT64_MAX/1000||due-s.task.period_ms!=s.task.scheduled_ms) {
        if(s.paced)speed_timer_release(timer);
        s={};
        return;
    }
    s.awaiting=false;
    if(s.confirmed<5)++s.confirmed;
    auto& clock=VMS_EXEC(g_game_clock);
    if(s.confirmed<5||(g_timer_clock_owner&&g_timer_clock_owner!=&timer)||
       (!s.paced&&clock.scale!=1.0))return;
    timer.timer.draw=s.task;
    timer.timer.draw_us=now;timer.timer.stable=s.confirmed;
    if(!s.paced) {
        s.paced=true;
        g_timer_clock_owner=&timer;
        clock.rate(now,s.task.period_ms*1000.0/speed_period_us());
        if(wait_trace_on)log_line("TIMER_NOTIFY_PRESENTED period="+std::to_string(s.task.period_ms));
    }
    if(timer.wake_us)return;
    const auto left=std::max<int64_t>(1,int64_t(std::ceil(double(due*1000-clock.value_us(now))/clock.scale)));
    const auto wake=now+left;
    if(wake/1000>=timer.wake)return;
    timer.timer.coalesced_original_wake_ms=timer.wake;
    timer.timer.coalesced_wake_us=timer.wake_us=wake;
    timer.timer.queue_wait=true;
    g_device_diag.sleeps.retime(timer.ref,diag_thread_generation(timer),now,timer.wake,wake,runtime_cause::Route::Frame);
    if(wait_trace_on&&timer.wait_trace.id)wait_trace_emit(timer,"retime","timer_notify_presented",now,s.worker);
}
