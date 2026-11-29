// A cooperative Thread backed by a Runnable can stop consuming turns while
// its audio command loop only stores the already-current idle sentinel.
static constexpr const char* audio_bank_type = "[Ljavax/microedition/media/Player;";
static constexpr int audio_yield_pc = 62, audio_resume_pc = audio_yield_pc + 3;

static bool audio_worker_player_start(const Class& cls, int cp) {
    const auto tag = [&](int index, int kind) {
        return index > 0 && size_t(index) < cls.cp.size() && cls.cp[index].tag == kind;
    };
    if (!tag(cp, 11)) return false;
    const auto& member = cls.cp[cp];
    if (!tag(member.a, 7) || !tag(member.b, 12)) return false;
    const auto& signature = cls.cp[member.b];
    const int owner = cls.cp[member.a].a;
    return tag(owner, 1) && tag(signature.a, 1) && tag(signature.b, 1) &&
        cls.cp[owner].utf == "javax/microedition/media/Player" &&
        cls.cp[signature.a].utf == "start" && cls.cp[signature.b].utf == "()V";
}

static void audio_worker_prove(const Method& method, const Class& cls, AudioWorkerIdle& proof) {
    const auto& code = method.code;
    if (method.native || method.name != "run" || method.desc != "()V" ||
        (method.flags & (0x0008 | 0x0010 | 0x0020)) != 0x0010 ||
        code.size() != 82 || method.handlers.size() != 1) return;
    const Handler& handler = method.handlers.front();
    if (handler.start != 0 || handler.end != audio_resume_pc || handler.pc != 68) return;

    using pure_wait_detail::u2;
    const auto bytes = [&](int pc, std::initializer_list<uint8_t> sequence) {
        return std::equal(sequence.begin(), sequence.end(), code.begin() + pc);
    };
    const auto member = [&](int pc, int opcode, int cp) { return code[pc] == opcode && u2(code, pc) == cp; };
    const int pending_cp = u2(code, 1), selected_cp = u2(code, 5);
    const int last_cp = u2(code, 24), bank_cp = u2(code, 34);
    const uint8_t idle = code[75];

    // The idle branch reads the two command fields and returns to the same
    // native yield. Its only store resets the selected command to idle.
    if (!idle || idle > 127 || !bytes(0, {42, 180}) || !bytes(4, {42, 180}) ||
        !bytes(8, {162, 0, audio_yield_pc - 8}) ||
        code[audio_yield_pc] != 184 || !worker_idle_member_is(cls, u2(code, audio_yield_pc),
            10, "java/lang/Thread", "yield", "()V") ||
        !bytes(audio_resume_pc, {167, 0, 8}) || !bytes(73, {42, 16, idle}) ||
        !member(76, 181, selected_cp) || !bytes(79, {167, 255, 177})) return;

    // A pending command goes through the original state writes and array
    // lookup, then calls MIDP Player.start if a player exists.
    if (!bytes(11, {42, 42}) || !member(13, 180, pending_cp) || !member(16, 181, selected_cp) ||
        !bytes(19, {42, 42}) || !member(21, 180, selected_cp) || !member(24, 181, last_cp) ||
        !bytes(27, {42, 16, idle}) || !member(30, 181, pending_cp) ||
        code[33] != 42 || !member(34, 180, bank_cp) || code[37] != 42 ||
        !member(38, 180, selected_cp) || !bytes(41, {50, 198, 0, 31}) ||
        code[45] != 42 || !member(46, 180, bank_cp) || code[49] != 42 ||
        !member(50, 180, selected_cp) || !bytes(53, {50, 185}) ||
        !audio_worker_player_start(cls, u2(code, 54)) ||
        !bytes(57, {1, 0, 167, 0, 14}) || !bytes(68, {89, 76, 182}) ||
        !worker_idle_member_is(cls, u2(code, 70), 10, "java/lang/Throwable", "printStackTrace", "()V")) return;

    const auto* selected = worker_idle_private_field(cls, selected_cp, "I");
    const auto* pending = worker_idle_private_field(cls, pending_cp, "I");
    const auto* last = worker_idle_private_field(cls, last_cp, "I");
    const auto* bank = worker_idle_private_field(cls, bank_cp, audio_bank_type);
    const auto resolves_to = [&](const Field* f) {
        return f && f->owner == method.class_id && find_field(method.class_id, f->name, f->desc) == f;
    };
    if (!resolves_to(selected) || !resolves_to(pending) || !resolves_to(last) || !resolves_to(bank) ||
        selected->slot == pending->slot || selected->slot == last->slot || pending->slot == last->slot ||
        bank->slot == selected->slot || bank->slot == pending->slot || bank->slot == last->slot) return;

    proof.selected_slot = selected->slot;
    proof.pending_slot = pending->slot;
    proof.bank_slot = bank->slot;
    proof.idle_command = idle;
}

static const Frame* audio_worker_frame(const JavaThreadContext& t) {
    const auto& heap = VMS_HEAP(g_heap);
    const auto& classes = VMS_CL(g_classes);
    if (t.frames.size() != 2 || t.ref <= 0 || size_t(t.ref) >= heap.size()) return nullptr;
    const auto& thread = heap[t.ref];
    const auto& wrapper = t.frames.front();
    const auto& frame = t.frames.back();
    if (thread.is_array || thread.cls < 0 || size_t(thread.cls) >= classes.size() ||
        !wrapper.method || wrapper.method->class_id != thread.cls ||
        wrapper.method->name != "run" || wrapper.method->desc != "()V" ||
        !wrapper.entry_checked || wrapper.locals.empty() || wrapper.locals[0].ref != t.ref ||
        wrapper.locals[0].is_long ||
        wrapper.sync_monitor || wrapper.init_class >= 0 || !wrapper.stack.empty() ||
        wrapper.op_pc != 11 || wrapper.pc != 16 ||
        !frame.method || !frame.entry_checked || frame.locals.empty() || !frame.stack.empty() ||
        frame.sync_monitor || frame.init_class >= 0 || frame.op_pc != audio_yield_pc ||
        frame.pc != audio_resume_pc) return nullptr;
    const auto& thread_class = classes[thread.cls];
    if (thread_class.name != "java/lang/Thread" || !thread_class.trusted_startup_api || thread_class.init_state != 2)
        return nullptr;
    const auto* target = find_field(thread.cls, "target", "Ljava/lang/Runnable;");
    if (!target || target->owner != thread.cls || target->is_static || size_t(target->slot) >= thread.fields.size())
        return nullptr;
    const int receiver = frame.locals[0].ref;
    if (receiver <= 0 || size_t(receiver) >= heap.size() || frame.locals[0].is_long ||
        thread.fields[target->slot].ref != receiver || thread.fields[target->slot].is_long) return nullptr;
    const auto& object = heap[receiver];
    if (object.cls < 0 || size_t(object.cls) >= classes.size() || object.cls != frame.method->class_id ||
        object.is_array || classes[object.cls].init_state != 2) return nullptr;
    return &frame;
}

static bool audio_worker_commands_idle(const AudioWorkerIdle& proof, const Obj& object) {
    const auto& heap = VMS_HEAP(g_heap);
    const auto& f = object.fields;
    if (proof.idle_command < 0 || object.indexed_key || size_t(proof.selected_slot) >= f.size() ||
        size_t(proof.pending_slot) >= f.size() || size_t(proof.bank_slot) >= f.size()) return false;
    const auto idle = [&](const Value& v) { return !v.ref && !v.is_long && v.i == proof.idle_command; };
    const auto& bank = f[proof.bank_slot];
    if (!idle(f[proof.selected_slot]) || !idle(f[proof.pending_slot]) || bank.is_long ||
        bank.ref <= 0 || size_t(bank.ref) >= heap.size()) return false;
    const auto& array = heap[bank.ref];
    return array.is_array && array.array_desc == audio_bank_type &&
        array.elems.size() == size_t(proof.idle_command);
}

static uint32_t audio_idle_epoch = 0;
static bool audio_idle_active() { return VMS_EXEC(g_speed_cap) == 60 && worker_idle_lifecycle_active(); }
static bool audio_idle_outer() {
    return audio_idle_epoch == resver::g_epoch && audio_idle_active() && worker_idle_host_quiet();
}

static bool audio_idle_serial_sleep(const JavaThreadContext& sleeper) {
    if (VMS_EXEC(g_speed_cap) != 60 || !worker_idle_lifecycle_active(true) ||
        !VMS_EXEC(g_lifecycle_busy) || startup_state_blocked() ||
        &sleeper != &VMS_EXEC(g_main_thread) || &sleeper != VMS_EXEC(g_exec_ctx).event_callback_owner ||
        sleeper.state != ThreadState::Sleeping || (!sleeper.wake && !sleeper.wake_us) ||
        g_cont.running.size() != 1) return false;
    const auto& task = *g_cont.running.back();
    return task.kind == ContKind::SerialRun && task.phase == ContPhase::Running && task.suiteEpoch == g_cont.epoch;
}

static void audio_worker_saw_yield(JavaThreadContext& t) {
    if (VMS_EXEC(g_speed_cap) != 60 || t.frames.size() != 2 || !t.frames.back().method ||
        t.frames.back().method->code.size() != 82 || t.frames.back().op_pc != audio_yield_pc ||
        VMS_EXEC(g_running_thread) != &t ||
        VMS_EXEC(g_active_stack) != &t.frames || VMS_EXEC(g_pump_depth) != 1 ||
        !VMS_EXEC(g_can_suspend) || !VMS_EXEC(g_yield)) return;
    const int depth = VMS_EXEC(g_run_depth);
    if (depth == 1) {
        if (!audio_idle_active()) return;
    } else if (depth != 2 || !audio_idle_serial_sleep(VMS_EXEC(g_main_thread))) return;
    const auto* frame = audio_worker_frame(t);
    if (!frame) return;
    const int receiver = frame->locals[0].ref;
    const auto& heap = VMS_HEAP(g_heap);
    const auto& object = heap[receiver];
    auto& proof = t.audio_idle;
    if (proof.epoch != resver::g_epoch || proof.method != frame->method ||
        proof.receiver != receiver || proof.receiver_generation != object.generation ||
        proof.thread_generation != heap[t.ref].generation) {
        proof = {};
        proof.method = frame->method;
        proof.epoch = resver::g_epoch;
        proof.receiver = receiver;
        proof.receiver_generation = object.generation;
        proof.thread_generation = heap[t.ref].generation;
        audio_worker_prove(*frame->method, VMS_CL(g_classes)[object.cls], proof);
    }
    proof.parked = audio_worker_commands_idle(proof, object);
    if (proof.parked) audio_idle_epoch = resver::g_epoch;
}

static bool audio_worker_is_idle(const JavaThreadContext& t) {
    const auto& proof = t.audio_idle;
    if (!proof.parked || proof.epoch != resver::g_epoch ||
        !worker_idle_thread_ready(t) || !worker_idle_frame_unowned(t)) return false;
    const auto* frame = audio_worker_frame(t);
    if (!frame || frame->method != proof.method || frame->locals[0].ref != proof.receiver) return false;
    const auto& heap = VMS_HEAP(g_heap);
    const auto& object = heap[proof.receiver];
    return heap[t.ref].generation == proof.thread_generation && object.generation == proof.receiver_generation &&
        audio_worker_commands_idle(proof, object) && !thread_interrupted(t.ref) && worker_idle_not_locked(t);
}

static bool audio_worker_idle60(const JavaThreadContext& t) {
    return t.audio_idle.parked && audio_idle_outer() && audio_worker_is_idle(t);
}

static int64_t audio_idle_serial_delay_us(const JavaThreadContext& sleeper) {
    if (sleeper.state != ThreadState::Sleeping) return 0;
    const int64_t now = paint_clock_us();
    int64_t delay = 1000;
    const auto check = [&](const JavaThreadContext& t) {
        if (t.state != ThreadState::Sleeping && t.state != ThreadState::Waiting && t.state != ThreadState::Joining)
            return;
        if (t.wake_us && t.state != ThreadState::Joining) {
            delay = std::min(delay, std::max<int64_t>(0, t.wake_us - now));
        } else if (t.wake && t.wake <= now / 1000 + 1) {
            const int64_t left = t.wake <= now / 1000 ? 0 : 1000 - now % 1000;
            delay = std::min(delay, left);
        }
    };
    check(sleeper);
    for (const auto& peer : VMS_EXEC(g_threads)) check(peer);
    return delay;
}
