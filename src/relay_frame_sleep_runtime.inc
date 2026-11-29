// One completed repaint may pay the next fresh worker's exact remainder sleep.
// No Java field, time sample, update, callback or enqueue is skipped.
static bool relay_environment() {
    return serial_worker_environment()&&!VMS_RS(g_repaint);
}
static bool relay_value(const Method& m,int cp,int64_t& value) {
    const auto* f=pacing_loaded_static_integral(VMS_CL(g_classes)[m.class_id],cp);
    if(!f||f->desc!="Z"||(f->flags&0x0040))return false;
    const auto& c=VMS_CL(g_classes)[f->owner];
    if(c.init_state!=2)return false;
    const auto& v=c.statics[f->slot];if(v.is_long||v.ref)return false;value=v.i;return true;
}
static bool relay_long(const Method& m,int cp,int64_t& value) {
    const auto* f=pacing_loaded_static_long(VMS_CL(g_classes)[m.class_id],cp);
    if(!f||(f->flags&0x0040))return false;
    const auto& c=VMS_CL(g_classes)[f->owner];if(c.init_state!=2)return false;
    const auto& v=c.statics[f->slot];if(!v.is_long)return false;value=v.l;return true;
}
static RelayFrameProof relay_bind(const Method& m) {
    if(m.native||m.name!="run"||m.desc!="()V")return {};
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_canvas_native(m.class_id,"repaint","()V","javax/microedition/lcdui/Canvas"))return {};
    return recognize_relay_frame_sleep(m.code,m.flags,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        [&](int cp,const char* d){
            const auto* f=wrapped_wait_field(cls,m.class_id,cp,d,true,true);return f&&f->flags==(std::string_view(d)=="J"?10:9);
        },[&](int cp,int64_t v){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==v;},
        m.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception");});
}
static bool relay_worker_target(const JavaThreadContext& t,const Frame& fr,int canvas) {
    const auto& heap=VMS_HEAP(g_heap);const auto& prep=t.frame_prep;
    // The successor must still be able to publish its own next real frame.
    // Permit only this protocol's completed sleep, not another timing owner.
    const bool paid=t.sleep_paced&&prep.sleep_method==fr.method&&prep.sleep_pc==117&&
        prep.canvas==canvas&&prep.period==speed_period_us()&&prep.awaiting_draw&&!prep.awaiting_wake&&prep.woke_us>0;
    if(t.state!=ThreadState::Runnable||t.ref<=0||size_t(t.ref)>=heap.size()||
       !fr.entry_checked||fr.init_class>=0||fr.init_super_pending||t.unhandled||t.service_repaints_deferred||
       t.owned_clock_wait.active||(t.sleep_paced&&!paid)||t.frame_sleep_bridge)return false;
    const auto base=VMS_CL(g_class_index).find("java/lang/Thread");
    if(base==VMS_CL(g_class_index).end()||heap[t.ref].cls!=base->second)return false;
    const auto* field=find_field(base->second,"target","Ljava/lang/Runnable;");
    return field&&field->owner==base->second&&!field->is_static&&field->slot>=0&&
        size_t(field->slot)<heap[t.ref].fields.size()&&heap[t.ref].fields[field->slot].ref==canvas;
}
static bool relay_owner(const JavaThreadContext& t,const Frame& fr,int canvas) {
    const auto& heap=VMS_HEAP(g_heap);
    if(!t.ref||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       t.frames.size()!=2||fr.sync_acquired||fr.locals.empty()||fr.locals[0].ref!=canvas||
       heap[canvas].cls!=fr.method->class_id||!relay_worker_target(t,fr,canvas))return false;
    const auto& parent=t.frames.front();
    return parent.method&&VMS_CL(g_classes)[parent.method->class_id].name=="java/lang/Thread"&&
        parent.method->name=="run"&&parent.method->desc=="()V"&&!parent.locals.empty()&&parent.locals[0].ref==t.ref;
}
static bool relay_owns_wake(const JavaThreadContext& t) {
    const auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;const auto& heap=VMS_HEAP(g_heap);
    return s.phase==RelayFrameSleep::Paced&&s.sleeper==t.ref&&
        t.state==ThreadState::Sleeping&&t.wake==s.original_ms&&t.wake_us==s.due_us&&
        t.ref>0&&size_t(t.ref)<heap.size()&&heap[t.ref].generation==s.sleeper_generation;
}
static void relay_cancel() {
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    if(s.phase==RelayFrameSleep::Paced) {
        if(auto* t=thread_context(s.sleeper);t&&relay_owns_wake(*t)) {
            t->wake_us=0;t->frame_prep.reset();t->sleep_paced=false;
            g_device_diag.sleeps.retime(t->ref,diag_thread_generation(*t),paint_clock_us(),t->wake,0,runtime_cause::Route::Unpaced);
        }
    }
    s={};
}
static void relay_repaint(int canvas) {
    relay_cancel();
    auto& t=current_context();const auto* stack=VMS_EXEC(g_active_stack);
    if(!relay_environment()||!VMS_EXEC(g_can_suspend)||stack!=&t.frames||stack->empty())return;
    const auto& fr=stack->back();
    if(!fr.method||fr.op_pc!=250||fr.pc!=253||fr.method->code.size()!=263||!relay_owner(t,fr,canvas))return;
    const auto p=relay_bind(*fr.method);int64_t anchor=0,now=0,enabled=0;
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!p.valid()||!serial||serial==UINT64_MAX||!relay_long(*fr.method,p.previous_cp,anchor)||
       !relay_long(*fr.method,p.current_cp,now)||anchor!=now||!relay_value(*fr.method,p.enabled_cp,enabled)||enabled!=1)return;
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    s.phase=RelayFrameSleep::Requested;s.method=fr.method;s.canvas=canvas;s.requester=t.ref;
    s.requester_generation=VMS_HEAP(g_heap)[t.ref].generation;s.generation=VMS_HEAP(g_heap)[canvas].generation;
    s.epoch=resver::g_epoch;s.serial=serial;s.draws=t.owned_draws;s.cap=VMS_EXEC(g_speed_cap);
    s.anchor=anchor;s.started_us=paint_clock_us();s.clock_epoch=VMS_EXEC(g_game_clock).real_us;s.proof=p;
    if(wait_trace_on)log_line("RELAY_REQUEST serial="+std::to_string(s.serial));
}
static uint64_t relay_paint_token(JavaThreadContext* owner,int canvas) {
    const auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    const auto& heap=VMS_HEAP(g_heap);
    return s.phase==RelayFrameSleep::Requested&&s.canvas==canvas&&s.requester>0&&size_t(s.requester)<heap.size()&&
        heap[s.requester].cls>=0&&heap[s.requester].generation==s.requester_generation&&
        (owner?owner->ref==s.requester:VMS_EXEC(g_repaint_owner_ref)==s.requester&&VMS_EXEC(g_repaint_yield_canvas)==canvas)&&
        s.serial==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.serial:0;
}
static void relay_painted(JavaThreadContext* owner,int canvas,uint64_t token,bool independent) {
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    if(!token||token!=s.serial||s.phase!=RelayFrameSleep::Requested)return;
    int64_t anchor=0;
    const auto* method=static_cast<const Method*>(s.method);
    if(!independent||!relay_environment()||s.canvas!=canvas||s.epoch!=resver::g_epoch||
       s.cap!=VMS_EXEC(g_speed_cap)||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       owner!=VMS_EXEC(g_speed_budget_owner)||
       (owner?(owner->owned_draws!=s.draws+1||owner->frame_due_us<=0):VMS_EXEC(g_speed_next_us)<=0)||
       !relay_long(*method,s.proof.previous_cp,anchor)||anchor!=s.anchor){relay_cancel();return;}
    s.phase=RelayFrameSleep::Painted;s.orphan=!owner;s.frame_budget=VMS_EXEC(g_speed_budget_frames);
    s.due_us=owner?owner->frame_due_us:VMS_EXEC(g_speed_next_us);
    if(wait_trace_on)log_line("RELAY_PAINT serial="+std::to_string(s.serial));
}
static bool relay_live(const RelayFrameSleep& s) {
    const auto& heap=VMS_HEAP(g_heap);int64_t anchor=0,enabled=0;
    const auto* m=static_cast<const Method*>(s.method);
    const auto age=paint_clock_us()-s.started_us;
    return m&&relay_environment()&&s.cap==VMS_EXEC(g_speed_cap)&&s.epoch==resver::g_epoch&&
        s.clock_epoch==VMS_EXEC(g_game_clock).real_us&&s.serial==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        s.canvas>0&&size_t(s.canvas)<heap.size()&&heap[s.canvas].generation==s.generation&&
        s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&age>=0&&age<=130000&&
        relay_long(*m,s.proof.previous_cp,anchor)&&anchor==s.anchor&&relay_value(*m,s.proof.enabled_cp,enabled)&&enabled==1;
}
static int64_t relay_sleep_wake(int64_t requested) {
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(s.phase!=RelayFrameSleep::Painted||!stack||stack!=&t.frames||stack->empty())return 0;
    const auto& fr=stack->back();int64_t now=0;
    if(fr.method!=s.method||fr.op_pc!=117||fr.pc!=120||fr.locals.size()<3||!fr.locals[1].is_long||
       !relay_live(s)||!relay_owner(t,fr,s.canvas)||t.ref==s.requester||!relay_long(*fr.method,s.proof.current_cp,now)||
       now<s.anchor||now-s.anchor!=fr.locals[1].l||fr.locals[1].l>=65||requested!=65-fr.locals[1].l||
       t.owned_clock_wait.active||t.frame_due_us||t.auto_fps.verified_gate_seen)return 0;
    auto* payer=s.orphan?nullptr:thread_context(s.requester);
    if(s.frame_budget!=VMS_EXEC(g_speed_budget_frames)||
       (s.orphan?(VMS_EXEC(g_speed_budget_owner)!=nullptr||VMS_EXEC(g_speed_next_us)!=s.due_us):
         (!payer||payer!=VMS_EXEC(g_speed_budget_owner)||payer->frame_due_us!=s.due_us||
          VMS_HEAP(g_heap)[s.requester].generation!=s.requester_generation||payer->owned_draws!=s.draws+1)))return 0;
    const auto clock=paint_clock_us();
    auto prep=t.frame_prep;prep.arm(s.canvas,speed_period_us(),fr.method,117);
    const auto wake=prep.wake_deadline(s.due_us,clock,speed_period_us());
    if(!wrapped_wait_earlier(wake,clock,thread_deadline(requested)))return 0;
    const auto due=speed_owned_frame_deadline(wake,clock,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    if(payer)payer->frame_due_us=0;t.frame_prep=prep;t.sleep_paced=true;
    s.phase=RelayFrameSleep::Paced;s.sleeper=t.ref;s.sleeper_generation=VMS_HEAP(g_heap)[t.ref].generation;s.original_ms=thread_deadline(requested);s.due_us=due;
    if(wait_trace_on)log_line("RELAY_FRAME_SLEEP cap="+std::to_string(s.cap)+" requested_ms="+std::to_string(requested));
    return due;
}
static void relay_refresh(JavaThreadContext& t) {
    const auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    if(s.phase==RelayFrameSleep::Paced&&s.sleeper==t.ref&&
       (!relay_live(s)||!relay_owns_wake(t)))relay_cancel();
}
static void relay_end_wait(JavaThreadContext& t,bool timeout) {
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    if(s.phase==RelayFrameSleep::Paced&&s.sleeper==t.ref){if(timeout)s={};else relay_cancel();}
}

static void relay_sleep_committed(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=VMS_EXEC(g_exec_ctx).relay_frame_sleep;
    if(s.phase!=RelayFrameSleep::Paced||s.sleeper!=t.ref)return;
    if(join||t.state!=ThreadState::Sleeping||t.wake_us!=s.due_us){relay_cancel();return;}
    // Keep the actual Java timeout in the ordinary deadline slot. wake_us is
    // the revocable earned-frame deadline, just as in the serial-worker route.
    s.original_ms=t.wake=thread_deadline(requested);
}
