// A key-edge latch computes pressed = held & ~previous, previous = held.
// Once held == previous and pressed == 0, repeating it is a fixed point.
// Prove that every following predicate can only test bits of this same edge.
// A changed input or a pending host callback restores ordinary Java dispatch.
namespace input_edge_idle {
using Slot = HiddenCanvasIdle::FieldSlot;
using Proof = JavaThreadContext::InputEdgeIdle;

static const Method* static_helper(const Class& caller, int cp, const char* signature) {
    std::string owner, name, desc;
    if (cp <= 0 || size_t(cp) >= caller.cp.size() || caller.cp[cp].tag != 10 ||
        !pacing_resolve_member(caller, cp, owner, name, desc) || desc != signature) return nullptr;
    const auto loaded = VMS_CL(g_class_index).find(owner);
    if (loaded == VMS_CL(g_class_index).end() || VMS_CL(g_classes)[loaded->second].init_state != 2) return nullptr;
    const auto* method = find_method(loaded->second, name, desc, false);
    return method && method->class_id == loaded->second && !method->native &&
        (method->flags & 0x0528) == 0x0008 && method->handlers.empty() ? method : nullptr;
}

static bool mask_test(const Class& caller, int cp, Slot pressed) {
    const auto* method = static_helper(caller, cp, "(I)Z");
    if (!method || method->max_locals < 1 || method->code.size() != 12) return false;
    const HiddenCanvasLoopCode code{method->code};
    // return (pressed & mask) != 0;
    return code.matches(0, {178,-1,-1,26,126,153,0,5,4,172,3,172}) &&
        canvas_deadline_static(VMS_CL(g_classes)[method->class_id], code.member(0), "I") == pressed;
}

static bool mask_predicate(const Class& caller, int cp, Slot pressed) {
    const auto* method = static_helper(caller, cp, "()Z");
    if (!method) return false;
    const HiddenCanvasLoopCode code{method->code};
    const auto& owner = VMS_CL(g_classes)[method->class_id];
    // A constant mask, a flag-selected mask, or (selected mask | constant).
    if (code.code.size() == 7 && code.matches(0,{17,-1,-1,184,-1,-1,172}))
        return mask_test(owner, code.member(3), pressed);
    if (code.code.size() == 20 &&
        code.matches(0,{178,-1,-1,153,0,10,17,-1,-1,184,-1,-1,172,17,-1,-1,184,-1,-1,172}))
        return canvas_deadline_static(owner, code.member(0), "Z").slot >= 0 &&
            mask_test(owner, code.member(9), pressed) && mask_test(owner, code.member(16), pressed);
    return method->max_locals >= 1 && code.code.size() == 28 &&
        code.matches(0,{3,59,178,-1,-1,153,0,10,17,-1,-1,59,167,0,7,17,-1,-1,59,
                        26,17,-1,-1,128,184,-1,-1,172}) &&
        canvas_deadline_static(owner, code.member(2), "Z").slot >= 0 &&
        mask_test(owner, code.member(24), pressed);
}

static bool prove(const Method& method, int yield, Proof& proof) {
    const HiddenCanvasLoopCode code{method.code};
    if (!code.matches(yield, {184,-1,-1,167,-1,-1}) || method.native ||
        (method.flags & 0x0020) || method.desc != "()Z" || method.class_id < 0 ||
        size_t(method.class_id) >= VMS_CL(g_classes).size()) return false;
    const int head = code.branch(yield + 3);
    if (!code.matches(head, {184,-1,-1}) || head >= yield || yield - head > 67) return false;
    const auto& owner = VMS_CL(g_classes)[method.class_id];
    const auto thread = VMS_CL(g_class_index).find("java/lang/Thread");
    if (!worker_idle_member_is(owner, code.member(yield), 10, "java/lang/Thread", "yield", "()V") ||
        thread == VMS_CL(g_class_index).end() || VMS_CL(g_classes)[thread->second].init_state != 2) return false;
    const auto* native = find_method(thread->second, "yield", "()V", false);
    if (!native || !native->native || (native->flags & 0x0028) != 0x0008) return false;
    for (const auto& h : method.handlers)
        if ((h.pc >= head && h.pc < yield + 6) || (h.start < yield + 6 && h.end > head)) return false;
    const auto* latch = static_helper(owner, code.member(head), "()V");
    if (!latch || latch->code.size() != 19) return false;
    const HiddenCanvasLoopCode update{latch->code};
    if (!update.matches(0,{178,-1,-1,2,130,178,-1,-1,126,179,-1,-1,178,-1,-1,179,-1,-1,177})) return false;
    const auto& fields = VMS_CL(g_classes)[latch->class_id];
    const Slot held = canvas_deadline_static(fields, update.member(5), "I");
    const Slot previous = canvas_deadline_static(fields, update.member(15), "I", true);
    const Slot pressed = canvas_deadline_static(fields, update.member(9), "I", true);
    if (held.slot < 0 || previous.slot < 0 || pressed.slot < 0 || held == previous || held == pressed ||
        previous == pressed || !(held == canvas_deadline_static(fields, update.member(12), "I")) ||
        !(previous == canvas_deadline_static(fields, update.member(0), "I"))) return false;
    // Each failed mask test advances to the next test (or yield); success returns a boolean.
    if (yield == head + 3 || (yield - head - 3) % 8 != 0) return false;
    for (int p = head + 3; p < yield; p += 8) {
        if (!code.matches(p,{184,-1,-1,153,0,5,-1,172}) ||
            (code.code[p+6] != 3 && code.code[p+6] != 4) || !mask_predicate(owner, code.member(p), pressed)) return false;
    }
    proof.held = held;
    proof.previous = previous;
    proof.pressed = pressed;
    return true;
}

static bool stationary(const Proof& proof) {
    const auto* held = canvas_deadline_static_value(proof.held);
    const auto* previous = canvas_deadline_static_value(proof.previous);
    const auto* pressed = canvas_deadline_static_value(proof.pressed);
    return held && !held->ref && !held->is_long && previous && !previous->ref && !previous->is_long &&
        held->i == previous->i && pressed && !pressed->ref && !pressed->is_long && pressed->i == 0;
}
}

static bool input_edge_idle60(const JavaThreadContext& t) {
    if (t.frames.empty() || t.executing || t.state != ThreadState::Runnable ||
        VMS_EXEC(g_speed_cap) != 60 || VMS_EXEC(g_game_clock_mode) != 60 || r4::state.active) return false;
    const auto& fr = t.frames.back();
    if (!fr.method || fr.op_pc < 0 || fr.pc != fr.op_pc + 3 || size_t(fr.pc) >= fr.method->code.size() ||
        fr.method->code[fr.op_pc] != 184 || fr.method->code[fr.pc] != 167 || !fr.entry_checked ||
        !fr.stack.empty() || fr.init_class >= 0 || fr.init_super_pending || fr.sync_monitor) return false;
    auto& proof = t.input_edge_idle;
    const size_t classes = VMS_CL(g_classes).size();
    if (proof.method != fr.method || proof.yield != fr.op_pc || proof.epoch != resver::g_epoch ||
        (proof.pressed.slot < 0 && proof.class_count != classes)) {
        proof = {};
        proof.method = fr.method;
        proof.yield = fr.op_pc;
        proof.epoch = resver::g_epoch;
        proof.class_count = classes;
        input_edge_idle::prove(*fr.method, fr.op_pc, proof);
    }
    if (proof.pressed.slot < 0 || !hidden_canvas_idle_mode() || VMS_EXEC(g_execution_profile).enabled ||
        !worker_idle_host_quiet() || !VMS_EXEC(g_exec_ctx).startup.inputs.empty() ||
        t.ref <= 0 || size_t(t.ref) >= VMS_HEAP(g_heap).size() || t.unhandled || t.interrupt_exception ||
        t.service_repaints_deferred || t.monitor || t.wake || t.wake_us || t.sleep_sample_due ||
        t.owned_clock_wait.origin || t.cached_elapsed.active || t.frame_sleep_bridge ||
        VMS_EXEC(g_speed_frame_open) || VMS_EXEC(g_repaint_yield_handoff)) return false;
    // Even a same-value putstatic revokes a counter gate observing its destination.
    // Let the original store perform the cancellation on the normal dispatch path.
    if (counter_gate_watched_static(proof.pressed.owner, proof.pressed.slot) ||
        counter_gate_watched_static(proof.previous.owner, proof.previous.slot)) return false;
    return input_edge_idle::stationary(proof) && !thread_interrupted(t.ref) && worker_idle_not_locked(t);
}
