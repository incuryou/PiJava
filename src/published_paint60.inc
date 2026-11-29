// Prove the clock publication and backedge without moving any Java instruction.
static bool published_paint_prove(const Frame& fr, PublishedClock60Proof& proof) {
    const auto& method = *fr.method;
    const auto& code = method.code;
    const auto& owner = VMS_CL(g_classes)[method.class_id];
    const int clock = fr.op_pc;
    const int after = fr.pc;
    if (method.native || (method.flags & 0x0008) || method.name != "paint" ||
        method.desc != "(Ljavax/microedition/lcdui/Graphics;)V" || after != clock + 3)
        return false;

    auto op = [&](int pc, uint8_t opcode) {
        return pc >= 0 && size_t(pc) < code.size() && code[size_t(pc)] == opcode;
    };
    auto cp = [&](int pc) {
        return pc >= 0 && size_t(pc + 2) < code.size() ? pure_wait_detail::u2(code, pc) : -1;
    };
    auto branch = [&](int pc, int target) {
        return cp(pc) >= 0 && pc + pure_wait_detail::s2(code, pc) == target;
    };
    auto instance_field = [&](int index, const char* type) -> PublishedClock60Proof::Slot {
        std::string cls, name, desc;
        if (index <= 0 || size_t(index) >= owner.cp.size() || owner.cp[index].tag != 9 ||
            !pacing_resolve_member(owner, index, cls, name, desc) || cls != owner.name || desc != type)
            return {};
        const auto* field = find_field(method.class_id, name, desc);
        if (!field || field->is_static || field->owner != method.class_id ||
            (field->flags & 0x0040) || field->slot < 0)
            return {};
        return {field->owner, field->slot};
    };
    auto safe_region = [&](int begin, int end) {
        if (begin < 0 || end <= begin || size_t(end) >= code.size()) return false;
        for (const auto& handler : method.handlers) {
            if (handler.pc >= begin && handler.pc < end) return false;
            if (handler.start < end && handler.end > begin &&
                (handler.start > begin || handler.end < end)) return false;
        }
        // An interpreter checkpoint may pump a peer only for the separate
        // pure-static-flag special case. Refuse every matching checkpoint.
        for (int pc=begin; pc<end;) {
            const int length=jvm_op_length(code,size_t(pc));
            if(length<=0||length>end-pc||pure_static_poll236(code.data(),code.size(),pc))return false;
            pc+=length;
        }
        return true;
    };

    const int time_cp = cp(clock);
    std::string cls, name, desc;
    if (!op(clock, 0xb8) || time_cp <= 0 || size_t(time_cp) >= owner.cp.size() ||
        owner.cp[time_cp].tag != 10 || !pacing_resolve_member(owner, time_cp, cls, name, desc) ||
        cls != "java/lang/System" || name != "currentTimeMillis" || desc != "()J" ||
        !pure_wait_native_static("java/lang/System", "currentTimeMillis", "()J", nullptr))
        return false;

    if (op(after, 0xb5)) {
        const int begin = clock - 1, ready = after + 32;
        const int written_cp = cp(after), anchor_cp = cp(after + 8);
        if (!op(begin, 0x2a) || !op(after + 3, 0x2a) || !op(after + 4, 0xb4) ||
            cp(after + 4) != written_cp || !op(after + 7, 0x2a) || !op(after + 8, 0xb4) ||
            !op(after + 11, 0x2a) || !op(after + 12, 0xb4) || !op(after + 15, 0x61) ||
            !op(after + 16, 0x94) || !op(after + 17, 0x9c) || !branch(after + 17, ready) ||
            !op(after + 20, 0x2a) || !op(after + 21, 0xb4) || cp(after + 21) != written_cp ||
            !op(after + 24, 0x2a) || !op(after + 25, 0xb4) || cp(after + 25) != anchor_cp ||
            !op(after + 28, 0x94) || !op(after + 29, 0x9c) || !branch(after + 29, begin) ||
            !op(ready, 0x2a) || !op(ready + 1, 0xb8) || cp(ready + 1) != time_cp ||
            !op(ready + 4, 0xb5) || cp(ready + 4) != anchor_cp || !op(ready + 7, 0xb1) ||
            !safe_region(begin, ready)) return false;

        const auto written = instance_field(written_cp, "J");
        const auto anchor = instance_field(anchor_cp, "J");
        const auto period = instance_field(cp(after + 12), "J");
        if (written.index < 0 || anchor.index < 0 || period.index < 0 ||
            written.index == anchor.index || written.index == period.index || anchor.index == period.index)
            return false;
        proof.written = written;
        proof.anchor = anchor;
        proof.period = period;
        proof.kind = PublishedClock60Proof::PaintFields;
        return true;
    }

    const int begin = clock - 5;
    const int array_cp = cp(begin + 1);
    if (!op(after, 0x50) || !op(begin, 0x2a) || !op(begin + 1, 0xb4) || !op(begin + 4, 0x03) ||
        !op(after + 1, 0x14) || !op(after + 4, 0x2a) || !op(after + 5, 0xb4) ||
        cp(after + 5) != array_cp || !op(after + 8, 0x03) || !op(after + 9, 0x2f) ||
        !op(after + 10, 0x2a) || !op(after + 11, 0xb4) || cp(after + 11) != array_cp ||
        !op(after + 14, 0x04) || !op(after + 15, 0x2f) || !op(after + 16, 0x65) ||
        !op(after + 17, 0x94) || !op(after + 18, 0x9d) || !branch(after + 18, begin) ||
        !safe_region(begin, after + 21)) return false;
    const int period_cp = cp(after + 1);
    const auto array = instance_field(array_cp, "[J");
    if (array.index < 0 || period_cp <= 0 || size_t(period_cp) >= owner.cp.size() ||
        owner.cp[period_cp].tag != 5) return false;
    const auto interval = owner.cp[period_cp].l;
    if (interval <= 6 || interval > 160) return false;
    proof.array = array;
    proof.interval = interval;
    proof.kind = PublishedClock60Proof::PaintArray;
    return true;
}

static bool published_paint_deadline(const Frame& fr, const PublishedClock60Proof& proof,
                                     const Obj& canvas, int64_t now, int64_t& deadline) {
    if (now < 0 || fr.locals.empty() || fr.locals[0].is_long || canvas.is_array) return false;
    const auto& heap = VMS_HEAP(g_heap);
    const auto& classes = VMS_CL(g_classes);
    const int self = fr.locals[0].ref;
    if (self <= 0 || size_t(self) >= heap.size() || &heap[size_t(self)] != &canvas ||
        canvas.cls < 0 || size_t(canvas.cls) >= classes.size() ||
        !class_assignable(canvas.cls, fr.method->class_id)) return false;

    auto field_value = [&](const PublishedClock60Proof::Slot& slot) -> const Value* {
        return slot.owner == fr.method->class_id && slot.index >= 0 && size_t(slot.index) < canvas.fields.size()
            ? &canvas.fields[size_t(slot.index)] : nullptr;
    };
    int64_t anchor = 0, period = 0;
    if (proof.kind == PublishedClock60Proof::PaintFields) {
        if (fr.stack.size() != 1 || fr.stack[0].is_long || fr.stack[0].ref != self) return false;
        const auto* written = field_value(proof.written);
        const auto* start = field_value(proof.anchor);
        const auto* span = field_value(proof.period);
        if (!written || !written->is_long || written->ref || !start || !start->is_long || start->ref ||
            !span || !span->is_long || span->ref) return false;
        anchor = start->l;
        period = span->l;
    } else if (proof.kind == PublishedClock60Proof::PaintArray) {
        if (fr.stack.size() != 2 || fr.stack[0].is_long || fr.stack[1].is_long ||
            fr.stack[1].ref || fr.stack[1].i != 0) return false;
        const auto* field = field_value(proof.array);
        if (!field || field->is_long || field->ref <= 0 || fr.stack[0].ref != field->ref ||
            size_t(field->ref) >= heap.size()) return false;
        const auto& array = heap[size_t(field->ref)];
        if (!array.is_array || array.array_desc != "[J" || array.elems.size() < 2) return false;
        // LASTORE changes element 0 only. The anchor lives in distinct element 1.
        const auto start = array.elems.get(1);
        if (!start.is_long || start.ref) return false;
        anchor = start.l;
        period = proof.interval;
    } else return false;

    // Keep rollback and Java long overflow on the original bytecode path.
    if (anchor < 0 || now < anchor || period <= 6 || period > 160 ||
        anchor > INT64_MAX - period || now - anchor >= period) return false;
    deadline = anchor + period;
    return true;
}
