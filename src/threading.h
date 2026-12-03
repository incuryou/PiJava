// Cooperative Java threads. Included after VM class/heap helpers, before natives.
// There is one host executor; Java stacks yield at explicit blocking operations
// or instruction/time budgets. Native-to-Java continuations remain synchronous.
static Value thread_field(int ref, const char* name, const char* desc) {
    Field* f = find_field(VMS_HEAP(g_heap)[ref].cls, name, desc);
    return f ? VMS_HEAP(g_heap)[ref].fields[f->slot] : Value{};
}
static void set_thread_field(int ref, const char* name, const char* desc, Value value) {
    if (Field* f = find_field(VMS_HEAP(g_heap)[ref].cls,name,desc)) VMS_HEAP(g_heap)[ref].fields[f->slot] = value;
}
static bool thread_alive(int ref) { return ref && thread_field(ref,"vmState","I").i == 1; }
static bool thread_interrupted(int ref) { return ref && thread_field(ref,"vmInterrupted","Z").i != 0; }
#if J2ME_OPT_ZERO_SLEEP_DEADLINE60
static void zero_sleep_wait60(JavaThreadContext&);
#endif
static void set_interrupted(int ref, bool value) { set_thread_field(ref,"vmInterrupted","Z",Value::of_i(value)); }
static int current_thread_ref() {
    auto& t = current_context();
    if (!t.ref) {
        t.ref = alloc_obj(ensure_class("java/lang/Thread"));
        set_thread_field(t.ref,"vmState","I",Value::of_i(1));
        set_thread_field(t.ref,"vmPriority","I",Value::of_i(5));
        set_thread_field(t.ref,"name","Ljava/lang/String;",Value::of_ref(make_string("main")));
    }
    return t.ref;
}
static JavaThreadContext* thread_context(int ref) {
    if (VMS_EXEC(g_main_thread).ref == ref) return &VMS_EXEC(g_main_thread);
    for (auto& t : VMS_EXEC(g_threads)) if (t.ref == ref && t.state != ThreadState::Terminated) return &t;
    return nullptr;
}
static int class_object(const std::string& name) {
    auto found = VMS_CL(g_class_objects).find(name);
    if (found != VMS_CL(g_class_objects).end()) return found->second;
    int ref = alloc_obj(ensure_class("java/lang/Class"));
    VMS_HEAP(g_heap)[ref].text = name;
    VMS_CL(g_class_objects)[name] = ref;
    return ref;
}
struct RunScope {
    std::vector<Frame>* prev;
    bool previous_can_suspend;
    JavaThreadContext* owner;
    RunScope(std::vector<Frame>* stack, bool resumable): prev(VMS_EXEC(g_active_stack)), previous_can_suspend(VMS_EXEC(g_can_suspend)), owner(&current_context()) {
        cpu_raster_boundary(m3g_raster_scope::Boundary::Reentry);
        ++VMS_EXEC(g_save_clock).exec_epoch;
        if(!VMS_EXEC(g_run_depth))VMS_HEAP(g_interpreter_gc).enter(resver::g_epoch,VMS_HEAP(g_heap).size());
        ++VMS_EXEC(g_run_depth); VMS_EXEC(g_active_stack) = stack; VMS_EXEC(g_can_suspend) = resumable;
        VMS_HEAP(g_root_stacks).push_back({stack,owner});
    }
    bool has_parent() const {
        for (size_t i=0;i+1<VMS_HEAP(g_root_stacks).size();++i) if (VMS_HEAP(g_root_stacks)[i].second == owner) return true;
        return false;
    }
    ~RunScope() { cpu_raster_boundary(m3g_raster_scope::Boundary::Return); VMS_HEAP(g_root_stacks).pop_back(); VMS_EXEC(g_active_stack) = prev; VMS_EXEC(g_can_suspend) = previous_can_suspend; if(!--VMS_EXEC(g_run_depth))VMS_HEAP(g_interpreter_gc).leave(); }
};
static int64_t thread_deadline(int64_t timeout) {
    int64_t now=monotonic_ms();
    return timeout > INT64_MAX-now ? INT64_MAX : now+timeout;
}
static void remove_waiter(JavaThreadContext& t) {
    auto found=VMS_EXEC(g_monitors).find(t.monitor);
    if(found==VMS_EXEC(g_monitors).end())return;
    auto& q=found->second.waiters;
    q.erase(std::remove(q.begin(),q.end(),&t),q.end());
}
#include "wait_trace.inc"
// These transitions revoke both the outstanding frame-wait receipt and the
// corresponding wake-to-draw estimate. Timeout alone has different semantics.
static void cancel_frame_wait_and_prep(JavaThreadContext& t) {
    speed_frame_wait_cancel_request(t);
    t.frame_prep.reset();
}
// Atomically leave the wait-set. Keep the original monitor and recursion
// depth until refresh_thread actually reacquires them.
static void begin_monitor_reacquire(JavaThreadContext& t,const char* reason,int actor,Monitor* notifying=nullptr) {
    // notify selects the current FIFO head. Timeout and signals withdraw a
    // specific thread, including any duplicate entries left by old snapshots.
    if(notifying) notifying->waiters.pop_front();
    else remove_waiter(t);
    t.state=ThreadState::Blocked; t.wake=0; t.wake_us=0;
    if(wait_trace_on)wait_trace_wake(t,reason,actor,false);
}
// Commit a sleep or join leaving its blocking state. Policies decide when a
// wake is due. Only an elapsed sleep earns its pacing and frame-prep credit.
enum class TimedWake { SleepDeadline, Vsync, Join, Signal };
static void complete_timed_block(JavaThreadContext& t, TimedWake cause, const char* reason, int actor) {
    t.dirty_flush_sleep={};
    if(t.counted_repaint_poll.method)speed_counted_repaint_woke(t,cause==TimedWake::SleepDeadline);
    if(t.serial_canvas_poll.method)speed_serial_canvas_woke(t,cause==TimedWake::SleepDeadline);
    if(t.paint_schedule.loop)speed_paint_schedule_woke(t,cause==TimedWake::SleepDeadline);
    if(t.forwarded_canvas_poll.run)forwarded_canvas_woke(t,cause==TimedWake::SleepDeadline);
    speed_sync_sleep_feedback_woke(t,cause==TimedWake::SleepDeadline);
    relay_end_wait(t,cause==TimedWake::SleepDeadline);
    const int64_t serial_due=serial_worker_end_wait(t);
    const int64_t movement_due=movement_sleep_owns_wake(t)?t.wake_us:0;
    if(movement_due&&cause==TimedWake::SleepDeadline) {
        t.sleep_paced=true;
        VMS_EXEC(g_speed_cut_us)+=t.wake*1000-movement_due;
    }
    t.movement_sleep={};
    const int64_t split_due=t.state==ThreadState::Sleeping&&t.long_frame_sleep.split_wake_us==t.wake_us?t.wake_us:0;
    if(t.long_frame_sleep.split_wake_us) {
        if(split_due&&cause==TimedWake::SleepDeadline&&
           (t.long_frame_sleep.pattern.repaint_deadline()||t.long_frame_sleep.pattern.scene_sleep()||
            t.long_frame_sleep.pattern.complement_sleep())) {
            if(t.long_frame_sleep.pattern.static_sync_deadline())static_sync_deadline_resume(t);
            t.long_frame_sleep.split_wake_us=0;
            t.sleep_paced=true;
            VMS_EXEC(g_speed_cut_us)+=t.wake*1000-split_due;
            if(t.long_frame_sleep.pattern.scene_sleep()||t.long_frame_sleep.pattern.static_sync_deadline()||
               (t.long_frame_sleep.pattern.nested_split_remainder()&&t.long_frame_sleep.elapsed_ms)||
               (t.long_frame_sleep.pattern.complement_sleep()&&
                (t.frames.empty()||t.frames.back().op_pc==44)))t.long_frame_sleep.reset();
        } else t.long_frame_sleep.reset();
    }
    const int64_t ack_due=speed_acknowledged_repaint_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t paired_due=speed_paired_frame_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t repeated_due=speed_repeat_frame_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t bracketed_due=bracketed_draw_sleep_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t board_due=speed_board_frame_gate_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t delegated_due=delegated_repaint_woke(t,cause==TimedWake::SleepDeadline);
    const int64_t nested_due=speed_nested_canvas_sleep_woke(t,cause==TimedWake::SleepDeadline);
    if (cause == TimedWake::SleepDeadline || cause == TimedWake::Vsync) {
        const int64_t paced_due=serial_due?serial_due:movement_due?movement_due:split_due?split_due:paired_due?paired_due:
            ack_due?ack_due:repeated_due?repeated_due:bracketed_due?bracketed_due:board_due?board_due:
            delegated_due?delegated_due:nested_due;
        t.sleep_sample_due=paced_due?paced_due/1000:t.wake;
    }
    t.dirty_paint_sleep={};
    t.sync_canvas_poll.wake_us=0;
    t.wake = 0;
    t.wake_us = 0;
    t.sleep_request = 0;
    t.join_target = 0;
    t.state = ThreadState::Runnable;
    if (cause == TimedWake::SleepDeadline) {
        speed_owned_clock_resume(t);
        t.frame_prep.woke(paint_clock_us());
    }
    if (wait_trace_on) wait_trace_wake(t, reason, actor, true);
    if (cause == TimedWake::SleepDeadline || cause == TimedWake::Join) diag_sleep_ready(t);
}
static void refresh_thread(JavaThreadContext& t) {
    if(t.timer.notified.loop)speed_timer_notify_refresh(t);
    counter_gate_refresh(t);
    serial_worker_refresh(t);
    relay_refresh(t);
    if(t.long_frame_sleep.split_wake_us)speed_split_frame_sleep_refresh(t);
    if(t.movement_sleep.wake_us)refresh_movement_sleep(t);
    speed_paired_frame_refresh(t);
    speed_repeat_frame_refresh(t);
    bracketed_draw_sleep_refresh(t);
    speed_acknowledged_repaint_refresh(t);
    speed_board_frame_gate_refresh(t);
    if(t.delegated_repaint_poll.phase==DelegatedRepaintPoll::Paced)delegated_repaint_refresh(t);
    if(t.nested_canvas_sleep.loop)speed_nested_canvas_sleep_refresh(t);
    if(t.sync_canvas_poll.wake_us)sync_canvas_poll_refresh(t);
    if(t.dirty_flush_sleep.consumer)dirty_flush_refresh(t);
    const bool sleeping=t.state==ThreadState::Sleeping;
    const int64_t sleep_host=sleeping&&t.wake_us?paint_clock_us():0;
    if(speed_clock_wait_owns_wake(t)&&sleep_host>=t.wake_us&&
       !speed_owned_clock_pending_valid(t,t.owned_clock_wait,sleep_host)){
        const auto& proof=t.owned_clock_wait;
        const char* reason=proof.rechecked_deadline?"rechecked_deadline_revoked":
            proof.carried_local_slot>=0?"carried_local_deadline_revoked":"midlet_deadline_revoked";
        speed_clock_wait_cancel(t);
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),sleep_host,t.wake,0,runtime_cause::Route::Unpaced);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime",reason,sleep_host,0);
    }
    int64_t now=monotonic_ms();
    if(t.state==ThreadState::Initializing && VMS_CL(g_classes)[t.init_wait].init_state!=1) {t.init_wait=-1;t.state=ThreadState::Runnable;}
    if(const char* reason=sleeping?dirty_paint_ready(t):nullptr) {
        const int64_t host=paint_clock_us();
        VMS_EXEC(g_speed_cut_us)+=std::max<int64_t>(0,t.wake*1000-host);
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),host,t.wake,host,runtime_cause::Route::Frame);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime",reason,host,0);
        complete_timed_block(t,TimedWake::SleepDeadline,reason,0);
        t.sleep_sample_due=host/1000;
        return;
    }
    if(sleeping && (t.wake_us ? sleep_host>=t.wake_us : now>=t.wake))
        complete_timed_block(t,TimedWake::SleepDeadline,"deadline",0);
    else if(sleeping && direct_handshake_calc_ready(t)) {
        const auto ready=paint_clock_us();
        g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),ready,t.wake,ready,runtime_cause::Route::Frame);
        if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","direct_presented_handshake",ready,0);
        complete_timed_block(t,TimedWake::SleepDeadline,"direct_presented_handshake",0);
    }
    if(t.state==ThreadState::Joining) {
        const bool ended=!thread_alive(t.join_target), expired=t.wake && now>=t.wake;
        if(ended || expired) {
            complete_timed_block(t,TimedWake::Join,ended?(expired?"ambiguous":"target_terminated"):"deadline",0);
        }
    }
    if(t.state==ThreadState::Waiting) {
        if(t.timer.replacement.original_wake_ms)speed_timer_refresh_replacement(t);
        if(t.timer.coalesced_original_wake_ms)speed_timer_refresh_coalesced_wait(t);
        if(t.wait_frame.paced&&(t.wait_frame.pattern.prior_sync||t.wait_frame.pattern.split_monitor||
           t.wait_frame.pattern.terminal_sync||t.wait_frame.pattern.visible_thread_slot>=0||
           t.wait_frame.pattern.async_canvas.valid()||t.wait_frame.pattern.async_helper.valid()||
           t.wait_frame.pattern.self_thread_monitor()||t.wait_frame.pattern.worker_receiver()||
           t.wait_frame.pattern.guarded_flush.valid()||t.wait_frame.pattern.forwarded_flush.valid()||t.wait_frame.pattern.nested_sync||
           t.wait_frame.pattern.delegated_sync()||t.wait_frame.pattern.staged.valid()))
            speed_recheck_owned_frame_wait(t);
        if(t.wake_us ? paint_clock_us()>=t.wake_us : t.wake && now>=t.wake) {
            t.wait_frame.timed_out=t.wait_frame.paced;
            if(t.wait_frame.awaiting_paint)speed_frame_wait_cancel_request(t);
            begin_monitor_reacquire(t,"deadline",0);
        }
    }
    if(t.state==ThreadState::Blocked) {
        auto& m=VMS_EXEC(g_monitors)[t.monitor];
        if(!m.owner || m.owner==&t) {
            if(t.reacquire) {
                m.owner=&t; m.depth=t.restore_depth;
                if(wait_trace_on)wait_trace_ready(t,"monitor_reacquired",paint_clock_us());
            }
            t.monitor=0; t.restore_depth=0; t.reacquire=false; t.state=ThreadState::Runnable;
            if(t.wait_frame.paced&&t.wait_frame.timed_out){
                t.frame_prep.woke(paint_clock_us());
                if(t.wait_frame.pattern.owned_submission()||t.wait_frame.pattern.wrapped.valid()||
                   t.wait_frame.pattern.async_canvas.valid()||t.wait_frame.pattern.async_helper.valid()||
                   t.wait_frame.pattern.async_elapsed||t.wait_frame.pattern.self_thread_monitor()||t.wait_frame.pattern.worker_receiver()||
                   t.wait_frame.pattern.forwarded_flush.valid()||t.wait_frame.pattern.nested_sync||
                   t.wait_frame.pattern.delegated_sync())t.sleep_paced=true;
            }
            t.wait_frame.paced=t.wait_frame.timed_out=false;
        } else if(t.wait_frame.paced) {
            cancel_frame_wait_and_prep(t);
        }
    }

}
static bool monitor_enter(int ref) {
    auto& t=current_context(); auto& m=VMS_EXEC(g_monitors)[ref];
    if (ref > 0 && size_t(ref) < VMS_HEAP(g_heap).size()) { VMS_HEAP(g_heap)[ref].fast_monitor = &m; g_monitors_hwm = VMS_EXEC(g_monitors).size(); }
    if(m.try_enter(t))return true;
    t.state=ThreadState::Blocked; t.monitor=ref; t.restore_depth=1; t.reacquire=false;
    return false;
}
// A worker can be pumped while a native event callback is sleeping or at an
// instruction budget. Entering its synchronous paint here can wait for a
// monitor owned by that suspended event (including locks inside collections).
// Leave the original serviceRepaints invoke pending until event delivery has
// returned or the request has been serviced. The event's own serviceRepaints
// keeps the MIDP synchronous exception.
static bool service_repaints_visible(int target){
    return target>0&&target==VMS_RS(g_current)&&target==VMS_RS(g_shown)&&
           !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_destroyed);
}
static bool service_repaints_pending(int target){return service_repaints_visible(target)&&VMS_RS(g_repaint);}
static bool service_repaints_wait_event(const Method* native,int target){
    auto* event=VMS_EXEC(g_exec_ctx).event_callback_owner;
    if(!event||event==&current_context()||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
       !service_repaints_pending(target)||!native||
       native->name!="serviceRepaints"||native->desc!="()V"||
       VMS_CL(g_classes)[native->class_id].name!="javax/microedition/lcdui/Canvas")return false;
    current_context().service_repaints_deferred=true;
    return true;
}
// In Starting, preserve a worker's exact pending invoke until a real
// depth-zero host paint completes. A new repaint requested by paint itself
// must not erase the receipt for the original request.
static bool service_repaints_wait_startup(const Method* native,int target){
    if(!startup_live()||!VMS_EXEC(g_can_suspend)||!service_repaints_pending(target)||!native||
       native->name!="serviceRepaints"||native->desc!="()V"||
       VMS_CL(g_classes)[native->class_id].name!="javax/microedition/lcdui/Canvas")return false;
    auto& t=current_context();if(t.startup_service_satisfied)return false;
    t.service_repaints_deferred=true;t.startup_service_canvas=target;
    t.startup_service_paint=VMS_EXEC(g_exec_ctx).startup.paint_completed+(VMS_RS(g_paint_depth)>0?1:0);
    t.startup_service_ticket=VMS_EXEC(g_exec_ctx).startup.screen_ticket;
    log_line("STARTUP service_worker_pending invoke_preserved=1 paint_receipt="+std::to_string(t.startup_service_paint));
    return true;
}
// A resumable worker must wait BEFORE entering a nonserializable native paint
// continuation when paint's first action necessarily acquires this Canvas.
// Otherwise a key callback sleeping with that lock pumps the worker, whose
// synchronous paint parks inside C++ waiting for the suspended ancestor.
// This is only admission: no monitor is acquired here, no repaint is consumed,
// and serviceRepaints still completes its paint before its caller proceeds.
static int service_repaints_wait_monitor(const Method* native,int target){
    if(!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||!service_repaints_pending(target)||
       !native||native->name!="serviceRepaints"||native->desc!="()V"||
       VMS_CL(g_classes)[native->class_id].name!="javax/microedition/lcdui/Canvas")return 0;
    auto locked=VMS_EXEC(g_monitors).find(target);
    if(locked==VMS_EXEC(g_monitors).end()||!locked->second.owner||locked->second.owner==&current_context())return 0;
    Method* paint=find_method(VMS_HEAP(g_heap)[target].cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||(paint->flags&0x0008))return 0;
    bool entry_lock=(paint->flags&0x0020)!=0;
    // javac's exact entry synchronized(this) prefix: aload_0, dup,
    // astore_<n> or astore n, monitorenter. Do not infer arbitrary locks.
    const auto& code=paint->code;
    if(!entry_lock&&code.size()>=4&&code[0]==42&&code[1]==89){
        if(code[2]>=75&&code[2]<=78)entry_lock=code[3]==194;
        else if(code[2]==58&&code.size()>=5)entry_lock=code[4]==194;
    }
    return entry_lock?target:0;
}
static void monitor_exit(int ref) {
    auto it=VMS_EXEC(g_monitors).find(ref);
    if(it==VMS_EXEC(g_monitors).end() || it->second.owner!=&current_context()) {
        throw_new("java/lang/IllegalMonitorStateException","monitor not owned"); return;
    }
    it->second.release_owned();
}
static void complete_class_initialization(Frame& fr, bool success, int exception) {
    if(fr.init_class<0)return;
    auto& c=VMS_CL(g_classes)[fr.init_class];c.init_state=success?2:3;c.init_owner=nullptr;c.init_error=exception;
    fr.init_class=-1;
}
static void release_frame_monitor(Frame& fr) {
    auto& t=current_context();
    if(t.sync_canvas_poll.method==fr.method)sync_canvas_poll_cancel(t);
    if(t.delegated_repaint_poll.loop==fr.method)delegated_repaint_cancel(t);
    if(t.forwarded_canvas_poll.run==fr.method&&!t.forwarded_canvas_poll.successor)t.forwarded_canvas_poll={};
    if(t.nested_canvas_sleep.loop==fr.method)speed_nested_canvas_sleep_cancel(t);
    if(t.local_sleep_gate.method==fr.method)speed_local_sleep_cancel(t);
    if(t.counter_gate.method==fr.method)counter_gate_cancel(t);
    if(t.wait_frame.method==fr.method||t.wait_frame.pattern.forwarded_flush.loop==fr.method)
        speed_frame_wait_cancel_request(t);
    if(t.compensated_sleep.method==fr.method)t.compensated_sleep.cancel();
    if(t.event_frame_sleep.method==fr.method)t.event_frame_sleep.cancel();
    if(t.cached_elapsed.method==fr.method)t.cached_elapsed.cancel();
    if(t.residual_sleep.method==fr.method)t.residual_sleep.cancel();
    if(t.rechecked_deadline.method==fr.method)t.rechecked_deadline.cancel();
    if(t.field_gate_anchor.method==fr.method)t.field_gate_anchor.reset();
    if(t.auto_fps.verified_gate_seen && t.auto_fps.gate_method==fr.method) {
        speed_invalidate_group(t);
    }
    if(fr.sync_acquired) {
        auto it=VMS_EXEC(g_monitors).find(fr.sync_monitor);
        if(it!=VMS_EXEC(g_monitors).end() && it->second.owner==&current_context()) {
            if(--it->second.depth==0)it->second.owner=nullptr;
        }
        fr.sync_acquired=false;
    }
}
static void update_thread_live() {
    VMS_EXEC(g_thread_live)=false;
    for(auto& t:VMS_EXEC(g_threads)) if(t.state!=ThreadState::Terminated) { VMS_EXEC(g_thread_live)=true; break; }
}
static void finish_thread(JavaThreadContext& t) {
    input_window_forget_thread(t);
    if(serial_worker_end_wait(t))t.wake_us=0;
    speed_local_sleep_cancel(t);
    if(t.nested_canvas_sleep.loop)speed_nested_canvas_sleep_cancel(t);
    startup_worker_terminated(t);
    cpu_raster_boundary(m3g_raster_scope::Boundary::Lifecycle);
    t.service_repaints_deferred=false;t.startup_service_canvas=0;t.startup_service_satisfied=false;
    diag_sleep_cancel(t,runtime_cause::CancelReason::Terminated);
    if(wait_trace_on)wait_trace_end(t,"cancel","thread_terminated");
    speed_timer_block(t);
    t.residual_sleep.reset();t.rechecked_deadline.reset();
    t.compensated_sleep.reset();t.cached_elapsed.reset();
    t.event_frame_sleep.reset();
    t.field_gate_anchor.reset();
    speed_frame_wait_cancel_request(t);t.wait_frame.reset();
    p1_thread_end(t);
    remove_waiter(t);
    for(auto& kv:VMS_EXEC(g_monitors)) if(kv.second.owner==&t) { kv.second.owner=nullptr;kv.second.depth=0; }
    speed_invalidate_group(t);
    t.frames.clear(); t.state=ThreadState::Terminated; t.monitor=t.join_target=0; t.wake=0;
    t.reacquire=t.interrupt_exception=false;
    set_thread_field(t.ref,"vmState","I",Value::of_i(2));
    update_thread_live();
}
static void deliver_interrupt() {
    auto& t=current_context();
    if(t.interrupt_exception && t.state==ThreadState::Runnable) {
        t.interrupt_exception=false; set_interrupted(current_thread_ref(),false);
        throw_new("java/lang/InterruptedException","interrupted");
    }
}
// A waiting thread must acquire its original monitor before a Java handler runs.
// The caller chooses which signal to deliver once the thread is runnable.
static bool wake_for_thread_signal(JavaThreadContext& t,runtime_cause::CancelReason signal) {
    t.owned_clock_wait.reset();
    t.timer.replacement={};
    sync_canvas_poll_cancel(t);
    t.forwarded_canvas_poll={};
    speed_local_sleep_cancel(t);
    if(t.nested_canvas_sleep.loop)speed_nested_canvas_sleep_cancel(t);
    diag_sleep_cancel(t,signal);
    cancel_frame_wait_and_prep(t);t.residual_sleep.cancel();
    t.compensated_sleep.cancel();speed_timer_block(t);t.event_frame_sleep.cancel();
    t.accumulated_sleep.cut=0;
    t.long_frame_sleep.reset();
    paired_frame_cancel(t);
    board_frame_gate_cancel(t);
    delegated_repaint_cancel(t);
    if(t.frame_sleep_bridge)speed_invalidate_group(t);
    const bool host=signal==runtime_cause::CancelReason::HostClose;
    const char* reason=host?"host_close":"interrupt";
    const int actor=wait_trace_on && !host ? (current_context().ref?current_context().ref:-1) : 0;
    if(t.state==ThreadState::Waiting) {
        begin_monitor_reacquire(t,reason,actor);
        return true;
    }
    if(t.state==ThreadState::Blocked && t.reacquire) {
        if(wait_trace_on)wait_trace_wake(t,reason,actor,false);
        return true;
    }
    if(t.state!=ThreadState::Sleeping && t.state!=ThreadState::Joining)return false;
    complete_timed_block(t,TimedWake::Signal,reason,actor);
    return true;
}
// The ordinary interpreter also uses the lifecycle and monitor predicates.
#include "cooperative_worker_idle.inc"
#if J2ME_COOPERATIVE_WORKER_IDLE_ENABLED
#if J2ME_RESOURCE_WORKER_IDLE_ENABLED
#include "resource_worker_idle.inc"
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
#include "audio_worker_idle.inc"
#endif
#if J2ME_OPT_INPUT_EDGE_IDLE60 || J2ME_OPT_HIDDEN_CANVAS_IDLE60 || J2ME_OPT_CANVAS_YIELD_DEADLINE60
#include "hidden_canvas_idle60.inc"
#endif
#if J2ME_OPT_CANVAS_YIELD_DEADLINE60 || J2ME_OPT_INPUT_EDGE_IDLE60
#include "canvas_static_fields.inc"
#endif
#if J2ME_OPT_INPUT_EDGE_IDLE60
#include "input_edge_idle60.inc"
#endif
#if J2ME_OPT_CANVAS_YIELD_DEADLINE60
#include "canvas_yield_deadline60.inc"
#endif
static bool worker_idle_outer() {
#if J2ME_RESOURCE_WORKER_IDLE_ENABLED
    if (resource_idle_outer()) return true;
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
    if (audio_idle_outer()) return true;
#endif
    return false;
}
static bool worker_idle60(const JavaThreadContext& t) {
#if J2ME_OPT_INPUT_EDGE_IDLE60
    if (input_edge_idle60(t)) return true;
#endif
#if J2ME_OPT_RESOURCE_WORKER_IDLE60
    if (resource_worker_idle60(t)) return true;
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
    if (audio_worker_idle60(t)) return true;
#endif
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60
    if (hidden_canvas_worker_idle60(t)) return true;
#endif
    return false;
}
#if J2ME_OPT_OFFLINE_CONNECT_RETRY60 || J2ME_OPT_LOADER_RETRY60
static int64_t bound_worker_retry_wake(int64_t due) {
    const auto bound_ms = [&](int64_t ms) {
        if (ms > 0 && ms <= INT64_MAX / 1000) due = std::min(due, ms * 1000);
    };
    bound_ms(VMS_RS(g_alert_deadline));
    for (const auto& t : VMS_EXEC(g_threads)) {
        if (t.state != ThreadState::Sleeping && t.state != ThreadState::Waiting && t.state != ThreadState::Joining) continue;
        if (t.wake_us > 0) due = std::min(due, t.wake_us);
        else bound_ms(t.wake);
    }
    return due;
}

#endif
#if J2ME_OPT_OFFLINE_CONNECT_RETRY60
#include "offline_connect_retry60.inc"
#endif
#if J2ME_OPT_LOADER_RETRY60
#include "loader_retry60.inc"
#endif
static bool pump_one_thread(uint64_t idle_turn, [[maybe_unused]] bool* audio_deferred) {
#else
static bool pump_one_thread() {
#endif
    cpu_raster_boundary(m3g_raster_scope::Boundary::Yield);
    if(r4::state.active&&r4::state.worker_phase&&r4::state.worker_left<=0)return false;
    refresh_thread(VMS_EXEC(g_main_thread));
    for(auto& t:VMS_EXEC(g_threads)) refresh_thread(t);
    if(VMS_EXEC(g_threads).empty()) {update_thread_live(); return false;}
    // Iterate stable list nodes directly. Nested pumps may append workers;
    // this invocation returns after running one, so no shared scratch list or
    // per-yield vector allocation is needed.
    const size_t count=VMS_EXEC(g_threads).size(), first=VMS_EXEC(g_round_robin)%count;
    auto cursor=VMS_EXEC(g_threads).begin();
    for(size_t n=0;n<first;++n)++cursor;
    for(size_t i=0;i<count;++i) {
        const size_t index=(first+i)%count;
        auto& t=*cursor;
        if(++cursor==VMS_EXEC(g_threads).end())cursor=VMS_EXEC(g_threads).begin();
        if(t.executing || t.state!=ThreadState::Runnable || !startup_worker_allowed(t))continue;
#if J2ME_OPT_OFFLINE_CONNECT_RETRY60
        if (t.offline_ready_us && offline_connect_dispatch_due(t, paint_clock_us()) > 0) continue;
        t.offline_ready_us = 0;
#endif
#if J2ME_OPT_LOADER_RETRY60
        if (t.loader_retry60.ready_us && loader_retry60_due(t, paint_clock_us())) continue;
        t.loader_retry60.ready_us = 0;
#endif
#if J2ME_OPT_INPUT_EDGE_IDLE60
        if (input_edge_idle60(t)) continue;
#endif
        if(t.service_repaints_deferred){
            if(t.startup_service_canvas){
                const auto& startup=VMS_EXEC(g_exec_ctx).startup;
                const bool visible=service_repaints_visible(t.startup_service_canvas)&&t.startup_service_ticket==startup.screen_ticket;
                if(visible&&startup.paint_completed<=t.startup_service_paint)continue;
                // A hidden target no longer has a synchronous wait. Re-enter
                // the original invoke without a paint receipt or queue change.
                t.startup_service_satisfied=visible;t.startup_service_canvas=0;
            }
            // A request may have been consumed by the event or the host. It
            // is complete only after paint returns; unrelated producers can
            // still run while that paint explicitly yields.
            const int target=t.frames.empty()||t.frames.back().stack.empty()?0:t.frames.back().stack.back().ref;
            if(VMS_RS(g_paint_depth)&&(target==VMS_EXEC(g_exec_ctx).active_paint_canvas||
               service_repaints_pending(target)))continue;
            auto* event=VMS_EXEC(g_exec_ctx).event_callback_owner;
            if(event&&event!=&t&&service_repaints_pending(target))continue;
            t.service_repaints_deferred=false;
        }
#if J2ME_RESOURCE_WORKER_IDLE_ENABLED
        if (idle_turn && t.resource_idle.last_turn == idle_turn && resource_idle_outer() && resource_worker_idle(t))
            continue;
        t.resource_idle.parked = false;
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
        if (idle_turn && t.audio_idle.last_turn == idle_turn && audio_worker_idle60(t)) continue;
        if (audio_deferred && audio_worker_is_idle(t) && !p7_pending_ends()) {
            *audio_deferred = true;
            continue;
        }
        t.audio_idle.parked = false;
#endif
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60
        if (hidden_canvas_worker_idle60(t)) continue;
        t.hidden_canvas_idle.parked = false;
#endif
        input_window_dispatch(t);
        diag_sleep_dispatch(t);
        if(t.sleep_sample_due) {VMS_EXEC(g_wake_stats).dispatched(t.sleep_sample_due,monotonic_ms());t.sleep_sample_due=0;}
        VMS_EXEC(g_round_robin)=(index+1)%count;
        const ExecutionContext::ThreadSlice saved_slice=VMS_EXEC(g_exec_ctx).save_slice();  // whole per-thread slice
        CityHostSpan city_host("worker",t.ref);
        ++VMS_EXEC(g_runtime_profile).pending.worker_turns;
        VMS_EXEC(g_exec_ctx).enter_thread(&t); t.executing=true; ++VMS_EXEC(g_pump_depth);
        Method* entry=nullptr;
        if(!t.begun) { entry=find_method(VMS_HEAP(g_heap)[t.ref].cls,"run","()V",true); if(!entry)die("thread has no run");t.begun=true;p1_event("worker run_enter ref=%d class=%s method=%s%s",t.ref,VMS_CL(g_classes)[entry->class_id].name.c_str(),entry->name.c_str(),entry->desc.c_str()); }
        if(entry){const int target=thread_field(t.ref,"target","Ljava/lang/Runnable;").ref;
            p1_event("worker target ref=%d target=%d target_class=%s",t.ref,target,target>0&&VMS_HEAP(g_heap)[target].cls>=0?VMS_CL(g_classes)[VMS_HEAP(g_heap)[target].cls].name.c_str():"-");}
        VMS_EXEC(g_resume_request)=true;
        run(entry,entry?std::vector<Value>{Value::of_ref(t.ref)}:std::vector<Value>{});
#if J2ME_RESOURCE_WORKER_IDLE_ENABLED
        if (t.resource_idle.parked) t.resource_idle.last_turn = idle_turn;
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
        if (t.audio_idle.parked) t.audio_idle.last_turn = idle_turn;
#endif
        if(t.frames.empty() && t.state!=ThreadState::Terminated)finish_thread(t);
        if(VMS_EXEC(g_yield))++VMS_EXEC(g_runtime_profile).pending.worker_yields;
        --VMS_EXEC(g_pump_depth); t.executing=false; VMS_EXEC(g_exec_ctx).restore_slice(saved_slice);
        update_thread_live();return true;
    }
    return false;
}
static void suspend_current(bool run_others) {
    if(VMS_RS(g_paint_depth))speed_sync_prefix_disrupt();
    cpu_raster_boundary(m3g_raster_scope::Boundary::Yield);
    CityWaitSpan city_wait;
    ++VMS_EXEC(g_runtime_profile).pending.worker_suspends;
    auto& t=current_context();
    if((t.state!=ThreadState::Sleeping||(!t.long_frame_sleep.awaiting&&!speed_original_frame_wait(t)))&&
       !(run_others&&t.state==ThreadState::Runnable&&static_sync_deadline_tail_yield(t)))
        t.long_frame_sleep.reset();
    if(t.state!=ThreadState::Sleeping&&!(run_others&&speed_local_yield_site(t)))speed_local_sleep_cancel(t);
    const auto& replacement=t.timer.replacement;
    const bool timer_wait=t.state==ThreadState::Waiting&&t.timer.queue_wait&&
        (t.monitor==t.timer.draw.queue||(replacement.original_wake_ms&&
         t.monitor==replacement.active.queue&&t.wake_us==replacement.ready_us));
    const bool timer_sleep=t.state==ThreadState::Sleeping&&t.timer.slept_prefix.prefix_sleep;
    if(t.state!=ThreadState::Runnable)t.residual_sleep.cancel();
    if(t.state!=ThreadState::Runnable)t.event_frame_sleep.cancel();
    t.timer.queue_wait=false;
    if(t.state!=ThreadState::Runnable&&!(t.state==ThreadState::Waiting&&(t.wait_frame.paced||t.wait_frame.awaiting_paint)))speed_frame_wait_cancel_request(t);
    if(t.state!=ThreadState::Runnable&&!timer_wait&&!timer_sleep)speed_timer_block(t);
    if(t.state!=ThreadState::Runnable && !(t.state==ThreadState::Sleeping && t.frame_sleep_bridge)) {speed_invalidate_group(t);}
    if(VMS_EXEC(g_can_suspend)) {VMS_EXEC(g_yield)=true;city_wait.end("yield");return;}
    if(r4::state.active)r4_abort("UNSUPPORTED_CALLBACK_BLOCK");
    // Native callbacks cannot serialize their C++ continuation. Keep that stack
    // parked while pumping other Java threads, and suppress GC until it returns.
    if(run_others)pump_one_thread();
    while(t.state!=ThreadState::Runnable && t.state!=ThreadState::Terminated) {
        city_wait.progress();
        refresh_thread(t);
        if(t.state==ThreadState::Runnable)break;
#if J2ME_OPT_AUDIO_WORKER_IDLE60
        // A running callSerially callback may block inside a real Thread.sleep.
        // Keep the callback on its original stack and skip only proven idle turns.
        bool audio_deferred = false;
        const bool serial_sleep = VMS_EXEC(g_run_depth) == 1 && !VMS_EXEC(g_pump_depth) &&
            VMS_EXEC(g_serial_calls).empty() && audio_idle_serial_sleep(t);
        const bool ran = pump_one_thread(0, serial_sleep ? &audio_deferred : nullptr);
#else
        const bool ran = pump_one_thread();
#endif
        if(!ran) {
#if J2ME_OPT_AUDIO_WORKER_IDLE60
            const int64_t delay_us = audio_deferred ? audio_idle_serial_delay_us(t) : 1000;
            if (!delay_us) continue;
#endif
            RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::NativeWait);
#if J2ME_OPT_AUDIO_WORKER_IDLE60
            { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::microseconds(delay_us)); }
#else
            { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
#endif
        }
    }
    if(t.state==ThreadState::Runnable)diag_sleep_dispatch(t);
    deliver_interrupt();
    city_wait.end(t.state==ThreadState::Terminated?"terminated":"resumed");
}
static int64_t next_thread_delay() {
    int64_t now=monotonic_ms(),delay=0;
    for(auto& t:VMS_EXEC(g_threads)) if(t.wake>now && (!delay || t.wake-now<delay))delay=t.wake-now;
    return delay;
}
// A literal sleep(0) on the proven ready edge still yields normally. Keep
// its pending drawing sample without granting timed-sleep bridge credit.
static bool retain_ready_gate(JavaThreadContext& t) {
    const auto& poll=t.poll_gate;
    const auto& learner=t.auto_fps;
    if(VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_game_clock_mode)!=60||r4::state.active||
       &t!=VMS_EXEC(g_speed_budget_owner)||&t!=VMS_EXEC(g_running_thread)||
       VMS_EXEC(g_active_stack)!=&t.frames||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
       VMS_EXEC(g_lifecycle_busy)||startup_state_blocked()||!VMS_EXEC(g_serial_calls).empty()||
       t.state!=ThreadState::Runnable||t.frames.empty()||t.frame_sleep_bridge||
       !poll.fresh_ready||!poll.certified||!learner.verified_gate_seen||!learner.verified_period_us||
       learner.gate_method!=poll.method||learner.gate_pc!=poll.pc||learner.gate_previous!=poll.previous_ms)
        return false;
    const auto& fr=t.frames.back();
    const int canvas=VMS_RS(g_current);
    if(!fr.method||fr.method!=poll.method||fr.pc!=fr.op_pc+3||fr.locals.empty()||fr.sync_acquired||
       fr.locals[0].ref!=canvas||canvas<=0||canvas!=VMS_RS(g_shown)||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas))||
       poll.pc<0||size_t(poll.pc)>=fr.method->quick.size())return false;
    const int index=fr.method->quick[poll.pc].time_gate-1;
    if(index<0||size_t(index)>=fr.method->time_gates.size())return false;
    const auto& gate=fr.method->time_gates[index];
    if(gate.ready_pc<0||gate.ready_pc+1!=fr.op_pc||learner.verified_period_us!=gate.millis*1000)return false;
    const auto* field=pacing_loaded_static_long(VMS_CL(g_classes)[fr.method->class_id],gate.static_field);
    if(!field||(field->flags&0x0040))return false;
    const auto& value=VMS_CL(g_classes)[field->owner].statics[field->slot];
    if(!value.is_long||value.l!=poll.previous_ms||
       !t.field_gate_anchor.owns(fr.method,gate,value.l,paint_clock_us(),t.owned_draws)||
       t.owned_draws-t.field_gate_anchor.draws!=1)return false;
    t.poll_gate.fresh_ready=false;
    return true;
}
static void thread_native(Method* method,Frame& fr) {
    auto arg=[&](int i){return i<(int)fr.locals.size()?fr.locals[i]:Value{};};
    auto ret=[&](Value v){fr.stack.push_back(v);};
    const auto& name=method->name;
    if(name=="currentThread") {ret(Value::of_ref(current_thread_ref()));return;}
    if(name=="activeCount") {int count=1;for(auto& t:VMS_EXEC(g_threads))if(t.state!=ThreadState::Terminated)++count;ret(Value::of_i(count));return;}
    if(name=="holdsLock") {
        int ref=arg(0).ref;if(!ref){throw_new("java/lang/NullPointerException","holdsLock");return;}
        auto it=VMS_EXEC(g_monitors).find(ref);ret(Value::of_i(it!=VMS_EXEC(g_monitors).end()&&it->second.owner==&current_context()));return;
    }
    if(name=="start") {
        int ref=arg(0).ref;
        if(thread_field(ref,"vmState","I").i!=0){throw_new("java/lang/IllegalThreadStateException","thread already started");return;}
#ifdef J2ME_TEST_STARTUP_THREAD_START_FAIL
        if(J2ME_TEST_STARTUP_THREAD_START_FAIL()){throw_new("java/lang/OutOfMemoryError","injected Java Thread.start bridge failure");return;}
#endif
        set_thread_field(ref,"vmState","I",Value::of_i(1));
        VMS_EXEC(g_threads).emplace_back();VMS_EXEC(g_threads).back().ref=ref;startup_capture_worker(VMS_EXEC(g_threads).back());VMS_EXEC(g_thread_live)=true;
#ifdef J2ME_TEST_STARTUP_CAPTURE_HOOK
        J2ME_TEST_STARTUP_CAPTURE_HOOK(VMS_EXEC(g_threads).back());
#endif
        p1_event("worker start ref=%d class=%s live_after=1",ref,VMS_CL(g_classes)[VMS_HEAP(g_heap)[ref].cls].name.c_str());return;
    }
    if(name=="isAlive") {ret(Value::of_i(thread_alive(arg(0).ref)));return;}
    if(name=="isInterrupted"||name=="interrupted") {
        int ref=name=="interrupted"?current_thread_ref():arg(0).ref;
        bool value=thread_interrupted(ref);if(name=="interrupted")set_interrupted(ref,false);ret(Value::of_i(value));return;
    }
    if(name=="interrupt") {
        int ref=arg(0).ref;auto* t=thread_context(ref);
        if(!t)return;
        if(wake_for_thread_signal(*t,runtime_cause::CancelReason::Interrupted))t->interrupt_exception=true;
        set_interrupted(ref,true);
        return;
    }
    if(name=="yield") {
        auto& t=current_context();const auto& s=t.wait_frame;
        if(!speed_local_yield_site(t))speed_local_sleep_cancel(t);
        speed_sync_prefix_disrupt();
        t.event_frame_sleep.cancel();
        const auto* stack=VMS_EXEC(g_active_stack);
        // This exact common-tail yield follows remainder wait or overtime;
        // it is not a repeated busy-poll yield. Keep all existing learner
        // evidence and all other methods/sites, including early-abort paths.
        const bool remainder_tail=s.pattern.branched&&s.pattern.yield_pc>=0&&stack&&stack->size()==s.depth&&!stack->empty()&&
            stack->back().method==s.method&&stack->back().op_pc==s.pattern.yield_pc&&
            !stack->back().locals.empty()&&stack->back().locals[0].ref==s.canvas&&
            s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&!VMS_RS(g_paint_depth);
        if(speed_period_us()&&!remainder_tail)t.auto_fps.cooperate();
        p125_spin_at_yield(t,VMS_EXEC(g_running_thread)!=nullptr); // 0.2.125 C4/C5: idle nap only
#if J2ME_OPT_CANVAS_YIELD_DEADLINE60
        canvas_yield_wait60(t);
#endif
        suspend_current(true);
#if J2ME_RESOURCE_WORKER_IDLE_ENABLED
        resource_worker_saw_yield(t);
#endif
#if J2ME_OPT_AUDIO_WORKER_IDLE60
        audio_worker_saw_yield(t);
#endif
        return;
    }
    if(name=="sleep" || name=="join") {
        speed_sync_prefix_disrupt();
        current_context().owned_clock_wait.reset();
        bool join=name=="join";int64_t ms=as_long(arg(join?1:0));const int64_t p84_req_ms=ms;
        const bool combat_paid=!join&&speed_controller_combat_sleep_paid(current_context(),ms);
        const bool shared_sleep_paid=!join&&(speed_prepaint_sleep_paid(current_context(),ms)||
            speed_postpaint_sleep_pair_paid(current_context(),ms));
        current_context().frame_prep.sleep_draws=0;
        speed_local_sleep_site(ms,join);
        if(join||ms<=0)current_context().event_frame_sleep.cancel();
        auto diagnostic_route=join?runtime_cause::Route::Join:ms>120?runtime_cause::Route::LongUnpaced:runtime_cause::Route::Unpaced;
        if(ms<0){throw_new("java/lang/IllegalArgumentException","negative timeout");return;}
        if(join&&!thread_alive(arg(0).ref))return;
        int ref=current_thread_ref();
        if(thread_interrupted(ref)){speed_repeat_frame_cancel(current_context());current_context().long_frame_sleep.reset();current_context().event_frame_sleep.cancel();current_context().frame_prep.reset();set_interrupted(ref,false);throw_new("java/lang/InterruptedException","interrupted");return;}
        auto& t=current_context();
        const bool paint_prefix_paid=!join&&speed_paint_prefix_delay_paid(ms);
#if J2ME_OPT_ZERO_SLEEP_DEADLINE60
        if (!join && ms == 0) zero_sleep_wait60(t);
#endif
        if(!join&&ms==0&&t.array_ack.request)speed_array_ack_sleep_handoff(t);
        const int64_t split_cycle=split_sleep_cycle_site(t,ms,join);
        const auto nested_site=speed_nested_canvas_sleep_site(t,ms,join);
        const bool nested_paid=nested_site==NestedCanvasSleepSite::Paid;
        const bool bracketed=!split_cycle&&!shared_sleep_paid&&nested_site==NestedCanvasSleepSite::Unmatched&&
            bracketed_draw_sleep_site(t,ms,join);
        const bool diagnostic_owned=t.frame_due_us!=0||split_cycle||shared_sleep_paid||nested_paid||bracketed||paint_prefix_paid;
        TimerFrameTask timer_prefix;
        const bool timer_sleep=!join&&timer_bind_prefix_sleep(t,ms,timer_prefix);
        if(!timer_sleep)speed_timer_block(t);
        if(join)t.frame_prep.reset();
        if(!join) {
            // A sleep within the current drawing owner's bounded frame cycle
            // closes a drawn group, not its timer proof. The next drawing
            // still needs fresh polling/ready evidence to retain the boost.
            const int period=speed_period_us();
            const bool bridge=period && ms>0 && ms<=120 && &t==VMS_EXEC(g_speed_budget_owner) &&
                t.auto_fps.verified_gate_seen && (counter_gate_bridge(t,ms) ||
                ((t.frame_due_us || t.frame_sleep_bridge) && t.frame_group_started_us>0 &&
                 paint_clock_us()-t.frame_group_started_us<=std::max<int64_t>(120000,int64_t(period)*4)));
            if(bridge) {
                t.frame_sleep_bridge=true;t.gate_recovery.reset();
                if(t.auto_fps.group_drawn){t.auto_fps.group_open=false;t.auto_fps.group_complete=true;}
            } else if(ms!=0||!retain_ready_gate(t))speed_invalidate_group(t);
        }
        if(!join && speed_period_us() && ms>=0 && ms<=7)t.auto_fps.cooperate();
        t.wake_us = 0;
        t.sleep_request = 0;
        bool repeated=false;
        if(paint_prefix_paid) {
            VMS_EXEC(g_speed_cut_us)+=ms*1000;
            ms=0;
            diagnostic_route=runtime_cause::Route::Frame;
        } else if(split_cycle) {
            t.wake_us=split_cycle;
            const int64_t left=split_cycle-paint_clock_us();
            ms=left>0?(left+999)/1000:0;
            diagnostic_route=runtime_cause::Route::Frame;
        } else if(nested_paid) {
            VMS_EXEC(g_speed_cut_us)+=ms*1000;
            ms=0;
            diagnostic_route=runtime_cause::Route::Frame;
        } else if(!join&&sync_canvas_poll_sleep(t,ms)) {
            if(t.sync_canvas_poll.wake_us)diagnostic_route=runtime_cause::Route::LocalSleepGate;
        } else if (!bracketed&&nested_site==NestedCanvasSleepSite::Unmatched&&!r4::state.active && !join && ms > 0) {
            const int64_t local=speed_local_sleep_wake_us(ms);
            const auto clock_wait=local?OwnedClockWait{}:speed_compound_sleep_prepare(ms);
            speed_compensated_sleep_begin(ms);
            const int64_t event=local?0:speed_event_frame_sleep_wake_us(ms);
            const int64_t checked=(local||event)?0:speed_rechecked_sleep_wake_us(ms);
            const int64_t cached=(local||event||checked)?0:speed_cached_elapsed_sleep_wake_us(ms);
            const int64_t residual=(local||event||checked||cached)?0:(ms<8?speed_residual_sleep_wake_us(ms):0);
            const int64_t relay=(local||event||checked||cached||residual)?0:relay_sleep_wake(ms);
            repeated=!relay&&!local&&!event&&!checked&&!cached&&!residual&&speed_repeat_frame_sleep_site(t,ms);
            const int64_t existing = relay?relay:local?local:event?event:checked?checked:cached?cached:residual?residual:repeated?0:speed_frame_wake_us(ms);
            const int64_t counter=(existing||repeated)?0:counter_gate_sleep_wake_us(ms);
            const int64_t due=existing?existing:counter?counter:(combat_paid||shared_sleep_paid)?-1:0;
            // Only the original one-credit frame route may arm repayment.
            // Other timing protocols retain their existing clock contracts.
            if(clock_wait.active&&existing>0&&!relay&&!event&&!checked&&!cached&&!residual&&
               double(std::max<int64_t>(0,due-paint_clock_us()))*clock_wait.scale<double(ms)*1000.0){
                t.owned_clock_wait=clock_wait;t.owned_clock_wait.wake_due_us=due;
            }
            if(local)diagnostic_route=runtime_cause::Route::LocalSleepGate;
            else if(event)diagnostic_route=runtime_cause::Route::EventFrame;
            else if(checked)diagnostic_route=runtime_cause::Route::Checked;
            else if(cached)diagnostic_route=runtime_cause::Route::Cached;
            else if(residual)diagnostic_route=runtime_cause::Route::Residual;
            else if(counter)diagnostic_route=runtime_cause::Route::CounterPeriod;
            else if(due)diagnostic_route=runtime_cause::Route::Frame;
            if (due < 0) {
                // The normal paint entry still enforces the cap after a cooperative yield.
                if(shared_sleep_paid)VMS_EXEC(g_speed_cut_us)+=ms*1000;
                ms = 0;
            }
            else if (due > 0) {
                t.wake_us = due;
                const int64_t left = due - paint_clock_us();
                ms = left > 0 ? (left + 999) / 1000 : 0;
                if (ms < 1 && left > 0) ms = 1;
            } else if (!speed_period_us() && ms >= 8 && ms <= 20) t.sleep_request = (int)ms;
        }
        if(!join)speed_compensated_sleep_retimed(p84_req_ms,ms);
        if(timer_sleep) {
            const int64_t frame_limit_ms=(speed_period_us()+999)/1000;
            if(ms>0&&ms<=frame_limit_ms&&t.wake_us>0&&t.sleep_paced) {
                timer_prefix.requested_us=paint_clock_us();
                t.timer.slept_prefix=timer_prefix;
            } else speed_timer_block(t);
        }
        if(!join)p84_note_sleep(p84_req_ms,ms); // P8.4: post-restore sleep log (log only)
        const bool deferred_deadline=t.owned_clock_wait.preserves_deadline()||
            (t.movement_sleep.wake_us>0&&t.movement_sleep.wake_us==t.wake_us);
        t.wake=join&&ms==0?0:thread_deadline(deferred_deadline?p84_req_ms:ms);
        t.state=join?ThreadState::Joining:((ms||deferred_deadline)?ThreadState::Sleeping:ThreadState::Runnable);
        t.join_target=join?arg(0).ref:0;
        diag_sleep_start(t,p84_req_ms,ms,r4::state.active?runtime_cause::Route::Virtual:diagnostic_route,diagnostic_owned);
        if(wait_trace_on) {
            wait_trace_begin(t,join?"join":"sleep",p84_req_ms,ms,runtime_cause::route_name(diagnostic_route));
            if(t.state==ThreadState::Runnable)wait_trace_wake(t,"immediate",0,true);
        }
        speed_long_frame_sleep(p84_req_ms,join);
        serial_worker_sleep(t,p84_req_ms,join);
        relay_sleep_committed(t,p84_req_ms,join);
        dirty_paint_sleep(t,p84_req_ms,join);
        speed_paired_frame_sleep(t,p84_req_ms,join);
        speed_board_frame_gate_sleep(t,p84_req_ms,join);
        dirty_flush_sleep_committed(t,p84_req_ms,join);
        delegated_repaint_sleep(t,p84_req_ms,join);
        speed_repeat_frame_sleep(t,repeated);
        bracketed_draw_sleep_commit(t,bracketed);
        if(t.state==ThreadState::Runnable&&(t.owned_clock_wait.local_anchor>=0||t.owned_clock_wait.step_active_slot>=0)){
            speed_owned_clock_resume(t);t.frame_prep.woke(paint_clock_us());
        }
        auto* receipt=VMS_EXEC(g_exec_ctx).paint_bracket_sleep;
        const auto* stack=VMS_EXEC(g_active_stack);
        const bool bracket=receipt&&receipt->owner==&t&&!join&&ms==5&&p84_req_ms==5&&!t.wake_us&&!VMS_EXEC(g_can_suspend)&&
            VMS_RS(g_paint_depth)==1&&stack&&stack->size()==1&&stack->back().method==receipt->paint&&
            receipt->expects(stack->back().op_pc);
        const int site=bracket?stack->back().op_pc:-1;
        const int64_t began=bracket?paint_clock_us():0;
        if(!join && (t.wake_us>0 || diagnostic_route==runtime_cause::Route::Frame))
            input_window_sleep(t,p84_req_ms,diagnostic_owned);
        suspend_current(ms==0&&!deferred_deadline&&!paint_prefix_paid);
        if(bracket&&receipt==VMS_EXEC(g_exec_ctx).paint_bracket_sleep&&stack==VMS_EXEC(g_active_stack)&&
           stack->size()==1&&stack->back().method==receipt->paint&&stack->back().pc==site+3&&
           !VMS_EXEC(g_thrown)&&t.state==ThreadState::Runnable&&paint_clock_us()-began>=3500)
            ++receipt->count;
        return;
    }
    die("native Thread."+name);
}
static void object_monitor_native(Method* method,Frame& fr) {
    int ref=fr.locals[0].ref;auto& t=current_context();
    if(method->name=="wait"&&t.repeated_frame_sleep.sync.valid())speed_repeat_frame_cancel(t);
    int64_t timeout=method->name=="wait"?as_long(fr.locals[1]):0;
    if(timeout<0){throw_new("java/lang/IllegalArgumentException","negative wait");return;}
    auto it=VMS_EXEC(g_monitors).find(ref);
    if(it==VMS_EXEC(g_monitors).end()||it->second.owner!=&t){throw_new("java/lang/IllegalMonitorStateException","monitor not owned");return;}
    auto& m=it->second;
    if(method->name!="wait") {
        const bool one=method->name=="notify";
        if(t.timer.notified.paced&&(!one||m.waiters.size()!=1))speed_timer_block(t);
        while(!m.waiters.empty()) {
            auto* waiter=m.waiters.front();
            if(waiter->state!=ThreadState::Waiting||waiter->monitor!=ref){
                if(t.timer.notified.paced)speed_timer_block(t);
                m.waiters.pop_front();continue;
            }
            if(one&&m.waiters.size()==1)speed_timer_notify_capture(t,*waiter,ref);
            cancel_frame_wait_and_prep(*waiter);
            begin_monitor_reacquire(*waiter,one?"notify":"notify_all",t.ref?t.ref:-1,&m);
            if(one)break;
        }
        return;
    }
    int self=current_thread_ref();
    t.event_frame_sleep.cancel();
    if(thread_interrupted(self)){cancel_frame_wait_and_prep(t);set_interrupted(self,false);throw_new("java/lang/InterruptedException","interrupted");return;}
    const auto requested=timeout;
    t.wake_us=0;
    if(timeout)timeout=speed_timer_wait_ms(ref,timeout,t);
    else speed_timer_block(t);
    if(timeout&&!t.timer.queue_wait) {
        const int64_t due=speed_frame_wait_wake_us(ref,timeout,t);
        if(due>0) {
            if(t.wait_frame.pattern.restore_original_wait())t.wait_frame.original_wake=thread_deadline(requested);
            t.wake_us=due;
            timeout=std::max<int64_t>(1,(due-paint_clock_us()+999)/1000);
        }
    }
    if(!t.wait_frame.paced){t.frame_prep.reset();if(!t.wait_frame.awaiting_paint)speed_frame_wait_cancel_request(t);}
    t.monitor=ref;t.restore_depth=m.depth;t.reacquire=true;
    t.state=ThreadState::Waiting;t.wake=timeout?thread_deadline(timeout):0;
    m.owner=nullptr;m.depth=0;m.waiters.push_back(&t);
    if(wait_trace_on)wait_trace_begin(t,"wait",requested,timeout,t.wait_frame.paced?"frame_wait":
                                      t.timer.queue_wait?"timer_queue_wait":"object_wait");
    suspend_current();
}
