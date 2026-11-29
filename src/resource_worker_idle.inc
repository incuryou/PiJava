// Included by threading.h. The receiver and request field are rechecked on
// every deferral. The proof and the yield receipt live only in JavaThreadContext.
static bool resource_idle_enabled() {
#if J2ME_OPT_RESOURCE_WORKER_IDLE && defined(__linux__) && !defined(__SWITCH__)
    static const bool enabled = [] {
        const char* value = std::getenv("J2ME_RESOURCE_WORKER_IDLE");
        return value && std::strcmp(value, "1") == 0;
    }();
    return enabled;
#else
    return false;
#endif
}
static bool resource_idle_60_mode() {
    return J2ME_OPT_RESOURCE_WORKER_IDLE60 && VMS_EXEC(g_speed_cap) == 60;
}
static bool resource_idle_active() {
    return (resource_idle_60_mode() || (resource_idle_enabled() && !speed_period_us())) &&
        worker_idle_lifecycle_active();
}
static ResourceWorkerIdle resource_idle_prove_static_dispatch(const Frame& root, const Obj& obj, const Class& cls) {
    // getstatic I; tableswitch 0..2. Both work arms load an interface
    // receiver, call a loader, store state 2, and repeat. State 2 only yields.
    const auto& code = root.method->code;
    using pure_wait_detail::s2;
    using pure_wait_detail::u2;
    constexpr int dispatch = 3, table = 4;
    constexpr int task_size = 15, first_task = table + 24;
    constexpr int yield = first_task + 2 * task_size, repeat = yield + 3;
    if (code.size() != repeat + 3 || code[0] != 178 || code[dispatch] != 170 ||
        code[yield] != 184 || code[repeat] != 167 || repeat + s2(code, repeat) != 0 ||
        !worker_idle_member_is(cls, u2(code, yield), 10, "java/lang/Thread", "yield", "()V")) return {};

    const auto word = [&](int pc) { return int32_t(ru32(code.data() + pc)); };
    if (word(table) != repeat - dispatch || word(table + 4) != 0 ||
        word(table + 8) != 2 || word(table + 20) != yield - dispatch) return {};

    const int state_cp = u2(code, 0);
    const auto* state = worker_idle_private_field(cls, state_cp, "I", true);
    if (!state || state->owner != obj.cls || size_t(state->slot) >= cls.statics.size()) return {};
    const auto& current = cls.statics[state->slot];
    if (current.ref || current.is_long || current.i < 0 || current.i > 1 ||
        root.op_pc != first_task + current.i * task_size + 3) return {};

    const int loader_cp = u2(code, first_task);
    std::string owner, name, type;
    if (loader_cp <= 0 || size_t(loader_cp) >= cls.cp.size() || cls.cp[loader_cp].tag != 9 ||
        !pacing_resolve_member(cls, loader_cp, owner, name, type) ||
        type.size() < 3 || type.front() != 'L' || type.back() != ';') return {};
    const auto tag = [&](int cp, int kind) {
        return cp > 0 && size_t(cp) < cls.cp.size() && cls.cp[cp].tag == kind;
    };
    for (int arm = 0; arm < 2; ++arm) {
        const int pc = first_task + arm * task_size;
        if (word(table + 12 + arm * 4) != pc - dispatch ||
            code[pc] != 178 || u2(code, pc) != loader_cp ||
            code[pc + 3] != 185 || code[pc + 6] != 1 || code[pc + 7] != 0 ||
            code[pc + 8] != 5 || code[pc + 9] != 179 || u2(code, pc + 9) != state_cp ||
            code[pc + 12] != 167 || pc + 12 + s2(code, pc + 12) != 0) return {};
        const int invoke = u2(code, pc + 3);
        if (!tag(invoke, 11)) return {};
        const auto& entry = cls.cp[invoke];
        if (!tag(entry.a, 7) || !tag(entry.b, 12)) return {};
        const auto& signature = cls.cp[entry.b];
        const int interface_name = cls.cp[entry.a].a;
        if (!tag(interface_name, 1) || !tag(signature.a, 1) || !tag(signature.b, 1) ||
            cls.cp[signature.b].utf != "()V") return {};
        const auto& interface_type = cls.cp[interface_name].utf;
        if (type.size() != interface_type.size() + 2 || type.compare(1, interface_type.size(), interface_type) != 0)
            return {};
    }
    ResourceWorkerIdle proof{root.method, obj.generation, resver::g_epoch, yield, state->slot};
    proof.static_dispatch = true;
    return proof;
}
static ResourceWorkerIdle resource_idle_prove(const Frame& root, const Obj& obj) {
    const auto& method = *root.method;
    if (method.native || method.name != "run" || method.desc != "()V" ||
        !method.handlers.empty() ||
        (method.flags & (0x0008 | 0x0010 | 0x0020)) != 0x0010 ||
        obj.cls != method.class_id) return {};
    const auto& cls = VMS_CL(g_classes)[obj.cls];
    if (cls.init_state != 2 || cls.super_id < 0 ||
        VMS_CL(g_classes)[cls.super_id].name != "java/lang/Thread") return {};
    if (resource_idle_60_mode() && !method.code.empty() && method.code.front() == 178)
        return resource_idle_prove_static_dispatch(root, obj, cls);

    // Only an idle branch that reads one private flag, executes the original
    // native yield, and jumps directly back to that flag is admitted. The
    // other branch dispatches a private request kind and can run arbitrary work.
    const auto& code = method.code;
    using pure_wait_detail::s2;
    using pure_wait_detail::u2;
    if (code.size() < 36 || code.size() > 65535 ||
        code[0] != 42 || code[1] != 183 || code[4] != 167 ||
        !worker_idle_member_is(cls, u2(code, 1), 10, "java/lang/Thread", "run", "()V"))
        return {};
    const int yield = int(code.size()) - 6, clear = yield - 5;
    const int head = 4 + s2(code, 4);
    if (head < 7 || head + 24 > clear ||
        code[head] != 42 || code[head + 1] != 180 || code[head + 4] != 153 ||
        head + 4 + s2(code, head + 4) != yield ||
        code[head + 7] != 42 || code[head + 8] != 180 ||
        code[clear] != 42 || code[clear + 1] != 3 || code[clear + 2] != 181 ||
        code[yield] != 184 || code[yield + 3] != 167 ||
        yield + 3 + s2(code, yield + 3) != head ||
        !worker_idle_member_is(cls, u2(code, yield), 10, "java/lang/Thread", "yield", "()V"))
        return {};
    const auto* pending = worker_idle_private_field(cls, u2(code, head + 1), "Z");
    const auto* request = worker_idle_private_field(cls, u2(code, head + 8), "I");
    if (!pending || !request || u2(code, head + 1) != u2(code, clear + 2) ||
        size_t(pending->slot) >= obj.fields.size() || size_t(request->slot) >= obj.fields.size()) return {};

    const int dispatch = head + 11;
    const int table = (dispatch + 4) & ~3;
    if (code[dispatch] != 170 || table + 12 > clear) return {};
    auto word = [&](int pc) { return int32_t(ru32(code.data() + pc)); };
    const int64_t count = int64_t(word(table + 8)) - word(table + 4) + 1;
    if (count < 1 || count > 16 || table + 12 + 4 * count > clear ||
        int64_t(dispatch) + word(table) != clear) return {};
    const int first = table + 12 + 4 * int(count);
    // The lookup must have happened in the request body, including its
    // callees. A lookup in the initial superclass call cannot arm the worker.
    if (root.op_pc < first || root.op_pc >= clear || code[root.op_pc] < 182 || code[root.op_pc] > 185)
        return {};
    for (int n = 0; n < count; ++n) {
        const int64_t target = int64_t(dispatch) + word(table + 12 + 4 * n);
        if (target < first || target >= clear) return {};
    }
    return {&method, obj.generation, resver::g_epoch, yield, pending->slot};
}
static bool resource_idle_live_request(const JavaThreadContext& t, int expected) {
    const auto& proof = t.resource_idle;
    if (!proof.root || proof.epoch != resver::g_epoch ||
        t.ref <= 0 || size_t(t.ref) >= VMS_HEAP(g_heap).size()) return false;
    const auto& obj = VMS_HEAP(g_heap)[t.ref];
    if (obj.cls != proof.root->class_id || obj.generation != proof.generation) return false;
    const auto& cls = VMS_CL(g_classes)[obj.cls];
    if (cls.init_state != 2 || (proof.static_dispatch && !resource_idle_60_mode())) return false;
    const auto& fields = proof.static_dispatch ? cls.statics : obj.fields;
    if (size_t(proof.pending_slot) >= fields.size()) return false;
    const auto& v = fields[proof.pending_slot];
    return !v.ref && !v.is_long && v.i == expected;
}
static uint32_t resource_idle_epoch = 0;
// Record a successful lookup only on the live interpreter stack of the
// resource worker, with its request flag actually set. Mere constant-pool
// mentions and lookups by a host callback do not qualify.
static void resource_worker_saw_asset() {
    auto* t = VMS_EXEC(g_running_thread);
    if (!t || (t->resource_idle.scanned && t->resource_idle.epoch == resver::g_epoch) ||
        !resource_idle_active() ||
        !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_pump_depth) != 1 || VMS_EXEC(g_run_depth) != 1 ||
        VMS_EXEC(g_active_stack) != &t->frames || t->frames.empty() ||
        t->ref <= 0 || size_t(t->ref) >= VMS_HEAP(g_heap).size()) return;
    const auto& root = t->frames.front();
    if (!root.method || !root.entry_checked || root.locals.empty() || root.locals[0].ref != t->ref) return;
    // A later switch to 60 fps may qualify the same dispatcher on a new load.
    if (!resource_idle_60_mode() && !root.method->code.empty() && root.method->code.front() == 178) return;
    t->resource_idle = resource_idle_prove(root, VMS_HEAP(g_heap)[t->ref]);
    t->resource_idle.scanned = true;
    t->resource_idle.epoch = resver::g_epoch;
    // Static dispatch proved the live 0/1 arm together with the loader receipt.
    if (!t->resource_idle.static_dispatch && !resource_idle_live_request(*t, 1)) t->resource_idle.root = nullptr;
    else resource_idle_epoch = resver::g_epoch;
}
static void resource_worker_saw_yield(JavaThreadContext& t) {
    const auto& proof = t.resource_idle;
    if (!proof.root || !resource_idle_active() ||
        VMS_EXEC(g_running_thread) != &t || VMS_EXEC(g_active_stack) != &t.frames ||
        VMS_EXEC(g_pump_depth) != 1 || VMS_EXEC(g_run_depth) != 1 ||
        !VMS_EXEC(g_can_suspend) || !VMS_EXEC(g_yield) || t.frames.size() != 1) return;
    const auto& frame = t.frames.front();
    t.resource_idle.parked = frame.method == proof.root && frame.op_pc == proof.yield_pc &&
        frame.pc == proof.yield_pc + 3 && frame.stack.empty();
}
static bool resource_worker_idle(const JavaThreadContext& t) {
    const auto& proof = t.resource_idle;
    if (!proof.parked || t.frames.size() != 1 || !worker_idle_thread_ready(t) ||
        !resource_idle_live_request(t, proof.static_dispatch ? 2 : 0) || thread_interrupted(t.ref)) return false;
    if (resource_idle_60_mode() && !worker_idle_frame_unowned(t)) return false;
    const auto& frame = t.frames.front();
    if (frame.method != proof.root || !frame.entry_checked || frame.pc != proof.yield_pc + 3 ||
        frame.op_pc != proof.yield_pc || !frame.stack.empty() || frame.sync_monitor ||
        frame.init_class >= 0 || frame.locals.empty() || frame.locals[0].ref != t.ref) return false;
    return worker_idle_not_locked(t);
}
static bool resource_idle_outer() {
    return resource_idle_epoch == resver::g_epoch && resource_idle_active() && worker_idle_host_quiet();
}
#if J2ME_OPT_RESOURCE_WORKER_IDLE60
// The Java thread stays Runnable. At an outer host decision a proved idle
// yield is not work until the original request field or another guard changes.
static bool resource_worker_idle60(const JavaThreadContext& t) {
    return t.resource_idle.parked && resource_idle_60_mode() &&
        resource_idle_outer() && resource_worker_idle(t);
}
#endif
