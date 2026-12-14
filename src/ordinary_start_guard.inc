// Owner-only, transient. Preserve the terminal reason through lifecycle_destroy
// until the next suite reset. Each run has an independent observation window.
enum class GameStallKind { None, Start, Constructor, Callback, Destroy };
static GameStallKind g_game_stall_kind=GameStallKind::None;
struct OrdinaryStartGuard { bool armed=false, watch_input_wait=false; };
static OrdinaryStartGuard g_ordinary_start_guard;
struct StallObservation {
    const Method* site=nullptr;
    int offset=-1, canvas=0;
    int64_t since=0, next_sample=0;
};
static GameStallKind game_stall_scope(const Method& entry,CallbackKind callback) {
    const auto& startup=VMS_EXEC(g_exec_ctx).startup;
    if(!VMS_EXEC(g_midlet) || VMS_DIAG(g_p1_profile).active ||
       startup.state.policy!=startup_compat::StartupPolicy::PreserveDefault)
        return GameStallKind::None;
    if(callback!=CallbackKind::None)return GameStallKind::Callback;
    if(entry.name=="__vmStart" && entry.desc=="()I")return g_ordinary_start_guard.armed ? GameStallKind::Start : GameStallKind::Callback;
    if(entry.name=="__vmPause" && entry.desc=="()I")return GameStallKind::Callback;
    if(startup.in_destroy_callback && entry.name=="__vmDestroy")return GameStallKind::Destroy;
    if(g_ordinary_start_guard.armed && entry.name=="<init>")return GameStallKind::Constructor;
    return GameStallKind::None;
}

// Recognize a closed self-jump, or the exact print-and-test loop that keeps a
// published input screen inside startApp. Resolve CP links without loading classes.
static int ordinary_stall_site(const Frame& frame,bool watch_input_wait){
    const auto& method=*frame.method;
    const auto& c=method.code;
    const int pc=frame.op_pc;
    if(pc<0 || size_t(pc)+3>c.size())return -1;
    if(frame.pc==pc && ((c[pc]==167 && ru16(c.data()+pc+1)==0) ||
       (c[pc]==200 && size_t(pc)+5<=c.size() && ru32(c.data()+pc+1)==0)))return pc;
    if(!watch_input_wait || method.name!="startApp" || method.desc!="()V")return -1;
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
static bool ordinary_stalled_at_boundary(StallObservation& guard,const std::vector<Frame>& stack,
                                         const Method& entry,CallbackKind callback){
    if(VMS_EXEC(g_run_depth)!=1 || VMS_EXEC(g_pump_depth) ||
       VMS_RS(g_paint_depth)!=(callback==CallbackKind::Paint?1:0) ||
       VMS_EXEC(g_running_thread) || VMS_EXEC(g_exec_ctx).native_call_depth ||
       jit236::active_code_calls())return false;
    const GameStallKind scope=game_stall_scope(entry,callback);
    if(scope==GameStallKind::None)return false;
    // notifyDestroyed requests retirement; it cannot complete while startApp
    // or hideNotify occupies this owner. Keep observing eligible callbacks, but
    // accept only an exact closed jump after the request, not an input wait.
    const bool exit_pending=VMS_EXEC(g_notify_destroyed);
    const GameStallKind kind=exit_pending?GameStallKind::Destroy:scope;
    const int64_t now=monotonic_ms();
    if(now<guard.next_sample)return false;
    if(guard.next_sample && now-guard.next_sample>500)guard.site=nullptr;
    guard.next_sample=now+100;
    const int canvas=VMS_RS(g_current);
    const bool watch=kind==GameStallKind::Start && g_ordinary_start_guard.armed &&
        g_ordinary_start_guard.watch_input_wait && canvas>0;
    for(const auto& frame:stack){
        if(!watch && &frame!=&stack.back())continue;
        const int site=ordinary_stall_site(frame,watch);
        if(site<0)continue;
        if(frame.method!=guard.site || site!=guard.offset || canvas!=guard.canvas){
            guard.site=frame.method;guard.offset=site;guard.canvas=canvas;guard.since=now;
        }
        if(now-guard.since<6000)return false;
        // Return naturally through RunScope; never abandon a native activation,
        // an initializer, or a monitor owned by this thread.
        for(const auto& f:stack)if(f.init_class>=0 || f.sync_acquired)return false;
        for(const auto& kv:VMS_EXEC(g_monitors))if(kv.second.owner==&current_context())return false;
        g_game_stall_kind=kind;
        VMS_EXEC(g_notify_destroyed)=true; // Host retires only after all RAII scopes have unwound.
        log_line(std::string(kind==GameStallKind::Start?"STARTUP_GUARD":"GAME_GUARD")+
                 " ordinary_stall method="+frame.method->name+" entry="+entry.name+
                 " bci="+std::to_string(site)+" observed_ms="+std::to_string(now-guard.since)+
                 " exit_pending="+std::to_string(exit_pending));
        return true;
    }
    guard.site=nullptr;
    return false;
}
