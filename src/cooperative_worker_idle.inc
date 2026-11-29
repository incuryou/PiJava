// Included before the worker-specific proofs. These are host-owned predicates;
// deferral never mutates a Java wait state or continuation.
static bool worker_idle_lifecycle_active(bool serial_sleep = false) {
    return !r4::state.active && !VMS_PLAT(g_host_paused) && !VMS_PLAT(g_host_frozen236) &&
        !VMS_RS(g_paint_depth) && VMS_EXEC(g_midlet_state) == MidletState::Active &&
        (serial_sleep || !VMS_EXEC(g_lifecycle_busy)) && !VMS_EXEC(g_game_clock).paused &&
        !VMS_EXEC(g_midlet_resume) && !VMS_EXEC(g_notify_paused) && !VMS_EXEC(g_notify_destroyed);
}
static bool worker_idle_host_quiet() {
    return !VMS_EXEC(g_pump_depth) && !VMS_EXEC(g_run_depth) &&
        !VMS_EXEC(g_exec_ctx).event_callback_owner && !startup_state_blocked() &&
        !VMS_RS(g_repaint) && !VMS_RS(g_fb_dirty) && VMS_EXEC(g_serial_calls).empty() && !p7_pending_ends();
}
static bool worker_idle_thread_ready(const JavaThreadContext& t) {
    return !t.executing && t.state == ThreadState::Runnable && !t.interrupt_exception &&
        !t.service_repaints_deferred && !t.wake && !t.wake_us && !t.sleep_sample_due &&
        !t.owned_draws && !t.monitor;
}
static bool worker_idle_frame_unowned(const JavaThreadContext& t) {
    return &t != VMS_EXEC(g_speed_budget_owner) && !t.frame_due_us && !t.frame_sleep_bridge;
}
static bool worker_idle_not_locked(const JavaThreadContext& t) {
    for (const auto& mon : VMS_EXEC(g_monitors)) {
        if (mon.second.owner == &t && mon.second.depth > 0) return false;
    }
    return true;
}
static bool worker_idle_member_is(const Class& cls, int cp, int tag,
                                  const std::string& owner, const char* name, const char* desc) {
    std::string declared, member, type;
    return cp > 0 && size_t(cp) < cls.cp.size() && cls.cp[cp].tag == tag &&
        pacing_resolve_member(cls, cp, declared, member, type) &&
        declared == owner && member == name && type == desc;
}
static const Field* worker_idle_private_field(const Class& cls, int cp, const char* desc, bool is_static = false) {
    std::string owner, name, type;
    if (cp <= 0 || size_t(cp) >= cls.cp.size() || cls.cp[cp].tag != 9 ||
        !pacing_resolve_member(cls, cp, owner, name, type) || owner != cls.name || type != desc)
        return nullptr;
    for (const auto& field : cls.fields) {
        if (field.name == name && field.desc == type && field.is_static == is_static &&
            (field.flags & (0x0002 | 0x0010 | 0x0040)) == 0x0002 && field.slot >= 0)
            return &field;
    }
    return nullptr;
}
static uint64_t worker_idle_turn = 0;
