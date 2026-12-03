// This is an observer. Sleep deadlines, the VM clock and the scheduler are owned
// by V8 and are never changed by the gesture detector.
static void native_gesture_reset();
struct InputWindowRate {
    input_window::EffectiveSpeedup speed;
    const JavaThreadContext* owner=nullptr;
    uint64_t draw=0;
    int64_t last_sleep=0;
    struct Sample {
        const JavaThreadContext* worker=nullptr;
        int cap=0,canvas=0;
        uint64_t draw=0;
        int64_t request=0,start=0,due=0;
    } pending;
};
static InputWindowRate input_window_rate;

static double input_native_speed(int64_t now) {
    const int cap=VMS_EXEC(g_speed_cap);
    if(r4::state.active || !input_window::capped(cap))return 1;
    const auto& s=input_window_rate;
    const double clock=VMS_EXEC(g_game_clock).scale;
    if(s.owner && s.owner==VMS_EXEC(g_speed_budget_owner) && now>=s.last_sleep && now-s.last_sleep<=1000000)
        return s.speed.value(cap,clock,now);
    return std::clamp(clock,1.0,8.0);
}
static bool input_timing_canvas() {
    const int canvas=VMS_RS(g_current);
    if(canvas<=0 || size_t(canvas)>=VMS_HEAP(g_heap).size() || canvas!=VMS_RS(g_shown) ||
       VMS_PLAT(g_host_paused) || VMS_PLAT(g_host_frozen236) || startup_live() ||
       VMS_EXEC(g_midlet_state)!=MidletState::Active || VMS_EXEC(g_notify_paused) || VMS_EXEC(g_notify_destroyed) ||
       !type_compatible(canvas,"javax/microedition/lcdui/Canvas"))return false;
    const auto cls=VMS_CL(g_class_index).find("javax/microedition/lcdui/Displayable");
    const Field* menu=cls==VMS_CL(g_class_index).end()?nullptr:find_field(cls->second,"commandMenu","Z");
    return !menu || !VMS_HEAP(g_heap)[canvas].fields[menu->slot].i;
}
static void input_window_reset() {
    input_window_rate={};
    native_gesture_reset();
}
static void input_window_forget_thread(const JavaThreadContext& t) {
    if(input_window_rate.owner==&t)input_window_reset();
}
static void input_window_sleep(JavaThreadContext& t,int64_t requested_ms,bool owns_frame) {
    const int cap=VMS_EXEC(g_speed_cap);
    if(r4::state.active || !input_window::capped(cap) || requested_ms<16 || requested_ms>250)return;
    const auto* budget_owner=VMS_EXEC(g_speed_budget_owner);
    if(budget_owner?budget_owner!=&t:!owns_frame)return;
    auto& s=input_window_rate;
    if(s.owner!=&t){s={};s.owner=&t;}
    if(!t.owned_draws || t.owned_draws==s.draw)return;
    const int64_t now=paint_clock_us();
    if(s.last_sleep && now-s.last_sleep>1000000)s.speed.reset();
    s.last_sleep=now;s.draw=t.owned_draws;s.pending={};
    s.speed.observe_sleep(cap,requested_ms*1000);
    if(budget_owner==&t && VMS_EXEC(g_can_suspend) && t.state==ThreadState::Sleeping &&
       t.wake_us>now && VMS_RS(g_current)>0 && VMS_RS(g_current)==VMS_RS(g_shown))
        s.pending={&t,cap,VMS_RS(g_current),s.draw,requested_ms*1000,now,t.wake_us};
}
static void input_window_dispatch(const JavaThreadContext& t) {
    auto& s=input_window_rate;
    if(s.pending.worker!=&t)return;
    const auto sample=s.pending;s.pending={};
    const int64_t now=paint_clock_us();
    if(t.interrupt_exception || r4::state.active || sample.cap!=VMS_EXEC(g_speed_cap) ||
       VMS_EXEC(g_speed_budget_owner)!=&t || sample.canvas!=VMS_RS(g_current) || sample.canvas!=VMS_RS(g_shown) ||
       sample.draw!=t.owned_draws || now<sample.due || now-sample.due>1000000/(4*sample.cap)){
        s.speed.discard_measurement();
        return;
    }
    s.speed.observe_dispatch(sample.cap,sample.draw,sample.request,now-sample.start,now);
}
