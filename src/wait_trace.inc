// Cooperative VM owner only. IDs describe observations, never Java roots or scheduler state.
static uint32_t diag_thread_generation(const JavaThreadContext&);
static uint32_t diag_method(Method*);
static bool wait_trace_on=false;
static uint64_t wait_trace_seq=0;

static void wait_trace_configure() {
#ifndef __SWITCH__
    const char* flag=std::getenv("J2ME_WAIT_TRACE");
    wait_trace_on=flag && std::strcmp(flag,"1")==0;
#endif
    if(wait_trace_on)log_line("WAITCONFIG schema=1 on=1 clock=steady_us scope=cooperative_threads");
}

static void wait_trace_emit(const JavaThreadContext& t,const char* event,const char* reason,
                            int64_t now,int actor,const char* extra="") {
    const auto& s=t.wait_trace;
    int holder=0;
    if(s.monitor) {
        auto it=VMS_EXEC(g_monitors).find(s.monitor);
        if(it!=VMS_EXEC(g_monitors).end() && it->second.owner)
            holder=it->second.owner->ref ? it->second.owner->ref : -1;
    }
    char line[1024];
    std::snprintf(line,sizeof(line),
        "WAITTRACE schema=1 seq=%llu id=%llu session=%llu launch=%llu thread=%d generation=%u "
        "kind=%s event=%s mono_us=%lld reason=%s monitor=%d target=%d depth=%d actor=%d holder=%d%s",
        (unsigned long long)++wait_trace_seq,(unsigned long long)s.id,
        (unsigned long long)g_device_diag.owner.session,(unsigned long long)g_device_diag.owner.launch,
        t.ref,s.generation,s.kind,event,(long long)now,reason,s.monitor,s.target,s.depth,actor,holder,extra);
    log_line(line);
}

static void wait_trace_end(JavaThreadContext& t,const char* event,const char* reason) {
    auto& s=t.wait_trace;
    if(!s.id)return;
    const auto now=paint_clock_us();
    char delay[80]="";
    if(std::strcmp(event,"dispatch")==0) {
        if(s.ready_us<0)reason="unknown";
        const auto us=s.ready_us>=0 && now>=s.ready_us ? now-s.ready_us : -1;
        std::snprintf(delay,sizeof(delay)," ready_to_dispatch_us=%lld",(long long)us);
    }
    if(s.generation!=diag_thread_generation(t)) {
        event="cancel";reason="generation_changed";delay[0]=0;
    }
    wait_trace_emit(t,event,reason,now,0,delay);
    s={};
}

static void wait_trace_begin(JavaThreadContext& t,const char* kind,int64_t requested,int64_t effective,
                             const char* route) {
    auto& s=t.wait_trace;
    if(s.id)wait_trace_end(t,"cancel","superseded");
    s.id=wait_trace_seq+1;s.kind=kind;s.generation=diag_thread_generation(t);
    s.monitor=t.monitor;s.target=t.join_target;s.depth=t.restore_depth;
    Method* method=nullptr;int bci=-1;
    if(auto* stack=VMS_EXEC(g_active_stack); stack && !stack->empty()) {
        method=stack->back().method;bci=stack->back().op_pc;
    }
    char extra[512];
    std::snprintf(extra,sizeof(extra),
        " requested_ms=%lld effective_ms=%lld deadline_ms=%lld deadline_us=%lld deadline_clock=%s "
        "route=%s cap=%d method=%s bci=%d",(long long)requested,(long long)effective,
        (long long)t.wake,(long long)t.wake_us,t.wake_us?"steady_us":!t.wake?"none":
        r4::state.active?"virtual_ms":"steady_ms",route,VMS_EXEC(g_speed_cap),
        g_device_diag.labels.get(diag_method(method)),bci);
    wait_trace_emit(t,"request","submitted",paint_clock_us(),0,extra);
}

static void wait_trace_ready(JavaThreadContext& t,const char* reason,int64_t now) {
    if(!t.wait_trace.id || t.wait_trace.ready_us>=0)return;
    t.wait_trace.ready_us=now;
    wait_trace_emit(t,"ready",reason,now,0);
}

static void wait_trace_wake(JavaThreadContext& t,const char* reason,int actor,bool runnable) {
    if(!t.wait_trace.id)return;
    const auto now=paint_clock_us();
    if(t.wait_trace.woke) {
        // E.g. the thread left the wait-set via notify, then was interrupted
        // before it reacquired the monitor. The first wake reason still holds.
        wait_trace_emit(t,"signal",reason,now,actor);
        return;
    }
    t.wait_trace.woke=true;
    wait_trace_emit(t,"wake",reason,now,actor);
    if(runnable)wait_trace_ready(t,"runnable",now);
}
