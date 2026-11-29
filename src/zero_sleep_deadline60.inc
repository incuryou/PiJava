// Preserve the real Thread.sleep(0), both clock reads, local stores and
// backedge. Only a proven waiting iteration can use a short host wait.
using ZeroSleepDeadline = JavaThreadContext::ZeroSleepDeadline;

static void prove_zero_sleep_deadline(const Frame& fr, ZeroSleepDeadline& proof) {
    const auto& method = *fr.method;
    const auto& pool = VMS_CL(g_classes)[method.class_id];
    const auto& code = method.code;
    const int start = fr.op_pc - 17;
    if (start < 4 || fr.op_pc + 13 > int(code.size()) || method.native || (method.flags & 0x0028)) return;
    const auto cp = [&](int pc) { return pure_wait_detail::u2(code, pc); };
    const auto branch = [&](int pc) { return pc + pure_wait_detail::s2(code, pc); };
    const auto matches = [&](int pc, std::initializer_list<int> bytes) {
        if (pc < 0 || size_t(pc) > code.size() || bytes.size() > code.size() - size_t(pc)) return false;
        for (const auto op : bytes) {
            if (op >= 0 && code[pc] != op) return false;
            ++pc;
        }
        return true;
    };
    if (!matches(start - 4, {184, -1, -1, -1}) ||
        !matches(start, {-1, -1, 101, 20, -1, -1, 148, 156, -1, -1, -1, -1, 148, 155, -1, -1,
                         9, 184, -1, -1, 184, -1, -1, -1, 167, -1, -1, 167, -1, -1}) ||
        branch(start + 7) != start + 27 || branch(start + 13) != start + 27 || branch(start + 24) != start ||
        branch(start + 27) >= start - 4 || branch(start + 27) < 0 || cp(start - 4) != cp(start + 20)) return;
    const int sample = int(code[start]) - 30;
    const int anchor = int(code[start + 1]) - 30;
    if (sample < 1 || sample > 3 || anchor < 1 || anchor > 3 || std::abs(sample - anchor) < 2 ||
        std::max(sample, anchor) + 1 >= method.max_locals || code[start - 1] != sample + 63 ||
        code[start + 10] != code[start] || code[start + 11] != code[start + 1] || code[start + 23] != sample + 63) return;
    std::string cls, name, desc;
    const auto native = [&](int pc, const char* owner, const char* member, const char* signature) {
        const int index = cp(pc);
        return index > 0 && size_t(index) < pool.cp.size() && pool.cp[index].tag == 10 &&
            pacing_resolve_member(pool, index, cls, name, desc) && cls == owner && name == member && desc == signature &&
            pure_wait_native_static(owner, member, signature, nullptr);
    };
    if (!native(fr.op_pc, "java/lang/Thread", "sleep", "(J)V") ||
        !native(start + 20, "java/lang/System", "currentTimeMillis", "()J")) return;
    const int c = cp(start + 3);
    if (c <= 0 || size_t(c) >= pool.cp.size() || pool.cp[c].tag != 5) return;
    const int64_t period = pool.cp[c].l;
    if (period < 8 || period > 120) return;
    for (const auto& h : method.handlers) {
        if ((h.pc >= start - 4 && h.pc < start + 27) ||
            (h.start < start + 27 && h.end > start - 4 && (h.start > start - 4 || h.end < start + 27))) return;
    }
    proof.anchor_local = anchor;
    proof.sample_local = sample;
    proof.period = period;
}

static void zero_sleep_wait60(JavaThreadContext& t) {
    const auto& exec = VMS_EXEC(g_exec_ctx);
    const auto& clock = VMS_EXEC(g_game_clock);
    if (VMS_EXEC(g_speed_cap) != 60 || VMS_EXEC(g_game_clock_mode) != 60 || r4::state.active ||
        VMS_EXEC(g_running_thread) != &t || VMS_EXEC(g_active_stack) != &t.frames || t.frames.empty() ||
        exec.g_pump_depth != 1 || exec.g_run_depth != 1 || exec.native_call_depth != 1 ||
        !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_thrown) || startup_state_blocked() || !exec.startup.inputs.empty() ||
        exec.startup.flush_pending || !exec.startup.cleanup_releases.empty() || startup_resume_pending() || VMS_RS(g_alert_deadline) ||
        VMS_DIAG(g_p1_profile).active || VMS_PLAT(g_host_frozen236) || VMS_EXEC(g_lifecycle_busy) ||
        VMS_EXEC(g_midlet_resume) || t.unhandled || t.state != ThreadState::Runnable || t.service_repaints_deferred ||
        VMS_EXEC(g_speed_budget_owner) != &t || t.cached_elapsed.active || t.auto_fps.verified_gate_seen ||
        !t.auto_fps.started || t.auto_fps.polls < 16 || !clock.initialized || !std::isfinite(clock.scale) ||
        clock.scale < 1.0 || clock.scale > 8.0 || (clock.scale <= 1.01 && t.auto_fps.stable < 5) ||
        !VMS_EXEC(g_serial_calls).empty() || VMS_EXEC(g_speed_frame_open) || VMS_EXEC(g_repaint_yield_handoff) ||
        (p7audio::g_enabled && !p7audio::fast_ends_ok())) return;
    const auto& fr = t.frames.back();
    if (!fr.method || !fr.entry_checked || fr.sync_monitor || fr.init_class >= 0 || fr.init_super_pending ||
        fr.pc != fr.op_pc + 3 || !fr.stack.empty() || fr.locals.empty() || fr.locals[0].is_long ||
        fr.locals[0].ref != VMS_RS(g_current)) return;
    auto& proof = t.zero_sleep_deadline;
    if (proof.method != fr.method || proof.pc != fr.op_pc || proof.epoch != resver::g_epoch) {
        proof = {};
        proof.method = fr.method;
        proof.pc = fr.op_pc;
        proof.epoch = resver::g_epoch;
        prove_zero_sleep_deadline(fr, proof);
    }
    if (!proof.period || size_t(std::max(proof.anchor_local, proof.sample_local)) >= fr.locals.size()) return;
    const auto& anchor = fr.locals[proof.anchor_local];
    const auto& sample = fr.locals[proof.sample_local];
    if (!anchor.is_long || anchor.ref || !sample.is_long || sample.ref || anchor.l < 0 || sample.l < anchor.l ||
        anchor.l > INT64_MAX / 1000 - proof.period || sample.l - anchor.l >= proof.period) return;
    const int64_t checked = paint_clock_us();
    int64_t peer_room = 0;
    if (!pure_wait_quiet(t, true, peer_room)) return;
    const int64_t now = paint_clock_us();
    if (now < checked || now < clock.real_us || now - clock.real_us < 500000 ||
        cooperative_poll_nap_backoff(proof.feedback, now)) return;
    if (peer_room != INT64_MAX) peer_room = std::max<int64_t>(0, peer_room - (now - checked));
    const int64_t game_now = clock.value_us(now), game_deadline = (anchor.l + proof.period) * 1000;
    if (game_now / 1000 < sample.l || game_now >= game_deadline) return;
    const int64_t time_room = int64_t(double(game_deadline - game_now) / clock.scale);
    const int64_t paint_due = speed_paint_wait_deadline(speed_period_us(), VMS_EXEC(g_speed_next_us), VMS_EXEC(g_speed_last_paint_us));
    const int64_t guard = 150 + proof.feedback.overrun_ewma_us;
    const int64_t paint_room = paint_due > now ? paint_due - now - guard : INT64_MAX;
    const int64_t request = std::min<int64_t>({500, time_room - guard, paint_room, peer_room - 1000,
                                               exec.native_poll_host_deadline_us - now - 1000});
    if (request < 50) return;
    {
        RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile), RuntimeProfile::Kind::PollWait);
        P7_SCOPE(Idle);
        std::this_thread::sleep_for(std::chrono::microseconds(request));
    }
    const int64_t after = paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if (after >= now) VMS_EXEC(g_poll_wait_us) += after - now;
    cooperative_poll_nap_feedback(proof.feedback, now, after, request, after);
    if (after < now || after - now >= time_room || after >= exec.native_poll_host_deadline_us ||
        (paint_due > now && after >= paint_due))
        proof.feedback.backoff_until_us = std::max(proof.feedback.backoff_until_us, after + kCooperativePollBackoffBaseUs);
}
