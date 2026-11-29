// A loader's catch can retry the same stage forever without advancing its
// progress. Record real catches, then yield after the original handler has
// logged the exception. Peers run while the scheduler defers the next retry.
static bool loader_retry_mode60() {
    return VMS_EXEC(g_speed_cap) == 60 && VMS_EXEC(g_game_clock_mode) == 60 && worker_idle_lifecycle_active() &&
        !VMS_EXEC(g_exec_ctx).event_callback_owner && !startup_state_blocked() &&
        VMS_EXEC(g_exec_ctx).startup.inputs.empty() && !VMS_DIAG(g_p1_profile).active;
}

static int loader_retry_progress(const JavaThreadContext::LoaderRetry60& retry) {
    const auto& classes = VMS_CL(g_classes);
    if (retry.owner < 0 || size_t(retry.owner) >= classes.size()) return -1;
    const auto& owner = classes[retry.owner];
    if (owner.init_state != 2 || size_t(retry.slot) >= owner.statics.size()) return -1;
    const auto& progress = owner.statics[retry.slot];
    return !progress.is_long && !progress.ref && progress.i >= 0 && progress.i < 100 ? progress.i : -1;
}

static int64_t loader_retry60_due(const JavaThreadContext& t, int64_t now) {
    const auto& retry = t.loader_retry60;
    if (retry.ready_us <= now || retry.epoch != resver::g_epoch || !loader_retry_mode60() ||
        VMS_EXEC(g_run_depth) || VMS_EXEC(g_pump_depth) ||
        t.state != ThreadState::Runnable || t.executing || t.unhandled || t.ref <= 0 ||
        size_t(t.ref) >= VMS_HEAP(g_heap).size() || t.interrupt_exception || thread_interrupted(t.ref) ||
        t.frames.size() != 1 || loader_retry_progress(retry) != retry.progress) return 0;
    const auto& frame = t.frames.front();
    return frame.method == retry.method && frame.pc == 0 ? retry.ready_us : 0;
}

static void prove_loader_retry60(const Frame& frame, JavaThreadContext::LoaderRetry60& retry) {
    const auto& method = *frame.method;
    const auto& classes = VMS_CL(g_classes);
    const auto& pool = classes[method.class_id];
    const auto& code = method.code;
    if (method.native || method.name != "run" || method.desc != "()V" || (method.flags & 0x0028) ||
        frame.op_pc != 8 || frame.pc != 15 || code.size() != 24 || method.handlers.size() != 1) return;
    const int expected[] = {184,-1,-1,16,100,162,0,18,184,-1,-1,87,167,255,244,
                            89,76,182,-1,-1,167,255,236,177};
    for (size_t i = 0; i < code.size(); ++i) if (expected[i] >= 0 && code[i] != expected[i]) return;
    const auto& handler = method.handlers.front();
    if (handler.start != 8 || handler.end != 12 || handler.pc != 15 || handler.catch_cp <= 0 ||
        size_t(handler.catch_cp) >= pool.cp.size() || pool.cp[handler.catch_cp].tag != 7 ||
        cp_class(pool, handler.catch_cp) != "java/lang/Exception") return;
    using pure_wait_detail::u2;
    if (!worker_idle_member_is(pool, u2(code, 17), 10, "java/lang/Exception", "printStackTrace", "()V")) return;

    const int getter_cp = u2(code, 0);
    std::string cls, name, desc;
    if (getter_cp <= 0 || size_t(getter_cp) >= pool.cp.size() || pool.cp[getter_cp].tag != 10 ||
        !pacing_resolve_member(pool, getter_cp, cls, name, desc) || desc != "()I") return;
    const auto declared = VMS_CL(g_class_index).find(cls);
    if (declared == VMS_CL(g_class_index).end() || classes[declared->second].init_state != 2) return;
    const auto* getter = find_method(declared->second, name, desc, false);
    if (!getter || getter->native || (getter->flags & 0x0528) != 0x0008 || !getter->handlers.empty() ||
        getter->code.size() != 4 || getter->code[0] != 178 || getter->code[3] != 172) return;
    const int worker_cp = u2(code, 8);
    if (worker_cp <= 0 || size_t(worker_cp) >= pool.cp.size() || pool.cp[worker_cp].tag != 10 ||
        !pacing_resolve_member(pool, worker_cp, cls, name, desc) || cls != declared->first || desc != "()I") return;
    const auto* body = find_method(declared->second, name, desc, false);
    if (!body || body == getter || body->native || (body->flags & 0x0528) != 0x0008) return;
    if (body->code.size() != 4 || body->code[0] != 184 || body->code[3] != 172 || !body->handlers.empty()) return;

    const auto& owner = classes[declared->second];
    const int field_cp = u2(getter->code, 0);
    if (field_cp <= 0 || size_t(field_cp) >= owner.cp.size() || owner.cp[field_cp].tag != 9 ||
        !pacing_resolve_member(owner, field_cp, cls, name, desc) || cls != owner.name || desc != "I") return;
    const auto* field = find_field(declared->second, name, desc);
    if (!field || field->owner != declared->second || !field->is_static || field->slot < 0 || (field->flags & 0x0040)) return;
    const int stage_cp = u2(body->code, 0);
    if (stage_cp <= 0 || size_t(stage_cp) >= owner.cp.size() || owner.cp[stage_cp].tag != 10 ||
        !pacing_resolve_member(owner, stage_cp, cls, name, desc) || cls != owner.name || desc != "()I") return;
    const auto* stage = find_method(declared->second, name, desc, false);
    if (!stage || stage == body || stage == getter || stage->native || (stage->flags & 0x0528) != 0x0008 ||
        stage->code.size() < 10 || !stage->handlers.empty()) return;
    const auto& stage_code = stage->code;
    const int update = int(stage_code.size()) - 10;
    if (stage_code[update] != 178 || stage_code[update + 3] != 89 || stage_code[update + 4] != 4 ||
        stage_code[update + 5] != 96 || stage_code[update + 6] != 179 || stage_code[update + 9] != 172 ||
        u2(stage_code, update) != field_cp || u2(stage_code, update + 6) != field_cp) return;
    for (int pc = 0; pc < update;) {
        const int op = stage_code[pc];
        const int len = pure_wait_detail::op_len(stage_code, pc);
        if (len <= 0 || pc + len > update || (op >= 168 && op <= 177) || op == 196 || op == 201) return;
        if (pure_wait_detail::is_cond(op) || op == 167 || op == 200) {
            const int64_t delta = op == 200 ? int32_t(ru32(stage_code.data() + pc + 1)) : pure_wait_detail::s2(stage_code, pc);
            if (pc + delta < 0 || pc + delta > update) return;
        }
        pc += len;
    }
    retry.owner = field->owner;
    retry.slot = field->slot;
}

static void loader_retry60_after_catch(int ref, const Frame& frame, const std::vector<Frame>& stack,
                                       const Method* origin, int origin_pc) {
    auto& t = current_context();
    const auto& exec = VMS_EXEC(g_exec_ctx);
    if (!loader_retry_mode60() || &stack != &t.frames || exec.g_run_depth != 1 || exec.g_pump_depth != 1 ||
        !VMS_EXEC(g_can_suspend) || t.state != ThreadState::Runnable || t.unhandled || t.interrupt_exception ||
        t.ref <= 0 || size_t(t.ref) >= VMS_HEAP(g_heap).size() || thread_interrupted(t.ref) ||
        !frame.method || !frame.entry_checked || frame.sync_monitor || frame.init_class >= 0 ||
        frame.method->code.size() != 24 || frame.op_pc != 8 || frame.pc != 15 ||
        !origin || origin == frame.method || !worker_idle_not_locked(t)) return;
    auto& retry = t.loader_retry60;
    retry.pending = false;
    const auto& heap = VMS_HEAP(g_heap);
    const auto& classes = VMS_CL(g_classes);
    if (ref <= 0 || size_t(ref) >= heap.size() || heap[ref].is_array || heap[ref].cls < 0 ||
        size_t(heap[ref].cls) >= classes.size()) return;
    const int exception = heap[ref].cls;
    if (classes[exception].name != "java/lang/NullPointerException" && classes[exception].name != "java/io/IOException") {
        if (retry.method == frame.method) retry.failures = 0;
        return;
    }
    if (retry.method != frame.method || retry.epoch != resver::g_epoch) {
        retry = {};
        retry.method = frame.method;
        retry.epoch = resver::g_epoch;
        prove_loader_retry60(frame, retry);
    }
    const int progress = loader_retry_progress(retry);
    const int64_t now = paint_clock_us();
    if (progress < 0 || now < 0) return;
    if (retry.origin != origin || retry.origin_pc != origin_pc || retry.exception != exception ||
        retry.progress != progress || now < retry.last_failure_us || now - retry.last_failure_us > 50000) {
        retry.origin = origin;
        retry.origin_pc = origin_pc;
        retry.exception = exception;
        retry.progress = progress;
        retry.failures = 0;
    }
    retry.last_failure_us = now;
    retry.pending = true;
    if (retry.failures < 8) ++retry.failures;
}

static bool loader_retry_jit_edge60(const JavaThreadContext& t, const Frame& frame) {
    return t.loader_retry60.pending && t.loader_retry60.epoch == resver::g_epoch &&
        frame.method == t.loader_retry60.method && frame.pc == 20;
}

static void loader_retry60_after_log(JavaThreadContext& t, const Frame& frame) {
    auto& retry = t.loader_retry60;
    if (!retry.pending || frame.method != retry.method || frame.op_pc != 20 || frame.pc != 0) return;
    retry.pending = false;
    if (retry.failures < 8 || retry.epoch != resver::g_epoch || !loader_retry_mode60() ||
        VMS_EXEC(g_run_depth) != 1 || VMS_EXEC(g_pump_depth) != 1 || !VMS_EXEC(g_can_suspend) ||
        t.state != ThreadState::Runnable || t.ref <= 0 || size_t(t.ref) >= VMS_HEAP(g_heap).size() ||
        thread_interrupted(t.ref) || !frame.stack.empty() ||
        loader_retry_progress(retry) != retry.progress || !worker_idle_not_locked(t)) return;
    const int64_t now = paint_clock_us();
    if (now < 0 || now > INT64_MAX - 2000) return;
    retry.ready_us = now + 2000;
    VMS_EXEC(g_yield) = true;
}
