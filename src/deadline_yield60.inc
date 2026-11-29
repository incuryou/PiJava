using DeadlineYield60Proof=JavaThreadContext::DeadlineYield60Proof;

#include "deadline_retry_console.inc"

// Certify only the wait region. The caller still executes the native clock,
// original comparisons, field updates and Thread.yield() on every turn.
static void prove_deadline_yield60(const Frame& fr,DeadlineYield60Proof& proof,CallbackKind callback) {
    const auto& method=*fr.method;
    const auto& code=method.code;
    const auto& owner=VMS_CL(g_classes)[method.class_id];
    auto op=[&](int pc,int byte) {return pc>=0&&size_t(pc)<code.size()&&code[pc]==byte;};
    auto cp=[&](int pc) {return pc>=0&&size_t(pc+2)<code.size()?pure_wait_detail::u2(code,pc):-1;};
    auto jump=[&](int pc) {return cp(pc)>=0?pc+pure_wait_detail::s2(code,pc):-1;};
    auto native_yield=[&](int pc) {
        if(!op(pc,0xb8))return false;
        bool retry=false,wrapped=false;
        const bool native=pure_wait_yield_identity(owner,cp(pc),&retry,&wrapped)&&!wrapped;
        if(retry)proof.method=nullptr;
        return native;
    };
    auto static_long=[&](int pc) {
        const auto* field=pacing_loaded_static_long(owner,cp(pc));
        return field&&!(field->flags&0x0040)?field:nullptr;
    };
    auto field=[&](int operand,const char* type,bool is_static) -> const Field* {
        std::string cls,name,desc;
        if(operand<=0||size_t(operand)>=owner.cp.size()||owner.cp[operand].tag!=9||
           !pacing_resolve_member(owner,operand,cls,name,desc))return nullptr;
        if(type ? desc!=type : (desc.size()<3||desc.front()!='L'||desc.back()!=';'))return nullptr;
        const auto found=VMS_CL(g_class_index).find(cls);
        if(found==VMS_CL(g_class_index).end()) {proof.method=nullptr;return nullptr;}
        if(!is_static&&cls!=owner.name)return nullptr;
        const auto* f=find_field(found->second,name,desc);
        if(!f||(!is_static&&f->owner!=method.class_id)||f->is_static!=is_static||
           (f->flags&0x0040)||f->slot<0||f->owner<0)return nullptr;
        return f;
    };
    auto canvas_call=[&](int pc,const char* expected) {
        const int operand=cp(pc);
        std::string cls,name,desc;
        return op(pc,0xb6)&&operand>0&&size_t(operand)<owner.cp.size()&&owner.cp[operand].tag==10&&
            pacing_resolve_member(owner,operand,cls,name,desc)&&
            cls=="javax/microedition/lcdui/Canvas"&&name==expected&&desc=="()V";
    };
    const int after=fr.pc,clock=fr.op_pc;
    int start=clock,end=0,exit=0;
    auto kind=DeadlineYield60Proof::None;
    if(callback!=CallbackKind::None) {
        // The original callback stores a clock sample before comparing it.
        // Its native yield may pump a Java peer before the next clock read.
        if((method.flags&0x0028)||!op(clock-1,0x2a)||!op(after,0xb5))return;
        const int field_cp=cp(after);
        if(!op(after+3,0x2a)||!op(after+4,0xb4)||cp(after+4)!=field_cp)return;
        if(size_t(after+7)>=code.size())return;
        const uint8_t load=code[after+7];
        const auto* written=field(field_cp,"J",false);
        if(load<0x1f||load>0x21||!written||(written->flags&0x0010))return;
        proof.written_owner=written->owner;
        proof.written_slot=written->slot;
        proof.anchor_local=load-0x1e;
        if(callback==CallbackKind::Paint) {
            start=clock-4;
            if(method.name!="paint"||method.desc!="(Ljavax/microedition/lcdui/Graphics;)V"||
               !(written->flags&0x0002)||!native_yield(start)||!op(after+8,0x94)||
               !op(after+9,0x9b)||jump(after+9)!=start)return;
            end=exit=after+12;
            proof.yield_pc=start;
            kind=DeadlineYield60Proof::Paint;
        } else {
            const int p=after+8;
            if(method.name!="run"||method.desc!="()V"||size_t(p+1)>=code.size()||
               !op(p,0x65)||code[p+1]<0x1a||code[p+1]>0x1d||!op(p+2,0x85)||
               !op(p+3,0x94)||!op(p+4,0x9b)||jump(p+4)!=p+10||
               !op(p+7,0xa7)||!native_yield(p+10)||!op(p+13,0xa7))return;
            start=jump(p+13);
            if(start<0||start+7>=clock||!op(start,0x2a)||!op(start+1,0xb4)||
               !op(start+4,0x9a)||jump(start+4)!=clock-1)return;
            const auto* running=field(cp(start+1),"Z",false);
            if(!running)return;
            proof.run_flag={running->owner,running->slot};
            proof.period_local=code[p+1]-0x1a;
            if(proof.period_local>=method.max_locals||proof.period_local==proof.anchor_local||
               proof.period_local==proof.anchor_local+1)return;
            // The false flag edge has its own original exit code. Only the
            // flag read and branch before the clock belong to this wait.
            for(const auto& h:method.handlers)
                if((h.pc>=start&&h.pc<start+7)||(h.start<start+7&&h.end>start))return;
            start=clock-1;
            end=p+16;
            exit=jump(p+7);
            proof.yield_pc=p+10;
            kind=DeadlineYield60Proof::Serial;
        }
    } else if(op(after,0x94)&&op(after+1,0x9e)) {
        // while (staticAnchor + staticPeriod > clock()) yield();
        // Keep the comparison and its exit, and retain the original yield.
        start=clock-8;
        end=after+10;
        exit=jump(after+1);
        if((method.flags&0x0028)||method.name!="run"||method.desc!="()V"||
           !op(start,0xb2)||!op(start+3,0xb2)||!op(start+6,0x85)||!op(start+7,0x61)||
           !op(clock,0xb8)||!native_yield(after+4)||!op(after+7,0xa7)||jump(after+7)!=start)return;
        const auto* anchor=field(cp(start),"J",true);
        const auto* period=field(cp(start+3),"I",true);
        if(!anchor||!period)return;
        proof.anchor_owner=anchor->owner;
        proof.anchor_slot=anchor->slot;
        proof.period_owner=period->owner;
        proof.period_slot=period->slot;
        proof.yield_pc=after+4;
        kind=DeadlineYield60Proof::SharedAbsolute;
    } else if(clock==3&&code.size()==33&&op(after,0x2a)&&method.desc=="()I") {
        // yield(); if (clock() - this.anchor < this.period) return -1;
        // Otherwise the original second clock publishes the next anchor.
        start=0;
        end=exit=24;
        if((method.flags&0x0028)||method.desc!="()I"||method.max_locals<3||!method.handlers.empty()||
           !native_yield(0)||!op(6,0x2a)||!op(7,0xb4)||!op(10,0x65)||!op(11,0x40)||
           !op(12,0x1f)||!op(13,0x2a)||!op(14,0xb4)||!op(17,0x85)||!op(18,0x94)||
           !op(19,0x9c)||jump(19)!=24||!op(22,0x02)||!op(23,0xac)||!op(24,0x2a)||
           !op(25,0xb8)||cp(25)!=cp(clock)||!op(28,0xb5)||cp(28)!=cp(7)||!op(31,0x03)||!op(32,0xac))return;
        const auto* anchor=field(cp(7),"J",false);
        const auto* period=field(cp(14),"I",false);
        if(!anchor||!period||(anchor->flags&0x0010))return;
        proof.anchor_owner=anchor->owner;
        proof.anchor_slot=anchor->slot;
        proof.period_owner=period->owner;
        proof.period_slot=period->slot;
        kind=DeadlineYield60Proof::RetryElapsed;
    } else if(op(after,0x2a)) {
        // yield(); this.elapsed = clock() - this.anchor;
        // if (this.elapsed < this.period) repeat; otherwise release the lock.
        start=clock-4;
        end=exit=after+20;
        if((method.flags&0x0028)||method.name!="run"||method.desc!="()V"||
           !native_yield(start)||!op(clock-1,0x2a)||!op(clock,0xb8)||!op(after+1,0xb4)||
           !op(after+4,0x65)||!op(after+5,0xb5)||!op(after+8,0x2a)||!op(after+9,0xb4)||
           cp(after+5)!=cp(after+9)||!op(after+12,0x2a)||!op(after+13,0xb4)||
           !op(after+16,0x94)||!op(after+17,0x9b)||jump(after+17)!=start||!op(end+1,0xc3))return;
        const int local=code[end]-0x2a;
        if(local<1||local>3||local>=method.max_locals)return;
        const auto* anchor=field(cp(after+1),"J",false);
        const auto* written=field(cp(after+5),"J",false);
        const auto* period=field(cp(after+13),"J",false);
        if(!anchor||!written||!period||anchor==written||anchor==period||written==period||
           (written->flags&0x0010))return;
        proof.anchor_owner=anchor->owner;
        proof.anchor_slot=anchor->slot;
        proof.period_owner=period->owner;
        proof.period_slot=period->slot;
        proof.written_owner=written->owner;
        proof.written_slot=written->slot;
        proof.monitor_local=local;
        kind=DeadlineYield60Proof::LockedElapsed;
    } else {
        if((method.flags&0x0008)||method.name!="run"||method.desc!="()V")return;
        int p=after;
        if(op(p,0xb2)) {
            const auto* anchor=static_long(p);
            if(!anchor)return;
            proof.anchor_owner=anchor->owner;
            proof.anchor_slot=anchor->slot;
            p+=3;
        } else {
            if(size_t(p)>=code.size()||code[p]<0x1f||code[p]>0x21)return;
            proof.anchor_local=code[p++]-0x1e;
        }
        if(!op(p++,0x65))return;
        if(proof.anchor_local>=0&&op(p,0x5c)&&op(p+1,0xb3)) {
            const auto* written=static_long(p+1);
            if(!written||(written->flags&0x0010)||!op(p+4,0xb2)||!op(p+7,0xb2)||
               !op(p+10,0x2e)||!op(p+11,0x85)||!op(p+12,0x94)||!op(p+13,0x9e))return;
            const auto* array=field(cp(p+4),"[I",true);
            const auto* index=field(cp(p+7),"B",true);
            const int yield=jump(p+13);
            if(!array||!index||yield<p+16||!native_yield(yield)||!op(yield+3,0xb2)||
               !op(yield+6,0x9a)||jump(yield+6)!=clock||size_t(yield+9)>=code.size())return;
            const auto* running=field(cp(yield+3),"Z",true);
            if(!running)return;
            // Bind the Runnable to the Canvas used by its own drawing
            // path. Historical budget ownership alone survives a switch.
            const Field* drawn=nullptr;
            for(int i=p+16;i<yield;) {
                if(i<=yield-14&&op(i,0x2a)&&op(i+1,0xb4)&&op(i+7,0x2a)&&op(i+8,0xb4)&&
                   cp(i+1)==cp(i+8)&&canvas_call(i+4,"repaint")&&canvas_call(i+11,"serviceRepaints")) {
                    const auto* f=field(cp(i+1),nullptr,false);
                    if(!f||(drawn&&drawn!=f))return;
                    drawn=f;
                }
                const int width=jvm_op_length(code,size_t(i));
                if(width<=0||width>yield-i)return;
                i+=width;
            }
            if(!drawn)return;
            for(const auto& h:method.handlers)
                if((h.pc>=yield&&h.pc<yield+9)||(h.start<yield+9&&h.end>yield))return;
            proof.array={array->owner,array->slot};
            proof.array_index={index->owner,index->slot};
            proof.run_flag={running->owner,running->slot};
            proof.draw_canvas={drawn->owner,drawn->slot};
            proof.written_owner=written->owner;
            proof.written_slot=written->slot;
            end=exit=p+16;
            kind=DeadlineYield60Proof::Array;
        } else {
            if(!op(p,0xb2))return;
            const auto* period=field(cp(p),"I",true);
            if(!period)return;
            p+=3;
            if(!op(p++,0x85)||!op(p++,0x94)||!op(p,0x9c)||
               !native_yield(p+3)||!op(p+6,0xa7)||jump(p+6)!=start)return;
            exit=jump(p);
            end=p+9;
            proof.period_owner=period->owner;
            proof.period_slot=period->slot;
            kind=DeadlineYield60Proof::Elapsed;
        }
    }
    if(exit<0||size_t(exit)>=code.size()||(exit>=start&&exit<end)||
       (proof.anchor_local>=0&&proof.anchor_local+1>=method.max_locals))return;
    for(const auto& h:method.handlers) {
        if(h.pc>=start&&h.pc<end)return;
        if(h.start<end&&h.end>start&&(h.start>start||h.end<end))return;
    }
    proof.kind=kind;
    // Only the self-repainting tail with the same timestamp as its own
    // deadline anchor can use the frame owner's completed-paint credit.
    if(kind!=DeadlineYield60Proof::Paint || size_t(end+5)!=code.size() ||
       !op(start-9,0x2a) || !op(start-8,0xb4) || cp(start-8)!=cp(after) ||
       !op(start-5,0x14) || !op(start-2,0x61) || !op(start-1,0x3f+proof.anchor_local) ||
       !op(end,0x2a) || !canvas_call(end+1,"repaint") || !op(end+4,0xb1))return;
    const int interval=cp(start-5);
    if(interval<=0||size_t(interval)>=owner.cp.size()||owner.cp[interval].tag!=5||
       owner.cp[interval].l<17||owner.cp[interval].l>120)return;
    for(const auto& h:method.handlers)
        if(h.pc>=start-9&&h.pc<end+5)return;
    proof.paint_interval_ms=owner.cp[interval].l;
}

static const Value* deadline_yield_static(int owner,int slot) {
    const auto& classes=VMS_CL(g_classes);
    if(owner<0||size_t(owner)>=classes.size())return nullptr;
    const auto& cls=classes[size_t(owner)];
    return cls.init_state==2&&slot>=0&&size_t(slot)<cls.statics.size()?&cls.statics[size_t(slot)]:nullptr;
}

static bool deadline_yield_pace_paint(const Frame& fr,DeadlineYield60Proof& proof,
                                    JavaThreadContext& ctx,int canvas,int canvas_base) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    // The shared present receipt marks submission for the render owner.
    // It does not establish completion of an asynchronous presentation.
    if(switch_present_is_async())return false;
#endif
    const int cap=VMS_EXEC(g_speed_cap),period_us=speed_period_us();
    if(!period_us||proof.paint_interval_ms*1000<=period_us||VMS_EXEC(g_game_clock_mode)!=cap||
       &ctx!=&VMS_EXEC(g_main_thread)||g_timer_clock_owner||
       ctx.owned_clock_wait.active||ctx.timer.queue_wait||ctx.interrupt_exception||
       (ctx.ref>0&&thread_interrupted(ctx.ref))||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_thrown)||
       !VMS_EXEC(g_serial_calls).empty())return false;
    // The monitor table retains released monitors; only live ownership or a
    // queued waiter makes the callback unsafe to pace.
    for(const auto& lock:VMS_EXEC(g_monitors))
        if(lock.second.owner||lock.second.depth||!lock.second.waiters.empty())return false;
    for(const auto& thread:VMS_EXEC(g_threads))
        if(thread.state!=ThreadState::Terminated)return false;
    const auto& object=VMS_HEAP(g_heap)[canvas];
    if(fr.locals[0].is_long||fr.stack[0].is_long||fr.stack[0].ref!=canvas||
       !class_assignable(object.cls,proof.written_owner)||size_t(proof.written_slot)>=object.fields.size()||
       size_t(proof.anchor_local+1)>=fr.locals.size())return false;
    const auto* repaint=find_method(object.cls,"repaint","()V",true);
    if(!repaint||!repaint->native||repaint->class_id!=canvas_base||(repaint->flags&0x0028))return false;
    const auto& previous=object.fields[size_t(proof.written_slot)];
    const auto& due=fr.locals[size_t(proof.anchor_local)];
    if(!previous.is_long||previous.ref||previous.l<0||!due.is_long||due.ref||
       previous.l>INT64_MAX-proof.paint_interval_ms||due.l!=previous.l+proof.paint_interval_ms||
       due.l>INT64_MAX/1000)return false;
    auto& clock=VMS_EXEC(g_game_clock);
    const int64_t host=paint_clock_us(),now=clock.value_us(host)/1000;
    if(clock.scale!=1.0||host<clock.real_us||now<previous.l||now>due.l)return false;
    proof.paint_tail_cap=cap;
    const int64_t last=VMS_EXEC(g_speed_last_paint_us),next=VMS_EXEC(g_speed_next_us);
    const auto& receipt=VMS_DIAG(g_p1);
    // A host prologue can start the next paint before the next turn clears
    // g_speed_frame_open. The presented draw ID owns this boundary.
    if(now==due.l||!proof.paint_credit||proof.paint_credit!=ctx.owned_draws||proof.paint_credit_cap!=cap||
       !(proof.paint_credit_canvas==resource_key_of(canvas))||proof.paint_credit_timestamp!=previous.l||
       !receipt.draw_id||receipt.draw_id!=proof.paint_credit_draw||receipt.draw_id!=receipt.present_draw_id||
       receipt.started_first_id>proof.paint_credit_request||receipt.start_id<proof.paint_credit_request||
       VMS_EXEC(g_speed_budget_owner)!=&ctx||last<=0||next<=0||ctx.frame_due_us!=next||
       host<speed_paint_wait_deadline(period_us,next,last))return false;
    // The clock advance does not sleep. Check the actual audio queue when
    // its snapshot is stale, and leave any queued completion to the VM.
    if(p7_pending_ends())return false;
    const int64_t commit=paint_clock_us();
    if(commit<host||clock.value_us(commit)>=due.l*1000)return false;
    // The original native clock, store, branch and repaint still execute.
    // The preceding real painting has already paid its wall-clock deadline.
    proof.paint_credit=0;
    clock.game_us=due.l*1000;
    clock.real_us=commit;
    return true;
}

static bool deadline_yield60_before_clock(const Frame& fr,bool worker,CallbackKind callback,int last_yield,int64_t slice_ms) {
    const bool paint=callback==CallbackKind::Paint, serial=callback==CallbackKind::Serial;
    const bool in_callback=paint||serial;
    const int cap=VMS_EXEC(g_speed_cap);
    const auto& exec=VMS_EXEC(g_exec_ctx);
    if(!fr.entry_checked||fr.init_class>=0||fr.locals.empty()||fr.pc!=fr.op_pc+3||
       VMS_EXEC(g_run_depth)!=1||exec.native_call_depth||r4::state.active||startup_live()||
       VMS_DIAG(g_p1_profile).active||jit236::active_code_calls()||
       (cap!=60&&(cap!=30||!paint))||VMS_EXEC(g_game_clock_mode)!=cap||
       fr.cooperative_poll.frame_paced||!exec.startup.inputs.empty())return false;
    const int canvas=VMS_RS(g_current);
    if(canvas<=0||canvas!=VMS_RS(g_shown)||!fr.locals[0].ref)return false;
    if(paint) {
        if(worker||VMS_RS(g_paint_depth)!=1||exec.active_paint_canvas!=canvas||fr.sync_acquired)return false;
    } else if(serial) {
        if(worker||VMS_RS(g_paint_depth)||fr.sync_acquired||g_cont.running.size()!=1)return false;
        const auto* active=g_cont.running.back();
        if(!active||active->kind!=ContKind::SerialRun||active->phase!=ContPhase::Running||
           active->suiteEpoch!=g_cont.epoch||active->runnableRef!=canvas)return false;
    } else if(!worker||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
              VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_speed_frame_open))return false;
    auto& ctx=current_context();
    if(ctx.state!=ThreadState::Runnable||ctx.owned_clock_wait.origin||ctx.cached_elapsed.active)return false;
    // The real clock read does not feed AutoFpsLearner during a paint.
    if(ctx.auto_fps.verified_gate_seen || (ctx.auto_fps.started&&ctx.auto_fps.polls<32&&
       (!paint||ctx.auto_fps.polls!=0)))return false;
    if(worker&&(ctx.ref<=0||VMS_EXEC(g_running_thread)!=&ctx||
               VMS_EXEC(g_active_stack)!=&ctx.frames))return false;
    const auto& clock=VMS_EXEC(g_game_clock);
    if(!clock.initialized||clock.paused||!std::isfinite(clock.scale)||clock.scale<1.0||clock.scale>8.0)return false;

    auto& proof=ctx.deadline_yield60;
    if(proof.method!=fr.method||proof.pc!=fr.op_pc||proof.suite_epoch!=resver::g_epoch) {
        proof={};
        proof.method=fr.method;proof.pc=fr.op_pc;proof.suite_epoch=resver::g_epoch;
        prove_deadline_yield60(fr,proof,callback);
    }
    if(proof.kind==DeadlineYield60Proof::None||paint!=(proof.kind==DeadlineYield60Proof::Paint)||
       serial!=(proof.kind==DeadlineYield60Proof::Serial))return false;
    if(in_callback&&last_yield!=proof.yield_pc)return false;
    const bool array=proof.kind==DeadlineYield60Proof::Array;
    const bool locked=proof.kind==DeadlineYield60Proof::LockedElapsed;
    const bool retry=proof.kind==DeadlineYield60Proof::RetryElapsed;
    const bool shared=proof.kind==DeadlineYield60Proof::SharedAbsolute;
    const int receiver=fr.locals[0].ref;
    // The host can have already painted the input prompt before its worker
    // owns any draw. Permit the existing bounded wait only for the exact
    // local-anchor/static-period loop on this visible Canvas. In particular,
    // an unrelated Runnable cannot borrow a host-owned presentation.
    const bool host_drawn_canvas=worker&&!ctx.owned_draws&&VMS_RS(g_present_frames)>0&&
        proof.kind==DeadlineYield60Proof::Elapsed&&proof.anchor_local>=0&&receiver==canvas&&
        !fr.locals[0].is_long&&!fr.sync_acquired&&!ctx.unhandled&&!ctx.service_repaints_deferred;
    if(worker&&!ctx.owned_draws&&!host_drawn_canvas)return false;
    if(retry) {
        // The live Java caller retries only the -1 result. Leave the call,
        // both returns, and the entire caller loop to the interpreter.
        if(fr.sync_acquired||fr.locals[0].is_long||ctx.frames.size()<2)return false;
        const auto& caller=ctx.frames[ctx.frames.size()-2];
        const auto& code=caller.method->code;
        const int pc=caller.pc;
        if(pc<3||size_t(pc+6)>=code.size()||caller.op_pc!=pc-3||code[pc-3]!=0xb6||
           code[pc]!=0x99||pure_wait_detail::s2(code,pc)!=6||code[pc+3]!=0xa7)return false;
        const int target=pc+3+pure_wait_detail::s2(code,pc+3);
        if(target<0||target>=caller.op_pc||
           thread_field(ctx.ref,"target","Ljava/lang/Runnable;").ref!=receiver)return false;
        if(proof.retry_caller!=caller.method||proof.retry_pc!=pc) {
            proof.retry_caller=caller.method;
            proof.retry_pc=pc;
            proof.retry_prefix=prove_deadline_console_retry(caller,target,proof);
        }
        if(!proof.retry_prefix||!deadline_console_retry_live(proof,caller,receiver))return false;
    } else if(array ? VMS_EXEC(g_speed_budget_owner)!=&ctx : receiver!=canvas)return false;
    const size_t stack_size=(in_callback||locked||shared)?1:0;
    if(fr.stack.size()!=stack_size)return false;
    int monitor=0;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    static const std::string canvas_class="javax/microedition/lcdui/Canvas";
    const auto base=VMS_CL(g_class_index).find(canvas_class);
    if(size_t(canvas)>=heap.size()||heap[size_t(canvas)].is_array||heap[size_t(canvas)].cls<0||
       size_t(heap[size_t(canvas)].cls)>=classes.size()||base==VMS_CL(g_class_index).end()||
       !class_assignable(heap[size_t(canvas)].cls,base->second))return false;
    if(paint&&deadline_yield_pace_paint(fr,proof,ctx,canvas,base->second))return true;
    // The remaining cases implement the existing 60-mode bounded waits.
    if(cap!=60)return false;
    if(array) {
        const int ref=fr.locals[0].ref;
        if(ref<=0||size_t(ref)>=heap.size()||heap[size_t(ref)].is_array||
           heap[size_t(ref)].cls<0||size_t(heap[size_t(ref)].cls)>=classes.size()||
           !class_assignable(heap[size_t(ref)].cls,proof.draw_canvas.owner)||fr.sync_acquired||
           size_t(proof.draw_canvas.index)>=heap[size_t(ref)].fields.size()||
           heap[size_t(ref)].fields[size_t(proof.draw_canvas.index)].ref!=canvas)return false;
        const int type=heap[size_t(canvas)].cls;
        if(proof.draw_type!=type) {
            proof.draw_type=type;
            const auto native=[&](const char* name) {
                const auto* api=find_method(type,name,"()V",true);
                return api&&api->class_id==base->second&&api->native&&!(api->flags&0x0028);
            };
            proof.native_draw=native("repaint")&&native("serviceRepaints");
        }
        if(!proof.native_draw)return false;
    }
    if(fr.sync_acquired||locked) {
        if(locked) {
            if(fr.sync_acquired||fr.locals[0].is_long||size_t(proof.monitor_local)>=fr.locals.size()||
               fr.locals[proof.monitor_local].ref!=canvas||fr.locals[proof.monitor_local].is_long||
               fr.stack[0].ref!=canvas||fr.stack[0].is_long)return false;
        } else if(fr.sync_monitor!=canvas||(fr.method->flags&0x0028)!=0x0020)return false;
        const auto& monitors=VMS_EXEC(g_monitors);
        const auto lock=monitors.find(canvas);
        if(lock==monitors.end()||lock->second.owner!=&ctx||lock->second.depth!=1||
           !lock->second.waiters.empty())return false;
        monitor=canvas;
    }
    if((fr.method->flags&0x0020)&&!monitor)return false;

    const int64_t start=paint_clock_us(),host=exec.native_poll_host_deadline_us;
    if(shared) {
        const int index=fr.method->quick[size_t(fr.op_pc)].cooperative_poll;
        if(ctx.unhandled||index<=0)return false;
        const auto& resolved=fr.method->cooperative_polls[size_t(index-1)];
        if(resolved.clock!=fr.op_pc||resolved.begin!=fr.op_pc-8||resolved.end!=fr.pc+10||
           resolved.sleep_disabled||resolved.backoff_until_us>start)return false;
    }
    const int64_t settle=locked||retry||shared||(proof.kind==DeadlineYield60Proof::Elapsed&&proof.anchor_local>=0&&!monitor)?5000:500000;
    if(start<clock.real_us||start-clock.real_us<settle)return false;
    // The original paint yield gave peers a scheduling opportunity. Retain
    // a millisecond for the next interpreter checkpoint and its audio pump.
    const int slice_margin_ms=paint?1:2;
    if(slice_ms<=start/1000+slice_margin_ms||((!in_callback||host>0)&&(host<=start||host-start<=2000)))return false;
    if(cooperative_poll_nap_backoff(proof.fuse,start)||(p7audio::g_enabled&&!p7audio::fast_ends_ok()))return false;
    int64_t peer=INT64_MAX;
    if(in_callback) {
        if(VMS_PLAT(g_host_paused)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
           VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||ctx.interrupt_exception||
           (ctx.ref>0&&thread_interrupted(ctx.ref))||p7_pending_ends()||
           !VMS_EXEC(g_serial_calls).empty())return false;
        for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner==&ctx&&lock.second.depth>0)return false;
        for(const auto& t:VMS_EXEC(g_threads))
            if(&t!=&ctx&&t.state!=ThreadState::Terminated&&!pure_wait_peer_ok(t,peer))return false;
        const auto& main=VMS_EXEC(g_main_thread);
        if(&main!=&ctx&&!main.frames.empty()&&main.state!=ThreadState::Terminated&&!pure_wait_peer_ok(main,peer))return false;
        const auto& object=heap[size_t(canvas)];
        if(fr.stack[0].ref!=canvas||!class_assignable(object.cls,proof.written_owner)||
           size_t(proof.written_slot)>=object.fields.size()||!object.fields[size_t(proof.written_slot)].is_long)return false;
        if(serial) {
            if(!class_assignable(object.cls,proof.run_flag.owner)||size_t(proof.run_flag.index)>=object.fields.size())return false;
            const auto& running=object.fields[size_t(proof.run_flag.index)];
            if(running.ref||running.is_long||running.i!=1)return false;
        }
    } else {
#if !J2ME_OPT_CANVAS_DEADLINE_WAIT60
        if(monitor)return false;
#endif
        SharedPollPeers peers{fr.method,proof.yield_pc,false};
        if(!pure_wait_quiet(ctx,true,peer,monitor,shared?&peers:nullptr,host_drawn_canvas)||(shared&&!peers.matched))return false;
    }
    const int64_t checked=paint_clock_us(),now=clock.value_us(checked)/1000;
    if(checked<start||now<0||peer<=1000||checked-start>=peer-1000||slice_ms<=checked/1000+slice_margin_ms||
       (host>0&&(host<=checked||host-checked<=2000)))return false;
    const auto instance_field=[&](int owner,int slot) -> const Value* {
        if(receiver<=0||size_t(receiver)>=heap.size())return nullptr;
        const auto& object=heap[size_t(receiver)];
        return !object.is_array&&object.cls>=0&&size_t(object.cls)<classes.size()&&
               class_assignable(object.cls,owner)&&size_t(slot)<object.fields.size()?&object.fields[size_t(slot)]:nullptr;
    };
    const Value* anchor=nullptr;
    if(locked||retry)anchor=instance_field(proof.anchor_owner,proof.anchor_slot);
    else if(proof.anchor_local>=0&&size_t(proof.anchor_local+1)<fr.locals.size())anchor=&fr.locals[size_t(proof.anchor_local)];
    else if(proof.anchor_local<0)anchor=deadline_yield_static(proof.anchor_owner,proof.anchor_slot);
    if(!anchor||!anchor->is_long||anchor->ref||anchor->l<0)return false;
    int64_t deadline=anchor->l;
    if(locked) {
        const auto* period=instance_field(proof.period_owner,proof.period_slot);
        const auto* written=instance_field(proof.written_owner,proof.written_slot);
        if(!period||!period->is_long||period->ref||period->l<=6||period->l>160||
           !written||!written->is_long||written->ref||now<deadline||deadline>INT64_MAX-period->l)return false;
        deadline+=period->l;
    } else if(proof.kind==DeadlineYield60Proof::Elapsed||serial||array||retry||shared) {
        const Value* p=nullptr;
        if(serial&&size_t(proof.period_local)<fr.locals.size())p=&fr.locals[size_t(proof.period_local)];
        else if(array) {
            const auto* flag=deadline_yield_static(proof.run_flag.owner,proof.run_flag.index);
            const auto* written=deadline_yield_static(proof.written_owner,proof.written_slot);
            const auto* ref=deadline_yield_static(proof.array.owner,proof.array.index);
            const auto* index=deadline_yield_static(proof.array_index.owner,proof.array_index.index);
            if(!flag||flag->is_long||flag->ref||flag->i!=1||!written||!written->is_long||written->ref||
               !ref||ref->ref<=0||ref->is_long||size_t(ref->ref)>=heap.size()||
               !index||index->is_long||index->ref||index->i<0||index->i>127)return false;
            const auto& values=heap[size_t(ref->ref)];
            if(!values.is_array||values.array_desc!="[I"||size_t(index->i)>=values.elems.size())return false;
            const Value period=values.elems.get(size_t(index->i));
            if(period.is_long||period.ref||period.i<=6||period.i>=160||now<deadline||
               deadline>INT64_MAX-period.i-1)return false;
            deadline+=period.i+1; // the original IFLE keeps the equal tick waiting
        } else if(retry)p=instance_field(proof.period_owner,proof.period_slot);
        else p=deadline_yield_static(proof.period_owner,proof.period_slot);
        if(!array) {
            if(!p||p->is_long||p->ref||p->i<=6||p->i>(retry?250:160)||now<deadline||deadline>INT64_MAX-p->i)return false;
            deadline+=p->i;
        }
    }
    if(shared&&(!fr.stack[0].is_long||fr.stack[0].ref||fr.stack[0].l!=deadline))return false;
    if(deadline<=now||deadline-now>(retry?250:160))return false;
    const int64_t room=int64_t(double(deadline-now-1)*1000/clock.scale)-5000-proof.fuse.overrun_ewma_us;
    const int64_t host_room=host>0?host-checked-2000:INT64_MAX;
    const int64_t nap=std::min<int64_t>({500,room,host_room,peer-1000-(checked-start),
                                      (slice_ms-checked/1000-slice_margin_ms)*1000-checked%1000});
    if(nap<50||checked>INT64_MAX-nap)return false;
    const int64_t awake=checked+nap,before=paint_clock_us();
    if(before<checked||before>=awake-49)return false;
    {
        RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
        P7_SCOPE(Idle);
        std::this_thread::sleep_for(std::chrono::microseconds(awake-before));
    }
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(proof.fuse,before,after,awake-before,after);
    if(after<before||after-before>5000)
        proof.fuse.backoff_until_us=std::max(proof.fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_DEADLINE_YIELD60_OBSERVER
    J2ME_DEADLINE_YIELD60_OBSERVER(proof.kind,awake-before,after-before);
#endif
    return true;
}
