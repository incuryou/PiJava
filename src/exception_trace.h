// Snapshots contain only compact frame coordinates (or lazily formatted text),
// never Java references or pointers to live frames.
// Keeping them outside Obj avoids increasing every ordinary object's size.
struct ExceptionTraceFrame {
    int class_id = -1;
    int method_index = -1; // >=0: cls.methods[i], -2: cls.init_stub
    int op_pc = 0;
};
struct LazyExceptionTrace;
static void format_exception_trace_entry(const LazyExceptionTrace& entry, std::string& out);
struct LazyExceptionTrace {
    static constexpr uint8_t kInlineFrames = 16;
    ExceptionTraceFrame inline_frames[kInlineFrames]{};
    uint8_t inline_count = 0;
    bool truncated = false;
    bool fallback_eager = false;
    mutable bool materialized = false;
    std::vector<ExceptionTraceFrame> extra_frames;
    mutable std::string text;

    void reset() {
        inline_count = 0;
        truncated = false;
        fallback_eager = false;
        materialized = false;
        extra_frames.clear();
        text.clear();
    }
    void push_frame(int cid, int midx, int op_pc) {
        const ExceptionTraceFrame f{cid, midx, op_pc};
        if (inline_count < kInlineFrames) inline_frames[inline_count++] = f;
        else extra_frames.push_back(f);
    }
    const std::string& str() const {
        if (!materialized) {
            format_exception_trace_entry(*this, text);
            materialized = true;
        }
        return text;
    }
    // Read-only std::string compatibility for diagnostics and existing tests.
    size_t find(const char* s, size_t pos = 0) const { return str().find(s, pos); }
    size_t find(const std::string& s, size_t pos = 0) const { return str().find(s, pos); }
    size_t find(char c, size_t pos = 0) const { return str().find(c, pos); }
    size_t size() const { return str().size(); }
    bool empty() const { return inline_count == 0 && extra_frames.empty() && !truncated && text.empty(); }
    const char* c_str() const { return str().c_str(); }
    char operator[](size_t i) const { return str()[i]; }
    std::string substr(size_t pos = 0, size_t len = std::string::npos) const { return str().substr(pos, len); }
    operator const std::string&() const { return str(); }
};
static void format_exception_trace_frame_line(const Class& cls, const Method& m, int op_pc, std::string& out) {
    out.append("\n\tat ");
    const size_t start = out.size();
    out.append(cls.name);
    for (size_t i = start; i < out.size(); ++i) if (out[i] == '/') out[i] = '.';
    out.push_back('.');
    out.append(m.name);
    out.append(m.desc);
    out.append(" (bci=");
    out.append(std::to_string(op_pc));
    out.push_back(')');
}
static void format_exception_trace_entry(const LazyExceptionTrace& entry, std::string& out) {
    if (entry.fallback_eager) return;
    out.clear();
    const auto& classes = VMS_CL(g_classes);
    const size_t total = size_t(entry.inline_count) + entry.extra_frames.size();
    out.reserve(total * 48 + (entry.truncated ? 40 : 0));
    auto emit_one = [&](const ExceptionTraceFrame& f) {
        if (f.class_id < 0 || size_t(f.class_id) >= classes.size()) return;
        const Class& cls = classes[size_t(f.class_id)];
        const Method* m = nullptr;
        if (f.method_index == -2) m = &cls.init_stub;
        else if (f.method_index >= 0 && size_t(f.method_index) < cls.methods.size()) m = &cls.methods[size_t(f.method_index)];
        if (!m) return;
        format_exception_trace_frame_line(cls, *m, f.op_pc, out);
    };
    for (uint8_t i = 0; i < entry.inline_count; ++i) emit_one(entry.inline_frames[i]);
    for (const auto& f : entry.extra_frames) emit_one(f);
    if (entry.truncated) out.append("\n\t... trace truncated at 128 frames");
}
 VMS_DIAG_ACCESSOR(g_exception_traces, std::unordered_map<int, LazyExceptionTrace>)
static void capture_exception_trace(int ref) {
    LazyExceptionTrace& entry = VMS_DIAG(g_exception_traces)[ref];
    entry.reset();
    size_t count = 0;
    bool constructors = true;
    const std::vector<Frame>* seen_inline[16];
    int seen_count = 0;
    std::vector<const std::vector<Frame>*> seen_extra;
    auto mark_seen = [&](const std::vector<Frame>* p) -> bool {
        for (int i = 0; i < seen_count; ++i) if (seen_inline[i] == p) return false;
        if (seen_count < 16) { seen_inline[seen_count++] = p; return true; }
        for (const auto* q : seen_extra) if (q == p) return false;
        seen_extra.push_back(p);
        return true;
    };
    const auto& classes = VMS_CL(g_classes);
    auto* ctx = &current_context();
    for (auto scope = VMS_HEAP(g_root_stacks).rbegin(); scope != VMS_HEAP(g_root_stacks).rend(); ++scope) {
        if (scope->second != ctx || !mark_seen(scope->first)) continue;
        for (auto frame = scope->first->rbegin(); frame != scope->first->rend(); ++frame) {
            const Method* m = frame->method;
            if (!m) continue;
            if (constructors && m->name == "<init>" && !frame->locals.empty() && frame->locals[0].ref == ref) continue;
            constructors = false;
            if (count++ == 128) {
                entry.truncated = true;
                if (entry.fallback_eager) { entry.text.append("\n\t... trace truncated at 128 frames"); entry.materialized = true; }
                return;
            }
            int midx = -1;
            if (m->class_id >= 0 && size_t(m->class_id) < classes.size()) {
                const Class& cls = classes[size_t(m->class_id)];
                if (!cls.methods.empty() && m >= cls.methods.data() && m < cls.methods.data() + cls.methods.size()) {
                    midx = int(m - cls.methods.data());
                } else if (m == &cls.init_stub) {
                    midx = -2;
                }
            }
            if (!entry.fallback_eager && midx != -1) {
                entry.push_frame(m->class_id, midx, frame->op_pc);
            } else {
                if (!entry.fallback_eager) {
                    format_exception_trace_entry(entry, entry.text);
                    entry.inline_count = 0;
                    entry.extra_frames.clear();
                    entry.fallback_eager = true;
                    entry.materialized = true;
                }
                if (m->class_id >= 0 && size_t(m->class_id) < classes.size()) {
                    format_exception_trace_frame_line(classes[size_t(m->class_id)], *m, frame->op_pc, entry.text);
                }
            }
        }
    }
}
static void log_exception_trace(int ref) {
    auto it = VMS_DIAG(g_exception_traces).find(ref);
    if (it == VMS_DIAG(g_exception_traces).end()) return;
    const std::string& text = it->second.str();
    size_t pos = 0;
    while (pos < text.size()) {
        if (text[pos] == '\n') ++pos;
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        log_line("EX " + text.substr(pos, end-pos)); pos = end;
    }
}
static void flush_console(int ref, bool newline) {
    std::string& pending = VMS_HEAP(g_heap)[ref].text;
    if (newline || !pending.empty()) {
        if (!pending.empty() && pending.back() == '\r') pending.pop_back();
        log_line("JAVA " + pending);
        if (pending.find_first_not_of(" \t\r\n") != std::string::npos) VMS_EXEC(g_last_console_line) = pending;  // 0.2.112 F2
        pending.clear();
    }
}
