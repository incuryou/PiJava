// 0.2.125 P7 accounting counters (see startup_queue_input).
namespace p125in { inline uint64_t requested=0,queued_unshown=0,delivered=0,handed_over=0; inline bool handover_logged=false; }
static bool startup_pump_cleanup_release();
static void release_game_keys();
static bool startup_queue_input(int,bool);
static void startup_pump_input();
static void startup_drain_flushes();
static bool startup_resume_pending();
static void startup_outer_turn();
static void startup_advance_turn();
// One VM owner only. Native calls publish requests; reconciliation never runs
// on a parked Java/native stack. No cross-thread VM access or forced abandon.
static StartupRuntime& startup_runtime(){return VMS_EXEC(g_exec_ctx).startup;}
static void startup_log(const startup_compat::Transition& t){
    const auto& s=t.state;
    static const char* phases[]={"None","Creating","Starting","Succeeded","Paused","StopPending","Failed","Destroyed"};
    log_line("STARTUP schema=1 launch_generation="+std::to_string(s.token.launch)+" attempt="+std::to_string(s.token.attempt)+
        " policy=explicit_compat phase="+std::string(phases[int(s.phase)])+" terminal_reason="+std::to_string(int(s.terminal_reason))+" event="+std::to_string(int(t.log.event))+
        " disposition="+std::to_string(int(t.disposition))+" time_us="+std::to_string(paint_clock_us())+
        " callback_completed="+std::to_string(s.callback_completed)+" outcome="+std::to_string(s.completion_outcome)+
        " exit_requested="+std::to_string(s.exit_requested||s.self_destroy_requested)+" exit_completed="+std::to_string(s.exit_completed));
}
static startup_compat::Transition startup_event(startup_compat::EventKind kind){
    auto& r=startup_runtime();auto t=startup_compat::startup_reduce(r.state,{kind,r.state.token});r.state=t.state;startup_log(t);return t;
}
static bool startup_live(){const auto& s=startup_runtime().state;return s.policy==startup_compat::StartupPolicy::ExplicitCompat && (s.phase==startup_compat::Phase::Creating||s.phase==startup_compat::Phase::Starting);}
static bool startup_state_blocked(){const auto& s=startup_runtime().state;return startup_live()||s.phase==startup_compat::Phase::StopPending||s.cleanup_pending||
    (s.phase!=startup_compat::Phase::Destroyed&&(s.exit_requested||s.self_destroy_requested));}
static bool startup_worker_allowed(const JavaThreadContext& t){
    const auto& r=startup_runtime();
    const auto& s=r.state;
    if(s.policy!=startup_compat::StartupPolicy::ExplicitCompat)return true;
    if(t.startup_capture_pending)return false;
    if(t.startup_launch!=s.token.launch)return false;
    // destroyApp may join a game thread or wait for its cleanup flag. The
    // synchronous callback pumps these peers on the same VM owner.
    if(s.phase==startup_compat::Phase::StopPending && r.in_destroy_callback)return !t.startup_role;
    if(s.phase==startup_compat::Phase::None)return true; // MIDlet constructor children must be able to satisfy join
    if(s.phase==startup_compat::Phase::Creating)return !t.startup_role&&!s.host_frozen;
    if(s.phase==startup_compat::Phase::Starting)return !s.host_frozen;
    return s.phase==startup_compat::Phase::Succeeded&&!s.host_frozen;
}
static void startup_capture_worker(JavaThreadContext& t){
    auto& r=startup_runtime();t.startup_launch=r.state.token.launch;
    if(!r.capture)return;
    t.startup_capture_pending=true;
    ++r.captured; // Any unexpected start in the capture scope invalidates admission.
    auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->empty()||stack->back().method!=r.helper)return;
    if(VMS_HEAP(g_heap)[t.ref].cls<0)return;
    const auto& tc=VMS_CL(g_classes)[VMS_HEAP(g_heap)[t.ref].cls];
    if(tc.name!="java/lang/Thread"||!tc.trusted_startup_api)return;
    const int target=thread_field(t.ref,"target","Ljava/lang/Runnable;").ref;
    if(target<=0||size_t(target)>=VMS_HEAP(g_heap).size())return;
    const int cid=VMS_HEAP(g_heap)[target].cls;if(cid<0)return;
    const auto& task=VMS_CL(g_classes)[cid];
    if(task.name!="javax/microedition/midlet/MIDlet$StartTask"||!task.trusted_startup_api)return;
    const auto* owner=find_field(cid,"owner","Ljavax/microedition/midlet/MIDlet;");
    if(!owner||VMS_HEAP(g_heap)[target].fields[owner->slot].ref!=r.midlet)return;
    t.startup_role=true;t.startup_attempt=r.state.token.attempt;r.worker=t.ref;
}
static void startup_worker_terminated(JavaThreadContext& t){
    auto& r=startup_runtime();
    if(!t.startup_role || t.startup_launch!=r.state.token.launch || t.startup_attempt!=r.state.token.attempt)return;
    startup_compat::StartupEvent e{startup_compat::EventKind::WorkerTerminated,{t.startup_launch,t.startup_attempt}};e.worker_id=uint64_t(t.ref);
    auto tr=startup_compat::startup_reduce(r.state,e);r.state=tr.state;startup_log(tr);
}
static bool startup_native_request(const std::string& name,int midlet,int outcome){
    auto& r=startup_runtime();
    if(r.state.policy!=startup_compat::StartupPolicy::ExplicitCompat)return false;
    if(name=="__vmStartCompleted"){
#ifdef J2ME_TEST_STARTUP_COMPLETION_DROP
        if(J2ME_TEST_STARTUP_COMPLETION_DROP())return true;
#endif
        // Identity before refs: an old/ordinary worker cannot publish completion.
        const auto& t=current_context();
        if(!t.startup_role||t.startup_launch!=r.state.token.launch||t.startup_attempt!=r.state.token.attempt){log_line("STARTUP rejected_completion reason=worker_identity");return true;}
        if(midlet!=r.midlet||t.ref!=r.worker){log_line("STARTUP rejected_completion reason=owner_identity");return true;}
        startup_compat::StartupEvent e{startup_compat::EventKind::PublishCompletion,{t.startup_launch,t.startup_attempt}};e.worker_id=uint64_t(t.ref);e.outcome=outcome;
        auto tr=startup_compat::startup_reduce(r.state,e);r.state=tr.state;startup_log(tr);return true;
    }
    if(midlet!=r.midlet||current_context().startup_launch!=r.state.token.launch){log_line("STARTUP rejected_request reason=launch_identity");return true;}
    if(r.state.phase==startup_compat::Phase::Paused&&r.state.retry_requires_explicit&&name=="resumeRequest"){startup_event(startup_compat::EventKind::RequestResume);return true;}
    if(r.state.phase==startup_compat::Phase::Creating&&name=="notifyPaused"){r.creating_self_pause=true;return true;}
    if(r.state.phase==startup_compat::Phase::Succeeded&&name=="notifyPaused"){r.pause_notify=true;startup_event(startup_compat::EventKind::HostPause);return true;}
    if(!startup_live())return false;
    if(midlet!=r.midlet||current_context().startup_launch!=r.state.token.launch)return true;
    if(name=="notifyPaused")startup_event(startup_compat::EventKind::SelfPause);
    else if(name=="notifyDestroyed")startup_event(startup_compat::EventKind::SelfDestroy);
    else if(name=="resumeRequest")startup_event(startup_compat::EventKind::RequestResume);
    else return false;
    return true;
}
static void startup_begin_explicit(){
    using namespace startup_compat;
    auto& r=startup_runtime();auto tr=startup_event(EventKind::BeginAttempt);
    if(tr.action!=Action::EnqueueWrapper)return;
    // Do not let a previous host pause mislabel a later application pause.
    r.pause_host=false;
    r.host_close_signal_delivered=false;
    r.midlet=VMS_EXEC(g_midlet);r.worker=0;r.captured=0;r.enqueue_fault=false;r.inputs.clear();r.last_input_us=0;p125in::requested=p125in::queued_unshown=p125in::delivered=p125in::handed_over=0;p125in::handover_logged=false;
    r.constructor_prompt={};
    VMS_EXEC(g_main_thread).startup_launch=r.state.token.launch;
    const int base=load_class_file("javax/microedition/midlet/MIDlet",false);
    const int task=load_class_file("javax/microedition/midlet/MIDlet$StartTask",false);
    const int thread=load_class_file("java/lang/Thread",false);
    r.helper=base>=0?find_method(base,"__vmStartAsync","()V",false):nullptr;
#ifdef J2ME_TEST_STARTUP_HELPER_VALIDATE
    J2ME_TEST_STARTUP_HELPER_VALIDATE(r);
#endif
    if(base<0||task<0||thread<0||!r.helper||!VMS_CL(g_classes)[base].trusted_startup_api||!VMS_CL(g_classes)[task].trusted_startup_api||!VMS_CL(g_classes)[thread].trusted_startup_api){startup_event(EventKind::CreationFailed);return;}
    VMS_PLAT(g_host_paused)=false;speed_pause_clock(false);audio_suspend(true);
    r.capture=true;run(r.helper,{Value::of_ref(r.midlet)});r.capture=false;
    StartupEvent e{EventKind::EnqueueSucceeded,r.state.token};
    e.helper_returned=!r.enqueue_fault;e.worker_count=r.captured;e.identity_verified=r.worker!=0;e.worker_id=uint64_t(r.worker);
    if(!e.helper_returned){startup_event(EventKind::CreationFailed);return;}
    tr=startup_reduce(r.state,e);r.state=tr.state;startup_log(tr);
    if(r.state.phase==Phase::Starting){
        if(r.creating_self_pause||VMS_EXEC(g_notify_paused)){r.creating_self_pause=false;VMS_EXEC(g_notify_paused)=false;startup_event(EventKind::SelfPause);}
        if(VMS_EXEC(g_midlet_resume)){VMS_EXEC(g_midlet_resume)=false;startup_event(EventKind::RequestResume);}
        if(auto* worker=thread_context(r.worker))worker->startup_capture_pending=false;
#ifdef J2ME_TEST_STARTUP_ADMITTED_HOOK
        J2ME_TEST_STARTUP_ADMITTED_HOOK(r);
#endif
    }
    log_line("STARTUP launch_enqueued="+std::to_string(r.state.phase==Phase::Starting)+" callback_completed=0 warning=experimental_early_UI_outer_initialization_not_proven safe_force_cancel_supported=0");
}
// Called only at the outer owner boundary, after render and native jobs drain.
// Throw on the admitted Java stack. Its handlers, finally blocks and real
// StartTask completion still control whether destruction can proceed.
static void startup_signal_host_close(StartupRuntime& r) {
    auto* worker=thread_context(r.worker);
    if(!worker || !worker->startup_role || worker->executing || worker->unhandled ||
       worker->interrupt_exception || worker->frames.empty() ||
       worker->startup_launch!=r.state.token.launch || worker->startup_attempt!=r.state.token.attempt ||
       uint64_t(worker->ref)!=r.state.worker_id || r.state.host_frozen || VMS_PLAT(g_host_paused))return;
    if(r.midlet<=0 || size_t(r.midlet)>=VMS_HEAP(g_heap).size())return;
    const auto* start=find_method(VMS_HEAP(g_heap)[r.midlet].cls,"startApp","()V",true);
    if(!start)return;
    const auto in_start=std::any_of(worker->frames.begin(),worker->frames.end(),[&](const Frame& f){
        return f.method==start && !f.locals.empty() && f.locals[0].ref==r.midlet;
    });
    if(!in_start || worker->state==ThreadState::Initializing)return;
    if(worker->state==ThreadState::Waiting || (worker->state==ThreadState::Blocked && worker->reacquire)) {
        const auto held=VMS_EXEC(g_monitors).find(worker->monitor);
        if(held!=VMS_EXEC(g_monitors).end() && held->second.owner && held->second.owner!=worker)return;
    }
    const bool interrupted_wait=wake_for_thread_signal(*worker,runtime_cause::CancelReason::HostClose);
    const bool at_invoke=worker->service_repaints_deferred || interrupted_wait;
    if(worker->state==ThreadState::Blocked)refresh_thread(*worker);
    if(worker->state!=ThreadState::Runnable)return;
    r.host_close_signal_delivered=true;
    worker->service_repaints_deferred=false;
    worker->startup_service_canvas=0;worker->startup_service_satisfied=false;
    auto& top=worker->frames.back();
    if(!at_invoke && top.pc>=0 && size_t(top.pc)<top.method->code.size())top.op_pc=top.pc;
    auto& exec=VMS_EXEC(g_exec_ctx);
    const auto saved=exec.save_slice();
    exec.enter_thread(worker);worker->executing=true;++VMS_EXEC(g_pump_depth);
    if(wait_trace_on)wait_trace_end(*worker,"dispatch","host_close_delivery");
    {
        RunScope scope(&worker->frames,true);
        log_line("STARTUP host_close_signal=java/lang/Error delivered=1 worker="+std::to_string(worker->ref));
        throw_new("java/lang/Error","Host requested MIDlet close");
        if(worker->unhandled) {
            const int exception=worker->unhandled;worker->unhandled=0;
            report_uncaught(exception);
        }
    }
    --VMS_EXEC(g_pump_depth);worker->executing=false;exec.restore_slice(saved);
}
static void startup_reconcile(){
    using namespace startup_compat;
    auto& r=startup_runtime();const auto& s=r.state;
    if(s.policy!=StartupPolicy::ExplicitCompat||r.delegating)return;
    const bool signal_close=s.phase==Phase::Starting && s.worker_admitted && s.exit_requested &&
        !s.self_destroy_requested && !s.completion_pending && !s.worker_fault_pending && !r.host_close_signal_delivered;
    if(!(signal_close||s.completion_pending||s.worker_fault_pending||s.cleanup_pending||s.host_pause_requested||((s.exit_requested||s.self_destroy_requested)&&s.callback_completed)))return;
    if(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||VMS_EXEC(g_exec_ctx).native_call_depth||VMS_EXEC(g_exec_ctx).event_callback_owner||!VMS_HEAP(g_root_stacks).empty()||jit236::active_code_calls())return;
    for(const auto& t:VMS_EXEC(g_threads))if(t.executing)return;
    if(!host_render_lifecycle::barrier())return;
    native_prep_runtime::Pause prep_pause;p7::pool().drain();
    if(signal_close){startup_signal_host_close(r);return;}
    const bool first_completion=s.completion_pending&&!s.completion_consumed;
    const bool was_destroyed=s.phase==Phase::Destroyed;
    StartupEvent e{EventKind::Reconcile,s.token};e.boundary={true,0,0,0,true,true,true,true};
    auto tr=startup_reduce(r.state,e);r.state=tr.state;
    // The reducer returns a matching Destroyed token unchanged as Duplicate.
    // Quiet only this periodic no-action receipt, never other event diagnostics.
    if(!(was_destroyed&&tr.state.phase==Phase::Destroyed&&tr.disposition==Disposition::Duplicate&&tr.action==Action::None))startup_log(tr);
    if(first_completion&&tr.state.completion_consumed&&tr.state.completion_outcome>=0){
        VMS_DIAG(g_p1).start_outcome=tr.state.completion_outcome;
        p1_event("startApp complete async=1 explicit_compat=1 attempt=%llu outcome=%d",(unsigned long long)tr.state.token.attempt,tr.state.completion_outcome);
    }
    if(tr.action==Action::EnterActive){VMS_EXEC(g_midlet_state)=MidletState::Active;VMS_EXEC(g_farm_startup).resume(monotonic_ms());audio_suspend(r.state.host_frozen||VMS_PLAT(g_host_paused));VMS_RS(g_repaint)=true;}
    else if(tr.action==Action::ParkSuite){if(r.state.resume_requested)r.resume_after_turn=r.host_turn+1;r.inputs.clear();release_game_keys();VMS_EXEC(g_midlet_state)=MidletState::Paused;VMS_PLAT(g_key_states)=0;audio_suspend(true);}
    else if(tr.action==Action::DelegatePause){
        r.inputs.clear();r.delegating=true;
        if(r.pause_notify){
            r.pause_notify=false;VMS_EXEC(g_notify_paused)=true;
            // The original host notifyPaused handler performs the existing
            // visibility/key/audio transition, without calling pauseApp.
        }else lifecycle_pause(r.pause_host);
        r.delegating=false;
    }
    else if(tr.action==Action::CleanupHostDestroy||tr.action==Action::CleanupNotifyOnly||tr.action==Action::CleanupFailure){
        // Existing destroy/stop drains again before reclaiming. Never call here
        // until real callback termination (or a worker never admitted) is proven.
        const StartupState cleanup=tr.state;
        r.delegating=true;lifecycle_destroy(tr.action!=Action::CleanupHostDestroy);
        // stop_thread cleared all transient refs. A tombstone keeps only value
        // diagnostics; no old generation is admitted or dereferenced again.
        StartupEvent ack{EventKind::CleanupResult,cleanup.token};ack.cleanup_sequence=cleanup.cleanup_sequence;
        ack.cleanup_succeeded=VMS_EXEC(g_midlet_state)==MidletState::Destroyed&&VMS_EXEC(g_threads).empty()&&
            VMS_EXEC(g_run_depth)==0&&VMS_EXEC(g_pump_depth)==0&&VMS_RS(g_paint_depth)==0&&
            VMS_HEAP(g_root_stacks).empty()&&!jit236::active_code_calls()&&host_render_lifecycle::barrier();
        if(ack.cleanup_succeeded)ack.boundary={true,0,0,0,true,true,true,true};
        auto receipt=startup_reduce(cleanup,ack);
        r.state=receipt.state;r.delegating=false;startup_log(receipt);
    }
}
static bool startup_worker_holds_monitor(const JavaThreadContext& worker){
    for(const auto& monitor:VMS_EXEC(g_monitors))
        if(monitor.second.owner==&worker&&monitor.second.depth>0)return true;
    return false;
}
// A Canvas can publish itself at the end of construction, then call its own
// prompt loop while waiting for input. Record this exact call site at
// Display.setCurrent, while its constructor is still the current frame.
static const Method* startup_terminal_entry(const Frame& ctor,int canvas){
    const auto* method=ctor.method;
    const int cid=VMS_HEAP(g_heap)[canvas].cls;
    if(!method||method->class_id!=cid||cid<0||method->name!="<init>"||
       (method->flags&0x0020)||ctor.locals.empty()||ctor.locals[0].ref!=canvas)return nullptr;
    const auto& code=method->code;
    const int pc=ctor.pc;
    if(pc<0||size_t(pc)+5!=code.size()||
       code[pc]!=42||code[pc+1]!=182||code[pc+4]!=177)return nullptr; // aload_0; invokevirtual; return
    for(const auto& handler:method->handlers)
        if(handler.start<=pc+1&&pc+1<handler.end)return nullptr;
    const auto& owner=VMS_CL(g_classes)[cid];
    const int cp=ru16(&code[pc+2]);
    std::string declaring_class,name,desc;
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10||
       !pacing_resolve_member(owner,cp,declaring_class,name,desc)||declaring_class!=owner.name||desc!="()V"||
       name=="<init>"||name=="<clinit>")return nullptr;
    const auto* entry=find_method(cid,name,desc,false);
    return entry&&entry->class_id==cid&&!entry->native&&!(entry->flags&(0x0008|0x0020|0x0400))?entry:nullptr;
}
// Certify only a leading boolean-guarded repaint/serviceRepaints/sleep loop.
// A one-shot splash can precede it. The only allowed splash transition clears
// its own guard, between the parked splash and prompt (never at a UI grant).
static StartupRuntime::ConstructorPrompt startup_prove_prompt(const Method& entry){
    using namespace pure_wait_detail;
    const auto& code=entry.code;
    if(code.empty()||code.size()>4096)return {};
    const int size=int(code.size());
    const auto& clazz=VMS_CL(g_classes)[entry.class_id];
    const auto thread=VMS_CL(g_class_index).find("java/lang/Thread");
    if(thread==VMS_CL(g_class_index).end()||!VMS_CL(g_classes)[thread->second].trusted_startup_api)return {};
    const auto* sleep=find_method(thread->second,"sleep","(J)V",false);
    if(!sleep||!sleep->native||!(sleep->flags&0x0008))return {};
    int pc=0;
    auto take=[&](int opcode,int length){
        if(pc+length>size||code[pc]!=opcode)return false;
        pc+=length;return true;
    };
    auto field_guard=[&](bool splash){
        const bool is_static=take(178,3); // getstatic, or aload_0; getfield
        if(!is_static&&(splash||!take(42,1)||!take(180,3)))return -1;
        const int cp=u2(code,pc-3);
        std::string owner,name,desc;
        if(cp<=0||size_t(cp)>=clazz.cp.size()||clazz.cp[cp].tag!=9||
           !pacing_resolve_member(clazz,cp,owner,name,desc)||owner!=clazz.name||desc!="Z")return -1;
        const auto* field=find_field(entry.class_id,name,desc);
        return field&&field->is_static==is_static&&(!is_static||field->owner==entry.class_id)?cp:-1;
    };
    auto canvas_call=[&](const char* name){
        if(!take(42,1)||!take(182,3))return false; // aload_0; invokevirtual
        const int cp=u2(code,pc-3);
        std::string owner,member,desc;
        if(cp<=0||size_t(cp)>=clazz.cp.size()||clazz.cp[cp].tag!=10||
           !pacing_resolve_member(clazz,cp,owner,member,desc)||member!=name||desc!="()V"||
           (owner!=clazz.name&&owner!="javax/microedition/lcdui/Canvas"))return false;
        const auto* method=find_method(entry.class_id,member,desc,true);
        return method&&method->native&&!(method->flags&(0x0008|0x0020))&&
               VMS_CL(g_classes)[method->class_id].name=="javax/microedition/lcdui/Canvas";
    };
    auto wait_body=[&](StartupRuntime::PromptWait& wait){
        if(!canvas_call("repaint")||!canvas_call("serviceRepaints"))return false;
        wait.service=pc-3;
        if(!take(20,3))return false; // ldc2_w: positive constant timeout
        const int delay=u2(code,pc-3);
        if(delay<=0||size_t(delay)>=clazz.cp.size()||clazz.cp[delay].tag!=5||clazz.cp[delay].l<=0)return false;
        wait.sleep=pc;
        if(!take(184,3))return false; // invokestatic
        const int cp=u2(code,pc-3);
        std::string owner,name,desc;
        return cp>0&&size_t(cp)<clazz.cp.size()&&clazz.cp[cp].tag==10&&
               pacing_resolve_member(clazz,cp,owner,name,desc)&&owner=="java/lang/Thread"&&name=="sleep"&&desc=="(J)V";
    };
    StartupRuntime::ConstructorPrompt proof;
    const int splash_flag=field_guard(true);
    if(splash_flag>0&&take(153,3)){
        const int jump=pc-3+s2(code,pc-3);
        StartupRuntime::PromptWait splash;
        if(wait_body(splash)&&take(3,1)&&take(179,3)&&u2(code,pc-3)==splash_flag&&pc==jump)
            proof.splash=splash;
    }
    if(proof.splash.service<0)pc=0;
    const int begin=pc;
    if(field_guard(false)<=0)return {};
    const int guard=pc;
    if(!take(153,3)&&!take(154,3))return {}; // ifeq / ifne exits the loop
    if(!wait_body(proof.loop))return {};
    const int back=pc;
    if(!take(167,3)||back+s2(code,back)!=begin)return {};
    const int exit=guard+s2(code,guard);
    if(exit<pc||exit>=size)return {};
    // No exceptional or normal edge may re-enter the admitted region once
    // execution has left it. Reject complex suffix branches conservatively.
    for(const auto& handler:entry.handlers)if(handler.pc<pc)return {};
    for(int pos=pc;pos<size;){
        const int len=op_len(code,pos), op=code[pos];
        if(!len||len>size-pos||op==168||op==169||op==170||op==171||op==196||op==200||op==201)return {};
        if((is_cond(op)||op==167)&&pos+s2(code,pos)<pc)return {};
        pos+=len;
    }
    proof.entry=&entry;
    return proof;
}
static const Frame* startup_screen_publishing_constructor(const JavaThreadContext& worker,int canvas){
    if(VMS_EXEC(g_active_stack)!=&worker.frames||worker.frames.empty())return nullptr;
    const auto& caller=worker.frames.back();
    if(caller.startup_activation)return &caller;
    // The bundled Display.setCurrent is a Java wrapper around setCurrent0.
    // Its Canvas path must already be at its last instruction, RETURN.
    const auto* method=caller.method;
    if(worker.frames.size()<2||!method||method->class_id<0||method->name!="setCurrent"||
       method->desc!="(Ljavax/microedition/lcdui/Displayable;)V"||!method->handlers.empty()||
       VMS_CL(g_classes)[method->class_id].name!="javax/microedition/lcdui/Display"||
       caller.locals.size()<2||caller.locals[1].ref!=canvas||
       caller.pc<0||size_t(caller.pc)+1!=method->code.size()||method->code.back()!=177)return nullptr;
    return &worker.frames[worker.frames.size()-2];
}
// Constructor tickets are activation identities, not guesses from a missing
// frame. Exception unwind invalidates a ticket even when an outer catch resumes.
static void startup_publish_screen(int target){
    auto& r=startup_runtime();r.canvas=target;r.inputs.clear();r.constructors.clear();r.canvas_failed=false;r.flush_pending=false;r.flush_rgb.clear();r.flush_mask.clear();
    r.constructor_prompt={};
    if(std::find(r.failed_canvases.begin(),r.failed_canvases.end(),target)!=r.failed_canvases.end())r.canvas_failed=true;
    VMS_PLAT(g_pressed_keys).clear();VMS_PLAT(g_command_keys).clear();VMS_PLAT(g_key_states)=0;
    if(VMS_RS(g_shown)>0)reset_game_keys(VMS_RS(g_shown));
    if(target<=0)return;
    auto collect_tickets=[&](std::vector<Frame>& frames){
        for(auto& fr:frames){
            if(!fr.method||fr.method->name!="<init>"||fr.locals.empty()||fr.locals[0].ref!=target)continue;
            if(!fr.startup_activation){if(r.next_activation==UINT64_MAX)die("startup activation identity exhausted");fr.startup_activation=++r.next_activation;}
            if(std::find(r.constructors.begin(),r.constructors.end(),fr.startup_activation)==r.constructors.end())r.constructors.push_back(fr.startup_activation);
        }
    };
    for(auto& active:VMS_HEAP(g_root_stacks))if(active.first)collect_tickets(*active.first);
    // A paint or input callback can republish this Canvas while its own
    // constructor is parked on a worker stack outside the active RunScope.
    collect_tickets(VMS_EXEC(g_main_thread).frames);
    for(auto& thread:VMS_EXEC(g_threads))
        if(thread.state!=ThreadState::Terminated)collect_tickets(thread.frames);
    const auto& worker=current_context();
    if(r.state.phase==startup_compat::Phase::Starting&&worker.startup_role&&worker.ref==r.worker&&
       worker.startup_launch==r.state.token.launch&&worker.startup_attempt==r.state.token.attempt&&
       r.constructors.size()==1&&!startup_worker_holds_monitor(worker)){
        const auto* ctor=startup_screen_publishing_constructor(worker,target);
        if(ctor&&ctor->startup_activation==r.constructors.front())
            if(const auto* entry=startup_terminal_entry(*ctor,target)){
                r.constructor_prompt=startup_prove_prompt(*entry);
                if(r.constructor_prompt.entry)r.constructor_prompt.activation=ctor->startup_activation;
            }
    }
    log_line("STARTUP screen_published canvas="+std::to_string(target)+" constructor_tickets="+std::to_string(r.constructors.size())+" outer_initialization_safe=unproven");
}
static void startup_frame_finished(Frame& fr,bool normal){
    if(!fr.startup_activation)return;
    auto& r=startup_runtime();
    const int receiver=fr.locals.empty()?0:fr.locals[0].ref;
    if(!normal&&receiver>0){
        if(std::find(r.failed_canvases.begin(),r.failed_canvases.end(),receiver)==r.failed_canvases.end()){
            if(r.failed_canvases.size()<64)r.failed_canvases.push_back(receiver);else r.ui_fault=true;
        }
        if(receiver==r.canvas)r.canvas_failed=true;
        log_line("STARTUP constructor_unwind canvas="+std::to_string(receiver)+" ui_ticket_failed=1");
    }
    auto& ids=r.constructors;ids.erase(std::remove(ids.begin(),ids.end(),fr.startup_activation),ids.end());
    if(fr.startup_activation==r.constructor_prompt.activation)r.constructor_prompt={};
    fr.startup_activation=0;
}
static bool startup_terminal_constructor_waiting(const StartupRuntime& r,int canvas,bool allow_splash){
    const auto& proof=r.constructor_prompt;
    if(!proof.entry||r.constructors.size()!=1||r.constructors.front()!=proof.activation)return false;
    const auto* worker=thread_context(r.worker);
    if(!worker||!worker->startup_role||worker->startup_launch!=r.state.token.launch||
       worker->startup_attempt!=r.state.token.attempt||worker->interrupt_exception||
       startup_worker_holds_monitor(*worker))return false;
    const auto& frames=worker->frames;
    if(frames.size()<2)return false;
    const auto& ctor=frames[frames.size()-2];
    const auto& entry=frames.back();
    if(ctor.startup_activation!=proof.activation||size_t(ctor.pc)+1!=ctor.method->code.size()||
       entry.method!=proof.entry||entry.locals.empty()||entry.locals[0].ref!=canvas)return false;
    auto parked=[&](const StartupRuntime::PromptWait& site){
        if(site.service<0)return false;
        if(entry.pc==site.service)
            return worker->service_repaints_deferred&&worker->startup_service_canvas==canvas&&
                   worker->startup_service_ticket==r.screen_ticket;
        return entry.pc==site.sleep+3&&entry.op_pc==site.sleep&&
               (worker->state==ThreadState::Sleeping||worker->state==ThreadState::Runnable);
    };
    return parked(proof.loop)||(allow_splash&&parked(proof.splash));
}
// 0.2.125 P6: canvas whose pending request a synchronous callback is
// servicing inline. Only the outermost paint entry (paint_depth==0) for that
// canvas is relaxed; checks inside the paint keep the boundary rule.
static int g_p125_sync_service_canvas=0;
static bool startup_ui_allowed_impl(int target,bool boundary,bool allow_splash){
    const auto& r=startup_runtime();const auto& s=r.state;
    if(s.policy!=startup_compat::StartupPolicy::ExplicitCompat||s.phase!=startup_compat::Phase::Starting||s.host_frozen||s.self_pause_requested||s.self_destroy_requested||r.canvas_failed||r.ui_fault)return false;
    if(VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||target<=0||target!=r.canvas||target!=VMS_RS(g_current)||size_t(target)>=VMS_HEAP(g_heap).size())return false;
    // A fully constructed Screen uses the same host paint/key/Command path as
    // Canvas. The terminal-constructor exception is proved only for Canvas;
    // publishing a Form/TextBox from any unfinished constructor stays blocked.
    if(!r.constructors.empty()&&(!type_compatible(target,"javax/microedition/lcdui/Canvas")||
       !startup_terminal_constructor_waiting(r,target,allow_splash)))return false;
    if(boundary&&g_p125_sync_service_canvas&&target==g_p125_sync_service_canvas&&!VMS_RS(g_paint_depth))boundary=false;
    if(boundary&&(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||VMS_EXEC(g_exec_ctx).event_callback_owner||jit236::active_code_calls()))return false;
    if(!type_compatible(target,"javax/microedition/lcdui/Displayable"))return false;
    for(int cid=VMS_HEAP(g_heap)[target].cls;cid>=0;cid=VMS_CL(g_classes)[cid].super_id)if(VMS_CL(g_classes)[cid].init_state!=2)return false;
    return true;
}
static bool startup_ui_allowed(int target,bool boundary){return startup_ui_allowed_impl(target,boundary,true);}
static bool startup_entry_allowed(Method* method,int receiver){
    if(startup_runtime().state.policy!=startup_compat::StartupPolicy::ExplicitCompat||!method||!(method->flags&0x0020))return true;
    int lock=receiver;
    if(method->flags&0x0008){auto it=VMS_CL(g_class_objects).find(VMS_CL(g_classes)[method->class_id].name);if(it==VMS_CL(g_class_objects).end())return true;lock=it->second;}
    auto it=VMS_EXEC(g_monitors).find(lock);
    if(it==VMS_EXEC(g_monitors).end()||!it->second.owner||it->second.owner==&current_context())return true;
    log_line("STARTUP callback_deferred reason=entry_monitor receiver="+std::to_string(receiver));return false;
}
static void startup_display_visibility(){
    auto& r=startup_runtime();
    if(r.state.host_frozen)return;
    if(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||VMS_EXEC(g_exec_ctx).event_callback_owner)return;
    if(!host_render_lifecycle::barrier())return;
    native_prep_runtime::Pause prep_pause;
    const int target=startup_ui_allowed(VMS_RS(g_current))?VMS_RS(g_current):0;
    int old=VMS_RS(g_shown);RootScope roots(ReentrySite::ShowHide,{&old,&target});
    if(old!=target)VMS_DIAG(g_p1).draw_canvas={};
    if(old!=target&&old){
        auto* hide=find_method(VMS_HEAP(g_heap)[old].cls,"hideNotify","()V",true);
        if(!startup_entry_allowed(hide,old))return;
        VMS_RS(g_shown)=0;if(hide)run_event_callback(hide,{Value::of_ref(old)},CallbackKind::HideNotify);
        if(target!=VMS_RS(g_current)||!startup_ui_allowed(target))return;
    }
    if(!target||!startup_ui_allowed(target))return;
    auto* size=find_method(VMS_HEAP(g_heap)[target].cls,"sizeChanged","(II)V",true);
    auto* show=find_method(VMS_HEAP(g_heap)[target].cls,"showNotify","()V",true);
    if(!startup_entry_allowed(size,target)||(!VMS_RS(g_shown)&&!startup_entry_allowed(show,target)))return;
    screen_notify_size(target);
    if(!startup_ui_allowed(target))return;
    if(VMS_RS(g_shown)!=target){
        VMS_RS(g_shown)=target;reset_game_keys(target);
        if(show)run_event_callback(show,{Value::of_ref(target)},CallbackKind::ShowNotify);
        if(!startup_ui_allowed(target)){VMS_RS(g_shown)=0;return;}
        log_line("STARTUP ui_visible=1 callback_completed=0 canvas="+std::to_string(target));VMS_RS(g_repaint)=true;
    }
}

// 0.2.125 P6: serviceRepaints from a synchronous system callback (keyPressed,
// showNotify, ... delivered on the main thread while startApp has not
// returned). The callback owns a nonserializable C++ continuation, so it cannot
// park like the startApp worker (service_worker_pending). Instead the same
// caller waits for one real host paint of the same pending request, run inline
// exactly where MIDP's event thread would run it. Nothing is faked: success is
// reported only when the game's paint() really ran. If any precondition fails
// the caller keeps the previous wait loop unchanged.
static bool p125_sync_service_paint(int canvas){
    JavaThreadContext& ctx=current_context();
    if(&ctx!=&VMS_EXEC(g_main_thread)||VMS_EXEC(g_exec_ctx).event_callback_owner!=&ctx)return false;
    if(VMS_RS(g_paint_depth)||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||!VMS_RS(g_repaint))return false;
    if(!startup_ui_allowed(canvas,false))return false;
    Method* paint=find_method(VMS_HEAP(g_heap)[canvas].cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||!startup_entry_allowed(paint,canvas))return false;
    const uint64_t painted_before=startup_runtime().paint_completed;
    const int unhandled_before=ctx.unhandled;
    VMS_RS(g_repaint)=false;
    g_p125_sync_service_canvas=canvas;
    repaint_current();
    g_p125_sync_service_canvas=0;
    // An exception escaping paint() must not surface inside the caller's
    // serviceRepaints (the game could catch it there). Hand it to the same
    // uncaught path a depth-zero host paint uses during startup.
    bool faulted=false;
    if(ctx.unhandled&&ctx.unhandled!=unhandled_before){
        const int ref=ctx.unhandled;ctx.unhandled=0;VMS_EXEC(g_thrown)=false;faulted=true;
        report_uncaught(ref);
    }
    const bool completed=!faulted&&startup_runtime().paint_completed>painted_before;
    if(!completed&&!faulted){VMS_RS(g_repaint)=true;return false;}   // paint refused: old path
    log_line(std::string("STARTUP service_sync_paint real_host_paint_completed=")+(completed?"1":"0")+
             " paint_faulted="+(faulted?"1":"0")+" canvas="+std::to_string(canvas));
    return true;
}

// Startup inputs are requests, not callbacks on a sleeping worker's C++ stack.
// One ordinary action per advance_game_frame, with >=1ms hold/gap. A target
// switch clears requests and held masks; exiting-pending alone does not.
// 0.2.125 P7 accounting: requested == delivered + handed_over + dropped(all
// reasons) + still queued. Counters only; they never change delivery.
static void p125_report_inputs(){
    using namespace p125in;
    if(!requested)return;
    log_line("STARTUP input_summary requested="+std::to_string(requested)+" delivered="+std::to_string(delivered)+
             " handed_over="+std::to_string(handed_over)+" queued_unshown="+std::to_string(queued_unshown)+
             " still_queued="+std::to_string(startup_runtime().inputs.size()));
}
static bool startup_queue_input(int code,bool release){
    auto& r=startup_runtime();if(!startup_live()||r.delivering_input)return false;
    const int target=VMS_RS(g_current);
    log_line("STARTUP input_requested code="+std::to_string(code)+" release="+std::to_string(release));
    ++p125in::requested;
    // 0.2.123 P9: same checks in the same order; only the dropped reason is counted.
    if(!code){p123_startup_drop(0,code,release);return true;}
    if(!startup_ui_allowed_impl(target,true,false)){p123_startup_drop(1,code,release);return true;}
    if(r.inputs.size()>=64){log_line("STARTUP input_rejected reason=queue_limit");p123_startup_drop(3,code,release);return true;}
    // 0.2.125 P7: a published screen that is not shown yet keeps the request
    // queued (FIFO); it is delivered after the screen is shown, or dropped as
    // stale_target if the game switches to another screen first.
    if(VMS_RS(g_shown)!=target){
        ++p125in::queued_unshown;
        log_line("STARTUP input_queued reason=not_shown_yet code="+std::to_string(code)+" release="+std::to_string(release)+" canvas="+std::to_string(target));
    }
    r.inputs.push_back({code,release,target,r.state.token});return true;
}
static void startup_pump_input(){
    auto& r=startup_runtime();if(startup_pump_cleanup_release())return;
    if(r.inputs.empty()||r.delivering_input)return;
    if(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth))return;
    if(VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236))return;
    if(r.last_input_us&&paint_clock_us()-r.last_input_us<1000)return;
    auto key=r.inputs.front();
    const bool live=startup_live();
    if(key.token!=r.state.token||key.canvas!=VMS_RS(g_current)){p123_startup_drop(4,key.code,key.release);r.inputs.pop_front();return;}
    // P7: still the current, published screen but not shown yet: wait, keep order.
    if(live&&key.canvas!=VMS_RS(g_shown))return;
    if(live&&!startup_ui_allowed_impl(key.canvas,true,false)){p123_startup_drop(4,key.code,key.release);r.inputs.pop_front();return;}
    if(!live&&key.canvas!=VMS_RS(g_shown)){p123_startup_drop(4,key.code,key.release);r.inputs.pop_front();return;}
    Method* method=find_method(VMS_HEAP(g_heap)[key.canvas].cls,key.release?"keyReleased":"keyPressed","(I)V",true);
    if(!startup_entry_allowed(method,key.canvas))return;
    if(!live&&!p125in::handover_logged){
        // P7: startApp has returned; requests still queued go through the
        // normal event path once each, in their original order.
        p125in::handover_logged=true;
        log_line("STARTUP input_handover pending="+std::to_string(r.inputs.size())+" path=normal_dispatch");
    }
    r.inputs.pop_front();r.delivering_input=true;
    dispatch_key(key.code,key.release);
    r.delivering_input=false;r.last_input_us=paint_clock_us();
    if(live)++p125in::delivered;else ++p125in::handed_over;
    log_line(std::string(live?"STARTUP input_delivered":"STARTUP input_handed_over")+" code="+std::to_string(key.code)+" release="+std::to_string(key.release)+" callback_completed="+std::to_string(r.state.callback_completed));
}

// A preflightable cleanup release cannot enter a monitor after its owner was
// parked. Clear physical/polled masks now, but retain the real Java delivery
// request until an unfrozen owner boundary can enter it. Not a fake callback.
static void startup_defer_cleanup_release(int target,int key){
    auto& r=startup_runtime();r.cleanup_releases.push_back({key,true,target,r.state.token});
    log_line("STARTUP cleanup_release_pending delivered=0 canvas="+std::to_string(target)+" key="+std::to_string(key));
}
static bool startup_pump_cleanup_release(){
    auto& r=startup_runtime();if(r.cleanup_releases.empty())return false;
    if(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||r.state.host_frozen||
       (r.state.phase!=startup_compat::Phase::Starting&&r.state.phase!=startup_compat::Phase::Succeeded))return true;
    auto key=r.cleanup_releases.front();
    if(key.token.launch!=r.state.token.launch){r.cleanup_releases.pop_front();return true;}
    if(key.canvas<=0||size_t(key.canvas)>=VMS_HEAP(g_heap).size()){r.cleanup_releases.pop_front();return true;}
    Method* m=find_method(VMS_HEAP(g_heap)[key.canvas].cls,"keyReleased","(I)V",true);
    if(!startup_entry_allowed(m,key.canvas))return true;
    r.cleanup_releases.pop_front();const int target=key.canvas;RootScope roots(ReentrySite::ReleaseKeys,{&target});
    if(m)run_event_callback(m,{Value::of_ref(target),Value::of_i(key.code)},CallbackKind::Key);
    log_line("STARTUP cleanup_release_delivered=1 canvas="+std::to_string(target)+" key="+std::to_string(key.code));return true;
}
static void startup_drain_flushes(){
    auto& r=startup_runtime();if(!r.flush_pending)return;
    if(VMS_EXEC(g_run_depth)||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||r.state.host_frozen)return;
    if(r.canvas!=VMS_RS(g_current)||r.canvas!=VMS_RS(g_shown)||r.flush_ticket!=r.screen_ticket||r.flush_w!=VMS_RS(g_screen_w)||r.flush_h!=VMS_RS(g_screen_h)){r.flush_pending=false;return;}
    if(startup_live()&&!startup_ui_allowed(r.canvas))return;
    if(!host_render_lifecycle::barrier())return;native_prep_runtime::Pause prep_pause;
    const size_t n=size_t(r.flush_w)*r.flush_h;if(VMS_RS(g_fb).size()!=n*3)VMS_RS(g_fb).assign(n*3,0);
    for(int y=0;y<r.flush_h;++y)for(int x=0;x<r.flush_w;){
        while(x<r.flush_w&&!r.flush_mask[size_t(y)*r.flush_w+x])++x;const int left=x;
        while(x<r.flush_w&&r.flush_mask[size_t(y)*r.flush_w+x])++x;
        if(x>left){const size_t at=(size_t(y)*r.flush_w+left)*3;std::memcpy(VMS_RS(g_fb).data()+at,r.flush_rgb.data()+at,size_t(x-left)*3);}
    }
    std::fill(r.flush_mask.begin(),r.flush_mask.end(),0);r.flush_pending=false;VMS_RS(g_fb_dirty)=true;
}
// Root ruling Q3: only a completed outcome0+self-pause may consume the
// coalesced application resume grant on a later host turn. Outcome1 is never
// replayed automatically; exit/self-destroy wins before any new attempt.
static bool startup_resume_pending(){
    const auto& s=startup_runtime().state;return s.policy==startup_compat::StartupPolicy::ExplicitCompat&&s.phase==startup_compat::Phase::Paused&&
        s.callback_completed&&s.completion_outcome==0&&s.self_pause_requested&&s.resume_requested&&!s.retry_requires_explicit&&
        !s.exit_requested&&!s.self_destroy_requested&&!s.host_frozen;
}
static void startup_outer_turn(){auto& r=startup_runtime();if(r.state.policy==startup_compat::StartupPolicy::ExplicitCompat){++r.host_turn;r.host_turn_prepared=true;}}
static void startup_advance_turn(){
    auto& r=startup_runtime();if(r.state.policy!=startup_compat::StartupPolicy::ExplicitCompat)return;
    if(!r.host_turn_prepared)++r.host_turn;r.host_turn_prepared=false;
    if(startup_resume_pending()&&!VMS_PLAT(g_host_paused)&&r.host_turn>=r.resume_after_turn)startup_begin_explicit();
}
