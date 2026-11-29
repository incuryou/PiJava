// Some Canvas loops publish a clock, then do no game update until a local
// deadline. Leave every publication and the native yield in place. Bound a
// short host wait by the original deadline and the current scheduler slice.
using CanvasYieldDeadline = JavaThreadContext::CanvasYieldDeadline;

static void prove_canvas_yield_deadline(const Frame& fr, CanvasYieldDeadline& proof) {
    const auto& method = *fr.method;
    const auto& pool = VMS_CL(g_classes)[method.class_id];
    const HiddenCanvasLoopCode code{method.code};
    const int yield = fr.op_pc;
    if (method.native || method.name != "run" || method.desc != "()V" || (method.flags & 0x0028) ||
        !code.matches(yield, {184, -1, -1, 167, -1, -1}) ||
        !worker_idle_member_is(pool, code.member(yield), 10, "java/lang/Thread", "yield", "()V")) return;

    const int start = code.branch(yield + 3);
    if (start < 0 || start >= yield ||
        !code.matches(start, {178, -1, -1, 153, -1, -1, 42, 182, -1, -1, 153, -1, -1,
                              178, -1, -1, 154, -1, -1, 184, -1, -1, 178, -1, -1, 178, -1, -1,
                              96, 179, -1, -1, 3, 60,
                              22, -1, 178, -1, -1, 148, 156, -1, -1,
                              22, -1, 178, -1, -1, 133, 97, 55, -1, 132, 1, 1,
                              167, -1, -1, 27, 158, -1, -1})) return;
    const int local = code.code[start + 35];
    if (local <= 3 || local + 1 >= method.max_locals || code.code[start + 44] != local ||
        code.code[start + 51] != local || code.branch(start + 3) <= yield + 5 ||
        code.branch(start + 10) != yield || code.branch(start + 16) != yield ||
        code.branch(start + 40) != start + 58 || code.branch(start + 55) != start + 34) return;
    const int tail = code.branch(start + 59);
    if (tail >= yield || tail < start + 62 || tail + 3 != yield ||
        !code.matches(tail, {32, 55, local}) || code.member(start + 22) != code.member(start + 29)) return;

    const int query_cp = code.member(start + 7);
    std::string cls, name, desc;
    if (query_cp <= 0 || size_t(query_cp) >= pool.cp.size() || pool.cp[query_cp].tag != 10 ||
        !pacing_resolve_member(pool, query_cp, cls, name, desc) || name != "isShown" || desc != "()Z") return;
    if (cls != pool.name && cls != "javax/microedition/lcdui/Displayable" && cls != "javax/microedition/lcdui/Canvas") return;

    const int timer_cp = code.member(start + 19);
    if (timer_cp <= 0 || size_t(timer_cp) >= pool.cp.size() || pool.cp[timer_cp].tag != 10 ||
        !pacing_resolve_member(pool, timer_cp, cls, name, desc) || desc != "()V") return;
    const auto timer_class = VMS_CL(g_class_index).find(cls);
    if (timer_class == VMS_CL(g_class_index).end()) return;
    const int timer_id = timer_class->second;
    const auto* tick = find_method(timer_id, name, desc, false);
    const auto& tick_pool = VMS_CL(g_classes)[timer_id];
    if (tick_pool.init_state != 2 || !tick || tick->native || (tick->flags & 0x0528) != 0x0008 ||
        !tick->handlers.empty() || tick->code.size() != 23) return;
    const HiddenCanvasLoopCode timer{tick->code};
    if (!timer.matches(0, {184, -1, -1, 178, -1, -1, 101, 136, 179, -1, -1,
                          178, -1, -1, 178, -1, -1, 133, 97, 179, -1, -1, 177}) ||
        !worker_idle_member_is(tick_pool, timer.member(0), 10, "java/lang/System", "currentTimeMillis", "()J") ||
        timer.member(3) != timer.member(11) || timer.member(3) != timer.member(19) ||
        timer.member(8) != timer.member(14)) return;
    const auto system = VMS_CL(g_class_index).find("java/lang/System");
    if (system == VMS_CL(g_class_index).end() || VMS_CL(g_classes)[system->second].init_state != 2) return;
    const auto* native_clock = find_method(system->second, "currentTimeMillis", "()J", false);
    if (!native_clock || !native_clock->native || (native_clock->flags & 0x0028) != 0x0008) return;
    proof.published = canvas_deadline_static(tick_pool, timer.member(3), "J", true);
    const auto elapsed = canvas_deadline_static(tick_pool, timer.member(8), "I", true);
    if (proof.published.slot < 0 || elapsed.slot < 0 ||
        !(proof.published == canvas_deadline_static(pool, code.member(start + 36), "J")) ||
        !(elapsed == canvas_deadline_static(pool, code.member(start + 25), "I"))) return;
    const auto sum = canvas_deadline_static(pool, code.member(start + 22), "I", true);
    proof.period = canvas_deadline_static(pool, code.member(start + 45), "I");
    proof.running = canvas_deadline_static(pool, code.member(start), "Z");
    proof.paused = canvas_deadline_static(pool, code.member(start + 13), "Z");
    if (sum.slot < 0 || proof.period.slot < 0 || proof.running.slot < 0 || proof.paused.slot < 0 ||
        sum == elapsed || sum == proof.period || elapsed == proof.period) return;
    for (const auto& h : method.handlers) {
        if ((h.pc >= start && h.pc < yield + 6) || (h.start < yield + 6 && h.end > start)) return;
    }
    proof.deadline_local = local;
    proof.resume = yield + 3;
}

static bool canvas_deadline_clock_exact(const Value& published, int64_t game_now, int64_t deadline_ms) {
    const int64_t now_ms = game_now / 1000;
    return game_now >= 0 && published.is_long && !published.ref && published.l >= 0 && published.l <= now_ms &&
        deadline_ms >= now_ms && deadline_ms - published.l <= INT32_MAX;
}

static bool canvas_deadline_matches_anchor(const Value& deadline, const Value& anchor) {
    return deadline.is_long && !deadline.ref && deadline.l >= 0 && deadline.l <= INT64_MAX / 1000 &&
        anchor.is_long && !anchor.ref && anchor.l == deadline.l;
}

static void canvas_yield_wait60(JavaThreadContext& t) {
    auto& proof = t.canvas_yield_deadline;
    const auto& exec = VMS_EXEC(g_exec_ctx);
    const auto& clock = VMS_EXEC(g_game_clock);
    const auto reset_streak = [&] { proof.consecutive = 0; };
    if (!hidden_canvas_idle_mode() || VMS_EXEC(g_active_stack) != &t.frames || t.frames.empty() ||
        exec.g_running_thread != &t || exec.g_run_depth != 1 || exec.g_pump_depth != 1 ||
        !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_thrown) || !exec.startup.inputs.empty() || t.unhandled ||
        t.interrupt_exception || t.ref <= 0 || thread_interrupted(t.ref) || t.owned_clock_wait.origin || t.cached_elapsed.active ||
        t.state != ThreadState::Runnable || VMS_EXEC(g_speed_budget_owner) != &t || !t.owned_draws ||
        t.auto_fps.verified_gate_seen || !t.auto_fps.started || t.auto_fps.stable < 5 || t.auto_fps.polls < 4 ||
        t.service_repaints_deferred || VMS_RS(g_repaint) || VMS_RS(g_fb_dirty) || VMS_EXEC(g_speed_frame_open) ||
        VMS_EXEC(g_repaint_yield_handoff) ||
        !VMS_EXEC(g_serial_calls).empty() || !worker_idle_not_locked(t) || !clock.initialized ||
        !std::isfinite(clock.scale) || clock.scale <= 1.01 || clock.scale > 8.0 ||
        (p7audio::g_enabled && !p7audio::fast_ends_ok()) || p7_pending_ends()) {
        reset_streak();
        return;
    }
    const auto& fr = t.frames.back();
    const int canvas = VMS_RS(g_shown);
    if (!fr.method || !fr.entry_checked || fr.sync_monitor || fr.init_class >= 0 || fr.init_super_pending ||
        !fr.stack.empty() || fr.locals.empty() || fr.locals[0].ref != canvas || fr.locals[0].is_long) {
        reset_streak();
        return;
    }
    const size_t classes = VMS_CL(g_classes).size();
    if (proof.method != fr.method || proof.yield != fr.op_pc || proof.epoch != resver::g_epoch ||
        (proof.resume < 0 && proof.class_count != classes)) {
        proof = {};
        proof.method = fr.method;
        proof.yield = fr.op_pc;
        proof.epoch = resver::g_epoch;
        proof.class_count = classes;
        prove_canvas_yield_deadline(fr, proof);
    }
    if (proof.resume < 0 || fr.pc != proof.resume || size_t(proof.deadline_local) >= fr.locals.size()) return;
    const auto& heap = VMS_HEAP(g_heap);
    if (size_t(canvas) >= heap.size() || heap[canvas].is_array || heap[canvas].cls < 0 || size_t(heap[canvas].cls) >= classes) return;
    const auto* shown = find_method(heap[canvas].cls, "isShown", "()Z", true);
    if (!shown || !shown->native || (shown->flags & 0x0028) ||
        VMS_CL(g_classes)[shown->class_id].name != "javax/microedition/lcdui/Displayable") return;
    const auto* running = canvas_deadline_static_value(proof.running);
    const auto* paused = canvas_deadline_static_value(proof.paused);
    const auto* period = canvas_deadline_static_value(proof.period);
    const auto& deadline = fr.locals[proof.deadline_local];
    if (!running || running->is_long || running->ref || running->i != 1 || !paused || paused->is_long ||
        paused->ref || paused->i != 0 || !period || period->is_long || period->ref || period->i < 8 || period->i > 120 ||
        !canvas_deadline_matches_anchor(deadline, fr.locals[2])) {
        reset_streak();
        return;
    }
    for (const auto& peer : VMS_EXEC(g_threads)) {
        if (&peer == &t || peer.state == ThreadState::Terminated) continue;
        if (peer.state != ThreadState::Runnable || peer.executing || !peer.hidden_canvas_idle.parked ||
            peer.hidden_canvas_idle.static_counter ||
            peer.frames.empty() || !hidden_canvas_still_idle(peer, peer.frames.back())) {
            reset_streak();
            return;
        }
    }
    const auto& main = VMS_EXEC(g_main_thread);
    if (!main.frames.empty()) { reset_streak(); return; }
    const int64_t now = paint_clock_us();
    const int64_t game_now = clock.value_us(now), game_deadline = deadline.l * 1000;
    const auto* published = canvas_deadline_static_value(proof.published);
    if (game_now < 0 || game_now >= game_deadline || game_deadline - game_now > int64_t(period->i) * 1000 ||
        !published || !canvas_deadline_clock_exact(*published, game_now, deadline.l)) {
        reset_streak();
        return;
    }
    if (proof.consecutive < 16) { ++proof.consecutive; return; }
    if (now < clock.real_us || now - clock.real_us < 500000 || cooperative_poll_nap_backoff(proof.feedback, now)) return;
    const int64_t timer_room = int64_t(double(game_deadline - game_now) / clock.scale);
    const int64_t host_room = exec.native_poll_host_deadline_us - now;
    const int64_t guard = 150 + proof.feedback.overrun_ewma_us;
    const int64_t draw_due = speed_paint_wait_deadline(speed_period_us(), VMS_EXEC(g_speed_next_us), VMS_EXEC(g_speed_last_paint_us));
    const int64_t draw_room = draw_due > now ? draw_due - now - guard : INT64_MAX;
    const int64_t nap = std::min<int64_t>({500, timer_room - guard, host_room - 1000, draw_room});
    if (nap < 50) return;
    {
        RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile), RuntimeProfile::Kind::PollWait);
        P7_SCOPE(Idle);
        std::this_thread::sleep_for(std::chrono::microseconds(nap));
    }
    const int64_t after = paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if (after >= now) VMS_EXEC(g_poll_wait_us) += after - now;
    cooperative_poll_nap_feedback(proof.feedback, now, after, nap, after);
    if (after < now || after - now >= timer_room || after >= exec.native_poll_host_deadline_us ||
        (draw_due > now && after >= draw_due))
        proof.feedback.backoff_until_us = std::max(proof.feedback.backoff_until_us, after + kCooperativePollBackoffBaseUs);
}
