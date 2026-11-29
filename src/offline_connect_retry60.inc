// The original offline exception and its Java catch are already installed.
// Repeated failures at a verified Connector.open call site defer only that
// worker until a short monotonic deadline, letting all peers run immediately.
static bool offline_retry_active60() {
    return VMS_EXEC(g_speed_cap) == 60 && VMS_EXEC(g_game_clock_mode) == 60 && worker_idle_lifecycle_active() &&
        !VMS_EXEC(g_exec_ctx).event_callback_owner && !startup_state_blocked() &&
        VMS_EXEC(g_exec_ctx).startup.inputs.empty() && !VMS_DIAG(g_p1_profile).active;
}

static int64_t offline_connect_dispatch_due(const JavaThreadContext& t, int64_t now) {
    if (t.offline_ready_us <= now || !offline_retry_active60() || t.offline_ready_epoch != resver::g_epoch ||
        VMS_EXEC(g_run_depth) || VMS_EXEC(g_pump_depth) ||
        t.state != ThreadState::Runnable || t.executing || t.unhandled || t.ref <= 0 ||
        size_t(t.ref) >= VMS_HEAP(g_heap).size() || t.interrupt_exception || thread_interrupted(t.ref) ||
        t.frames.empty() || t.frames.size() != t.offline_ready_depth) return 0;
    const auto& frame = t.frames.back();
    return frame.method == t.offline_ready_method && frame.pc == t.offline_ready_pc ? t.offline_ready_us : 0;
}

static JavaThreadContext::OfflineRetrySite& offline_retry_observe(JavaThreadContext& t, const Method* caller,
                                                                const Method* origin, int pc, int handler,
                                                                int endpoint, uint32_t generation, int64_t now) {
    auto* site = &t.offline_retry_sites[0];
    for (auto& entry : t.offline_retry_sites) {
        if (entry.epoch == resver::g_epoch && entry.caller == caller && entry.pc == pc &&
            entry.origin == origin && entry.handler == handler && entry.endpoint == endpoint &&
            entry.endpoint_generation == generation) {
            site = &entry;
            break;
        }
        if (!entry.caller || entry.epoch != resver::g_epoch || entry.last_failure_us < site->last_failure_us) site = &entry;
    }
    if (site->epoch != resver::g_epoch || site->caller != caller || site->origin != origin ||
        site->pc != pc || site->handler != handler || site->endpoint != endpoint ||
        site->endpoint_generation != generation || now < site->last_failure_us ||
        now - site->last_failure_us > 8000) {
        *site = {};
        site->epoch = resver::g_epoch;
        site->caller = caller;
        site->origin = origin;
        site->pc = pc;
        site->handler = handler;
        site->endpoint = endpoint;
        site->endpoint_generation = generation;
    }
    site->last_failure_us = now;
    if (site->rapid_failures < 8) ++site->rapid_failures;
    return *site;
}

static void offline_connect_retry60(int ref, int name, const Frame& caught, int handler, const std::vector<Frame>& stack,
                                    const Method* origin, int bci, size_t depth) {
    auto& t = current_context();
    const auto& exec = VMS_EXEC(g_exec_ctx);
    if (!offline_retry_active60() || exec.g_running_thread != &t || exec.g_run_depth != 1 || exec.g_pump_depth != 1 ||
        !VMS_EXEC(g_can_suspend) || &stack != &t.frames || stack.size() >= depth || depth - stack.size() > 2 ||
        !caught.method || caught.op_pc < 0 || caught.init_class >= 0 || !caught.entry_checked ||
        t.unhandled || t.state != ThreadState::Runnable || t.interrupt_exception || t.ref <= 0 ||
        size_t(t.ref) >= VMS_HEAP(g_heap).size() || thread_interrupted(t.ref) || t.service_repaints_deferred ||
        t.owned_clock_wait.origin || t.cached_elapsed.active || !worker_idle_not_locked(t)) return;

    const auto& classes = VMS_CL(g_classes);
    const auto& heap = VMS_HEAP(g_heap);
    constexpr const char* connector = "javax/microedition/io/Connector";
    constexpr const char* failure = "javax/microedition/io/ConnectionNotFoundException";
    constexpr const char* open_full = "(Ljava/lang/String;IZ)Ljavax/microedition/io/Connection;";
    if (bci != 69 || origin->desc != open_full || !m3g_gpu_bridge::trusted_class(origin->class_id, connector) ||
        classes[origin->class_id].init_state != 2 || ref <= 0 || size_t(ref) >= heap.size() || heap[ref].is_array ||
        !m3g_gpu_bridge::trusted_class(heap[ref].cls, failure)) return;

    // The catching instruction directly calls the bundled API. In the
    // one-argument form the API's frozen forwarding overload adds one frame.
    const auto& bytes = caught.method->code;
    const size_t pc = caught.op_pc;
    if (pc + 3 > bytes.size() || bytes[pc] != 184 || pc >= caught.method->quick.size()) return;
    const auto& site = caught.method->quick[pc];
    if (site.kind != 3 || site.a != origin->class_id) return;
    const auto* call = method_at((uint32_t(site.a) << 16) | uint32_t(site.b));
    if (!call || call->name != "open" || call->class_id != origin->class_id ||
        (depth - stack.size() == 1 ? call != origin :
         call->desc != "(Ljava/lang/String;)Ljavax/microedition/io/Connection;" &&
         call->desc != "(Ljava/lang/String;I)Ljavax/microedition/io/Connection;")) return;

    if (name <= 0 || size_t(name) >= heap.size()) return;
    const auto& endpoint = heap[name];
    if (endpoint.is_array || endpoint.cls < 0 || size_t(endpoint.cls) >= classes.size() ||
        classes[endpoint.cls].name != "java/lang/String") return;
    const int64_t now = paint_clock_us();
    if (now < 0 || now > INT64_MAX - 500) return;
    const auto& retry = offline_retry_observe(t, caught.method, origin, caught.op_pc, handler, name, endpoint.generation, now);
    if (retry.rapid_failures < 8) return;

    t.offline_ready_method = caught.method;
    t.offline_ready_pc = handler;
    t.offline_ready_depth = stack.size();
    t.offline_ready_epoch = resver::g_epoch;
    t.offline_ready_us = now + 500;
    VMS_EXEC(g_yield) = true;
}
