// A hidden Canvas can leave a worker in a read-only loop. At an existing
// interpreter checkpoint, return the slice to the host and recheck the exact
// loop guards on the next scheduling decision. The Java thread stays Runnable.
using HiddenCanvasIdle = JavaThreadContext::HiddenCanvasIdle;

struct HiddenCanvasLoopCode {
    const std::vector<uint8_t>& code;

    bool matches(int pc, std::initializer_list<int> pattern) const {
        if (pc < 0 || size_t(pc) > code.size() || pattern.size() > code.size() - size_t(pc)) return false;
        for (int op : pattern) {
            if (op >= 0 && code[pc] != op) return false;
            ++pc;
        }
        return true;
    }

    int member(int pc) const { return pure_wait_detail::u2(code, pc); }
    int branch(int pc) const { return pc + pure_wait_detail::s2(code, pc); }
};

static bool hidden_canvas_static_backedge(const Frame& fr) {
    return (fr.pc == 3 || fr.pc == 10) && fr.op_pc == fr.pc + 91;
}

static HiddenCanvasIdle::FieldSlot hidden_canvas_field(const Class& owner, int cp, int receiver_class,
                                                       const char* descriptor, int* reference_class = nullptr) {
    std::string cls, name, desc;
    const auto& classes = VMS_CL(g_classes);
    if (cp <= 0 || size_t(cp) >= owner.cp.size() || owner.cp[cp].tag != 9 ||
        !pacing_resolve_member(owner, cp, cls, name, desc) || cls != classes[receiver_class].name) return {};
    if (descriptor && desc != descriptor) return {};
    const auto* f = find_field(receiver_class, name, desc);
    if (!f || f->owner != receiver_class || f->is_static || f->slot < 0 || (f->flags & 0x0040)) return {};
    if (reference_class) {
        if (desc.size() < 3 || desc.front() != 'L' || desc.back() != ';') return {};
        const auto found = VMS_CL(g_class_index).find(desc.substr(1, desc.size() - 2));
        if (found == VMS_CL(g_class_index).end()) return {};
        *reference_class = found->second;
    }
    return {f->owner, f->slot};
}

// A Java static accessor qualifies only when its initialized declaring class
// takes the Canvas as its sole argument and the entire body reads one reference.
static HiddenCanvasIdle::FieldSlot hidden_canvas_state_field(const Class& owner, int cp, int canvas_class,
                                                             int& state_class) {
    std::string cls, name, desc;
    const auto& classes = VMS_CL(g_classes);
    if (cp <= 0 || size_t(cp) >= owner.cp.size() || owner.cp[cp].tag != 10 ||
        !pacing_resolve_member(owner, cp, cls, name, desc) || cls != classes[canvas_class].name ||
        classes[canvas_class].init_state != 2) return {};
    const auto* m = find_method(canvas_class, name, desc, false);
    if (!m || m->class_id != canvas_class || m->native || (m->flags & 0x0528) != 0x0008 ||
        !m->handlers.empty() || m->code.size() != 5) return {};
    const HiddenCanvasLoopCode getter{m->code};
    if (!getter.matches(0, {42, 180, -1, -1, 176})) return {};
    const auto state = hidden_canvas_field(classes[canvas_class], getter.member(1), canvas_class, nullptr, &state_class);
    if (state.slot < 0 || desc != "(L" + cls + ";)L" + classes[state_class].name + ";") return {};
    return state;
}

static void prove_hidden_canvas_loop(const Method& method, HiddenCanvasIdle& proof) {
    const auto& owner = VMS_CL(g_classes)[method.class_id];
    const HiddenCanvasLoopCode code{method.code};
    if (method.native || method.name != "run" || method.desc != "()V" || (method.flags & 0x0028)) return;
    const auto is_shown = [&](int pc) {
        return worker_idle_member_is(owner, code.member(pc), 10, "javax/microedition/lcdui/Displayable", "isShown", "()Z");
    };
    const auto canvas = VMS_CL(g_class_index).find("javax/microedition/lcdui/Canvas");
    if (canvas == VMS_CL(g_class_index).end()) return;

    // The startup branch jumps straight to a private static counter check.
    // When isShown is false, these two branches never execute the visible work.
    int visibility = -1;
    if (code.matches(0, {167, -1, -1}) && code.branch(0) == 86) {
        visibility = 3;
    } else if (code.matches(0, {178, -1, -1, 4, 162, -1, -1, 167, -1, -1}) &&
               code.branch(4) == 121 && code.branch(7) == 93 &&
               worker_idle_private_field(owner, code.member(0), "I", true)) {
        visibility = 10;
    }
    if (visibility >= 0) {
        const int compare = visibility + 83;
        if (!code.matches(visibility, {42, 182, -1, -1, 153, -1, -1}) ||
            code.branch(visibility + 4) != compare || !is_shown(visibility + 1) ||
            !code.matches(compare, {178, -1, -1, 42, 180, -1, -1, 148, 155, -1, -1}) ||
            code.branch(compare + 8) != visibility || !class_assignable(method.class_id, canvas->second)) return;
        const auto* counter = worker_idle_private_field(owner, code.member(compare), "J", true);
        const auto* limit = worker_idle_private_field(owner, code.member(compare + 4), "J");
        if (!counter || !limit || counter->owner != method.class_id || limit->owner != method.class_id) return;
        proof.guard = {counter->owner, counter->slot};
        proof.stop = {limit->owner, limit->slot};
        proof.canvas_class = canvas->second;
        proof.visibility_check = visibility;
        proof.back = compare;
        proof.static_counter = true;
        return;
    }

    // Read two instance counters, check the native visibility, and go back
    // without updating the counters while the receiver is hidden.
    if (code.matches(0, {42, 180, -1, -1, 42, 180, -1, -1, 148, 158, -1, -1,
                         167, -1, -1, 42, 182, -1, -1, 153, -1, -1})) {
        const int back = code.branch(19);
        if (code.branch(9) != 15 || back <= 21 || !code.matches(back, {167, -1, -1}) ||
            code.branch(back) != 0 || code.branch(12) <= back + 2 ||
            !is_shown(16) || !class_assignable(method.class_id, canvas->second)) return;
        proof.guard = hidden_canvas_field(owner, code.member(1), method.class_id, "J");
        proof.stop = hidden_canvas_field(owner, code.member(5), method.class_id, "J");
        if (proof.guard.slot < 0 || proof.stop.slot < 0) return;
        proof.canvas_class = canvas->second;
        proof.visibility_check = 15;
        proof.back = back;
        return;
    }

    // The worker reads its Canvas's hidden flag through an exact accessor.
    // The hidden arm only reads the stop flag and jumps back when it is clear.
    if (!code.matches(0, {42, 180, -1, -1, 184, -1, -1, 180, -1, -1, 154, -1, -1,
                          42, 180, -1, -1, 182, -1, -1, 153, -1, -1})) return;
    const int back = code.branch(10);
    if (back <= 22 || code.branch(20) != back || !is_shown(17) ||
        !code.matches(back, {42, 180, -1, -1, 184, -1, -1, 180, -1, -1, 153, -1, -1}) ||
        code.branch(back + 10) != 0 || code.member(1) != code.member(14) ||
        code.member(1) != code.member(back + 1) || code.member(4) != code.member(back + 4)) return;

    int canvas_class = -1;
    proof.canvas = hidden_canvas_field(owner, code.member(1), method.class_id, nullptr, &canvas_class);
    if (proof.canvas.slot < 0 || !class_assignable(canvas_class, canvas->second)) return;
    int state_class = -1;
    proof.state = hidden_canvas_state_field(owner, code.member(4), canvas_class, state_class);
    if (proof.state.slot < 0) return;
    proof.guard = hidden_canvas_field(owner, code.member(7), state_class, "Z");
    proof.stop = hidden_canvas_field(owner, code.member(back + 7), state_class, "Z");
    if (proof.guard.slot < 0 || proof.stop.slot < 0) return;
    proof.canvas_class = canvas->second;
    proof.back = back;
}

static bool hidden_canvas_idle_mode(bool static_counter = false) {
    const int cap = VMS_EXEC(g_speed_cap);
    return (cap == 60 || (static_counter && cap == 30)) && VMS_EXEC(g_game_clock_mode) == cap && worker_idle_lifecycle_active() &&
        !VMS_EXEC(g_exec_ctx).event_callback_owner && !startup_state_blocked() && !VMS_DIAG(g_p1_profile).active &&
        VMS_RS(g_current) > 0 && VMS_RS(g_current) == VMS_RS(g_shown);
}

#if J2ME_OPT_FAST_DISPATCH && J2ME_OPT_HIDDEN_CANVAS_IDLE60
static bool hidden_canvas_pending_backedge(const Frame& fr) {
    const int pc = fr.pc;
    if (pc != 94 && pc != 101) return false;
    const HiddenCanvasLoopCode code{fr.method->code};
    return code.matches(pc - 1, {148, 155, 255, 165}) && fr.stack.size() == 1 &&
        fr.stack.back().i < 0 && hidden_canvas_idle_mode(true);
}
#endif

static const Value* hidden_canvas_live_field(int ref, HiddenCanvasIdle::FieldSlot field) {
    const auto& heap = VMS_HEAP(g_heap);
    if (ref <= 0 || size_t(ref) >= heap.size()) return nullptr;
    const auto& obj = heap[ref];
    if (obj.cls < 0 || size_t(obj.cls) >= VMS_CL(g_classes).size() || obj.is_array ||
        !class_assignable(obj.cls, field.owner) || size_t(field.slot) >= obj.fields.size())
        return nullptr;
    return &obj.fields[field.slot];
}

static bool hidden_canvas_still_idle(const JavaThreadContext& t, const Frame& fr) {
    const auto& proof = t.hidden_canvas_idle;
    const bool loop_pc = proof.static_counter
        ? fr.pc == proof.visibility_check && fr.op_pc == proof.back + 8
        : fr.pc == 0 || fr.pc == proof.back || fr.pc == proof.visibility_check;
    if (proof.back < 0 || proof.method != fr.method || proof.epoch != resver::g_epoch ||
        !loop_pc ||
        !fr.entry_checked || fr.sync_monitor || fr.init_class >= 0 || fr.init_super_pending ||
        !fr.stack.empty() || fr.locals.empty() || fr.locals[0].is_long ||
        t.state != ThreadState::Runnable || t.ref <= 0 || size_t(t.ref) >= VMS_HEAP(g_heap).size() ||
        t.unhandled || t.interrupt_exception || t.service_repaints_deferred || t.monitor || t.wake || t.wake_us ||
        t.frame_due_us || t.frame_sleep_bridge || t.owned_clock_wait.origin || t.cached_elapsed.active ||
        thread_interrupted(t.ref) || !worker_idle_not_locked(t)) return false;
    const int receiver = fr.locals[0].ref;
    int canvas = receiver, state = receiver;
    if (proof.canvas.slot >= 0) {
        const auto* target = hidden_canvas_live_field(receiver, proof.canvas);
        if (!target || target->is_long) return false;
        canvas = target->ref;
        const auto* flags = hidden_canvas_live_field(canvas, proof.state);
        if (!flags || flags->is_long) return false;
        state = flags->ref;
    }
    const auto& heap = VMS_HEAP(g_heap);
    const auto& classes = VMS_CL(g_classes);
    if (canvas <= 0 || canvas == VMS_RS(g_shown) || size_t(canvas) >= heap.size() ||
        heap[canvas].is_array || heap[canvas].cls < 0 || size_t(heap[canvas].cls) >= classes.size()) return false;
    const int actual = heap[canvas].cls;
    if (actual != proof.checked_class) {
        proof.checked_class = actual;
        const auto* query = find_method(actual, "isShown", "()Z", true);
        proof.native_visibility = class_assignable(actual, proof.canvas_class) && query && query->native &&
            !(query->flags & 0x0028) && classes[query->class_id].name == "javax/microedition/lcdui/Displayable";
    }
    if (!proof.native_visibility) return false;
    if (proof.static_counter) {
        if (proof.guard.owner < 0 || size_t(proof.guard.owner) >= classes.size()) return false;
        const auto& counter_class = classes[proof.guard.owner];
        if (counter_class.init_state != 2 || size_t(proof.guard.slot) >= counter_class.statics.size()) return false;
        const auto& counter = counter_class.statics[proof.guard.slot];
        const auto* limit = hidden_canvas_live_field(receiver, proof.stop);
        return limit && counter.is_long && limit->is_long && !counter.ref && !limit->ref && counter.l < limit->l;
    }
    const auto* guard = hidden_canvas_live_field(state, proof.guard);
    const auto* stop = hidden_canvas_live_field(state, proof.stop);
    if (!guard || !stop || guard->ref || stop->ref) return false;
    if (proof.canvas.slot < 0) return guard->is_long && stop->is_long && guard->l <= stop->l;
    return !guard->is_long && !stop->is_long && guard->i == 1 && stop->i == 0;
}

static bool hidden_canvas_idle_checkpoint(JavaThreadContext& t, const Frame& fr) {
    const bool static_edge = hidden_canvas_static_backedge(fr);
    if (!fr.method || fr.method->code.size() < 23 || (!static_edge && fr.method->code[0] != 42) ||
        !fr.stack.empty() || VMS_EXEC(g_running_thread) != &t || VMS_EXEC(g_pump_depth) != 1 ||
        VMS_EXEC(g_run_depth) != 1 || (t.frames.size() != 1 && t.frames.size() != 2) ||
        VMS_EXEC(g_thrown) || !hidden_canvas_idle_mode(static_edge)) return false;
    if (t.frames.size() == 2) {
        const auto* entry = t.frames.front().method;
        if (!entry || entry->name != "run" || VMS_CL(g_classes)[entry->class_id].name != "java/lang/Thread") return false;
    }
    auto& proof = t.hidden_canvas_idle;
    const size_t classes = VMS_CL(g_classes).size();
    if (proof.method != fr.method || proof.epoch != resver::g_epoch || (proof.back < 0 && proof.class_count != classes)) {
        proof = {};
        proof.method = fr.method;
        proof.epoch = resver::g_epoch;
        proof.class_count = classes;
        prove_hidden_canvas_loop(*fr.method, proof);
    }
    if (static_edge != proof.static_counter) return false;
    const bool was_parked = proof.parked;
    proof.parked = hidden_canvas_still_idle(t, fr);
    if (wait_trace_on && proof.static_counter && proof.parked && !was_parked)
        log_line("HIDDEN_CANVAS_IDLE phase=park cap=" + std::to_string(VMS_EXEC(g_speed_cap)) +
                 " thread=" + std::to_string(t.ref) + " receiver=" + std::to_string(fr.locals[0].ref) +
                 " bci=" + std::to_string(fr.op_pc));
    return proof.parked;
}

static bool hidden_canvas_worker_idle60(const JavaThreadContext& t) {
    return t.hidden_canvas_idle.parked && !t.executing && !t.frames.empty() &&
        !VMS_EXEC(g_run_depth) && !VMS_EXEC(g_pump_depth) && hidden_canvas_idle_mode(t.hidden_canvas_idle.static_counter) &&
        hidden_canvas_still_idle(t, t.frames.back());
}
