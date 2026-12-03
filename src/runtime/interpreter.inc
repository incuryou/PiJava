// Tiered interpreter and call-site dispatch; safepoints retained; optional verified leaf JIT at static call sites.
// Included once by the runtime composition unit; not a standalone TU.
// The normal interpreter has no per-bytecode profiling branch. The diagnostic
// copy is selected once per run entry, and keeps exact method-transition CPU
// accounting. No Java semantics or opcode implementation is duplicated by hand.
#include "../interpreter_fast.inc"
#include "../flag_spin236.h"

static bool field_canvas_gate_live(const Frame& fr,const JavaThreadContext& t) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const int canvas=VMS_RS(g_current);
    if(VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_game_clock_mode)!=60||r4::state.active||startup_live()||
       !worker_idle_lifecycle_active()||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_run_depth)!=1||
       VMS_RS(g_paint_depth)||&t!=VMS_EXEC(g_running_thread)||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=2||&fr!=&t.frames.back()||
       !fr.entry_checked||fr.init_class>=0||fr.sync_acquired||(fr.method->flags&0x0028)||
       fr.method->name!="run"||fr.method->desc!="()V"||
       t.state!=ThreadState::Runnable||t.interrupt_exception||t.unhandled||g_timer_clock_owner||
       t.timer.queue_wait||t.ref<=0||thread_interrupted(t.ref)||!worker_idle_not_locked(t)||
       canvas<=0||canvas!=VMS_RS(g_shown)||fr.locals.empty()||fr.locals[0].ref!=canvas)return false;
    const auto& p1=VMS_DIAG(g_p1);
    if(!p1.draw_id||!(p1.draw_canvas==resource_key_of(canvas)))return false;
    const auto& root=t.frames.front();
    return root.method&&VMS_CL(g_classes)[root.method->class_id].name=="java/lang/Thread"&&
        root.method->name=="run"&&root.method->desc=="()V"&&!root.locals.empty()&&root.locals[0].ref==t.ref&&
        thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==canvas;
}

static bool field_canvas_gate_pending(const JavaThreadContext& t) {
    const auto& p1=VMS_DIAG(g_p1);
    return VMS_RS(g_repaint)&&VMS_EXEC(g_repaint_owner_ref)==t.ref&&
        VMS_EXEC(g_repaint_yield_canvas)==VMS_RS(g_current)&&p1.draw_id==p1.present_draw_id&&
        p1.pending_first_id==p1.request_id&&p1.request_id>p1.completed_id&&
        p1.request_id-p1.completed_id==1;
}

static bool keep_field_canvas_gate_anchor(const Frame& fr,const JavaThreadContext& t,const Class& owner,int written) {
    const auto& receipt=t.field_gate_anchor;
    const auto& gates=fr.method->time_gates;
    if(receipt.method!=fr.method||!fr.method->handlers.empty()||gates.size()!=1||gates.front().static_field<0||
       fr.op_pc+16!=gates.front().site_pc||receipt.draws==UINT64_MAX||
       !receipt.matches(fr.method,gates.front(),receipt.value,paint_clock_us())||!field_canvas_gate_live(fr,t))return false;
    const auto& p1=VMS_DIAG(g_p1);
    const bool completed=t.owned_draws==receipt.draws+1&&p1.completed_id==p1.request_id&&
        p1.completed_first_id==p1.completed_id&&!VMS_RS(g_repaint);
    if(!completed&&!(t.owned_draws==receipt.draws&&field_canvas_gate_pending(t)))return false;
    const auto& code=fr.method->code;
    const int pc=fr.op_pc;
    // A periodic clock store publishes an independent statistics timestamp,
    // copies a counter, clears it, then falls through to the frame gate.
    if(pc<14||code[pc-14]!=0xb8||ru16(code.data()+pc-13)!=ru16(code.data()+pc+1)||
       code[pc-11]!=0xb2||ru16(code.data()+pc-10)!=written||code[pc-8]!=0x65||
       code[pc-7]!=0x14||code[pc-4]!=0x94||code[pc-3]!=0x9e||ru16(code.data()+pc-2)!=19||
       code[pc+3]!=0xb3||code[pc+6]!=0xb2||code[pc+9]!=0xb3||code[pc+12]!=0x03||
       code[pc+13]!=0xb3||ru16(code.data()+pc+7)!=ru16(code.data()+pc+14))return false;
    const auto* anchor=pacing_loaded_static_long(owner,receipt.field);
    const auto* accounting=pacing_loaded_static_long(owner,written);
    return anchor&&accounting&&anchor!=accounting&&anchor->owner==fr.method->class_id&&
        accounting->owner==anchor->owner&&owner.init_state==2&&!(anchor->flags&0x0040)&&!(accounting->flags&0x0040);
}

#if J2ME_OPT_FAST_DISPATCH && !defined(J2ME_P61_PROF)
static int private_int_array(Frame& frame,const private_int_scratch::Plan& plan,bool fuse_initializer) {
    int ref=frame.locals[plan.local].ref;
    auto& heap=VMS_HEAP(g_heap);
    const bool reuse=frame.int_scratch_site==plan.site && ref>0 && size_t(ref)<heap.size() &&
        frame.int_scratch_ref==resource_key_of(ref) && heap[ref].array_desc=="[I" &&
        heap[ref].elems.size()==size_t(plan.size);
    if(!reuse) {
        ref=alloc_array("[I",size_t(plan.size));
        frame.int_scratch_site=plan.site;
        frame.int_scratch_ref=resource_key_of(ref);
    }
    auto& array=VMS_HEAP(g_heap)[ref];
    if(fuse_initializer) {
        for(int i=0;i<plan.size;++i)store_array_element(array,size_t(i),79,Value::of_i(0));
    } else if(reuse) {
        // At the next safepoint this must already look like a new, zeroed array.
        // Subsequent iastores still execute and apply their ordinary barriers.
        std::memset(array.elems.int_bytes_for_write(),0,array.elems.payload_bytes());
    }
    return ref;
}
#endif

#if J2ME_OPT_FAST_DISPATCH && J2ME_OPT_ASCII_SCAN && J2ME_OPT_LIBRARY_INDEX && !defined(J2ME_P61_PROF)
#include "ascii_reverse_fold.inc"
#endif

template<bool ProfileMethods>
static Value run_impl(Method* entry, const std::vector<Value>& args) { P61_SCOPE(5, entry);
    // P1: consume the one-shot boundary before anything can start a nested run.
    const CallbackKind boundary_kind = g_callback_boundary_next; g_callback_boundary_next = CallbackKind::None;
#if J2ME_OPT_DEADLINE_YIELD60
    const bool deadline_callback=boundary_kind==CallbackKind::Paint||boundary_kind==CallbackKind::Serial;
    int callback_yield_pc=-1;
#endif
    const int boundary_unhandled_before = boundary_kind != CallbackKind::None ? current_context().unhandled : 0;
    ExecutionProfile::Context profile_context(VMS_EXEC(g_execution_profile),nullptr,ProfileMethods,true);
    bool use_thread = VMS_EXEC(g_resume_request);
    VMS_EXEC(g_resume_request) = false;
    struct LocalFrameStack {
        std::vector<Frame> frames;
        static std::vector<std::vector<Frame>>& pool() {
            static thread_local std::vector<std::vector<Frame>> p;
            return p;
        }
        explicit LocalFrameStack(bool acquire) {
            if (!acquire) return;
            auto& p = pool();
            if (!p.empty()) {
                frames = std::move(p.back());
                p.pop_back();
                frames.clear();
            } else {
                frames.reserve(8);
            }
        }
        ~LocalFrameStack() {
            frames.clear();
            auto& p = pool();
            if (frames.capacity() > 0 && frames.capacity() <= 32 && p.size() < 4) {
                p.push_back(std::move(frames));
            }
        }
    } local_stack(!use_thread);
    std::vector<Frame>* st = use_thread ? &current_context().frames : &local_stack.frames;
    RunScope scope(st, use_thread);
    Value result;
    auto push_frame = [&](Method* mth, const Value* a, int an) {
        city_method_enter(mth);
        if constexpr(ProfileMethods)VMS_EXEC(g_execution_profile).called(mth->cpu_profile);
        if (mth->native) {
            ExecutionProfile::Context native_profile(VMS_EXEC(g_execution_profile),&mth->cpu_profile,ProfileMethods);
            Frame fr; fr.method = mth;
#if J2ME_OPT_FRAME_POOL
            VMS_HEAP(g_frame_buffer_pool).acquire(fr.locals,size_t(an));
            VMS_HEAP(g_frame_buffer_pool).acquire(fr.stack,1);
#endif
            if(an)fr.locals.assign(a, a + an); fr.op_pc = st->empty() ? 0 : st->back().op_pc;
            call_native(mth, fr);
            if (!VMS_EXEC(g_thrown) && !fr.stack.empty()) { result = fr.stack.back(); if (!st->empty()) st->back().stack.push_back(result); }
            return;
        }
        int sync_mon = 0;
        if (mth->flags & 0x0020) sync_mon = (mth->flags & 0x0008) ? class_object(VMS_CL(g_classes)[mth->class_id].name) : a[0].ref;
        const int lc = std::max<int>(mth->max_locals, an + 2);
        const bool mmapi_clear = mth->mmapi_stream_factory && an == 2 && mmapi_infer_audio_type(a[0].ref, a[1].ref);
        st->emplace_back();
        Frame& fr = st->back();
        fr.method = mth;
        fr.sync_monitor = sync_mon;
#if J2ME_OPT_FRAME_POOL
        VMS_HEAP(g_frame_buffer_pool).acquire(fr.locals,size_t(lc));
        VMS_HEAP(g_frame_buffer_pool).acquire(fr.stack,mth->max_stack > 0 ? mth->max_stack : 8);
#else
        if (mth->max_stack > int(Frame::ValueVec::inline_capacity())) fr.stack.reserve(size_t(mth->max_stack));
#endif
        fr.locals.assign(size_t(lc), Value{});
        int slot = 0;
        for (int i = 0; i < an; ++i) {
            if (slot < lc) fr.locals[size_t(slot)] = a[i];
            slot += a[i].is_long ? 2 : 1;
        }
        if (mmapi_clear) fr.locals[1] = Value::of_ref(0);
    };
    std::function<bool(int)> initialize = [&](int cid) -> bool {
        Class& c=VMS_CL(g_classes)[cid];
        if(c.init_state==2 || (c.init_state==1 && c.init_owner==&current_context())) return true;
        if(c.init_state==3) { throw_new("java/lang/NoClassDefFoundError",c.name+" initialization failed");return false; }
        if(c.init_state==1) {
            current_context().state=ThreadState::Initializing; current_context().init_wait=cid;
            suspend_current();return false;
        }
        Method* cl=find_method(cid,"<clinit>","()V",false);
        if(!cl) {
            c.init_stub.class_id=cid;c.init_stub.name="<clinit>";c.init_stub.desc="()V";
            c.init_stub.code={177};cl=&c.init_stub;
        }
        c.init_state=1;c.init_owner=&current_context();
        push_frame(cl,nullptr,0);st->back().init_class=cid;st->back().entry_checked=true;st->back().init_super_pending=true;
        return false;
    };
    if (entry) push_frame(entry, args.data(), (int)args.size());
    int r4_quantum=use_thread?1024:10000000;
    int guard = 0;
    int64_t slice_deadline = monotonic_ms() + VMS_EXEC(g_slice_ms);
    while (!st->empty() && !(use_thread && VMS_EXEC(g_yield))) {
        if (current_context().interrupt_exception) { deliver_interrupt(); if (st->empty()) break; }
        if (VMS_EXEC(g_thrown)) VMS_EXEC(g_thrown) = false;
        if(st->back().init_super_pending) {
            const Class& c=VMS_CL(g_classes)[st->back().init_class];
            if(c.super_id>=0 && !(c.flags & 0x0200) && !initialize(c.super_id))continue;
            st->back().init_super_pending=false;
        }
        if(!st->back().entry_checked) {
            int cls=st->back().method->class_id;
            if(st->back().method->name!="<clinit>" && !initialize(cls))continue;
            st->back().entry_checked=true;
        }
        if (st->back().sync_monitor && !st->back().sync_acquired) {
            if (!monitor_enter(st->back().sync_monitor)) { suspend_current(); continue; }
            st->back().sync_acquired = true;
        }
        if(r4::state.active&&r4::state.available(use_thread,r4_quantum)<=0) {
            if(use_thread){VMS_EXEC(g_yield)=true;break;}
            r4_abort("CALLBACK_FUEL_LIMIT");
        }
        ++guard;
        if((guard&1023)==0)gc_interpreter_safepoint();
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60
        if (use_thread && (guard & 1023) == 0 && hidden_canvas_idle_checkpoint(current_context(), st->back())) {
            VMS_EXEC(g_yield) = true;
            break;
        }
#endif
        // 0.2.125 C4/C5: a proven read-only spin naps away the rest of the
        // slice it would have spun through (same wall time, less CPU).
        if (!r4::state.active && (guard & 1023) == 0 && !VMS_RS(g_paint_depth) && monotonic_ms() < slice_deadline)
            p125_spin_at_checkpoint(current_context(), *st, use_thread, slice_deadline);
        if (!r4::state.active && (guard > (VMS_EXEC(g_slice_ms) <= 4 ? 250000 : 1000000) || ((guard & 1023) == 0 && monotonic_ms() >= slice_deadline))) {
            cpu_raster_boundary(m3g_raster_scope::Boundary::Yield);
            city_sync_step(st->back(),st->size(),VMS_EXEC(g_fast_ops)+VMS_EXEC(g_slow_ops));
            diag_checkpoint(*st);
            if(g_ordinary_start_guard.armed && !use_thread && entry && entry->name=="__vmStart" &&
               ordinary_stalled_at_boundary(*st))return Value::of_i(2);
            guard = 0;
            VMS_EXEC(g_cuts)++;
            if(VMS_RS(g_paint_depth)>0)paint_hotspots241::sample(*st);
            else if(use_thread)paint_hotspots241::sample_worker(*st);
#ifdef J2ME_TRACE_THROW
            if(VMS_EXEC(g_cuts)<8 || (VMS_EXEC(g_cuts)%200)==0)log_line("TRACE_SLICE thread="+std::to_string(use_thread)+" paint="+std::to_string(VMS_RS(g_paint_depth))+" "+VMS_CL(g_classes)[st->back().method->class_id].name+"."+st->back().method->name+" pc="+std::to_string(st->back().pc));
#endif
#ifndef __SWITCH__
            audio_pump();
#endif
            S0_HOOK(s0_assert_poll(st->back(),use_thread,VMS_EXEC(g_can_suspend),VMS_EXEC(g_active_stack)==&current_context().frames));
            if (use_thread) {
                if (VMS_EXEC(g_cuts) <= 4)
                    log_line("SLICE cut " + VMS_CL(g_classes)[st->back().method->class_id].name + "." + st->back().method->name);
                VMS_EXEC(g_yield) = true;
                break;
            } else if (VMS_RS(g_paint_depth) == 0) pump_one_thread();
            else if(pure_static_poll236(st->back().method->code.data(),st->back().method->code.size(),st->back().pc)) {
                // A Java producer is allowed to clear an explicit read-only
                // flag spin inside paint. Never preempt an arbitrary drawing
                // body and never unlock a monitor or fabricate a flag value.
                if(pump_one_thread()) ++VMS_EXEC(g_flag_spin_pumps);
            }
            slice_deadline=monotonic_ms()+VMS_EXEC(g_slice_ms);
        }
        if (st->back().method->native) {
            result = st->back().stack.empty() ? Value{} : st->back().stack.back();
            st->pop_back();
            break;
        }
        if (VMS_EXEC(g_thrown)) { VMS_EXEC(g_thrown) = false; if (st->empty()) break; }
        if (st->empty()) break;
        size_t frame_index = st->size() - 1;
        Frame& fr = st->back();
        if(fr.pc==192&&fr.op_pc==189&&fr.method->code.size()==328)fr.midlet_step_updated=true;
        if constexpr(ProfileMethods)VMS_EXEC(g_execution_profile).activate(&fr.method->cpu_profile);
#if J2ME_OPT_FAST_DISPATCH
        // Stop BEFORE the next original 1024-op clock check. No safepoint,
        // exception edge or Java call is hidden inside this batch.
        const int remaining=r4::state.active?r4::state.available(use_thread,r4_quantum):std::min(1024-(guard&1023),
            (VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard+1);
        // P6.2 T2: a compiled region has execute_fast_batch's exact contract (same budget, same stop points);
        // the op count it returns is charged to guard below, so slice length and game pacing are unchanged.
        const bool region_dispatch = !ProfileMethods && (!r4::state.active||r4::state.cfg.profile=="optimized-v1") &&
            VMS_NATIVE(g_native_jit).enabled && VMS_NATIVE(g_native_jit).available;
        // Keep the paid worker's clock/compare suffix on the interpreter path.
        // V1: lazy short-circuiting split by use_thread avoids loading 15 cold guard structs on hot loops.
        const Method* const cur_m = fr.method;
        const int cur_pc = fr.pc;
        const int gesture_budget=native_gesture_method_guard(cur_m)?native_gesture_budget(cur_m,cur_pc):INT32_MAX;
        bool original_dispatch = gesture_budget==0 || speed_paint_schedule_edge(fr);
        if (!original_dispatch) {
            if (use_thread) {
                const auto& cur_ctx = current_context();
                original_dispatch =
                    (cur_ctx.buffer_frame.method == cur_m && cur_ctx.buffer_frame.poll_gate >= 0 &&
                     cur_pc >= cur_ctx.buffer_frame.poll_gate - 20 && cur_pc <= cur_ctx.buffer_frame.poll_gate) ||
#if J2ME_OPT_LOADER_RETRY60
                    (st->size() == 1 && loader_retry_jit_edge60(cur_ctx, fr)) ||
#endif
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60
                    hidden_canvas_pending_backedge(fr) ||
#endif
                    (cur_ctx.repeated_frame_sleep.ready && cur_ctx.repeated_frame_sleep.loop == cur_m && cur_pc >= 122 && cur_pc <= 137) ||
                    (cur_ctx.elapsed_repaint_poll.due && cur_ctx.elapsed_repaint_poll.method == cur_m && cur_pc >= 101 && cur_pc <= 112) ||
                    (cur_ctx.counted_repaint_poll.woke_us && cur_ctx.counted_repaint_poll.method == cur_m && cur_pc >= 42 && cur_pc <= 63) ||
                    (cur_ctx.sync_canvas_poll.due_us && cur_ctx.sync_canvas_poll.method == cur_m &&
                     cur_pc >= cur_m->sync_canvas_poll_pattern.poll_pc - 1 && cur_pc <= cur_m->sync_canvas_poll_pattern.compare_pc) ||
                    (cur_ctx.fixed_tick_batch.method == cur_m && cur_pc >= 214 && cur_pc <= 507 && speed_period_us()) ||
                    (cur_ctx.array_ack.completed_us && cur_ctx.array_ack.method == cur_m && cur_pc >= 49 && cur_pc <= 61 &&
                     cur_ctx.array_ack.cap == VMS_EXEC(g_speed_cap) && cur_ctx.array_ack.epoch == resver::g_epoch) ||
                    delegated_repaint_edge(fr) ||
                    ((cur_pc==205||cur_pc==43||cur_pc==56||cur_pc==64||cur_pc==75||cur_pc==78||cur_pc==94||cur_pc==104) && speed_board_frame_gate_edge(fr)) ||
                    (cur_pc == 11 && owned_static_deadline_edge(fr));
            } else {
                const auto& serial_clock = VMS_EXEC(g_main_thread).serial_midlet_clock;
                original_dispatch =
                    (serial_clock.completed_us && cur_pc >= 43 && cur_pc <= 53 &&
                     serial_clock.enqueue_first() && serial_clock.method == cur_m) ||
                    speed_serial_canvas_edge(fr);
            }
        }
        const uint8_t peek_op = (fr.pc >= 0 && size_t(fr.pc) < fr.method->code.size()) ? fr.method->code[size_t(fr.pc)] : 255;
        const bool skip_batch_op = (peek_op >= 172 && peek_op <= 177);
        bool overlap_deferred=false;
        if (!skip_batch_op && region_dispatch && !original_dispatch && !jitr_skipped(fr)) {   // P6.8: retired pcs skip the table lookup
            const int region_remaining = r4::state.active ? remaining : std::min(8192-(guard&8191),(VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard+1);
            const int compiled=jit_region_try(fr,std::min(region_remaining,gesture_budget),&overlap_deferred);
            if(compiled){guard+=compiled-1;if(r4::state.active){r4::state.charge(compiled,use_thread);r4_quantum-=compiled;r4::state.jit_ops+=compiled;}continue;}
        }
        // Only a deferred, covered interior needs a handoff to its loop header.
        // Other failures retain batching: some valid Java loops carry values
        // the integer region cannot represent, or repeatedly fail a helper.
        const int fast=(!skip_batch_op&&!original_dispatch&&(!r4::state.active||r4::state.cfg.profile=="optimized-v1"))?
            (overlap_deferred?execute_fast_batch<true>(fr,std::min(remaining,gesture_budget)):execute_fast_batch(fr,std::min(remaining,gesture_budget))):0;
        if(fast) {guard+=fast-1;VMS_EXEC(g_fast_ops)+=uint64_t(fast);++VMS_EXEC(g_fast_blocks);if(r4::state.active){r4::state.charge(fast,use_thread);r4_quantum-=fast;r4::state.fast_ops+=fast;}continue;}
#endif
        if(r4::state.active){r4::state.charge(1,use_thread);--r4_quantum;}
        ++VMS_EXEC(g_slow_ops);
        const auto& code = fr.method->code;
        const Class& owner = VMS_CL(g_classes)[fr.method->class_id];
        if (fr.pc < 0 || fr.pc >= (int)code.size()) die("bad pc in " + owner.name + "." + fr.method->name);
        fr.op_pc = fr.pc;
        if (fr.method->quick.size() < code.size()) fr.method->quick.resize(code.size());
        uint8_t op = code[fr.pc++]; P61_OP(fr.method, fr.op_pc, op | 0x100u);
        auto u8 = [&]() { return code[fr.pc++]; };
        auto u16 = [&]() { uint16_t v = ru16(&code[fr.pc]); fr.pc += 2; return v; };
        auto s16 = [&]() { int v = (int)rs16(&code[fr.pc]); fr.pc += 2; return v; };
        auto push = [&](Value v) { fr.stack.push_back(v); };
        auto pop = [&]() {
            if (fr.stack.empty()) { underflow_log("pop", fr, 1, std::string()); die("stack underflow in " + owner.name + "." + fr.method->name); }
            Value v = fr.stack.back(); fr.stack.pop_back(); return v;
        };
        auto branch = [&](int off) { fr.pc = fr.op_pc + off; };
        auto ldc = [&](int idx) {
            const CpEntry& e = owner.cp[idx];
            if (e.tag == 3 || e.tag == 4) push(Value::of_i(e.a));
            else if (e.tag == 8) push(Value::of_ref(literal_string(cp_utf(owner, e.a))));
            else if (e.tag == 7) {
                std::string name = cp_class(owner, idx);
                if (name[0] != '[') ensure_class(name);
                push(Value::of_ref(class_object(name)));
            } else die("ldc tag " + std::to_string(e.tag));
        };
        auto do_invoke = [&](int idx, bool is_static, bool is_interface, bool virtual_dispatch) {
            if (is_interface) { u8(); u8(); }
            QuickSite& site = fr.method->quick[fr.op_pc];
            int argc = site.kind ? (int)site.argc : -1;
            bool is_void = site.flags & 1;
            std::string ocn, mn, desc;
            if (argc < 0) {
                resolve_member(owner, idx, ocn, mn, desc);
                argc = count_args(desc);
                is_void = returns_void(desc);
            }
            int n = argc + (is_static ? 0 : 1);
            if ((int)fr.stack.size() < n) {
                std::string ucn, umn, udesc; resolve_member(owner, idx, ucn, umn, udesc);   // error path only
                underflow_log("invoke", fr, n, ucn + "." + umn + udesc);
                die("invoke underflow " + owner.name + "." + fr.method->name + " argc=" + std::to_string(argc));
            }
            Value tmp[16];
            std::vector<Value> extra;
            Value* a = tmp;
            if (n > 16) { extra.resize(n); a = extra.data(); }
            for (int i = n - 1; i >= 0; --i) a[i] = pop();
            if (!is_static && a[0].ref <= 0) {
                if (mn.empty()) resolve_member(owner, idx, ocn, mn, desc);
                throw_new("java/lang/NullPointerException", ocn + "." + mn + " from " + owner.name + "." + fr.method->name);
                return;
            }
            Method* mm = nullptr;
            int runtime = -1;
            const int prev_vclass = (virtual_dispatch && site.kind == 4) ? site.vclass : -1;
            const int prev_va = site.va, prev_vb = site.vb;
            if (!virtual_dispatch && site.kind == 3) mm = method_at(((uint32_t)site.a << 16) | (uint32_t)site.b);
            if (virtual_dispatch && a[0].ref > 0) {
                runtime = VMS_HEAP(g_heap)[a[0].ref].cls;
                if (site.kind == 4 && site.vclass == runtime) {
                    mm = method_at(((uint32_t)site.va << 16) | (uint32_t)site.vb);
                } else if (runtime >= 0) {
                    const size_t ph = ((reinterpret_cast<uintptr_t>(fr.method) >> 4) ^ (size_t(fr.op_pc) * 2654435761u) ^ (size_t(runtime) * 40503u)) & 2047u;
                    const auto& ps = g_poly_invoke_cache[ph];
                    if (ps.epoch == resver::g_epoch && ps.caller == fr.method && ps.pc == fr.op_pc && ps.runtime_cls == runtime && ps.target) {
                        mm = ps.target;
                        argc = ps.argc;
                        is_void = (ps.flags & 1) != 0;
                        site.kind = 4; site.argc = ps.argc; site.flags = ps.flags;
                        site.intrinsic = ps.intrinsic; site.library_intrinsic = ps.library_intrinsic;
                        site.vclass = runtime; site.va = ps.va; site.vb = ps.vb;
                        if (prev_vclass >= 0 && prev_vclass != runtime && prev_va == ps.va && prev_vb == ps.vb)
                            jitr_poly_record_same(fr.method, fr.op_pc, prev_vclass, runtime, ps.va, ps.vb);
                    }
                }
            }
            if (!mm) {
                if (ocn.empty()) resolve_member(owner, idx, ocn, mn, desc);
                int start = ensure_class(!is_static && !ocn.empty() && ocn[0]=='[' ? "java/lang/Object" : ocn);
                if (virtual_dispatch && runtime >= 0) start = runtime;
                mm = find_method(start, mn, desc, true);
                if (!mm) die("missing method " + ocn + "." + mn + desc);
                is_void = returns_void(desc);
                int mi = (int)(mm - &VMS_CL(g_classes)[mm->class_id].methods[0]);
                site.argc = (uint8_t)argc;
                site.flags = (is_void ? 1 : 0) | (uint8_t(stream_intrinsic_kind(mm)) << 1);
                site.intrinsic = (uint8_t)graphics_intrinsic(mm);
                site.library_intrinsic = (uint8_t)library_intrinsic_kind(mm);
                if (virtual_dispatch) {
                    site.kind = 4; site.vclass = runtime; site.va = mm->class_id; site.vb = mi;
                    if (runtime >= 0) {
                        const size_t ph = ((reinterpret_cast<uintptr_t>(fr.method) >> 4) ^ (size_t(fr.op_pc) * 2654435761u) ^ (size_t(runtime) * 40503u)) & 2047u;
                        g_poly_invoke_cache[ph] = {resver::g_epoch, fr.method, fr.op_pc, runtime, mm, mm->class_id, mi,
                            site.argc, site.flags, site.intrinsic, site.library_intrinsic};
                        if (prev_vclass >= 0 && prev_vclass != runtime && prev_va == mm->class_id && prev_vb == mi)
                            jitr_poly_record_same(fr.method, fr.op_pc, prev_vclass, runtime, mm->class_id, mi);
                    }
                } else {
                    site.kind = 3; site.a = mm->class_id; site.b = mi;
                }
            }
            auto retry_after_init = [&](int cid) -> bool {
                if(initialize(cid))return false;
                if(!VMS_EXEC(g_thrown)) {
                    auto& caller=(*st)[frame_index];caller.pc=caller.op_pc;
                    for(int i=0;i<n;++i)caller.stack.push_back(a[i]);
                }
                return true;
            };
            if(is_static && retry_after_init(mm->class_id))return;
            if constexpr(!ProfileMethods) {
#if J2ME_OPT_FAST_DISPATCH && J2ME_OPT_ASCII_SCAN && J2ME_OPT_LIBRARY_INDEX && !defined(J2ME_P61_PROF)
                if(is_static && n==1 && mm->byte_fold.invoke>=0 && !r4::state.active) {
                    const unsigned budget=unsigned(std::max(0,std::min(1023-(guard&1023),
                        (VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard)));
                    Value folded;unsigned ops=0;
                    if(ascii_reverse_fold(*mm,a[0],budget,folded,ops)) {
                        guard+=int(ops);VMS_EXEC(g_fast_ops)+=ops;++VMS_EXEC(g_fast_blocks);push(folded);return;
                    }
                }
#endif
#if J2ME_OPT_FAST_DISPATCH
                if(!is_static && (!r4::state.active||r4::state.cfg.profile=="optimized-v1")) {
                    const unsigned budget=r4::state.active?unsigned(r4::state.available(use_thread,r4_quantum)):unsigned(std::max(0,std::min(1023-(guard&1023),
                        (VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard)));
                    Value leaf_result;unsigned executed=0;
                    if(execute_read_leaf(mm,a,n,budget,leaf_result,executed)) {
                        guard+=int(executed);if(r4::state.active){r4::state.charge(executed,use_thread);r4_quantum-=int(executed);r4::state.fast_ops+=executed;}
                        VMS_EXEC(g_fast_ops)+=executed;++VMS_EXEC(g_fast_blocks);push(leaf_result);return;
                    }
                }
#endif
                if(is_static&&VMS_NATIVE(g_native_jit).enabled&&(!r4::state.active||r4::state.cfg.profile=="optimized-v1")){
                    const unsigned budget=r4::state.active?unsigned(r4::state.available(use_thread,r4_quantum)):unsigned(std::max(0,std::min(1023-(guard&1023),
                        (VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard)));
                    Value compiled_result;unsigned executed=0;
                    if(jit_try_call(mm,a,n,budget,compiled_result,executed)){
                        guard+=int(executed);if(r4::state.active){r4::state.charge(executed,use_thread);r4_quantum-=int(executed);r4::state.jit_ops+=executed;}push(compiled_result);return;
                    }
#if J2ME_OPT_FAST_DISPATCH
                    if(!r4::state.active && execute_read_leaf(mm,a,n,budget,compiled_result,executed)) {
                        guard+=int(executed);VMS_EXEC(g_fast_ops)+=executed;++VMS_EXEC(g_fast_blocks);push(compiled_result);return;
                    }
#endif
                }
            }
            if(mm->native && VMS_CL(g_classes)[mm->class_id].name=="java/lang/Class") {
                if(mm->name=="forName") {
                    if(!a[0].ref){throw_new("java/lang/NullPointerException","forName");return;}
                    std::string name=read_string(a[0].ref);for(char& c:name)if(c=='.')c='/';
                    int id=load_class_file(name,false);
                    if(id<0){throw_new("java/lang/ClassNotFoundException",name);return;}
                    if(retry_after_init(id))return;
                } else if(mm->name=="newInstance") {
                    const std::string requested=VMS_HEAP(g_heap)[a[0].ref].text;
                    if(!requested.empty()&&requested[0]=='['){throw_new("java/lang/InstantiationException",requested);return;}
                    int id=ensure_class(requested);
                    Method* ctor=reflective_constructor(id,fr.method->class_id);if(!ctor)return;
                    if(retry_after_init(id))return;
                    int obj=alloc_obj(id);Value value=Value::of_ref(obj);
                    push_frame(ctor,&value,1);st->back().return_object=true;st->back().constructed=value;return;
                }
            }
            const bool profiled_native = mm->native || (site.flags >> 1) || site.intrinsic || site.library_intrinsic;
            ExecutionProfile::Context native_profile(VMS_EXEC(g_execution_profile),&mm->cpu_profile,ProfileMethods && profiled_native);
            if constexpr(ProfileMethods)if(mm->native)VMS_EXEC(g_execution_profile).called(mm->cpu_profile);
            unsigned r4_cost=0;Value r4_expected;
            bool shortcut_allowed=!r4::state.active;
            if(r4::state.active&&((site.flags>>1)||(site.library_intrinsic&&site.library_intrinsic!=LibStringDefaultBytes))&&r4::state.cfg.profile=="optimized-v1") {
                // Synchronized library calls retain their complete Java
                // frame/monitor and exact-fuel path in deterministic mode.
                shortcut_allowed=!(mm->flags&0x0020)&&r4_shortcut_cost(mm,a,n,unsigned(r4::state.available(use_thread,r4_quantum)),r4_cost,r4_expected);
                if(!shortcut_allowed)++r4::state.uncertified_fallbacks;
            }
            auto charge_shortcut=[&](const Value& value){
                if(!r4::state.active)return;
                if(!is_void&&(value.i!=r4_expected.i||value.ref!=r4_expected.ref||value.l!=r4_expected.l||value.is_long!=r4_expected.is_long))r4_abort("SHORTCUT_RESULT_MISMATCH");
                r4::state.charge(r4_cost,use_thread);r4_quantum-=int(r4_cost);++r4::state.certified_shortcuts;
            };
            if (shortcut_allowed && (site.flags >> 1)) {
                Value result;
                if (stream_intrinsic_dispatch(site.flags >> 1, mm, a, result)) {
                    charge_shortcut(result);
                    // A rejected Java stream intrinsic enters push_frame below;
                    // count it there, not twice as probe + actual invocation.
                    if constexpr(ProfileMethods)if(!mm->native)VMS_EXEC(g_execution_profile).called(mm->cpu_profile);
                    if (!VMS_EXEC(g_thrown) && !is_void) push(result);
                    return;
                }
            }
            if (shortcut_allowed && site.library_intrinsic) {
#if J2ME_OPT_FAST_DISPATCH && J2ME_OPT_ASCII_SCAN && J2ME_OPT_LIBRARY_INDEX && !defined(J2ME_P61_PROF)
                if(site.library_intrinsic==LibStringDefaultBytes && fr.method->byte_fold.invoke==-1)
                    fr.method->byte_fold=prove_ascii_reverse_fold(*fr.method);
#endif
                const unsigned original_ops=library_intrinsic_ops(site.library_intrinsic);
                const unsigned budget=unsigned(std::max(0,std::min(1023-(guard&1023),
                    (VMS_EXEC(g_slice_ms)<=4?250000:1000000)-guard)));
                Value result;
                if (original_ops<=budget && library_intrinsic_dispatch(site.library_intrinsic, mm, a, result)) {
                    guard+=int(original_ops);VMS_EXEC(g_fast_ops)+=original_ops;
                    if(original_ops)++VMS_EXEC(g_fast_blocks);
                    charge_shortcut(result);
                    if constexpr(ProfileMethods)if(!mm->native)VMS_EXEC(g_execution_profile).called(mm->cpu_profile);
                    if (!VMS_EXEC(g_thrown) && !is_void) push(result);
                    return;
                }
            }
            if (site.intrinsic) {
                if(site.intrinsic>=10&&site.intrinsic<=16)push(Value::of_i(gfx_query_intrinsic(site.intrinsic,a[0].ref,mm)));
                else gfx_intrinsic(site.intrinsic, a);
                return;
            }
            if (mm->native && !(mm->flags & 0x0020) &&
                VMS_CL(g_classes)[mm->class_id].name == "java/lang/System" &&
                mm->name == "currentTimeMillis" && mm->desc == "()J") {
                if(use_thread&&(fr.op_pc==102||fr.op_pc==248)) {
                    auto& t=current_context();
                    if(t.timer.replacement.ready_us) {
                        int64_t now=0;
                        if(speed_timer_replacement_compare(t,fr,now)) {
                            push(Value::of_l(now));
                            return;
                        }
                    }
                }
                ++VMS_EXEC(g_poll_calls);
                if (site.time_gate == -1) {
#if J2ME_OPT_ARRAY_PERIOD_POLL60
                    if(!array_period_runtime::candidate(fr))site.array_period=1;
#endif
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
                    if(fr.op_pc!=7 || code.size()!=13)site.guarded_yield=1;
#endif
                    auto constant = [&](int cp) -> int64_t {
                        return cp > 0 && cp < int(owner.cp.size()) && owner.cp[cp].tag == 5 ? owner.cp[cp].l : 0;
                    };
                    auto is_yield = [&](int cp) {
                        if (cp <= 0 || cp >= int(owner.cp.size()) || owner.cp[cp].tag != 10) return false;
                        std::string cls, name, desc;if(!pacing_resolve_member(owner,cp,cls,name,desc))return false;
                        return cls == "java/lang/Thread" && name == "yield" && desc == "()V";
                    };
                    auto is_clock = [&](int cp) {
                        if(cp<=0 || cp>=int(owner.cp.size()) || owner.cp[cp].tag!=10)return false;
                        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc))return false;
                        return cls=="java/lang/System" && name=="currentTimeMillis" && desc=="()J";
                    };
                    auto is_long_static = [&](int cp) {
                        if(cp<=0 || cp>=int(owner.cp.size()) || owner.cp[cp].tag!=9)return false;
                        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc))return false;return desc=="J";
                    };
                    site.bounded_deadline=1;
                    if(fr.method->desc=="(J)V" && (fr.method->flags&0x0528)==0x0008 &&
                       fr.method->handlers.empty()&&recognize_bounded_deadline_helper(code,is_clock,is_yield)) {
                        if(fr.op_pc==1&&fr.pc==4)site.bounded_deadline=2;
                        else if(fr.op_pc==7&&fr.pc==10)site.bounded_deadline=3;
                    }
                    auto gate = recognize_time_gate(code, fr.op_pc, fr.pc, constant, is_yield);
                    if(gate.local>=0 && fr.method->name=="run" && fr.method->desc=="()V" &&
                       !(fr.method->flags&0x0028) && fr.method->handlers.empty()) {
                        gate.nested_frame_wait=nested_repaint_tick(code,fr.op_pc,gate,
                            [&](int pc){return jvm_op_length(code,pc);},is_clock,
                            [&](int cp,const char* name){
                                std::string cls,n,d;
                                return cp>0 && cp<int(owner.cp.size()) && owner.cp[cp].tag==10 &&
                                    pacing_resolve_member(owner,cp,cls,n,d) && cls=="javax/microedition/lcdui/Canvas" &&
                                    n==name && d=="()V";
                            },constant);
                    }
                    if(gate.local<0)gate=recognize_field_time_gate(code,fr.op_pc,fr.pc,constant,is_yield,is_clock,
                        is_long_static,[&](int pc){return jvm_op_length(code,pc);});
                    if(gate.local<0&&gate.static_field<0)gate=recognize_aliased_field_time_gate(code,fr.op_pc,fr.pc,constant,is_yield,is_clock,
                        [&](int cp){const auto* field=pacing_loaded_static_long(owner,cp);return field&&!(field->flags&0x0040);},
                        [&](int a,int b)->int {
                            std::string c,n,d;
                            if(a<=0||a>=int(owner.cp.size())||owner.cp[a].tag!=9||!pacing_resolve_member(owner,a,c,n,d))return -1;
                            if(d!="J")return 0; // A non-long write cannot alias the long anchor.
                            const auto* left=pacing_loaded_static_long(owner,a);
                            const auto* right=pacing_loaded_static_long(owner,b);
                            if(!left||!right)return -1;
                            return left->owner==right->owner&&left->slot==right->slot?1:0;
                        },[&](int pc){return jvm_op_length(code,pc);},[&](int pc){
                            for(const auto& handler:fr.method->handlers)if(handler.pc==pc)return true;return false;
                        });
                    if(gate.local<0&&gate.static_field<0&&fr.method->name=="run"&&fr.method->desc=="()V"&&
                       !(fr.method->flags&0x0028)) {
                        const int start=fr.op_pc-11,end=fr.op_pc+16;
                        const bool caught=std::any_of(fr.method->handlers.begin(),fr.method->handlers.end(),
                            [&](const auto& h){return (h.pc>=start&&h.pc<end)||(h.start<end&&h.end>start);});
                        if(!caught)gate=recognize_guarded_absolute_time_gate(code,fr.op_pc,constant,is_clock,is_yield);
                    }
                    if(gate.ready_pc>=0) {
                        const int ready=gate.ready_pc,end=ready+4;
                        const bool handler_entry=std::any_of(fr.method->handlers.begin(),fr.method->handlers.end(),
                            [&](const auto& h){return h.pc>=fr.op_pc&&h.pc<end;});
                        if(fr.method->name!="run"||fr.method->desc!="()V"||(fr.method->flags&0x0028)||
                           ready<=fr.op_pc||end>=int(code.size())||code[ready]!=0x09||code[ready+1]!=0xb8||
                           !native_deadline_flow_safe(code,fr.op_pc,end,handler_entry,[&](int pc){return jvm_op_length(code,pc);})) {
                            gate.ready_pc=-1;
                        } else {
                            const int cp=(int(code[ready+2])<<8)|code[ready+3];
                            std::string cls,name,desc;
                            if(cp<=0||cp>=int(owner.cp.size())||owner.cp[cp].tag!=10||
                               !pacing_resolve_member(owner,cp,cls,name,desc)||cls!="java/lang/Thread"||
                               name!="sleep"||desc!="(J)V")
                                gate.ready_pc=-1;
                        }
                    }
                    site.time_gate = 0;
                    if (gate.local >= 0 || gate.static_field >= 0) {
                        fr.method->time_gates.push_back(gate);
                        site.time_gate = int(fr.method->time_gates.size());
                    } else {
                        const int local=recognize_native_deadline_gate(code,fr.op_pc,fr.pc,
                            [&](int cp){return pacing_loaded_static_integral(owner,cp)!=nullptr;},is_yield,is_clock,
                            [&](int start,int end){return native_deadline_flow_safe(code,start,end,
                                !fr.method->handlers.empty(),[&](int pc){return jvm_op_length(code,pc);});});
                        // Separate cache domain: this must neither certify a
                        // paced group nor ban JIT through Method::time_gates.
                        if(local>=0)site.time_gate=-2-local;
                    }
                }
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
                if(site.guarded_yield!=1 &&
                   ((J2ME_OPT_GUARDED_CLOCK_YIELD && VMS_EXEC(g_speed_cap)==0) ||
                    (J2ME_OPT_GUARDED_CLOCK_YIELD60 && VMS_EXEC(g_speed_cap)==60 &&
                     site.time_gate==0 && site.cooperative_poll==0 && site.pure_cfg_shape==2)))
                    guarded_yield_clock(fr,site,use_thread,slice_deadline);
#endif
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60
                if(fr.sync_acquired && VMS_EXEC(g_speed_cap)==60 && (site.cooperative_poll>0 ||
                   (site.canvas_yield_first!=1 && size_t(fr.pc)+1<code.size() &&
                    code[fr.pc]==0x94 && code[fr.pc+1]==0x9d)))
                    canvas_deadline_before_clock(fr,site,use_thread,slice_deadline);
#endif
#if J2ME_OPT_ELAPSED_YIELD60
                if(VMS_EXEC(g_speed_cap)==60 && site.time_gate==0 && site.cooperative_poll==0 &&
                   site.cached_elapsed==0 && size_t(fr.pc)+3<code.size() &&
                   code[fr.pc]==0xb2 && code[fr.pc+3]==0x65)
                    elapsed_yield_before_clock(fr,use_thread,slice_deadline);
#endif
#if J2ME_OPT_ARRAY_PERIOD_POLL60
                if(VMS_EXEC(g_speed_cap)==60 && site.array_period!=1 && site.time_gate==0 &&
                   site.cooperative_poll==0 && site.pure_cfg_shape==2)
                    array_period_runtime::poll(fr,site,use_thread,slice_deadline);
                if(VMS_EXEC(g_speed_cap)==60 && fr.op_pc>=10 && code[fr.op_pc-2]==0x2e &&
                   code[fr.op_pc-1]==0x85 && site.time_gate==0 && site.cooperative_poll==0)
                    array_period_runtime::poll_yield(fr,use_thread,slice_deadline);
#endif
#if J2ME_OPT_TIGHT_FIELD_CLOCK60
                if(VMS_EXEC(g_speed_cap)==60 && site.time_gate==0 &&
                   (((fr.op_pc==9 || fr.op_pc==10) && site.cooperative_poll==0) ||
                    ((fr.op_pc==12 || fr.op_pc==13) && code[fr.op_pc-3]==0xb8 &&
                     !current_context().owned_draws)))
                    tight_field_clock_before_read(fr,use_thread,slice_deadline);
#endif
#if J2ME_OPT_DEADLINE_YIELD60
                const auto callback_wait=deadline_callback&&st->size()==1&&fr.method==entry?boundary_kind:CallbackKind::None;
                const bool shared_absolute=VMS_EXEC(g_speed_cap)==60&&use_thread&&callback_wait==CallbackKind::None&&
                    fr.op_pc>=8&&size_t(fr.pc)+1<code.size()&&code[fr.op_pc-1]==0x61&&
                    code[fr.pc]==0x94&&code[fr.pc+1]==0x9e&&site.cooperative_poll>0&&
                    fr.method->cooperative_polls[size_t(site.cooperative_poll-1)].kind==14&&
                    !fr.method->cooperative_polls[size_t(site.cooperative_poll-1)].sleep_disabled;
                const int deadline_cap=VMS_EXEC(g_speed_cap);
                const bool deadline_handled=(deadline_cap==60||(deadline_cap==30&&callback_wait==CallbackKind::Paint))&&
                    site.time_gate==0&&site.cached_elapsed<=0&&
                    site.bounded_deadline<=1&&size_t(fr.pc)+3<code.size()&&
                    (shared_absolute||(callback_wait!=CallbackKind::None&&code[fr.pc]==0xb5&&code[fr.pc+3]==0x2a)||
                     (use_thread&&(
                       (code[fr.pc]>=0x1f&&code[fr.pc]<=0x21&&code[fr.pc+1]==0x65&&
                        (code[fr.pc+2]==0xb2||code[fr.pc+2]==0x5c))||
                       (callback_wait==CallbackKind::None&&site.cooperative_poll==0&&fr.op_pc==3&&
                        code.size()==33&&code[6]==0x2a&&code[7]==0xb4&&code[19]==0x9c)||
                       (callback_wait==CallbackKind::None&&site.cooperative_poll==0&&size_t(fr.pc)+17<code.size()&&
                        code[fr.pc]==0x2a&&code[fr.pc+1]==0xb4&&code[fr.pc+17]==0x9b)||
                       (code[fr.pc]==0xb2&&code[fr.pc+3]==0x65&&size_t(fr.pc)+4<code.size()&&code[fr.pc+4]==0xb2))))&&
                    deadline_yield60_before_clock(fr,use_thread,callback_wait,callback_yield_pc,slice_deadline);
                if(callback_wait!=CallbackKind::None)callback_yield_pc=-1;
#endif
#if J2ME_OPT_PUBLISHED_CLOCK60
                const bool published_paint=boundary_kind==CallbackKind::Paint&&st->size()==1&&fr.method==entry;
                const Frame* wrapped_caller=use_thread&&st->size()>=2&&fr.op_pc==0&&code.size()==4&&
                    code[3]==0xad&&(*st)[st->size()-2].op_pc==10?&(*st)[st->size()-2]:nullptr;
                const int published_cap=VMS_EXEC(g_speed_cap);
                const bool paced_published_fields=published_cap==30&&published_paint&&
                    VMS_EXEC(g_exec_ctx).published_paint_frame&&size_t(fr.pc)<code.size()&&code[fr.pc]==0xb5;
                const bool published_wait=(published_cap==60||paced_published_fields)&&site.time_gate==0&&site.cached_elapsed<=0&&
#if J2ME_OPT_DEADLINE_YIELD60
                    !deadline_handled&&
#endif
                    site.bounded_deadline<=1&&(wrapped_caller||(size_t(fr.pc)+3<code.size()&&
                    ((published_paint&&(code[fr.pc]==0x50||(code[fr.pc]==0xb5&&code[fr.pc+3]==0x2a)))||
                     (use_thread&&fr.op_pc==16&&code[fr.pc]==0xb5))))&&
                    published_clock60_before_read(fr,use_thread,published_paint,wrapped_caller,slice_deadline);
#endif
#if J2ME_OPT_PREUPDATE_CLOCK60
                auto* preupdate_clock=use_thread&&VMS_EXEC(g_speed_cap)==60&&size_t(fr.pc)+1<code.size()&&
                    ((code[fr.pc]==0x5c&&code[fr.pc+1]==0x40)||code[fr.pc]==0xb2||code[fr.pc]==0xb3)?
                    preupdate_clock_before(fr):nullptr;
#endif
                int64_t now = game_current_ms();
                if(use_thread&&fr.op_pc==32)delegated_repaint_clock(fr,now);
#if J2ME_OPT_DEADLINE_YIELD60 && J2ME_OPT_PUBLISHED_CLOCK60
                if(!deadline_handled&&!published_wait) {
#elif J2ME_OPT_DEADLINE_YIELD60
                if(!deadline_handled) {
#elif J2ME_OPT_PUBLISHED_CLOCK60
                if(!published_wait) {
#endif
                if(site.cooperative_poll!=0||fr.cooperative_poll.frame_paced)cooperative_poll_clock(fr,now,site,use_thread,slice_deadline);
                else if(site.pure_cfg_shape!=2)pure_cfg_clock(fr,now,site,use_thread,slice_deadline);
#if J2ME_OPT_DEADLINE_YIELD60 || J2ME_OPT_PUBLISHED_CLOCK60
                }
#endif
                if(fr.op_pc==92&&!use_thread&&VMS_EXEC(g_speed_cap)==60&&
                   VMS_EXEC(g_main_thread).serial_midlet_clock.completed_us)
                    now=speed_serial_midlet_clock(fr,now);
                auto& context = current_context();
                speed_long_frame_clock(fr,now);
                speed_local_sleep_clock(fr,now);
                speed_compensated_clock(fr,now);
                if(site.event_frame_sleep!=0)speed_event_frame_clock(fr,now,site);
                if(site.rechecked_deadline!=0)speed_rechecked_clock(fr,now,site);
                if(site.cached_elapsed!=0)speed_cached_elapsed_clock(fr,now,site);
                if(speed_period_us()&&!r4::state.active&&!VMS_RS(g_paint_depth)&&VMS_EXEC(g_can_suspend)&&
                   !fr.locals.empty()&&fr.locals[0].ref==VMS_RS(g_current)&&VMS_RS(g_current)==VMS_RS(g_shown)&&
                   site.residual_sleep!=1)
                    site.residual_sleep=speed_residual_clock(fr,now)?2:1;
                speed_frame_wait_clock_cached(fr,now,site);
                if(fr.op_pc==0&&code.size()==4&&use_thread&&VMS_EXEC(g_speed_cap)==60)
                    speed_frame_wait_simple_clock(fr,now);
                if(fr.op_pc==7&&code.size()==13&&use_thread&&speed_period_us())
                    speed_frame_wait_wrapped_clock(fr,now);
                if(speed_period_us() && VMS_RS(g_paint_depth)==0) {
                    int stored=field_clock_store(code,fr.pc);
                    if(stored<0)for(const auto& gate:fr.method->time_gates)
                        if(gate.static_field>=0&&gate.anchor_clock_pc==fr.op_pc){stored=gate.static_field;break;}
                    if(stored>=0&&(VMS_EXEC(g_speed_cap)!=60||!keep_field_canvas_gate_anchor(fr,context,owner,stored)))
                        context.field_gate_anchor.record(fr.method,fr.op_pc,stored,now,paint_clock_us(),context.owned_draws);
                }
                if(!r4::state.active&&VMS_EXEC(g_can_suspend)&&VMS_RS(g_paint_depth)==0&&
                   (VMS_EXEC(g_speed_cap)==0||site.bounded_deadline>1)) {
                    auto& evidence=context.native_deadline;
                    const int stored=VMS_EXEC(g_speed_cap)==0?clock_long_local_store(code,fr.pc):-1;
                    if(stored>=0) {
                        if(!fr.native_deadline_activation&&context.native_deadline_generation<UINT64_MAX)
                            fr.native_deadline_activation=++context.native_deadline_generation;
                        if(VMS_RS(g_current)==VMS_RS(g_shown))
                            evidence.record(fr.native_deadline_activation,stored,now,VMS_RS(g_current),
                                            context.owned_draws,VMS_EXEC(g_game_clock).scale);
                        else evidence.reset();
                    }
                    if(site.bounded_deadline==2) {
                        const bool values=!fr.locals.empty()&&fr.locals[0].is_long&&
                            fr.stack.size()==1&&fr.stack.back().is_long&&fr.stack.back().l==fr.locals[0].l;
                        if(!fr.native_deadline_activation&&context.native_deadline_generation<UINT64_MAX)
                            fr.native_deadline_activation=++context.native_deadline_generation;
                        if(values&&VMS_RS(g_current)==VMS_RS(g_shown))
                            evidence.record_bounded_delay(fr.native_deadline_activation,fr.locals[0].l,now,
                                VMS_RS(g_current),context.owned_draws,VMS_EXEC(g_game_clock).scale);
                        else evidence.reset();
                    }
                    const bool bounded=site.bounded_deadline==3;
                    if((VMS_EXEC(g_speed_cap)==0&&site.time_gate<=-2)||bounded) {
                        const int local=bounded?0:-2-site.time_gate;
                        const bool values=local<int(fr.locals.size())&&fr.locals[local].is_long&&
                            fr.stack.size()==1&&fr.stack.back().is_long;
                        const int64_t anchor=bounded?evidence.value:values?fr.locals[local].l:0;
                        const int64_t target=values?fr.stack.back().l:0;
                        const bool owned=values&&VMS_RS(g_current)==VMS_RS(g_shown)&&
                            (bounded?(fr.locals[local].l==target&&evidence.owns_bounded_delay(fr.native_deadline_activation,
                                target,VMS_RS(g_current),context.owned_draws,VMS_EXEC(g_game_clock).scale,now)):
                                evidence.owns(fr.native_deadline_activation,local,anchor,VMS_RS(g_current),
                                    context.owned_draws,VMS_EXEC(g_game_clock).scale));
                        if(!owned) {if(bounded)evidence.reset();else evidence.poll.reset();}
                        else {
                            if(bounded)evidence.last_ms=now;
                            ++VMS_EXEC(g_poll_gate_reads);
                            evidence.poll.observe_deadline(fr.method,fr.op_pc,anchor,target,now,true);
                            const int64_t nap=evidence.poll.wait_us(now,VMS_EXEC(g_game_clock).scale,false);
                            bool quiet=nap>0&&!VMS_RS(g_repaint)&&!VMS_RS(g_fb_dirty)&&
                                VMS_EXEC(g_serial_calls).empty()&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed);
                            if(quiet) {
                                // Even sleeping/blocked Java peers may soon
                                // become runnable; the new path rejects all.
                                for(const auto& peer:VMS_EXEC(g_threads))
                                    if(&peer!=&context&&peer.state!=ThreadState::Terminated){quiet=false;break;}
                                const auto& main=VMS_EXEC(g_main_thread);
                                if(&main!=&context&&!main.frames.empty()&&main.state!=ThreadState::Terminated)quiet=false;
                                for(const auto& monitor:VMS_EXEC(g_monitors))
                                    if(monitor.second.owner==&context&&monitor.second.depth>0){quiet=false;break;}
                            }
                            const int64_t host_left=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us-paint_clock_us();
                            if(quiet&&host_left>2000&&!p7_pending_ends()) {
                                audio_pump();
                                now=game_current_ms();
                                if(bounded) {
                                    if(evidence.owns_bounded_delay(fr.native_deadline_activation,target,VMS_RS(g_current),
                                        context.owned_draws,VMS_EXEC(g_game_clock).scale,now))evidence.last_ms=now;
                                    else evidence.reset();
                                }
                                const int64_t requested=evidence.poll.wait_us(now,VMS_EXEC(g_game_clock).scale,false);
                                const int64_t remaining=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us-paint_clock_us();
                                if(requested>0&&remaining>2000&&!p7_pending_ends()&&!VMS_RS(g_repaint)&&
                                   !VMS_RS(g_fb_dirty)&&VMS_EXEC(g_serial_calls).empty()) {
                                    const int64_t before=paint_clock_us();
                                    { RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
                                      P7_SCOPE(Idle);std::this_thread::sleep_for(std::chrono::microseconds(requested)); }
                                    VMS_EXEC(g_poll_wait_us)+=paint_clock_us()-before;++VMS_EXEC(g_poll_waits);
                                    now=game_current_ms();
                                    if(bounded) {
                                        if(evidence.owns_bounded_delay(fr.native_deadline_activation,target,VMS_RS(g_current),
                                            context.owned_draws,VMS_EXEC(g_game_clock).scale,now))evidence.last_ms=now;
                                        else evidence.reset();
                                    }
                                }
                            }
                        }
                    }
                } else if(site.time_gate<=-2||site.bounded_deadline>1)context.native_deadline.reset();
                if (!r4::state.active && site.time_gate > 0 && VMS_RS(g_paint_depth) == 0 &&
                    !sync_canvas_poll_owns_yield(context,fr)) {
                    const auto gate = fr.method->time_gates[site.time_gate-1];
                    const int gate_pc=gate.site_pc>=0?gate.site_pc:fr.op_pc;
                    bool valid=gate.local>=0 && gate.local<int(fr.locals.size()) && fr.locals[gate.local].is_long;
                    int64_t previous=valid?fr.locals[gate.local].l:0;
                    if(gate.guarded_absolute) {
                        const auto& draw=VMS_DIAG(g_p1);
                        valid=valid&&previous>0&&previous<=now&&draw.completed_id==draw.request_id&&
                            draw.completed_first_id==draw.completed_id&&!VMS_RS(g_repaint)&&field_canvas_gate_live(fr,context);
                        if(!valid&&VMS_EXEC(g_speed_cap)==60&&context.auto_fps.verified_gate_seen&&
                           context.auto_fps.gate_method==fr.method&&context.auto_fps.gate_pc==gate_pc)
                            speed_invalidate_group(context);
                    }
                    if(gate.static_field>=0) {
                        // The field must still contain this thread's own
                        // anchor, followed by its completed drawing. Merely
                        // reading another thread's timestamp is not proof.
                        auto& field_site=fr.method->quick[fr.pc];
                        if(field_site.kind==1) {
                            const auto value=VMS_CL(g_classes)[field_site.a].statics[field_site.b];
                            previous=value.l;valid=value.is_long;
                        } else {
                            std::string cls,name,desc;resolve_member(owner,gate.static_field,cls,name,desc);
                            auto found=VMS_CL(g_class_index).find(cls);
                            Field* field=found==VMS_CL(g_class_index).end()?nullptr:find_field(found->second,name,desc);
                            valid=field && field->is_static && field->desc=="J";
                            if(valid)previous=VMS_CL(g_classes)[field->owner].statics[field->slot].l;
                        }
                        const auto& anchor=context.field_gate_anchor;
                        const int64_t host=paint_clock_us();
                        // A repaint request can still be waiting for its first
                        // normal Java yield. Leave the old certificate alone
                        // until this request actually completes and presents.
                        const bool pending=valid&&fr.method->handlers.empty()&&fr.op_pc==gate.site_pc&&anchor.draws==context.owned_draws&&
                            anchor.matches(fr.method,gate,previous,host)&&field_canvas_gate_pending(context)&&
                            field_canvas_gate_live(fr,context);
                        valid=valid && anchor.owns(fr.method,gate,previous,host,context.owned_draws);
                        if(!valid && !pending && context.auto_fps.verified_gate_seen && context.auto_fps.gate_method==fr.method &&
                           context.auto_fps.gate_pc==gate_pc)speed_invalidate_group(context);
                    }
                    if (valid) {
                        ++VMS_EXEC(g_poll_gate_reads);
                        const bool same_site=context.auto_fps.gate_method==fr.method && context.auto_fps.gate_pc==gate_pc;
                        if(context.auto_fps.verified_gate_seen && !same_site)speed_invalidate_group(context);
                        const bool closed_group=context.auto_fps.helper_drawing() && !context.auto_fps.group_complete && same_site;
                        if(closed_group) {
                            context.auto_fps.group_complete=true;
                            // The final repaint can be asynchronous. Finish it
                            // before opening the next logical gate group.
                            if(VMS_RS(g_repaint) && VMS_EXEC(g_repaint_owner_ref)==context.ref) {
                                VMS_RS(g_repaint)=false;repaint_current();
                            }
                            if(previous==context.auto_fps.gate_previous)context.auto_fps.group_open=false;
                            if(VMS_EXEC(g_can_suspend)) {VMS_EXEC(g_speed_frame_open)=true;VMS_EXEC(g_yield)=true;}
                        }
                        auto certify_frame = [&] {
                            if (!speed_period_us()) return;
                            if (gate.nested_frame_wait && VMS_EXEC(g_speed_cap)==60) {
                                const int canvas=VMS_RS(g_current);
                                const bool same_canvas=use_thread && VMS_EXEC(g_can_suspend) &&
                                    VMS_EXEC(g_running_thread)==&context && VMS_EXEC(g_active_stack)==&context.frames &&
                                    canvas>0 && canvas==VMS_RS(g_shown) &&
                                    VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas) &&
                                    !fr.locals.empty() && fr.locals[0].ref==canvas;
                                if (!same_canvas || VMS_EXEC(g_speed_budget_owner)!=&context) {
                                    // Invalidating an earlier mistaken certificate releases its budget
                                    // owner until the next paint. It cannot re-earn that certificate
                                    // in the gap whose repeated tick already disproved it.
                                    const auto& tick=context.nested_tick;
                                    if (same_canvas && !VMS_EXEC(g_speed_budget_owner) && tick.method==fr.method &&
                                        tick.site==gate_pc && tick.canvas==canvas && tick.multiple &&
                                        tick.owner_draws==context.owned_draws && tick.all_draws==VMS_DIAG(g_p1).draw_id)
                                        return;
                                    context.nested_tick.reject();
                                }
                                else if (context.nested_tick.subframe(fr.method,gate_pc,canvas,context.owned_draws,
                                                                    VMS_DIAG(g_p1).draw_id,previous)) {
                                    if (same_site && context.auto_fps.verified_gate_seen) speed_invalidate_group(context);
                                    return;
                                }
                            }
                            speed_certified_gate(context,fr.method,gate_pc,previous,gate.millis);
                        };
                        if (context.poll_gate.observe(fr.method, gate_pc, previous, gate.millis, now,
                                                      context.owned_draws > 0)) certify_frame();
                        const bool paced_verified = speed_period_us() && &context==VMS_EXEC(g_speed_budget_owner) &&
                            context.auto_fps.verified_gate_seen && context.auto_fps.stable>=5 && same_site;
                        const int64_t nap = context.poll_gate.wait_us(now, VMS_EXEC(g_game_clock).scale, J2ME_OPT_POLL_MARGIN && paced_verified);
                        bool peer = false, locked = false;
                        if (nap > 0 && VMS_EXEC(g_can_suspend)) {
                            for (const auto& t : VMS_EXEC(g_threads))
                                if (&t != &context && t.state == ThreadState::Runnable && !t.executing) {peer=true;break;}
                            for (const auto& monitor : VMS_EXEC(g_monitors))
                                if (monitor.second.owner == &context && monitor.second.depth > 0) {locked=true;break;}
                            if (!peer && !locked) {
                                audio_pump();
                                const int64_t before = paint_clock_us();
                                { RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
                                  P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::microseconds(nap)); }
                                const int64_t observed=paint_clock_us()-before;
                                if(J2ME_OPT_POLL_MARGIN && paced_verified && context.poll_gate.certified)
                                    context.poll_gate.note_wait(nap,observed);
                                VMS_EXEC(g_poll_wait_us) += observed; ++VMS_EXEC(g_poll_waits);
                                now = game_current_ms();
                                // Host oversleep can cross the gate. The value
                                // returned to Java must register that ready
                                // cycle too, instead of borrowing its old group.
                                if(now>=context.poll_gate.deadline_ms
                                   && context.poll_gate.observe(fr.method,gate_pc,previous,gate.millis,now,context.owned_draws>0))
                                    certify_frame();
                            }
                        }
                    }
                }
                counter_gate_clock(fr,now);
#if J2ME_OPT_PREUPDATE_CLOCK60
                if(preupdate_clock)preupdate_clock_sample(fr,*preupdate_clock,now);
#endif
                if(fr.op_pc==242&&fr.midlet_step_updated){
                    // The same initialized class supplies the anchor and period.
                    // Decline if Java could yield before the update count is stored.
                    const int limit=VMS_EXEC(g_slice_ms)<=4?250000:1000000;
                    if(!VMS_EXEC(g_yield)&&!VMS_EXEC(g_thrown)&&(guard&1023)<=1011&&guard<=limit-12)
                        now=speed_midlet_frame_clock(fr,now);
                    else fr.midlet_step_updated=false;
                }
                if(context.local_sleep_gate.active&&context.local_sleep_gate.pattern.yield_deadline())
                    now=speed_local_yield_compare(fr,now);
                sync_canvas_poll_clock(fr,now);
                if(fr.op_pc==456||fr.op_pc==112)forwarded_canvas_clock(fr,now);
                push(Value::of_l(now));
                return;
            }
            // Only a new invocation can use the bridge. Restored frames continue
            // their original bytecode PC; an unsupported probe has no Java writes.
            if (!r4::state.active) {
                Value gpu_result;
                if (m3g_gpu_bridge::try_invoke(mm,a,n,gpu_result) ||
                    m3g_native_batch::try_invoke(mm,a,n,gpu_result)) {
                    if constexpr(ProfileMethods)if(!mm->native)VMS_EXEC(g_execution_profile).called(mm->cpu_profile);
                    if (!VMS_EXEC(g_thrown) && !is_void) push(gpu_result);
                    return;
                }
            }
            if (mm->native) {
                if(service_repaints_wait_startup(mm,n?a[0].ref:0)||service_repaints_wait_event(mm,n?a[0].ref:0)){
                    // No native/paint work has begun. Preserve this exact
                    // invocation and receiver until the event callback returns.
                    for(int i=0;i<n;++i)push(a[i]);
                    fr.pc=fr.op_pc;VMS_EXEC(g_yield)=true;return;
                }
                const int paint_monitor=service_repaints_wait_monitor(mm,n?a[0].ref:0);
                if(paint_monitor && !monitor_enter(paint_monitor)){
                    // Exactly the existing synchronized-native retry contract:
                    // retain Java args and invocation BCI before yielding.
                    S0_HOOK(++s0.s4_r02_retries);
                    for(int i=0;i<n;++i)push(a[i]);
                    fr.pc=fr.op_pc;suspend_current();return;
                }
                Frame nf; nf.method = mm;
#if J2ME_OPT_FRAME_POOL
                VMS_HEAP(g_frame_buffer_pool).acquire(nf.locals,size_t(n));
                VMS_HEAP(g_frame_buffer_pool).acquire(nf.stack,is_void?0:1);
#endif
                if(n)nf.locals.assign(a, a + n); nf.op_pc = fr.op_pc;
                int native_lock = 0;
                if (mm->flags & 0x0020) {
                    native_lock = (mm->flags & 0x0008) ? class_object(VMS_CL(g_classes)[mm->class_id].name) : a[0].ref;
                    if (!monitor_enter(native_lock)) {
                        for (int i = 0; i < n; ++i) push(a[i]);
                        fr.pc = fr.op_pc; suspend_current(); return;
                    }
                }
                bool previous_suspend=VMS_EXEC(g_can_suspend);
#if J2ME_OPT_DEADLINE_YIELD60
                const int callback_cap=VMS_EXEC(g_speed_cap);
                const bool original_callback_yield=deadline_callback&&
                    (callback_cap==60||(callback_cap==30&&boundary_kind==CallbackKind::Paint))&&
                    st->size()==1&&fr.method==entry&&!native_lock&&is_static&&n==0&&mm->name=="yield"&&
                    mm->desc=="()V"&&VMS_CL(g_classes)[mm->class_id].name=="java/lang/Thread";
#endif
                if(native_lock)VMS_EXEC(g_can_suspend)=false;
                call_native(mm, nf);
                VMS_EXEC(g_can_suspend)=previous_suspend;
                if (native_lock) monitor_exit(native_lock);
                if (current_context().unhandled) { int ref = current_context().unhandled; current_context().unhandled = 0; throw_ref(ref); }
                if (VMS_EXEC(g_thrown)) return;
#if J2ME_OPT_DEADLINE_YIELD60
                if(original_callback_yield&&st->size()==1&&st->back().method==entry)callback_yield_pc=nf.op_pc;
#endif
                if (!is_void && !nf.stack.empty()) push(nf.stack.back());
            } else {
                if((use_thread||(g_timer_clock_owner&&g_timer_clock_owner->timer.draw.fixed_rate_delegate))&&
                   n==2&&VMS_EXEC(g_speed_cap)==60&&mm->name=="add"&&
                   mm->desc=="(Ljava/util/TimerTask;)V")
                    speed_timer_replacement_add(*st,*mm,a[0].ref,a[1].ref);
#if J2ME_OPT_FAST_DISPATCH
                if constexpr (!ProfileMethods) {
                    if (!r4::state.active && !VMS_EXEC(g_execution_profile).enabled) {
                        const unsigned budget = unsigned(std::max(0, std::min(1023 - (guard & 1023),
                            (VMS_EXEC(g_slice_ms) <= 4 ? 250000 : 1000000) - guard)));
                        Value wres{};
                        unsigned executed = 0;
                        if (execute_write_leaf(mm, a, n, budget, wres, executed)) {
                            guard += int(executed); VMS_EXEC(g_fast_ops) += executed; ++VMS_EXEC(g_fast_blocks);
                            if (!is_void) push(wres);
                            return;
                        }
                    }
                }
#endif
                push_frame(mm,a,n);m3g_cpu_raster_bridge::open_frame(st->back());
            }
        };
        if (op == 196) {
            op = u8();
            int idx = u16();
            if (idx < 0 || (size_t)idx >= fr.locals.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "local"); continue; }
            if (op == 132) { int d = s16(); fr.locals[idx].i = int_bits((uint32_t)fr.locals[idx].i + (uint32_t)d); }
            else if (op == 21 || op == 22 || op == 23 || op == 24 || op == 25) push(fr.locals[idx]);
            else if (op == 54 || op == 55 || op == 56 || op == 57 || op == 58) fr.locals[idx] = pop();
            else if (op == 169) fr.pc = fr.locals[idx].i;
            else die("wide opcode " + std::to_string(op));
            continue;
        }
        switch (op) {
        case 0: break;
        case 1: push(Value::of_ref(0)); break;
        case 2: case 3: case 4: case 5: case 6: case 7: case 8: push(Value::of_i(op - 3)); break;
        case 9: case 10: push(Value::of_l(op - 9)); break;
        case 11: push(Value::of_i(f_bits(0))); break;
        case 12: push(Value::of_i(f_bits(1))); break;
        case 13: push(Value::of_i(f_bits(2))); break;
        case 14: push(Value::of_l(d_bits(0))); break;
        case 15: push(Value::of_l(d_bits(1))); break;
        case 16: push(Value::of_i((int8_t)u8())); break;
        case 17: push(Value::of_i(s16())); break;
        case 18: ldc(u8()); break;
        case 19: ldc(u16()); break;
        case 20: {
            int idx = u16();
            const CpEntry& e = owner.cp[idx];
            push(e.tag == 5 || e.tag == 6 ? Value::of_l(e.l) : Value::of_l((int64_t)e.a));
            break;
        }
        case 21: case 22: case 23: case 24: case 25: {
            int idx = u8();
            if (idx < 0 || (size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 26: case 27: case 28: case 29: {
            int idx = op - 26;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 30: case 31: case 32: case 33: {
            int idx = op - 30;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 34: case 35: case 36: case 37: {
            int idx = op - 34;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 38: case 39: case 40: case 41: {
            int idx = op - 38;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 42: case 43: case 44: case 45: {
            int idx = op - 42;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else push(fr.locals[idx]);
            break;
        }
        case 46: case 47: case 48: case 49: case 50: case 51: case 52: case 53: {
            int idx = pop().i, ref = pop().ref;
            if (ref <= 0 || (size_t)ref >= VMS_HEAP(g_heap).size()) { throw_new("java/lang/NullPointerException", "aload"); break; }
            if (idx < 0 || idx >= (int)VMS_HEAP(g_heap)[ref].elems.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "aload"); break; }
            push(VMS_HEAP(g_heap)[ref].elems.get(idx));
            break;
        }
        case 54: case 55: case 56: case 57: case 58: {
            int idx = u8();
            if (idx < 0 || (size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 59: case 60: case 61: case 62: {
            int idx = op - 59;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 63: case 64: case 65: case 66: {
            int idx = op - 63;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 67: case 68: case 69: case 70: {
            int idx = op - 67;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 71: case 72: case 73: case 74: {
            int idx = op - 71;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 75: case 76: case 77: case 78: {
            int idx = op - 75;
            if ((size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx] = pop();
            break;
        }
        case 79: case 80: case 81: case 82: case 83: case 84: case 85: case 86: {
            Value v = pop(); int idx = pop().i, ref = pop().ref;
            if (ref <= 0 || (size_t)ref >= VMS_HEAP(g_heap).size()) { throw_new("java/lang/NullPointerException", "astore"); break; }
            if (idx < 0 || idx >= (int)VMS_HEAP(g_heap)[ref].elems.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "astore"); break; }
            if (op == 83 && v.ref != 0) {
                Obj& arr = VMS_HEAP(g_heap)[ref];
                if (arr.array_elem_cls == -1) arr.array_elem_cls = resolve_array_elem_cls_fast(arr.array_desc);
                bool compat = arr.array_elem_cls == -2;
                if (!compat && arr.array_elem_cls >= 0 && v.ref > 0 && size_t(v.ref) < VMS_HEAP(g_heap).size()) {
                    const Obj& vo = VMS_HEAP(g_heap)[size_t(v.ref)];
                    if (!vo.is_array && vo.cls >= 0) {
                        compat = (vo.cls == arr.array_elem_cls) || class_assignable(vo.cls, arr.array_elem_cls);
                    }
                }
                if (!compat && !type_compatible(v.ref, component_type(arr.array_desc))) {
                    throw_new("java/lang/ArrayStoreException", "aastore"); break;
                }
            }
            store_array_element(VMS_HEAP(g_heap)[ref], size_t(idx), op, v);
            break;
        }
        case 87: pop(); break;
        case 88: { Value a = pop(); if (!a.is_long) pop(); break; }
        case 89: { Value v = pop(); push(v); push(v); break; }
        case 90: { Value v = pop(); Value w = pop(); push(v); push(w); push(v); break; }
        case 91: { Value v = pop(), w = pop(); if (w.is_long) { push(v); push(w); push(v); } else { Value u = pop(); push(v); push(u); push(w); push(v); } break; }
        case 92: { Value a = pop(); if (a.is_long) { push(a); push(a); } else { Value b = pop(); push(b); push(a); push(b); push(a); } break; }
        case 93: {
            Value v1 = pop();
            if (v1.is_long) { Value v2 = pop(); push(v1); push(v2); push(v1); }
            else { Value v2 = pop(); Value v3 = pop(); push(v2); push(v1); push(v3); push(v2); push(v1); }
            break;
        }
        case 94: {
            Value v1 = pop();
            if (v1.is_long) {
                Value v2 = pop();
                if (v2.is_long) { push(v1); push(v2); push(v1); }
                else { Value v3 = pop(); push(v1); push(v3); push(v2); push(v1); }
            } else {
                Value v2 = pop(), v3 = pop();
                if (v3.is_long) { push(v2); push(v1); push(v3); push(v2); push(v1); }
                else { Value v4 = pop(); push(v2); push(v1); push(v4); push(v3); push(v2); push(v1); }
            }
            break;
        }
        case 95: { Value a = pop(); Value b = pop(); push(a); push(b); break; }
        case 96: { int b = pop().i, a = pop().i; push(Value::of_i(int_bits((uint32_t)a + (uint32_t)b))); break; }
        case 97: { int64_t b = as_long(pop()), a = as_long(pop()); push(Value::of_l(long_bits((uint64_t)a + (uint64_t)b))); break; }
        case 98: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(f_bits(a + b))); break; }
        case 99: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_l(d_bits(a + b))); break; }
        case 100: { int b = pop().i, a = pop().i; push(Value::of_i(int_bits((uint32_t)a - (uint32_t)b))); break; }
        case 101: {
            const Value right=pop(),left=pop();
            const int64_t a=as_long(left),b=as_long(right);
            int64_t result=speed_compensated_subtract(fr,a,b,long_bits(uint64_t(a)-uint64_t(b)));
            if(current_context().sync_sleep_feedback.waited_us)
                result=speed_sync_sleep_feedback_subtract(fr,a,b,result);
            push(Value::of_l(speed_repeat_sync_budget(fr,left,right,result)));
            break;
        }
        case 102: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(f_bits(a - b))); break; }
        case 103: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_l(d_bits(a - b))); break; }
        case 104: { int b = pop().i, a = pop().i; push(Value::of_i(int_bits((uint32_t)a * (uint32_t)b))); break; }
        case 105: { int64_t b = as_long(pop()), a = as_long(pop()); push(Value::of_l(long_bits((uint64_t)a * (uint64_t)b))); break; }
        case 106: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(f_bits(a * b))); break; }
        case 107: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_l(d_bits(a * b))); break; }
        case 108: { int b = pop().i; if (!b) { throw_new("java/lang/ArithmeticException", "div0"); break; } int a = pop().i; push(Value::of_i(a == INT32_MIN && b == -1 ? INT32_MIN : a / b)); break; }
        case 109: { int64_t b = as_long(pop()); if (!b) { throw_new("java/lang/ArithmeticException", "ldiv0"); break; } int64_t a = as_long(pop()); push(Value::of_l(a == INT64_MIN && b == -1 ? INT64_MIN : a / b)); break; }
        case 110: { float b = bits_f(pop().i); push(Value::of_i(f_bits(bits_f(pop().i) / b))); break; }
        case 111: { double b = bits_d(as_long(pop())); push(Value::of_l(d_bits(bits_d(as_long(pop())) / b))); break; }
        case 112: { int b = pop().i; if (!b) { throw_new("java/lang/ArithmeticException", "rem0"); break; } int a = pop().i; push(Value::of_i(a == INT32_MIN && b == -1 ? 0 : a % b)); break; }
        case 113: { int64_t b = as_long(pop()); if (!b) { throw_new("java/lang/ArithmeticException", "lrem0"); break; } int64_t a = as_long(pop()); push(Value::of_l(a == INT64_MIN && b == -1 ? 0 : a % b)); break; }
        case 114: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(f_bits(std::fmod(a, b)))); break; }
        case 115: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_l(d_bits(std::fmod(a, b)))); break; }
        case 116: push(Value::of_i(int_bits(0u - (uint32_t)pop().i))); break;
        case 117: push(Value::of_l(long_bits(0ull - (uint64_t)as_long(pop())))); break;
        case 118: push(Value::of_i(f_bits(-bits_f(pop().i)))); break;
        case 119: push(Value::of_l(d_bits(-bits_d(as_long(pop()))))); break;
        case 120: { int b = pop().i & 31, a = pop().i; push(Value::of_i(int_bits((uint32_t)a << b))); break; }
        case 121: { int b = (int)(as_long(pop()) & 63); push(Value::of_l(long_bits((uint64_t)as_long(pop()) << b))); break; }
        case 122: { int b = pop().i & 31, a = pop().i; push(Value::of_i(a >> b)); break; }
        case 123: { int b = (int)(as_long(pop()) & 63); push(Value::of_l(as_long(pop()) >> b)); break; }
        case 124: { int b = pop().i & 31; uint32_t a = (uint32_t)pop().i; push(Value::of_i((int)(a >> b))); break; }
        case 125: { int b = (int)(as_long(pop()) & 63); uint64_t a = (uint64_t)as_long(pop()); push(Value::of_l((int64_t)(a >> b))); break; }
        case 126: { int b = pop().i, a = pop().i; push(Value::of_i(a & b)); break; }
        case 127: { int64_t b = as_long(pop()), a = as_long(pop()); push(Value::of_l(a & b)); break; }
        case 128: { int b = pop().i, a = pop().i; push(Value::of_i(a | b)); break; }
        case 129: { int64_t b = as_long(pop()), a = as_long(pop()); push(Value::of_l(a | b)); break; }
        case 130: { int b = pop().i, a = pop().i; push(Value::of_i(a ^ b)); break; }
        case 131: { int64_t b = as_long(pop()), a = as_long(pop()); push(Value::of_l(a ^ b)); break; }
        case 132: {
            int idx = u8(); int32_t d = (int32_t)(int8_t)u8();
            if (idx < 0 || (size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.locals[idx].i = int_bits((uint32_t)fr.locals[idx].i + (uint32_t)d);
            break;
        }
        case 133: push(Value::of_l(pop().i)); break;
        case 134: push(Value::of_i(f_bits((float)pop().i))); break;
        case 135: push(Value::of_l(d_bits((double)pop().i))); break;
        case 136: push(Value::of_i((int)as_long(pop()))); break;
        case 137: push(Value::of_i(f_bits((float)as_long(pop())))); break;
        case 138: push(Value::of_l(d_bits((double)as_long(pop())))); break;
        case 139: push(Value::of_i(java_fp_integer<int32_t>(bits_f(pop().i)))); break;
        case 140: push(Value::of_l(java_fp_integer<int64_t>(bits_f(pop().i)))); break;
        case 141: push(Value::of_l(d_bits((double)bits_f(pop().i)))); break;
        case 142: push(Value::of_i(java_fp_integer<int32_t>(bits_d(as_long(pop()))))); break;
        case 143: push(Value::of_l(java_fp_integer<int64_t>(bits_d(as_long(pop()))))); break;
        case 144: push(Value::of_i(f_bits((float)bits_d(as_long(pop()))))); break;
        case 145: push(Value::of_i((int8_t)pop().i)); break;
        case 146: push(Value::of_i((uint16_t)pop().i)); break;
        case 147: push(Value::of_i((int16_t)pop().i)); break;
        case 148: {
            const Value right=pop(),left=pop();
#if J2ME_OPT_PUBLISHED_CLOCK60
            const int64_t b=as_long(right),a=VMS_EXEC(g_exec_ctx).published_paint_frame?
                published_paint_compare(fr,fr.op_pc,left,right):as_long(left);
#else
            const int64_t b=as_long(right),a=as_long(left);
#endif
            const bool buffer_due=current_context().buffer_frame.poll_gate==fr.op_pc&&a<=b&&
                left.is_long&&right.is_long&&buffer_poll_due(fr,a,b);
            const bool due=(fr.op_pc==17&&a<=b&&speed_repaint_deadline_compare(fr,left,right))||
                (fr.op_pc==65&&a<b&&wrapped_repaint_gate_compare(fr,fr.op_pc,left,right));
            const bool static_due=fr.op_pc==45&&current_context().long_frame_sleep.pattern.static_repaint_deadline()&&
                speed_repaint_deadline_compare(fr,left,right);
            const bool poll_due=current_context().local_sleep_gate.pattern.published_repaint()&&
                speed_published_repaint_compare(fr,fr.op_pc,left,right);
            const bool serial_due=fr.op_pc==53&&a<b&&
                VMS_EXEC(g_main_thread).serial_midlet_clock.enqueue_first()&&
                speed_serial_prepaint_compare(fr,left,right);
            const bool serial_canvas_due=(fr.op_pc==22||fr.op_pc==37||fr.op_pc==107||fr.op_pc==152)&&a<b&&speed_serial_canvas_compare(fr,left,right);
            const bool elapsed_due=fr.op_pc==111&&a<b&&speed_elapsed_repaint_compare(fr,left,right);
            const bool paint_schedule_due=fr.op_pc==42&&a>=b&&speed_paint_schedule_compare(fr,left,right);
            const bool buffer_clock_due=fr.op_pc==20&&speed_buffer_clock_poll_compare(fr,left,right);
            const bool inline_buffer_due=current_context().buffer_frame.inline_compare==fr.op_pc&&
                speed_buffer_inline_clock_poll_compare(fr,left,right);
            const bool counted_due=fr.op_pc==63&&a<b&&speed_counted_repaint_compare(fr,left,right);
            const bool ack_due=fr.op_pc==935&&speed_locked_ack_compare(fr,fr.op_pc,left,right);
            const bool tick_due=(fr.op_pc==304||fr.op_pc==502)&&a<b&&speed_fixed_tick_batch_compare(fr,left,right);
            const bool array_due=fr.op_pc==61&&speed_array_ack_compare(fr,fr.op_pc,left,right);
            const bool sync_poll_due=sync_canvas_poll_compare(fr,fr.op_pc,left,right);
            const bool forwarded_due=(fr.op_pc==490||fr.op_pc==146)&&forwarded_canvas_compare(fr,left,right);
            const bool delegated_due=fr.op_pc==45&&delegated_repaint_compare(fr,left,right);
            const bool reached_deadline=tick_due||elapsed_due||counted_due||buffer_clock_due||inline_buffer_due||
                poll_due||serial_due||serial_canvas_due||ack_due||array_due||sync_poll_due||delegated_due||forwarded_due||(static_due&&a<b);
            int result=paint_schedule_due?-1:sync_poll_due&&fr.method->sync_canvas_poll_pattern.kind==
                SyncCanvasPollPattern::Kind::PriorSleepElapsed?1:
                sync_poll_due&&fr.method->sync_canvas_poll_pattern.strict_exit?-1:
                reached_deadline?0:(a>b||due||buffer_due)?1:a<b?-1:0;
            if(fr.native_gesture_branch==fr.op_pc)
                result=native_gesture_compare(fr,result,0,boundary_kind==CallbackKind::Key && st->size()==1 && fr.method==entry);
            push(Value::of_i((fr.op_pc==137||fr.op_pc==359)&&current_context().repeated_frame_sleep.request&&left.is_long&&right.is_long?
                speed_repeat_frame_compare(fr,a,b,result):result));break;
        }
        case 149: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(fcmp(a, b, -1))); break; }
        case 150: { float b = bits_f(pop().i), a = bits_f(pop().i); push(Value::of_i(fcmp(a, b, 1))); break; }
        case 151: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_i(dcmp(a, b, -1))); break; }
        case 152: { double b = bits_d(as_long(pop())), a = bits_d(as_long(pop())); push(Value::of_i(dcmp(a, b, 1))); break; }
        case 153: { int off = s16(); if (pop().i == 0) branch(off); break; }
        case 154: {
            const int off=s16();int v=pop().i;
            if(fr.native_gesture_branch==fr.op_pc)
                v=native_gesture_compare(fr,v,0,boundary_kind==CallbackKind::Key && st->size()==1 && fr.method==entry);
            if(v!=0)branch(off);
            break;
        }
        case 155: {
            int off = s16();
            int v=pop().i;
            if(fr.method->counter_gate)counter_gate_branch(fr,fr.op_pc,v);
            if(v<0) {
                branch(off);
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60
                if (use_thread && hidden_canvas_static_backedge(fr) &&
                    hidden_canvas_idle_checkpoint(current_context(), fr)) VMS_EXEC(g_yield) = true;
#endif
            }
            break;
        }
        case 156: {
            int off=s16(),v=pop().i;
            const bool take=fr.method->cached_elapsed_gates.empty()?v>=0:speed_cached_elapsed_branch(fr,fr.op_pc,v);
            const bool early=(fr.op_pc==205||fr.op_pc==43||fr.op_pc==56||fr.op_pc==64||fr.op_pc==75||fr.op_pc==78||
                fr.op_pc==94||fr.op_pc==104)&&speed_board_frame_gate_compare(fr,v);
            if(take||early)branch(off);
            break;
        }
        case 157: { int off = s16(); int v=pop().i; if (fr.method->has_rechecked_deadline)v=speed_rechecked_branch(fr,fr.op_pc,v); if (v > 0) branch(off); break; }
        case 158: { int off = s16(); int v=pop().i; if (fr.method->has_rechecked_deadline)v=speed_rechecked_branch(fr,fr.op_pc,v); if (v <= 0 || (fr.op_pc==11&&owned_static_deadline_elapsed(fr))) branch(off); break; }
        case 159: { int off = s16(); int b = pop().i, a = pop().i; if (a == b) branch(off); break; }
        case 160: { int off = s16(); int b = pop().i, a = pop().i; if(fr.native_gesture_branch==fr.op_pc)a=native_gesture_compare(fr,a,b); if (a != b) branch(off); break; }
        case 161: { int off = s16(); int b = pop().i, a = pop().i; if(fr.native_gesture_branch==fr.op_pc)a=native_gesture_compare(fr,a,b); if (a < b) branch(off); break; }
        case 162: { int off = s16(); int b = pop().i, a = pop().i; if (a >= b) branch(off); break; }
        case 163: { int off = s16(); int b = pop().i, a = pop().i; if (a > b) branch(off); break; }
        case 164: { int off = s16(); int b = pop().i, a = pop().i; if (a <= b) branch(off); break; }
        case 165: { int off = s16(); int b = pop().ref, a = pop().ref; if (a == b) branch(off); break; }
        case 166: { int off = s16(); int b = pop().ref, a = pop().ref; if (a != b) branch(off); break; }
        case 167:
            branch(s16());
#if J2ME_OPT_LOADER_RETRY60
            if (use_thread && st->size() == 1 && fr.op_pc == 20) loader_retry60_after_log(current_context(), fr);
#endif
            break;
        case 170: {
            int base = fr.op_pc, index = base + 1; while (index % 4) ++index;
            fr.pc = index;
            int def = (int)ru32(&code[fr.pc]); fr.pc += 4;
            int low = (int)ru32(&code[fr.pc]); fr.pc += 4;
            int high = (int)ru32(&code[fr.pc]); fr.pc += 4;
            int key = pop().i, off = def;
            if (key >= low && key <= high) off = (int)ru32(&code[fr.pc + (key - low) * 4]);
            fr.pc = base + off;
            break;
        }
        case 171: {
            int base = fr.op_pc, index = base + 1; while (index % 4) ++index;
            fr.pc = index;
            int def = (int)ru32(&code[fr.pc]); fr.pc += 4;
            int np = (int)ru32(&code[fr.pc]); fr.pc += 4;
            int key = pop().i, off = def;
            for (int i = 0; i < np; ++i) {
                int m = (int)ru32(&code[fr.pc]); fr.pc += 4;
                int o = (int)ru32(&code[fr.pc]); fr.pc += 4;
                if (m == key) { off = o; break; }
            }
            fr.pc = base + off;
            break;
        }
        case 172: case 173: case 174: case 175: case 176: {
#if J2ME_OPT_LOADER_RETRY60
            if (use_thread && st->size() == 2) {
                auto& retry = current_context().loader_retry60;
                if (retry.failures && (*st)[0].method == retry.method && (*st)[0].op_pc == 8 && (*st)[0].pc == 11) {
                    retry.failures = 0;
                }
            }
#endif
            m3g_cpu_raster_bridge::close_frame(st->back()); p1_snapshot(current_context(),st->back(),st->size()); result = pop(); startup_frame_finished(st->back(),true); complete_class_initialization(st->back(),true); release_frame_monitor(st->back()); st->pop_back(); if (st->empty()) return result; st->back().stack.push_back(result); break;
        }
        case 177: {
            m3g_cpu_raster_bridge::close_frame(st->back());
            p1_snapshot(current_context(),st->back(),st->size());
            bool object=st->back().return_object;Value value=st->back().constructed;
            startup_frame_finished(st->back(),true);complete_class_initialization(st->back(),true);release_frame_monitor(st->back());st->pop_back();
            if(st->empty())return object?value:Value{};
            if(object)st->back().stack.push_back(value);
            break;
        }
        case 178: case 180: {
            int idx = u16();
            QuickSite& site = fr.method->quick[fr.op_pc];
            int cid = site.a, slot = site.b;
            if (site.kind != 1) {
                std::string ocn, fn, desc; resolve_member(owner, idx, ocn, fn, desc);
                cid = ensure_class(ocn);
                Field* f = find_field(cid, fn, desc);
                if (!f && op == 178 && (f = find_superinterface_field_after_miss(cid, fn, desc))) p123_note_iface_field(ocn, fn, desc, f->owner);
                if (!f) die("missing field " + ocn + "." + fn);
                slot = f->slot; cid = f->owner;
                site.kind = 1; site.a = cid; site.b = slot;
            }
            if(op==178 && !initialize(cid)){if(!VMS_EXEC(g_thrown))(*st)[frame_index].pc=(*st)[frame_index].op_pc;break;}
            if (op == 178) {
                if (slot < 0 || (size_t)slot >= VMS_CL(g_classes)[cid].statics.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "getstatic"); break; }
                push(VMS_CL(g_classes)[cid].statics[slot]);
            } else {
                int ref = pop().ref;
                if (ref <= 0 || (size_t)ref >= VMS_HEAP(g_heap).size()) { throw_new("java/lang/NullPointerException", "getfield"); break; }
                if (slot < 0 || (size_t)slot >= VMS_HEAP(g_heap)[ref].fields.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "getfield"); break; }
                push(VMS_HEAP(g_heap)[ref].fields[slot]);
                if(native_gesture_method_guard(fr.method))native_gesture_read(fr,ref);
            }
            break;
        }
        case 179: case 181: {
            int idx = u16();
            QuickSite& site = fr.method->quick[fr.op_pc];
            int cid = site.a, slot = site.b;
            if (site.kind != 1) {
                std::string ocn, fn, desc; resolve_member(owner, idx, ocn, fn, desc);
                cid = ensure_class(ocn);
                Field* f = find_field(cid, fn, desc);
                if (!f && op == 179 && (f = find_superinterface_field_after_miss(cid, fn, desc))) p123_note_iface_field(ocn, fn, desc, f->owner);
                if (!f) die("missing field " + ocn + "." + fn);
                slot = f->slot; cid = f->owner;
                site.kind = 1; site.a = cid; site.b = slot;
            }
            if(op==179 && !initialize(cid)){if(!VMS_EXEC(g_thrown))(*st)[frame_index].pc=(*st)[frame_index].op_pc;break;}
            Value v = pop();
            if (op == 179) {
                if (slot < 0 || (size_t)slot >= VMS_CL(g_classes)[cid].statics.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "putstatic"); break; }
                if(counter_gate_watched_static(cid,slot))counter_gate_cancel(*g_counter_gate_owner);VMS_CL(g_classes)[cid].statics[slot] = v;
            } else {
                int ref = pop().ref;
                if (ref <= 0 || (size_t)ref >= VMS_HEAP(g_heap).size()) { throw_new("java/lang/NullPointerException", "putfield"); break; }
                if (slot < 0 || (size_t)slot >= VMS_HEAP(g_heap)[ref].fields.size()) { throw_new("java/lang/ArrayIndexOutOfBoundsException", "putfield"); break; }
                if (VMS_HEAP(g_heap)[ref].indexed_key) ++VMS_NATIVE(g_index_key_epoch);
                VMS_HEAP(g_heap)[ref].fields[slot] = v;
                if(native_gesture_method_guard(fr.method))
                    native_gesture_write(fr,ref,v.i,boundary_kind==CallbackKind::Key && st->size()==1 && fr.method==entry);
                if(fr.op_pc==63&&VMS_EXEC(g_exec_ctx).paint_schedule_owner)speed_paint_schedule_store(*st,fr,ref,slot,v);
            }
            break;
        }
        case 182:
            if(use_thread&&code.size()==250&&(fr.op_pc==128||fr.op_pc==160)) {
                auto& t=current_context();
                if(t.wait_frame.method==fr.method&&t.wait_frame.pattern.wrapped.async())
                    speed_frame_wait_cancel_request(t);
            }
            do_invoke(u16(), false, false, true);
            break;
        case 183:
            if(use_thread&&(fr.op_pc==173||fr.op_pc==441)){
                const auto& movement=current_context().wait_frame.pattern.movement;
                if(fr.op_pc==movement.step_pc)speed_frame_wait_movement_sample(fr);
                else if(fr.op_pc==movement.draw_pc)speed_frame_wait_movement_draw(fr);
            }
            do_invoke(u16(), false, false, false);
            break;
        case 184: do_invoke(u16(), true, false, false); break;
        case 185: do_invoke(u16(), false, true, true); break;
        case 187: {
            int cid=ensure_class(cp_class(owner,u16()));
            if(!initialize(cid)){if(!VMS_EXEC(g_thrown))(*st)[frame_index].pc=(*st)[frame_index].op_pc;break;}
            push(Value::of_ref(alloc_obj(cid)));break;
        }
        case 188: case 189: {
            int n = pop().i;
            std::string desc;
            if (op == 189) { desc = cp_class(owner, u16()); desc = desc[0] == '[' ? "[" + desc : "[L" + desc + ";"; }
            else { int atype = u8(); const char* types = "ZCFDBSIJ"; if (atype < 4 || atype > 11) die("invalid newarray type"); desc = std::string("[") + types[atype - 4]; }
            if (n < 0) { throw_new("java/lang/NegativeArraySizeException", "newarray"); break; }
#if J2ME_OPT_FAST_DISPATCH && !defined(J2ME_P61_PROF)
            if(!ProfileMethods&&!r4::state.active&&op==188&&desc=="[I"&&n>0&&n<=32&&
               size_t(fr.pc)<code.size()&&code[fr.pc]==89&&fr.method->handlers.empty()&&
               VMS_NATIVE(g_native_jit).enabled&&VMS_NATIVE(g_native_jit).available) {
                auto& sites=fr.method->int_scratch_sites;
                auto it=std::find_if(sites.begin(),sites.end(),[&](const auto& p){return p.site==fr.op_pc;});
                if(it==sites.end()&&sites.size()<8) {
                    private_int_scratch::Plan p;p.site=fr.op_pc;
                    private_int_scratch::prove(code,fr.op_pc,fr.method->max_locals,p);
                    sites.push_back(p);it=sites.end()-1;
                }
                if(it!=sites.end()&&it->size==n&&size_t(it->local)<fr.locals.size()&&
                   fr.stack.size()+4<=fr.method->max_stack) {
                    const bool fuse_initializer=remaining>it->extra_ops();
                    const auto array=Value::of_ref(private_int_array(fr,*it,fuse_initializer));
                    if(!fuse_initializer){push(array);break;}
                    fr.locals[it->local]=array;
                    fr.op_pc=it->store_pc;fr.pc=it->end;
                    guard+=it->extra_ops();VMS_EXEC(g_fast_ops)+=uint64_t(it->extra_ops());break;
                }
            }
#endif
            int ref = alloc_array(desc, (size_t)n);
            push(Value::of_ref(ref));
            break;
        }
        case 190: {
            int ref = pop().ref;
            if (ref <= 0 || (size_t)ref >= VMS_HEAP(g_heap).size()) { throw_new("java/lang/NullPointerException", "arraylength"); break; }
            push(Value::of_i((int)VMS_HEAP(g_heap)[ref].elems.size()));
            break;
        }
        case 191: { int ref = pop().ref; if (!ref) throw_new("java/lang/NullPointerException", "athrow"); else throw_ref(ref); break; }
        case 192: {
            int idx = u16();
            int ref = fr.stack.empty() ? 0 : fr.stack.back().ref;
            if (ref && !type_compatible(ref, cp_class(owner, idx))) throw_new("java/lang/ClassCastException", cp_class(owner, idx));
            break;
        }
        case 193: {
            int idx = u16();
            int ref = pop().ref;
            push(Value::of_i(ref && type_compatible(ref, cp_class(owner, idx)) ? 1 : 0));
            break;
        }
        case 194: {
            int ref = pop().ref;
            if (!ref) { throw_new("java/lang/NullPointerException", "monitorenter"); break; }
            if (!monitor_enter(ref)) { push(Value::of_ref(ref)); fr.pc = fr.op_pc; suspend_current(); }
            break;
        }
        case 195: { int ref = pop().ref; if (!ref) throw_new("java/lang/NullPointerException", "monitorexit"); else monitor_exit(ref); break; }
        case 197: {
            int cls = u16(); int dims = u8(); std::string desc = cp_class(owner, cls);
            if (dims < 1) { push(Value::of_ref(0)); break; }
            std::vector<int> ds(dims);
            for (int i = dims - 1; i >= 0; --i) ds[i] = pop().i;
            if (std::any_of(ds.begin(), ds.end(), [](int n) { return n < 0; })) { throw_new("java/lang/NegativeArraySizeException", "multianewarray"); break; }
            std::function<int(int)> make = [&](int d) {
                int ref = alloc_array(desc.substr(d), (size_t)ds[d]);
                if (d + 1 < dims) for (int i = 0; i < ds[d]; ++i) VMS_HEAP(g_heap)[ref].elems.set(i, Value::of_ref(make(d + 1)));
                return ref;
            };
            push(Value::of_ref(make(0)));
            break;
        }
        case 198: { int off = s16(); if (pop().ref == 0) branch(off); break; }
        case 199: { int off = s16(); if (pop().ref != 0) branch(off); break; }
        case 200: { int off = (int)ru32(&code[fr.pc]); fr.pc = fr.op_pc + off; break; }
        case 168: { int off = s16(); push(Value::of_i(fr.pc)); fr.pc = fr.op_pc + off; break; }
        case 169: {
            int idx = u8();
            if (idx < 0 || (size_t)idx >= fr.locals.size()) throw_new("java/lang/ArrayIndexOutOfBoundsException", "local");
            else fr.pc = fr.locals[idx].i;
            break;
        }
        case 201: { int off = (int)ru32(&code[fr.pc]); fr.pc += 4; push(Value::of_i(fr.pc)); fr.pc = fr.op_pc + off; break; }
        default: die("opcode " + std::to_string(op) + " in " + owner.name + "." + fr.method->name);
        }
        if (VMS_EXEC(g_thrown) && st->empty()) break;
    }
    if(!st->empty())cpu_raster_boundary(m3g_raster_scope::Boundary::Yield);
    // P1: an exception that escaped a system-dispatched callback stops at its
    // boundary (logged, counted) unless it is a storm; ExplicitCompat startup
    // keeps its own fault flow. Everything else falls through unchanged.
    // Paint completion is independent of that policy: startup and storms also
    // failed to complete, even when their legacy handler clears the exception.
    if (boundary_kind == CallbackKind::Paint && current_context().unhandled &&
        current_context().unhandled != boundary_unhandled_before)
        g_callback_boundary_faulted = true;
    if (boundary_kind != CallbackKind::None && current_context().unhandled && current_context().unhandled != boundary_unhandled_before &&
        !VMS_EXEC(g_exec_ctx).startup.capture && !startup_live() &&
        callback_boundary_fault(boundary_kind, entry, current_context().unhandled, scope.has_parent())) {
        current_context().unhandled = 0; VMS_EXEC(g_thrown) = false;
        result = boundary_kind == CallbackKind::CommandAction ? Value::of_i(1) : Value{};
    }
    if (current_context().unhandled && !scope.has_parent()) {
        int ref = current_context().unhandled; current_context().unhandled = 0;
        report_uncaught(ref);
    }
    return result;
}

static Value run(Method* entry, const std::vector<Value>& args) {
    P7_SCOPE(Interp);
    RootScope roots(ReentrySite::RunArgs, {}, &args); // S5: host/native-supplied arguments until the callee frame owns them
#ifdef J2ME_TEST_REENTRY_GC_HOOK
    J2ME_TEST_REENTRY_GC_HOOK();
#endif
    return VMS_EXEC(g_execution_profile).enabled ? run_impl<true>(entry,args) : run_impl<false>(entry,args);
}

