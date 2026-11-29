// Private admission state. These four entries never consume a generic wait plan,
// frame observation or fuse. Nobody else can acquire an entry via a game value.
namespace array_period_runtime {
struct Entry {
    const Method* method = nullptr;
    const uint8_t* code = nullptr;
    int pc = -1, symbol_owner = -1, field_owner = -1, field_slot = -1;
    array_period_poll::Loop loop;
    CooperativePollPattern fuse;
    CooperativePollObservation seen;
    int array_ref = 0;
    uint32_t array_generation = 0;
    const Frame* frame = nullptr;
    unsigned failures = 0, skip = 0;
    void defer() {
        seen.reset();
        failures=std::min(failures+1,8u);
        skip=(1u<<failures)-1;
    }
};
static std::array<Entry,4> entries;
static uint64_t epoch = 0;

static bool candidate(const Frame& fr) {
    const auto& m = *fr.method;
    if (m.native || (m.flags & 0x0020)) return false;
    const auto loop = array_period_poll::match(m.code,fr.op_pc,m.max_locals);
    if (loop.end < 0 || size_t(loop.end) >= m.code.size()) return false;
    for (const auto& h : m.handlers)
        if ((h.start < loop.end && fr.op_pc < h.end) || (h.pc >= fr.op_pc && h.pc < loop.end)) return false;
    return true;
}

static Entry* entry(Frame& fr, QuickSite& quick) {
    if (epoch != resver::g_epoch) { entries = {}; epoch = resver::g_epoch; }
    const auto& m = *fr.method;
    if (quick.array_period >= 2 && size_t(quick.array_period-2) < entries.size()) {
        auto& old = entries[quick.array_period-2];
        if (old.method == &m && old.code == m.code.data() && old.pc == fr.op_pc) return &old;
    }
    quick.array_period = 0;
    const auto loop = array_period_poll::match(m.code,fr.op_pc,m.max_locals);
    if (loop.end < 0 || size_t(loop.field_pc) >= m.quick.size()) { quick.array_period=1; return nullptr; }
    // The ordinary getfield must already have resolved and executed. No lookup
    // in this function can load a class, initialize a field or execute Java.
    const auto& actual = m.quick[size_t(loop.field_pc)];
    if (actual.kind != 1) return nullptr;
    const auto& owner = VMS_CL(g_classes)[m.class_id];
    const int cp = pure_wait_detail::u2(m.code,loop.field_pc);
    std::string cls,name,desc;
    if (cp<=0 || size_t(cp)>=owner.cp.size() || owner.cp[cp].tag!=9 ||
        !pacing_resolve_member(owner,cp,cls,name,desc) || desc!="[I") { quick.array_period=1; return nullptr; }
    const auto found = VMS_CL(g_class_index).find(cls);
    if (found==VMS_CL(g_class_index).end()) return nullptr;
    const int symbol = found->second;
    if (symbol<0 || size_t(symbol)>=VMS_CL(g_classes).size()) return nullptr;
    const Field* field=find_field(symbol,name,desc);
    if (!field || field->is_static || (field->flags&0x0040) || field->owner!=actual.a || field->slot!=actual.b ||
        field->slot<0 || field->owner<0 || size_t(field->owner)>=VMS_CL(g_classes).size()) { quick.array_period=1; return nullptr; }
    for (size_t i=0; i<entries.size(); ++i) {
        auto& out=entries[i];
        if (out.method) continue;
        out.method=&m; out.code=m.code.data(); out.pc=fr.op_pc; out.loop=loop;
        out.symbol_owner=symbol; out.field_owner=field->owner; out.field_slot=field->slot;
        quick.array_period=uint8_t(i+2);
        return &out;
    }
    // A full private table only opts this site out of the new mechanism.
    quick.array_period=1; return nullptr;
}

struct Sample { int64_t anchor=0; int period=0, receiver=0, array_ref=0; uint32_t generation=0; };
static bool read(const Frame& fr,const Entry& e,Sample& out) {
    const auto& s=e.loop;
    if (!fr.stack.empty() || size_t(s.receiver)>=fr.locals.size() || size_t(s.anchor+1)>=fr.locals.size() ||
        VMS_CL(g_classes)[e.symbol_owner].init_state!=2 || VMS_CL(g_classes)[e.field_owner].init_state!=2) return false;
    const auto& field=fr.method->quick[size_t(s.field_pc)];
    if (field.kind!=1 || field.a!=e.field_owner || field.b!=e.field_slot) return false;
    const auto& target=fr.locals[size_t(s.receiver)];
    const auto& anchor=fr.locals[size_t(s.anchor)];
    const auto& heap=VMS_HEAP(g_heap);
    if (!anchor.is_long || anchor.ref || target.is_long || target.i || target.ref<=0 || size_t(target.ref)>=heap.size()) return false;
    const auto& receiver=heap[size_t(target.ref)];
    if (receiver.is_array || receiver.cls<0 || size_t(receiver.cls)>=VMS_CL(g_classes).size() ||
        !class_assignable(receiver.cls,e.symbol_owner) || size_t(e.field_slot)>=receiver.fields.size()) return false;
    const auto& ref=receiver.fields[size_t(e.field_slot)];
    if (ref.is_long || ref.i || ref.ref<=0 || size_t(ref.ref)>=heap.size()) return false;
    const auto& arr=heap[size_t(ref.ref)];
    if (!arr.is_array || arr.array_desc!="[I" || size_t(s.index)>=arr.elems.size()) return false;
    const auto period=arr.elems.get(size_t(s.index));
    if (period.is_long || period.ref) return false;
    out={anchor.l,period.i,target.ref,ref.ref,arr.generation}; return true;
}

static bool context(const JavaThreadContext& ctx,bool worker,int64_t us,int64_t slice) {
    const auto& clock=VMS_EXEC(g_game_clock);
    if (!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 || VMS_EXEC(g_exec_ctx).native_call_depth ||
        r4::state.active || VMS_DIAG(g_p1_profile).active || jit236::active_code_calls() || VMS_RS(g_paint_depth) ||
        VMS_EXEC(g_speed_cap)!=60 || VMS_EXEC(g_game_clock_mode)!=60 || !clock.initialized || clock.paused ||
        !std::isfinite(clock.scale) || clock.scale<1.0 || clock.scale>8.0 ||
        ctx.owned_clock_wait.active || ctx.auto_fps.verified_gate_seen || VMS_EXEC(g_speed_frame_open) ||
        startup_live() || !VMS_EXEC(g_exec_ctx).startup.inputs.empty()) return false;
    // A short wait must not consume the real reads needed by AutoFpsLearner's
    // busy-gate evidence. Its own drawing/sampling path remains authoritative.
    if (VMS_EXEC(g_speed_budget_owner)!=&ctx || !ctx.auto_fps.started || ctx.auto_fps.polls<32)
        return false;
    const int64_t host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
    if (host<=us || host-us<=2000 || slice<=us/1000+2) return false;
    for (const auto& t:VMS_EXEC(g_threads)) if (&t!=&ctx && t.state==ThreadState::Runnable) return false;
    const auto& main=VMS_EXEC(g_main_thread);
    return &ctx==&main || main.frames.empty() || main.state!=ThreadState::Runnable;
}
static int64_t preview(int64_t us) {
    return VMS_EXEC(g_game_clock).value_us(us)/1000;
}

static void poll(Frame& fr,QuickSite& quick,bool worker,int64_t slice) {
    if (!worker || fr.cooperative_poll.frame_paced || fr.method->class_id<0 ||
        size_t(fr.method->class_id)>=VMS_CL(g_classes).size()) return;
    Entry* e=entry(fr,quick); if (!e) return;
    if (e->skip) { --e->skip; return; }
    auto& w=e->seen; auto& ctx=current_context(); const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t us=paint_clock_us();
    if (!context(ctx,worker,us,slice)) { e->defer(); return; }
    if (cooperative_poll_nap_backoff(e->fuse,us)) return;
    Sample s; const auto now=preview(us);
    if (!read(fr,*e,s) || s.receiver!=VMS_RS(g_current) ||
        !array_period_poll::inside(s.anchor,now,0,s.period)) { e->defer(); return; }
    if (e->frame!=&fr || w.site!=fr.op_pc || w.generation!=resver::g_epoch || w.receiver!=s.receiver ||
        w.canvas!=VMS_RS(g_current) || w.draws!=ctx.owned_draws || w.epoch!=clock.real_us ||
        w.scale!=clock.scale || now<w.last_ms ||
        w.anchor!=s.anchor || w.period!=s.period || e->array_ref!=s.array_ref || e->array_generation!=s.generation) {
        w.reset(); e->frame=&fr; w.site=fr.op_pc; w.generation=resver::g_epoch; w.receiver=s.receiver;
        w.canvas=VMS_RS(g_current); w.draws=ctx.owned_draws; w.epoch=clock.real_us; w.scale=clock.scale;
        w.anchor=s.anchor; w.period=s.period; e->array_ref=s.array_ref; e->array_generation=s.generation;
    }
    w.last_ms=now;
    if (w.reads<4) { ++w.reads; return; }
    // Recheck the heap, timed peers, and the truncated Java clock before
    // waiting. The stock host scheduler continues servicing audio.
    auto allowance=[&](int64_t& sampled_at)->int64_t {
        const auto start=paint_clock_us(); Sample fresh; int64_t peer=0;
        // Admission and later sleep checks run on this same VM owner.
        // Delay no audio work and never acquire the async engine here.
        if (p7audio::g_enabled && !p7audio::fast_ends_ok()) return 0;
        if (!context(ctx,worker,start,slice) || clock.real_us!=w.epoch || clock.scale!=w.scale ||
            !pure_wait_quiet(ctx,true,peer) || !read(fr,*e,fresh) || fresh.receiver!=VMS_RS(g_current) ||
            fresh.anchor!=s.anchor || fresh.period!=s.period || fresh.receiver!=s.receiver ||
            fresh.array_ref!=s.array_ref || fresh.generation!=s.generation) return 0;
        const int64_t sample=preview(paint_clock_us());
        const auto end=paint_clock_us();
        const int64_t host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
        if (end<start || host<=end || host-end<=2000 || slice<=end/1000+2 ||
            peer<=1000 || end-start>=peer-1000 || sample<now ||
            !array_period_poll::inside(s.anchor,sample,0,s.period)) return 0;
        const int64_t room=array_period_poll::host_room_us(s.anchor,sample,s.period,clock.scale)
            -5000-e->fuse.overrun_ewma_us;
        // The preview itself and a possible preemption during admission are
        // charged even when a peer or host deadline was very close.
        sampled_at=end;
        return std::min<int64_t>({500,room-(end-start),peer-1000-(end-start),
                                  host-end-2000,(slice-end/1000-2)*1000});
    };
    int64_t checked=0;
    const int64_t room=allowance(checked);
    if (room<50) { e->defer(); return; }
    const int64_t before=paint_clock_us();
    const int64_t nap=array_period_poll::remaining(room,checked,before);
    if (nap<50) return;
    if (before>std::numeric_limits<int64_t>::max()-nap ||
        pure_wait_sleep<true>(ctx,true,before+nap)<=0) return;
    e->failures=e->skip=0;
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits); if (after>=before) VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(e->fuse,before,after,nap,after);
    if (after<before || after-before>5000)
        e->fuse.backoff_until_us=std::max(e->fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_ARRAY_PERIOD_OBSERVER
    J2ME_ARRAY_PERIOD_OBSERVER(nap,after-before);
#endif
}
}

namespace array_period_runtime {
static int prove_yield_loop(const Frame& fr) {
    const auto& m=*fr.method;
    if(m.native || (m.flags&0x0028) || m.name!="run" || m.desc!="()V")return -1;
    const auto loop=array_period_poll::match_yield(m.code,fr.op_pc,m.max_locals);
    if(loop.anchor<0)return -1;
    for(const auto& h:m.handlers) {
        if(h.pc>=loop.begin&&h.pc<loop.end)return -1;
        if(std::max(loop.begin,h.start)<std::min(loop.end,h.end) &&
           (h.start>loop.begin||h.end<loop.end))return -1;
    }
    if(!native_deadline_flow_safe(m.code,loop.begin,loop.end,false,
                                 [&](int pc){return jvm_op_length(m.code,pc);}))return -1;
    const auto& owner=VMS_CL(g_classes)[m.class_id];
    bool retry=false,wrapped=false;
    if(!pure_wait_yield_identity(owner,pure_wait_detail::u2(m.code,fr.op_pc+9),&retry,&wrapped)||wrapped)
        return retry?-2:-1;
    for(const int pc:{loop.begin+1,loop.begin+5}) {
        const int cp=pure_wait_detail::u2(m.code,pc);
        std::string symbol,name,type;
        if(cp<=0 || size_t(cp)>=owner.cp.size() || owner.cp[cp].tag!=9 ||
           !pacing_resolve_member(owner,cp,symbol,name,type) ||
           type!=(pc==loop.begin+1?"[I":"B"))return -1;
        const auto cid=VMS_CL(g_class_index).find(symbol);
        if(cid==VMS_CL(g_class_index).end())return -2;
        const auto* field=find_field(cid->second,name,type);
        if(!field || field->is_static || (field->flags&0x0040))return -1;
    }
    return loop.anchor;
}

// No opcode is replaced. The original period is already on the operand stack;
// retain it and let the original clock, comparison, yield and backedge run.
static void poll_yield(Frame& fr,bool worker,int64_t slice) {
    if(!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 ||
       VMS_EXEC(g_exec_ctx).native_call_depth || jit236::active_code_calls() ||
       r4::state.active || VMS_DIAG(g_p1_profile).active || startup_live() ||
       VMS_EXEC(g_lifecycle_busy) || VMS_EXEC(g_speed_frame_open) ||
       VMS_EXEC(g_exec_ctx).event_callback_owner || !VMS_EXEC(g_exec_ctx).startup.inputs.empty() ||
       VMS_EXEC(g_game_clock_mode)!=60 || fr.pc!=fr.op_pc+3 || !fr.entry_checked ||
       fr.sync_acquired || fr.sync_monitor || fr.init_class>=0 || fr.cooperative_poll.frame_paced ||
       fr.locals.empty() || fr.stack.size()!=1 || !fr.stack.back().is_long || fr.stack.back().ref)return;
    auto& ctx=current_context();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int canvas=VMS_RS(g_current);
    if(canvas<=0 || canvas!=VMS_RS(g_shown) || fr.locals[0].ref!=canvas ||
       fr.locals[0].is_long || !ctx.owned_draws || ctx.state!=ThreadState::Runnable ||
       VMS_EXEC(g_running_thread)!=&ctx || VMS_EXEC(g_active_stack)!=&ctx.frames ||
       VMS_EXEC(g_speed_budget_owner)!=&ctx || ctx.auto_fps.verified_gate_seen ||
       ctx.owned_clock_wait.origin || ctx.cached_elapsed.active || ctx.unhandled ||
       !clock.initialized || clock.paused || !std::isfinite(clock.scale) ||
       clock.scale<1.0 || clock.scale>8.0)return;
    static struct {
        const Method* method=nullptr;
        int pc=-1,anchor=-2;
        uint64_t epoch=0;
        CooperativePollPattern fuse;
    } cached;
    if(cached.method!=fr.method || cached.pc!=fr.op_pc || cached.epoch!=resver::g_epoch) {
        cached={};cached.method=fr.method;cached.pc=fr.op_pc;cached.epoch=resver::g_epoch;
    }
    if(cached.anchor==-2)cached.anchor=prove_yield_loop(fr);
    if(cached.anchor<0 || size_t(cached.anchor)>=fr.locals.size())return;
    const auto& anchor=fr.locals[size_t(cached.anchor)];
    const auto period=fr.stack.back().l;
    if(!anchor.is_long || anchor.ref || period<=6 || period>120)return;
    const int64_t start=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
    auto& fuse=cached.fuse;
    if(start<clock.real_us || start-clock.real_us<500000 || host<=start || host-start<=2000 ||
       slice<=start/1000+2 || (p7audio::g_enabled&&!p7audio::fast_ends_ok()) ||
       cooperative_poll_nap_backoff(fuse,start))return;
    int64_t peer=0;
    if(!pure_wait_quiet(ctx,true,peer))return;
    const int64_t checked=paint_clock_us(),now=clock.value_us(checked)/1000;
    if(checked<start || host<=checked || host-checked<=2000 || slice<=checked/1000+2 ||
       peer<=1000 || checked-start>=peer-1000 || !array_period_poll::inside(anchor.l,now,0,int(period)))return;
    const int64_t room=array_period_poll::host_room_us(anchor.l,now,int(period),clock.scale)-5000-fuse.overrun_ewma_us;
    const int64_t nap=std::min<int64_t>({500,room,peer-1000-(checked-start),host-checked-2000,
                                        (slice-checked/1000-2)*1000-checked%1000});
    if(nap<50 || checked>INT64_MAX-nap)return;
    const int64_t deadline=checked+nap,before=paint_clock_us();
    if(before<checked || before>=deadline-49 || pure_wait_sleep<true>(ctx,true,deadline)<=0)return;
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(fuse,before,after,deadline-before,after);
    if(after<before || after-before>5000)
        fuse.backoff_until_us=std::max(fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
}
}
