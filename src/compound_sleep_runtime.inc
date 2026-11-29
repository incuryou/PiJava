#include "carried_frame_deadline.h"
#include "frame_clock_field_access.h"

static bool owned_clock_wait_field(int owner,int slot,bool wide,int64_t expected){
    if(owner<0||size_t(owner)>=VMS_CL(g_classes).size())return false;
    const auto& c=VMS_CL(g_classes)[owner];if(c.init_state!=2||slot<0||size_t(slot)>=c.statics.size())return false;
    const auto& value=c.statics[slot];return wide?value.is_long&&value.l==expected:!value.is_long&&!value.ref&&value.i==expected;
}
static bool owned_clock_timer_conflict(const JavaThreadContext& t){
    TimerFrameTask task;
    return g_timer_clock_owner||t.timer.queue_wait||timer_drawing_task(t,task);
}
// A scheduling-only field can be realigned after its own genuine timed wake.
// Check the declared method and the full application archive once. Recheck
// newly loaded classes before spending a receipt, including auxiliary APIs.
static bool carried_anchor_closed_impl(Method& run,int slot,int sleep_pc,bool static_request,int end_pc,bool serial_poll) {
    auto& classes=VMS_CL(g_classes);
    if(run.carried_anchor_epoch!=resver::g_epoch||run.carried_anchor_classes>classes.size()) {
        run.carried_anchor_slot=-1;
        run.carried_anchor_classes=0;
        run.carried_anchor_epoch=resver::g_epoch;
    }
    if(run.carried_anchor_slot==-2)return false;
    if(run.carried_anchor_slot==slot&&run.carried_anchor_classes==classes.size())return true;
    const auto& owner=classes[run.class_id];
    const Field* anchor=nullptr;
    for(const auto& f:owner.fields)
        if(f.is_static==static_request&&f.owner==run.class_id&&f.slot==slot&&f.desc=="J")anchor=&f;
    if(!anchor||(anchor->flags&(static_request?0x0040:0x0045)))return false;
    auto refers=[&](const Class& c,int cp) {
        std::string declared,name,type;
        return cp>0&&std::size_t(cp)<c.cp.size()&&c.cp[cp].tag==9&&
            pacing_resolve_member(c,cp,declared,name,type)&&declared==owner.name&&name==anchor->name&&type=="J";
    };
    if(run.carried_anchor_slot<0) {
        run.carried_anchor_slot=-2;
        for(const auto& m:owner.methods) {
            for(int pc=0;pc<int(m.code.size());) {
                const int len=jvm_op_length(m.code,std::size_t(pc));
                if(len<=0||len>int(m.code.size())-pc)return false;
                const auto op=m.code[pc];
                if(len==3&&op>=0xb2&&op<=0xb5&&refers(owner,ru16(m.code.data()+pc+1))) {
                    const bool expected=serial_poll?
                        (&m==&run&&(pc==12||pc==96||pc==100))||
                        (&m!=&run&&m.desc=="()V"&&pc==4&&op==0xb5&&
                         frame_wait_bytes(m,0,{0x2a,0xb8,-1,-1,0xb5,-1,-1})&&
                         frame_wait_member(owner,ru16(m.code.data()+2),"java/lang/System","currentTimeMillis","()J")):
                        static_request?
                        (&m==&run&&(pc==sleep_pc-6||pc==sleep_pc-3))||(m.name=="<clinit>"&&op==0xb3):
                        (&m==&run&&pc<(end_pc?end_pc:sleep_pc))||(m.name=="<init>"&&op==0xb5);
                    if(!expected)return false;
                }
                pc+=len;
            }
        }
        bool declaring_file=false;
        std::size_t number=0,total=0;
        for(const auto& item:VMS_CL(g_jar_files)) {
            const std::string_view filename=item.first;
            if(filename.size()<7||filename.substr(filename.size()-6)!=".class")continue;
            const auto class_name=filename.substr(0,filename.size()-6);
            total+=item.second.size();
            if(++number>4096||total>64*1024*1024||
               !frame_anchor_unreferenced(item.second,class_name,owner.name,anchor->name))return false;
            if(class_name==owner.name)declaring_file=true;
        }
        if(!declaring_file)return false;
        run.carried_anchor_slot=slot;
    }
    for(std::size_t i=run.carried_anchor_classes;i<classes.size();++i) {
        const auto& c=classes[i];
        if(&c==&owner)continue;
        if(c.super_id==run.class_id) {run.carried_anchor_slot=-2;return false;}
        for(std::size_t cp=1;cp<c.cp.size();++cp)if(refers(c,int(cp))) {
            run.carried_anchor_slot=-2;return false;
        }
    }
    run.carried_anchor_classes=classes.size();
    return true;
}

static bool carried_anchor_closed(Method& run,int slot,int sleep_pc,bool static_request=false,int end_pc=0) {
    return carried_anchor_closed_impl(run,slot,sleep_pc,static_request,end_pc,false);
}

static bool carried_deadline_worker(const JavaThreadContext& t,int midlet,const void* method) {
    if(VMS_EXEC(g_speed_cap)!=60||VMS_PLAT(g_host_frozen236)||startup_live()||
       t.auto_fps.verified_gate_seen||t.ref<=0||size_t(t.ref)>=VMS_HEAP(g_heap).size()||
       t.frames.size()!=2||t.frames.back().method!=method||t.frames.back().locals.empty()||
       t.frames.back().locals[0].ref!=midlet)return false;
    const auto& caller=t.frames.front();
    return caller.method&&caller.method->name=="run"&&caller.method->desc=="()V"&&
        VMS_CL(g_classes)[caller.method->class_id].name=="java/lang/Thread"&&
        !caller.locals.empty()&&caller.locals[0].ref==t.ref&&
        thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==midlet;
}
static bool owned_clock_wait_anchor(const JavaThreadContext& t,const OwnedClockWait& proof){
    if(!proof.anchor_instance)return owned_clock_wait_field(proof.anchor_owner,proof.anchor_slot,true,proof.anchor);
    const int ref=proof.deadline_midlet?proof.deadline_midlet:proof.canvas;
    if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size()||proof.anchor_owner<0||
       size_t(proof.anchor_owner)>=VMS_CL(g_classes).size())return false;
    const auto& object=VMS_HEAP(g_heap)[ref];
    if(proof.deadline_midlet&&(ref!=VMS_EXEC(g_midlet)||object.generation!=proof.deadline_midlet_generation||
       proof.deadline_canvas_slot<0||size_t(proof.deadline_canvas_slot)>=object.fields.size()||
       object.fields[proof.deadline_canvas_slot].ref!=proof.canvas))return false;
    if(proof.carried_subtract_pc>=0&&(!carried_deadline_worker(t,ref,proof.origin)||
       !carried_anchor_closed(*t.frames.back().method,proof.anchor_slot,t.frames.back().op_pc)))return false;
    if(proof.deadline_thread_slot>=0&&(size_t(proof.deadline_thread_slot)>=object.fields.size()||
       object.fields[proof.deadline_thread_slot].ref!=t.ref))return false;
    return object.cls>=0&&class_assignable(object.cls,proof.anchor_owner)&&proof.anchor_slot>=0&&
        size_t(proof.anchor_slot)<object.fields.size()&&object.fields[proof.anchor_slot].is_long&&
        object.fields[proof.anchor_slot].l==proof.anchor;
}
// Callers must prove their Java wait's endpoint. Admission does not consume
// the owned frame credit, schedule a wait, or advance any Java timestamp.
static const Continuation* owned_clock_serial_context(const JavaThreadContext& t,const void* origin,size_t depth){
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!origin||VMS_EXEC(g_can_suspend)||&t!=&VMS_EXEC(g_main_thread)||&t!=&current_context()||
       VMS_RS(g_current)<=0||size_t(VMS_RS(g_current))>=VMS_HEAP(g_heap).size()||VMS_HEAP(g_heap)[VMS_RS(g_current)].cls<0||
       VMS_EXEC(g_exec_ctx).event_callback_owner!=&t||VMS_EXEC(g_run_depth)!=1||VMS_EXEC(g_pump_depth)||
       VMS_RS(g_paint_depth)||!VMS_EXEC(g_lifecycle_busy)||startup_live()||
       !stack||stack->size()!=depth||stack->front().method!=origin||g_cont.running.size()!=1)return nullptr;
    const auto* serial=g_cont.running.back();
    return serial&&serial->kind==ContKind::SerialRun&&serial->phase==ContPhase::Running&&serial->taskId&&
        serial->suiteEpoch==g_cont.epoch&&!serial->ownerThreadRef&&serial->runnableRef==VMS_RS(g_current)?serial:nullptr;
}
static OwnedClockWait speed_owned_clock_prepare_impl(int64_t target_game_us,bool serial,int canvas_lock_depth=0){
    OwnedClockWait out;auto& t=current_context();const auto& clock=VMS_EXEC(g_game_clock);const int64_t host=paint_clock_us();
    if(!speed_period_us()||t.owned_clock_wait.active||!t.frame_due_us||!t.owned_draws||&t!=VMS_EXEC(g_speed_budget_owner)||owned_clock_timer_conflict(t)||
       r4::state.active||(!VMS_EXEC(g_can_suspend)&&!serial)||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_RS(g_current)<=0||VMS_RS(g_current)!=VMS_RS(g_shown)||!clock.initialized||clock.paused||
       !std::isfinite(clock.scale)||clock.scale<1.0||clock.scale>8.0||t.interrupt_exception||
       (t.ref>0&&thread_interrupted(t.ref))||t.frame_due_us<host-120000)return out;
    const int64_t game=clock.value_us(host);if(target_game_us<=game||target_game_us-game>120000)return out;
    bool canvas_locked=false;
    for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&t&&m.second.depth>0){
        if(!canvas_lock_depth||m.first!=VMS_RS(g_current)||m.second.depth!=canvas_lock_depth)return out;
        canvas_locked=true;
    }
    if(canvas_lock_depth&&!canvas_locked)return out;
    out.active=true;out.canvas=VMS_RS(g_current);out.canvas_generation=VMS_HEAP(g_heap)[out.canvas].generation;
    out.cap=VMS_EXEC(g_speed_cap);out.draws=t.owned_draws;out.epoch=resver::g_epoch;out.clock_epoch=clock.real_us;out.scale=clock.scale;
    out.target_us=target_game_us;out.started_us=host;out.credit_due_us=t.frame_due_us;out.canvas_lock_depth=canvas_lock_depth;return out;
}
static OwnedClockWait speed_owned_clock_prepare(int64_t target_game_us){return speed_owned_clock_prepare_impl(target_game_us,false);}
// Only the directly dispatched current-Canvas Runnable may use this exception
// to suspendable-worker admission. It still runs synchronously to completion.
static OwnedClockWait speed_owned_clock_prepare_serial(int64_t target_game_us,const Frame& fr){
    const auto* serial=owned_clock_serial_context(current_context(),fr.method);
    if(!serial||&VMS_EXEC(g_active_stack)->back()!=&fr||!fr.method||fr.method->native||(fr.method->flags&0x0008)||
       fr.method->name!="run"||fr.method->desc!="()V"||fr.locals.empty()||fr.locals[0].ref!=serial->runnableRef||
       find_method(VMS_HEAP(g_heap)[serial->runnableRef].cls,"run","()V",true)!=fr.method)return {};
    auto proof=speed_owned_clock_prepare_impl(target_game_us,true);
    if(proof.active){proof.serial_task=serial->taskId;proof.serial_epoch=serial->suiteEpoch;}return proof;
}
// A pending wait can be checked between cooperative turns without consuming it.
// Pure-yield origins carry their armed FramePrep receipt, not a fabricated
// Java-sleep flag. Canvas changes invalidate that receipt even after a roundtrip.
static bool speed_owned_clock_pending_valid(const JavaThreadContext& t,const OwnedClockWait& proof,int64_t now){
    const auto& clock=VMS_EXEC(g_game_clock);
    if(proof.serial_task){const auto* serial=owned_clock_serial_context(t,proof.origin);
        if(!serial||serial->taskId!=proof.serial_task||serial->suiteEpoch!=proof.serial_epoch)return false;}
    const bool completed_request=proof.step_active_slot<0&&proof.deadline_painted&&t.frame_due_us>0&&t.owned_draws==proof.draws+1;
    if(!proof.active||proof.wake_due_us<=0||!speed_period_us()||proof.cap!=VMS_EXEC(g_speed_cap)||r4::state.active||
       (proof.deadline_requires_paint&&!completed_request)||
       (!completed_request&&(t.frame_due_us||(!proof.origin&&!t.sleep_paced)||t.owned_draws!=proof.draws))||
       (proof.deadline_request&&proof.deadline_request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)||
       &t!=VMS_EXEC(g_speed_budget_owner)||owned_clock_timer_conflict(t)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       clock.paused||clock.real_us!=proof.clock_epoch||clock.scale!=proof.scale||resver::g_epoch!=proof.epoch||
       t.interrupt_exception||(t.ref>0&&thread_interrupted(t.ref))||
       proof.canvas!=VMS_RS(g_current)||proof.canvas!=VMS_RS(g_shown)||proof.canvas<=0||size_t(proof.canvas)>=VMS_HEAP(g_heap).size()||
       VMS_HEAP(g_heap)[proof.canvas].generation!=proof.canvas_generation||now<proof.started_us||now-proof.started_us>240000||
       (proof.origin&&(!t.frame_prep.awaiting_wake||!t.frame_prep.awaiting_draw||t.frame_prep.canvas!=proof.canvas||
           t.frame_prep.period!=speed_period_us()||t.frame_prep.sleep_method!=proof.origin))||
       (proof.anchor_instance&&proof.anchor_owner<0)||(proof.anchor_owner>=0&&!owned_clock_wait_anchor(t,proof))||
       (proof.step_active_slot>=0&&(VMS_RS(g_repaint)||!owned_clock_wait_field(proof.anchor_owner,proof.step_active_slot,false,1)))||
       (proof.period_owner>=0&&!owned_clock_wait_field(proof.period_owner,proof.period_slot,false,proof.period)))return false;
    if(proof.local_anchor>=0&&!speed_local_sleep_receipt_valid(t,proof))return false;
    if(proof.rechecked_deadline&&!speed_rechecked_pending(t,proof))return false;
    if(proof.carried_local_slot>=0) {
        if(t.frames.size()!=2||proof.anchor_owner<0)return false;
        const auto& fr=t.frames.back();
        const auto& statics=VMS_CL(g_classes)[proof.anchor_owner].statics;
        if(fr.method!=proof.origin||fr.op_pc!=319||fr.pc!=322||!fr.stack.empty()||
           fr.locals.size()<4||size_t(proof.carried_local_slot)>=fr.locals.size()||
           fr.locals[0].ref!=proof.canvas||fr.locals[3].ref!=t.ref||
           proof.deadline_thread_slot<0||size_t(proof.deadline_thread_slot)>=statics.size()||
           statics[proof.deadline_thread_slot].ref!=t.ref||
           !fr.locals[proof.carried_local_slot].is_long||fr.locals[proof.carried_local_slot].l!=proof.carried_local_value||
           !carried_anchor_closed(*fr.method,proof.anchor_slot,319,true))return false;
    }
    return true;
}

// The next async repaint may finish before the paced worker resumes. Record
// only its captured request, so a replacement repaint cannot redeem the wait.
static void speed_owned_clock_painted(JavaThreadContext* owner,int canvas,uint64_t request){
    if(!request||!owner)return;
    auto& proof=owner->owned_clock_wait;
    if(proof.active&&proof.deadline_request==request&&proof.canvas==canvas&&
       request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&owner->owned_draws==proof.draws+1)
        proof.deadline_painted=true;
}
// Shared commit point: no caller may advance a clock twice for the same credit.
// The frame scheduler has already consumed the credit and performed its wait.
static void speed_owned_clock_resume(JavaThreadContext& t){
    const auto proof=t.owned_clock_wait;t.owned_clock_wait.reset();
    auto& clock=VMS_EXEC(g_game_clock);const int64_t now=paint_clock_us();
    const bool valid=speed_owned_clock_pending_valid(t,proof,now)&&now>=proof.wake_due_us;
    if(proof.local_anchor>=0)t.local_sleep_gate.cancel();
    if(!valid||proof.rechecked_deadline)return;
    const int64_t current=clock.value_us(now);
    if(proof.target_us<=current)return;
    if(proof.carried_local_slot>=0) {
        // This local is the next pacing deadline. Its actual Java time
        // source, authored sleep, and original loop still execute.
        const int64_t actual=current/1000;
        if(actual<proof.carried_local_value) {
            t.frames.back().locals[proof.carried_local_slot]=Value::of_l(actual);
            if(wait_trace_on)log_line("CARRIED_LOCAL_DEADLINE cut_ms="+std::to_string(proof.carried_local_value-actual));
        }
        return;
    }
    if(proof.carried_subtract_pc>=0){
        // This loop already stored its predicted wake. Keep that Java write;
        // its next frame-local elapsed calculation can consume the paid wait.
        auto& s=t.compensated_sleep;
        s.reset();
        s.method=proof.origin;s.pattern.subtract=proof.carried_subtract_pc;
        s.pattern.carried_anchor_slot=proof.anchor_slot;s.pattern.sleep=t.frame_prep.sleep_pc;
        s.cap=proof.cap;s.canvas=proof.canvas;s.feedback_canvas_generation=proof.canvas_generation;
        s.feedback_epoch=proof.epoch;s.feedback_clock_epoch=proof.clock_epoch;
        s.feedback_request=proof.deadline_request;s.draws=t.owned_draws;s.started_us=now;
        s.before_ms=proof.anchor;s.after_ms=current/1000;s.pending=true;
        return;
    }
    clock.game_us=proof.target_us;clock.real_us=now;
}

static int64_t carried_frame_elapsed(const Frame& fr,JavaThreadContext& t,CompensatedSleepState& s,
                                     int64_t sample,int64_t anchor,int64_t original) {
    const uint64_t request=s.feedback_request;
    s.cancel();
    const auto& heap=VMS_HEAP(g_heap);
    const int64_t now=paint_clock_us();
    const int midlet=VMS_EXEC(g_midlet);
    if(!carried_deadline_worker(t,midlet,fr.method)||!VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_active_stack)!=&t.frames||&fr!=&t.frames.back()||VMS_RS(g_paint_depth)||
       VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||!frame_wait_real_clock()||
       s.feedback_clock_epoch!=VMS_EXEC(g_game_clock).real_us||s.feedback_epoch!=resver::g_epoch||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.canvas<=0||
       size_t(s.canvas)>=heap.size()||heap[s.canvas].generation!=s.feedback_canvas_generation||
       !VMS_RS(g_repaint)||VMS_EXEC(g_repaint_yield_canvas)!=s.canvas||VMS_EXEC(g_repaint_owner_ref)!=t.ref||
       request>=UINT64_MAX-1||VMS_EXEC(g_exec_ctx).long_frame_repaint_serial!=request+1||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws||!t.frame_due_us||
       t.interrupt_exception||thread_interrupted(t.ref)||owned_clock_timer_conflict(t)||
       t.frame_prep.sleep_method!=fr.method||t.frame_prep.sleep_pc!=s.pattern.sleep||
       now<s.started_us||now-s.started_us>120000||fr.locals.size()<2||!fr.locals[1].is_long||
       fr.locals[1].l!=sample||anchor!=s.before_ms||sample<s.after_ms||
       sample-s.after_ms>120||s.after_ms>anchor||
       !carried_anchor_closed(*fr.method,s.pattern.carried_anchor_slot,s.pattern.sleep))return original;
    if(wait_trace_on)log_line("CARRIED_FRAME_DEADLINE cut_ms="+std::to_string(anchor-s.after_ms));
    return sample-s.after_ms;
}

static OwnedClockWait speed_midlet_deadline_prepare(const Frame& fr,int64_t requested){
    const auto& method=*fr.method;
    if((fr.op_pc!=83&&fr.op_pc!=75)||fr.pc!=fr.op_pc+3||!fr.stack.empty()||fr.locals.size()<7||
       method.name!="run"||method.desc!="()V"||method.handlers.size()!=1)return {};
    const int ref=fr.locals[0].ref;
    if(ref<=0||ref!=VMS_EXEC(g_midlet)||size_t(ref)>=VMS_HEAP(g_heap).size())return {};
    const auto& object=VMS_HEAP(g_heap)[ref];
    if(object.cls!=method.class_id)return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto valid_cp=[&](int cp,int tag){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==tag;};
    auto call=[&](int cp,const char* owner,const char* name,const char* desc){
        std::string c,n,d;
        return valid_cp(cp,10)&&pacing_resolve_member(cls,cp,c,n,d)&&c==owner&&n==name&&d==desc;
    };
    auto constant=[&](int cp){return valid_cp(cp,5)?cls.cp[cp].l:int64_t(0);};
    auto pattern=recognize_recurring_frame_wait(method.code,call,constant);
    const bool carried=pattern.sleep<0;
    if(carried){
        if(!frame_wait_real_clock()||!carried_deadline_worker(current_context(),ref,&method))return {};
        pattern=recognize_carried_frame_deadline(method.code,call,constant,jvm_op_length,method.handlers);
    }
    if(pattern.sleep!=fr.op_pc||pattern.period_ms*1000<=speed_period_us()||!fr.locals[1].is_long||!fr.locals[3].is_long||!fr.locals[5].is_long||
       fr.locals[3].l!=pattern.period_ms-requested||fr.locals[5].l!=requested)return {};
    const auto& handler=method.handlers.front();
    if(handler.start!=pattern.try_start||(!carried&&handler.end!=fr.pc)||
       handler.pc!=pattern.handler||!valid_cp(handler.catch_cp,7))return {};
    const auto caught=cp_class(cls,handler.catch_cp);
    if(caught!="java/lang/Exception"&&caught!="java/lang/InterruptedException"&&caught!="java/lang/Throwable")return {};

    auto field=[&](int cp)->const Field* {
        std::string owner,name,desc;
        if(!valid_cp(cp,9)||!pacing_resolve_member(cls,cp,owner,name,desc)||owner!=cls.name)return nullptr;
        const auto* f=find_field(method.class_id,name,desc);
        return f&&f->owner==method.class_id&&!f->is_static&&!(f->flags&0x0040)&&f->slot>=0&&
            size_t(f->slot)<object.fields.size()?f:nullptr;
    };
    const auto* anchor=field(pattern.anchor_cp);
    const auto* canvas=field(pattern.canvas_cp);
    const auto* thread=field(pattern.thread_cp);
    if(carried&&!pattern.thread_cp){
        // Some compilers omit the unused Thread read before the static sleep.
        // Bind the sole declared worker field and also verify Thread.target.
        for(const auto& f:cls.fields) {
            if(f.owner!=method.class_id||f.is_static||f.desc!="Ljava/lang/Thread;")continue;
            if(thread||(f.flags&0x0040)||f.slot<0||size_t(f.slot)>=object.fields.size())return {};
            thread=&f;
        }
    }
    const auto& context=current_context();
    const int shown=VMS_RS(g_current);
    if(!anchor||anchor->desc!="J"||!canvas||object.fields[canvas->slot].ref!=shown||
       !thread||thread->desc!="Ljava/lang/Thread;"||context.ref<=0||object.fields[thread->slot].ref!=context.ref||
       VMS_EXEC(g_active_stack)!=&context.frames||shown<=0||size_t(shown)>=VMS_HEAP(g_heap).size()||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(shown)))return {};
    if(carried&&!carried_anchor_closed(*fr.method,anchor->slot,fr.op_pc))return {};
    const int canvas_class=VMS_HEAP(g_heap)[shown].cls;
    const auto* repaint=canvas_class>=0?find_method(canvas_class,"repaint","()V",true):nullptr;
    if(!repaint||!repaint->native||VMS_CL(g_classes)[repaint->class_id].name!="javax/microedition/lcdui/Canvas")return {};
    const auto& value=object.fields[anchor->slot];
    const int64_t stamp=fr.locals[1].l;
    if(!value.is_long||stamp<0||stamp>INT64_MAX/1000-requested||value.l!=stamp+requested)return {};

    auto proof=speed_owned_clock_prepare(value.l*1000);
    if(proof.active){
        // Tie the wait to the same frame prep that Canvas changes cancel.
        proof.origin=fr.method;
        proof.anchor_instance=true;
        proof.anchor_owner=anchor->owner;
        proof.anchor_slot=anchor->slot;
        proof.anchor=value.l;
        proof.deadline_midlet=ref;
        proof.deadline_midlet_generation=object.generation;
        proof.deadline_canvas_slot=canvas->slot;
        if(VMS_RS(g_repaint)&&VMS_EXEC(g_repaint_owner_ref)==context.ref&&VMS_EXEC(g_repaint_yield_canvas)==shown){
            const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
            if(request!=UINT64_MAX)proof.deadline_request=request;
        }
        if(pattern.requires_paint&&!proof.deadline_request)return {};
        proof.deadline_requires_paint=pattern.requires_paint;
        proof.carried_subtract_pc=pattern.carried_subtract_pc;
        if(pattern.requires_paint)proof.deadline_thread_slot=thread->slot;
    }
    return proof;
}

// The local absolute deadline and its mirrored sleep argument must stay
// inside the Java pacing loop. No other local access may alias the long.
static bool carried_local_deadline_closed(const Method& run) {
    const auto& code=run.code;
    auto enters_tail=[](int64_t target){return target>298&&target<322;};
    for(int pc=0;pc<int(code.size());) {
        const int len=jvm_op_length(code,size_t(pc));
        if(len<=0||len>int(code.size())-pc)return false;
        const int op=code[pc];
        int slot=-1,width=1;
        if((op>=0x15&&op<=0x19)||(op>=0x36&&op<=0x3a)||op==0x84) {
            slot=code[pc+1];
            width=op==0x16||op==0x18||op==0x37||op==0x39?2:1;
        } else if((op>=0x1a&&op<=0x2d)||(op>=0x3b&&op<=0x4e)) {
            const int index=op-(op>=0x3b?0x3b:0x1a);
            slot=index%4;
            width=index/4==1||index/4==3?2:1;
        }
        if(slot>=0&&slot<=2&&slot+width>1&&pc!=3&&pc!=298&&pc!=303&&pc!=305)return false;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(len!=3||enters_tail(pc+int16_t(ru16(code.data()+pc+1))))return false;
        } else if(op==0xaa) {
            const int table=(pc+4)&~3;
            if(table+12>pc+len||enters_tail(int64_t(pc)+int_bits(ru32(code.data()+table))))return false;
            for(int p=table+12;p<pc+len;p+=4)
                if(enters_tail(int64_t(pc)+int_bits(ru32(code.data()+p))))return false;
        } else if((op>=0xa8&&op<=0xab)||op==0xc4||op==0xc8||op==0xc9)return false;
        pc+=len;
    }
    return true;
}

static OwnedClockWait speed_carried_local_deadline_prepare(const Frame& fr,int64_t requested) {
    auto& run=*fr.method;
    if(speed_period_us()!=16667||!frame_wait_real_clock()||fr.op_pc!=319||fr.pc!=322||!fr.stack.empty()||
       run.code.size()!=330||run.flags!=0x11||run.name!="run"||run.desc!="()V"||run.handlers.size()!=2||
       fr.locals.size()<4||!fr.locals[1].is_long||VMS_RS(g_repaint))return {};
    const int canvas=fr.locals[0].ref;
    const auto& t=current_context();
    const auto& stamp=t.fixed_step_paint;
    if(!t.ref||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=2||fr.locals[3].ref!=t.ref||
       !stamp.clean||!stamp.method||stamp.draw!=t.owned_draws||stamp.service_pc!=8||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       size_t(canvas)>=VMS_HEAP(g_heap).size()||VMS_HEAP(g_heap)[canvas].cls!=run.class_id||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return {};

    constexpr int any=-1;
    if(!frame_wait_bytes(run,0,{0xb8,any,any,0x40,0xb8,any,any,0x4e,0x2d,0xb2,any,any,0xa6,1,0x3d,0xb2,any,any,0xaa})||
       !frame_wait_bytes(run,254,{0x2a,0xb6,any,any})||
       !frame_wait_bytes(run,298,{0x1f,0x14,any,any,0x61,0x40,9,0x1f,0xb8,any,any,0x65,0xb8,any,any,
           0xb3,any,any,0xb2,any,any,0xb8,any,any,0xa7,0xfe,0xc6,0x57,0xa7,0xfe,0xc2,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    auto cp=[&](int pc){return ru16(run.code.data()+pc+1);};
    const auto* delay=adaptive_sleep_field(run,cp(313),"J",false,true);
    const auto* worker=adaptive_sleep_field(run,cp(9),"Ljava/lang/Thread;",true,true);
    const auto* scene=adaptive_sleep_field(run,cp(15),"I",true,true);
    const auto& handler=run.handlers[1];
    if(!delay||!worker||!scene||cls.init_state!=2||size_t(worker->slot)>=cls.statics.size()||
       cls.statics[worker->slot].ref!=t.ref||!owned_clock_wait_field(run.class_id,scene->slot,false,2)||
       !owned_clock_wait_field(run.class_id,delay->slot,true,requested)||cp(313)!=cp(316)||
       cp(0)!=cp(306)||!frame_wait_member(cls,cp(0),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,cp(4),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !frame_wait_member(cls,cp(310),"java/lang/Math","max","(JJ)J")||
       !frame_wait_member(cls,cp(319),"java/lang/Thread","sleep","(J)V")||
       handler.start!=298||handler.end!=322||handler.pc!=325||
       !frame_wait_catch_is(cls,handler.catch_cp,"java/lang/InterruptedException")||
       (run.handlers[0].pc>298&&run.handlers[0].pc<322))return {};
    const int period=cp(299);
    const auto* helper=wrapped_wait_method(cls,cp(255),nullptr,"()V",false);
    if(period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||
       cls.cp[period].l<=16||cls.cp[period].l>120||requested>cls.cp[period].l||
       helper!=stamp.method||helper->class_id!=run.class_id||
       !frame_wait_bytes(*helper,0,{0xb8,any,any,0x2a,0xb6,any,any,0x2a,0xb6,any,any,0xb1,0x57,0xb1})||
       helper->code.size()!=14||
       !frame_wait_member(cls,frame_wait_operand(*helper,0,0xb8),"java/lang/System","gc","()V")||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(*helper,4,0xb6),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(*helper,8,0xb6),"serviceRepaints","()V"))return {};

    if((run.carried_anchor_slot<0||run.carried_anchor_epoch!=resver::g_epoch)&&!carried_local_deadline_closed(run))return {};
    if(!carried_anchor_closed(run,delay->slot,319,true))return {};
    const int64_t deadline=fr.locals[1].l;
    const int64_t now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
    const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!request||request==UINT64_MAX||deadline<=now||deadline>INT64_MAX/1000||
       deadline-now>requested||deadline-now<requested-4)return {};
    auto proof=speed_owned_clock_prepare(deadline*1000);
    if(proof.active){
        proof.origin=&run;proof.deadline_request=request;
        proof.anchor_owner=proof.period_owner=run.class_id;
        proof.anchor_slot=delay->slot;proof.anchor=requested;
        proof.period_slot=scene->slot;proof.period=2;
        proof.deadline_thread_slot=worker->slot;
        proof.carried_local_slot=1;proof.carried_local_value=deadline;
    }
    return proof;
}

static OwnedClockWait speed_compound_sleep_prepare(int64_t requested){
    OwnedClockWait out;const auto& clock=VMS_EXEC(g_game_clock);
    const auto* stack=VMS_EXEC(g_active_stack);const int64_t host=paint_clock_us();
    if(!speed_period_us()||requested<8||requested>120||!stack||stack->empty())return out;
    const auto& fr=stack->back();if(!fr.method||fr.method->native||(fr.method->flags&0x0020))return out;
    if(!(fr.method->flags&0x0008)){
        const auto local=speed_carried_local_deadline_prepare(fr,requested);
        return local.active?local:speed_midlet_deadline_prepare(fr,requested);
    }
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    auto call=[&](int cp,int kind){
        std::string c,n,d;if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10||!pacing_resolve_member(owner,cp,c,n,d))return false;
        const char* cls=kind==0?"java/lang/System":"java/lang/Thread";
        const char* name=kind==0?"currentTimeMillis":kind==1?"yield":"sleep";const char* desc=kind==0?"()J":kind==1?"()V":"(J)V";
        if(c!=cls||n!=name||d!=desc)return false;auto found=VMS_CL(g_class_index).find(c);
        if(found==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[found->second].init_state!=2)return false;
        const auto* m=find_method(found->second,n,d,false);return m&&m->native&&(m->flags&0x0028)==0x0008;
    };
    const auto p=recognize_compound_sleep(fr.method->code,fr.op_pc,call,[&](int cp)->int64_t{return cp>0&&size_t(cp)<owner.cp.size()&&owner.cp[cp].tag==5?owner.cp[cp].l:0;});
    if(!p.valid()||fr.method->handlers.size()!=1||fr.pc!=p.sleep+3||!fr.stack.empty())return out;
    const auto& h=fr.method->handlers[0];if(h.start!=p.positive||h.end!=p.after||h.pc!=p.handler)return out;
    if(h.catch_cp){if(h.catch_cp<0||size_t(h.catch_cp)>=owner.cp.size()||owner.cp[h.catch_cp].tag!=7)return out;
        const auto name=cp_class(owner,h.catch_cp);if(name!="java/lang/Exception"&&name!="java/lang/InterruptedException")return out;}
    auto field=[&](int cp,const char* desc)->const Field*{
        std::string c,n,d;if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9||!pacing_resolve_member(owner,cp,c,n,d)||d!=desc)return nullptr;
        auto loaded=VMS_CL(g_class_index).find(c);if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2)return nullptr;
        const auto* f=find_field(loaded->second,n,d);return f&&f->is_static&&!(f->flags&0x0040)&&f->slot>=0&&size_t(f->slot)<VMS_CL(g_classes)[f->owner].statics.size()?f:nullptr;
    };
    const auto* af=field(p.anchor_cp,"J");if(!af)return out;const auto anchor=VMS_CL(g_classes)[af->owner].statics[af->slot];if(!anchor.is_long||anchor.l<0)return out;
    const int64_t game=clock.value_us(host),now=game/1000;int64_t period=p.constant_ms;
    const Field* pf=nullptr;
    if(p.kind==1){if(requested!=p.constant_ms||anchor.l<=now||anchor.l-now>120)return out;}
    else{
        pf=field(p.period_cp,"I");if(!pf||p.elapsed_local+1>=fr.method->max_locals||size_t(p.elapsed_local+1)>=fr.locals.size())return out;
        const auto value=VMS_CL(g_classes)[pf->owner].statics[pf->slot];const auto elapsed=fr.locals[p.elapsed_local];period=value.i;
        if(value.is_long||value.ref||period<8||period>120||!elapsed.is_long||elapsed.l<0||elapsed.l>=period||requested!=period-elapsed.l||
           now<anchor.l||now-anchor.l>120||elapsed.l>now-anchor.l)return out;
    }
    if(game>INT64_MAX-requested*1000)return out;
    out=speed_owned_clock_prepare(game+requested*1000);if(!out.active)return out;
    out.anchor_owner=af->owner;out.anchor_slot=af->slot;out.anchor=anchor.l;
    if(pf){out.period_owner=pf->owner;out.period_slot=pf->slot;out.period=period;}return out;
}
