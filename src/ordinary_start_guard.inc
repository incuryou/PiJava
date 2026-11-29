// Only armed around the initial synchronous MIDlet start. The observer runs on
// the VM owner at an existing interpreter slice boundary, outside native/JIT code.
struct OrdinaryStartGuard {
    bool armed=false, watch_input_wait=false;
    const Method* site=nullptr;
    int offset=-1, canvas=0;
    int64_t since=0, next_sample=0;
};
static OrdinaryStartGuard g_ordinary_start_guard;

// Recognize a closed self-jump, or the exact print-and-test loop that keeps a
// published input screen inside startApp. Resolve CP links without loading classes.
static int ordinary_stall_site(const Frame& frame,bool has_canvas){
    const auto& method=*frame.method;
    const auto& c=method.code;
    const int pc=frame.op_pc;
    if(pc<0 || size_t(pc)+3>c.size())return -1;
    if(c[pc]==167 && c[pc+1]==0 && c[pc+2]==0)return pc;
    if(!g_ordinary_start_guard.watch_input_wait || !has_canvas || method.name!="startApp" || method.desc!="()V")return -1;
    const auto& owner=VMS_CL(g_classes)[method.class_id];
    for(int start:{pc,pc-3,pc-6,pc-9}){
        if(start<0 || size_t(start)+12>c.size() || c[start]!=178 || c[start+3]!=182 ||
           c[start+6]!=178 || (c[start+9]!=153 && c[start+9]!=154) ||
           rs16(c.data()+start+10)!=-9)continue;
        std::string cls,name,desc;
        if(!pacing_resolve_member(owner,ru16(c.data()+start+1),cls,name,desc) ||
           cls!="java/lang/System" || name!="out" || desc!="Ljava/io/PrintStream;")continue;
        if(!pacing_resolve_member(owner,ru16(c.data()+start+4),cls,name,desc) ||
           cls!="java/io/PrintStream" || name!="println" || desc!="()V")continue;
        if(pacing_resolve_member(owner,ru16(c.data()+start+7),cls,name,desc) && desc=="Z")return start;
    }
    return -1;
}
static bool ordinary_stalled_at_boundary(const std::vector<Frame>& stack){
    auto& guard=g_ordinary_start_guard;
    if(VMS_EXEC(g_run_depth)!=1 || VMS_EXEC(g_pump_depth) || VMS_RS(g_paint_depth) ||
       VMS_EXEC(g_running_thread) || VMS_EXEC(g_exec_ctx).native_call_depth ||
       jit236::active_code_calls() || VMS_EXEC(g_notify_destroyed))return false;
    const int64_t now=monotonic_ms();
    if(now<guard.next_sample)return false;
    if(guard.next_sample && now-guard.next_sample>500)guard.site=nullptr;
    guard.next_sample=now+100;
    const int canvas=VMS_RS(g_current);
    for(const auto& frame:stack){
        const int site=ordinary_stall_site(frame,canvas>0);
        if(site<0)continue;
        if(frame.method!=guard.site || site!=guard.offset || canvas!=guard.canvas){
            guard.site=frame.method;guard.offset=site;guard.canvas=canvas;guard.since=now;
        }
        if(now-guard.since<6000)return false;
        // Return naturally through RunScope; never abandon a native activation,
        // an initializer, or a monitor owned by this thread.
        for(const auto& f:stack)if(f.init_class>=0 || f.sync_acquired)return false;
        for(const auto& kv:VMS_EXEC(g_monitors))if(kv.second.owner==&current_context())return false;
        log_line("STARTUP_GUARD ordinary_stall method="+frame.method->name+
                 " bci="+std::to_string(site)+" observed_ms="+std::to_string(now-guard.since));
        return true;
    }
    guard.site=nullptr;
    return false;
}
