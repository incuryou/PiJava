#include "accumulated_sleep_runtime.inc"

static bool carried_anchor_closed(Method&,int,int,bool,int);
static bool carried_deadline_worker(const JavaThreadContext&,int,const void*);
static int64_t carried_frame_elapsed(const Frame&,JavaThreadContext&,CompensatedSleepState&,
                                     int64_t sample,int64_t anchor,int64_t original);

static const Field* adaptive_sleep_field(const Method& m,int cp,const char* descriptor,bool require_private,bool is_static=false) {
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,owner,name,type)||
       owner!=cls.name||type!=descriptor)return nullptr;
    const auto* f=find_field(m.class_id,name,type);
    return f&&f->owner==m.class_id&&f->is_static==is_static&&!(f->flags&0x0040)&&f->slot>=0&&
        (!require_private||(f->flags&7)==2)?f:nullptr;
}
static const Value* adaptive_sleep_field_value(const Frame& fr,int cp,const char* descriptor,bool private_field) {
    const auto* f=adaptive_sleep_field(*fr.method,cp,descriptor,private_field);
    const auto& heap=VMS_HEAP(g_heap);
    if(!f||fr.locals.empty())return nullptr;
    const auto ref=fr.locals[0].ref;
    if(ref<=0||size_t(ref)>=heap.size()||heap[ref].cls!=fr.method->class_id||
       size_t(f->slot)>=heap[ref].fields.size())return nullptr;
    return &heap[ref].fields[f->slot];
}
static bool adaptive_sleep_private(const Method& run,const CompensatedSleepPattern& p) {
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    const auto* first=adaptive_sleep_field(run,p.feedback_start,"J",true);
    const auto* last=adaptive_sleep_field(run,p.feedback_after,"J",true);
    const auto* elapsed=adaptive_sleep_field(run,p.feedback_elapsed,"J",true);
    const auto* error=adaptive_sleep_field(run,p.feedback_error,"J",true,p.midlet_deadline);
    const auto* request=adaptive_sleep_field(run,p.feedback_sleep,"J",true);
    const Field* fields[]={first,last,elapsed,error,request};
    const int count=p.midlet_deadline?4:5;
    for(int i=0;i<count;++i) {
        if(!fields[i])return false;
        for(int j=0;j<i;++j)if(fields[i]==fields[j])return false;
    }
    for(const auto& m:cls.methods) {
        if(&m==&run||m.native)continue;
        for(int pc=0;pc<int(m.code.size());) {
            const int len=jvm_op_length(m.code,size_t(pc));
            if(len<=0||len>int(m.code.size())-pc)return false;
            const auto op=m.code[pc];
            if(op>=0xb2&&op<=0xb5&&len==3) {
                const int cp=(int(m.code[pc+1])<<8)|m.code[pc+2];
                const auto* f=adaptive_sleep_field(m,cp,"J",true,op==0xb2||op==0xb3);
                if(f&&(f==first||f==last||f==elapsed||f==error||f==request)&&
                   (m.name!="<init>"||op!=0xb5))return false;
            }
            pc+=len;
        }
    }
    return true;
}
static bool adaptive_sleep_live(const Frame& fr,const CompensatedSleepState& s) {
    const auto& heap=VMS_HEAP(g_heap);
    return s.canvas>0&&size_t(s.canvas)<heap.size()&&heap[s.canvas].generation==s.feedback_canvas_generation&&
        s.feedback_epoch==resver::g_epoch&&s.feedback_clock_epoch==VMS_EXEC(g_game_clock).real_us&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&
        !VMS_EXEC(g_notify_destroyed)&&fr.method&&VMS_EXEC(g_midlet_state)==MidletState::Active;
}
static bool compensated_sleep_owner(const Frame& fr,const CompensatedSleepState& s) {
    auto& t=current_context();const auto* stack=VMS_EXEC(g_active_stack);TimerFrameTask task;
    return speed_period_us()&&s.cap==VMS_EXEC(g_speed_cap)&&!r4::state.active&&!VMS_RS(g_paint_depth)&&
        VMS_EXEC(g_can_suspend)&&stack&&stack->size()==s.depth&&fr.method==s.method&&
        !fr.locals.empty()&&fr.locals[0].ref==s.canvas&&s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&
        &t==VMS_EXEC(g_speed_budget_owner)&&VMS_EXEC(g_game_clock).scale==1.0&&
        !t.auto_fps.verified_gate_seen&&!timer_drawing_task(t,task);
}

static int midlet_feedback_period(const Frame& fr,const CompensatedSleepPattern& p) {
    const auto* field=adaptive_sleep_field(*fr.method,p.period_field,"S",false,true);
    if(!field)return 0;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    if(cls.init_state!=2||size_t(field->slot)>=cls.statics.size())return 0;
    const auto& v=cls.statics[field->slot];
    return !v.is_long&&!v.ref?v.i:0;
}

static bool midlet_feedback_visible(int canvas) {
    return frame_wait_real_clock()&&!r4::state.active&&!startup_live()&&!g_timer_clock_owner&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&size_t(canvas)<VMS_HEAP(g_heap).size();
}

static bool compounded_sleep_unlocked(const JavaThreadContext& t) {
    if(VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_resume))return false;
    const auto& monitors=VMS_EXEC(g_monitors);
    return std::none_of(monitors.begin(),monitors.end(),[&](const auto& entry){
        return entry.second.owner==&t&&entry.second.depth>0;
    });
}

static bool midlet_published_deadline_owner(const Frame& fr,const JavaThreadContext& t,
                                             const CompensatedSleepPattern& pattern,int canvas) {
    if(!pattern.deadline_canvas)return true;
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    if(speed_period_us()!=16667||!carried_deadline_worker(t,VMS_EXEC(g_midlet),fr.method)||
       !compounded_sleep_unlocked(t)||
       !frame_wait_canvas_native(VMS_HEAP(g_heap)[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    std::string owner,name,type;
    if(!pacing_resolve_member(cls,pattern.deadline_canvas,owner,name,type)||type.size()<3||type.front()!='L'||
       type.back()!=';')return false;
    const auto* canvas_field=adaptive_sleep_field_value(fr,pattern.deadline_canvas,type.c_str(),false);
    const auto* thread_field=adaptive_sleep_field_value(fr,pattern.deadline_thread,"Ljava/lang/Thread;",false);
    const auto* anchor=adaptive_sleep_field(*fr.method,pattern.feedback_after,"J",false);
    return canvas_field&&canvas_field->ref==canvas&&thread_field&&thread_field->ref==t.ref&&anchor&&
        carried_anchor_closed(*fr.method,anchor->slot,pattern.sleep,false,103);
}

static void midlet_feedback_submission(const Frame& fr,JavaThreadContext& t,CompensatedSleepState& s,int64_t requested) {
    s.cancel();
    const int canvas=VMS_RS(g_current),midlet=VMS_EXEC(g_midlet);
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!midlet_feedback_visible(canvas)||!t.ref||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||&t.frames.back()!=&fr||
       fr.locals.empty()||fr.locals[0].ref!=midlet||
       fr.pc!=fr.op_pc+3||!fr.stack.empty()||!t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||
       t.auto_fps.verified_gate_seen||!VMS_RS(g_repaint)||VMS_EXEC(g_repaint_owner_ref)!=t.ref||
       VMS_EXEC(g_repaint_yield_canvas)!=canvas||!serial||serial==UINT64_MAX||!midlet_published_deadline_owner(fr,t,s.pattern,canvas))return;
    const bool private_fields=!s.pattern.deadline_canvas;
    const auto* stamp=adaptive_sleep_field_value(fr,s.pattern.feedback_start,"J",private_fields);
    const auto* anchor=adaptive_sleep_field_value(fr,s.pattern.feedback_after,"J",private_fields);
    const auto* elapsed=adaptive_sleep_field_value(fr,s.pattern.feedback_elapsed,"J",private_fields);
    const int period=midlet_feedback_period(fr,s.pattern);
    if(period<8||period>120||!stamp||!stamp->is_long||stamp->l<0||!anchor||!anchor->is_long||stamp->l!=anchor->l||
       !elapsed||!elapsed->is_long||elapsed->l<period-120||elapsed->l>=period||requested!=period-elapsed->l)return;
    s.canvas=canvas;s.cap=VMS_EXEC(g_speed_cap);s.draws=t.owned_draws;s.depth=t.frames.size();
    s.feedback_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    s.feedback_request=serial;s.feedback_epoch=resver::g_epoch;s.feedback_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.anchor_ms=stamp->l;s.requested_ms=requested;s.feedback_period_ms=period;
    s.started_us=paint_clock_us();s.pending=true;
}

static void speed_midlet_feedback_drawn(JavaThreadContext& t,int canvas) {
    auto& s=t.compensated_sleep;
    if(s.feedback_request&&s.pending&&s.canvas==canvas&&t.state==ThreadState::Sleeping&&
       t.wake_us>0&&s.draws+1==t.owned_draws&&s.feedback_request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)
        s.after_seen=true;
}

static int64_t midlet_feedback_advance(const Frame& fr,JavaThreadContext& t,CompensatedSleepState& s,
                                      int64_t period,int64_t result) {
    const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t now=paint_clock_us();
    const auto serial=s.feedback_request;
    const bool completed=s.after_seen;
    s.cancel();
    if(!completed||period!=s.feedback_period_ms||result!=s.requested_ms||
       !midlet_feedback_visible(s.canvas)||s.cap!=VMS_EXEC(g_speed_cap)||
       s.feedback_epoch!=resver::g_epoch||s.feedback_clock_epoch!=clock.real_us||
       VMS_HEAP(g_heap)[s.canvas].generation!=s.feedback_canvas_generation||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=s.depth||&t.frames.back()!=&fr||
       fr.locals.empty()||fr.locals[0].ref!=VMS_EXEC(g_midlet)||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||serial!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       t.frame_prep.sleep_method!=fr.method||t.frame_prep.sleep_pc!=s.pattern.sleep||
       t.frame_prep.woke_us<s.started_us||now-s.started_us>120000||t.interrupt_exception||thread_interrupted(t.ref)||
       midlet_feedback_period(fr,s.pattern)!=s.feedback_period_ms||
       !midlet_published_deadline_owner(fr,t,s.pattern,s.canvas))return result;
    const auto* anchor=adaptive_sleep_field_value(fr,s.pattern.feedback_after,"J",!s.pattern.deadline_canvas);
    if(!anchor||!anchor->is_long||anchor->l!=s.anchor_ms)return result;
    // This addend predicts the next clock sample. Feed back the observed time
    // since the private stamp after the paced sleep's own paint and real wake.
    const int64_t observed=clock.value_us(now)/1000;
    if(observed<=s.anchor_ms||observed-s.anchor_ms>120)return result;
    const int64_t elapsed=observed-s.anchor_ms;
    if(wait_trace_on&&elapsed!=result)
        log_line("MIDLET_DEADLINE_FEEDBACK requested_ms="+std::to_string(result)+" observed_ms="+std::to_string(elapsed));
    return elapsed;
}
static void speed_compensated_clock(const Frame& fr,int64_t now) {
    auto& t=current_context();auto& s=t.compensated_sleep;
    if(s.method!=fr.method)return;
    if(fr.op_pc==s.pattern.anchor_clock) {
        s.cancel();
        const auto* stack=VMS_EXEC(g_active_stack);
        if(!speed_period_us()||!stack||fr.locals.empty()||fr.locals[0].ref!=VMS_RS(g_current)||
           VMS_RS(g_current)!=VMS_RS(g_shown)||VMS_RS(g_paint_depth)||r4::state.active)return;
        s.cap=VMS_EXEC(g_speed_cap);s.canvas=fr.locals[0].ref;s.depth=stack->size();
        s.anchor_ms=now;s.draws=t.owned_draws;s.anchor_seen=true;
        if(s.pattern.feedback()||s.pattern.earlier_anchor()) {
            if(s.canvas<=0||size_t(s.canvas)>=VMS_HEAP(g_heap).size()) {s.cancel();return;}
            s.feedback_canvas_generation=VMS_HEAP(g_heap)[s.canvas].generation;
            s.feedback_epoch=resver::g_epoch;s.feedback_clock_epoch=VMS_EXEC(g_game_clock).real_us;
            s.feedback_disruptions=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions;
        }
    } else if(s.pending&&fr.op_pc==s.pattern.after_clock) {
        if(!compensated_sleep_owner(fr,s)||t.owned_draws!=s.draws+1||
           paint_clock_us()-s.started_us>120000){s.cancel();return;}
        s.after_ms=now;s.after_seen=true;
    }
}
static void speed_compensated_sleep_begin(int64_t requested) {
    auto& t=current_context();auto& s=t.compensated_sleep;
    const auto* stack=VMS_EXEC(g_active_stack);const Frame* fr=stack&&!stack->empty()?&stack->back():nullptr;
    accumulated_sleep_begin(t,fr,requested);
    if(!speed_period_us()||!fr||requested<=0||requested>120){s.cancel();return;}
    auto& site=fr->method->quick[fr->op_pc];
    if(site.compensated_sleep<0) {
        site.compensated_sleep=0;const auto& cls=VMS_CL(g_classes)[fr->method->class_id];
        auto member=[&](int cp,const char* c,const char* n,const char* d) {
            std::string rc,rn,rd;return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==10&&
                pacing_resolve_member(cls,cp,rc,rn,rd)&&rc==c&&rn==n&&rd==d;
        };
        auto p=recognize_compensated_sleep(fr->method->code,fr->op_pc,jvm_op_length,member,
            [&](int cp,bool integer){int64_t ignored=0;return cached_elapsed_static(*fr,cp,ignored,integer);},
            fr->method->handlers);
        if(!p.valid()&&fr->method->name=="run"&&fr->method->desc=="()V"&&
           type_compatible(fr->locals.empty()?0:fr->locals[0].ref,"javax/microedition/lcdui/Canvas")) {
            p=recognize_adaptive_compensated_sleep(fr->method->code,fr->method->flags,fr->op_pc,member,
                [&](int cp,const char* d,bool own){return adaptive_sleep_field(*fr->method,cp,d,own)!=nullptr;},
                [&](int cp)->int64_t{return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;},
                fr->method->handlers,[&](int cp){
                    const auto name=cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==7?cp_class(cls,cp):std::string{};
                    return name=="java/lang/InterruptedException"||name=="java/lang/Exception";
                });
            if(p.valid()&&!adaptive_sleep_private(*fr->method,p))p={};
        }
        if(!p.valid()&&fr->method->name=="run"&&fr->method->desc=="()V"&&
           !fr->locals.empty()&&fr->locals[0].ref==VMS_EXEC(g_midlet)) {
            p=recognize_midlet_deadline_feedback(fr->method->code,fr->method->flags,fr->op_pc,member,
                [&](int cp,const char* d,bool is_static,bool own){
                    return adaptive_sleep_field(*fr->method,cp,d,own,is_static)!=nullptr;
                },[&](int cp)->int64_t{return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;},
                fr->method->handlers,[&](int cp){
                    return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==7&&cp_class(cls,cp)=="java/lang/Exception";
                });
            if(p.valid()&&!adaptive_sleep_private(*fr->method,p))p={};
            if(!p.valid()) {
                p=recognize_midlet_published_deadline(fr->method->code,fr->method->flags,fr->op_pc,member,
                    [&](int cp,const char* d,bool is_static,bool own){
                        return adaptive_sleep_field(*fr->method,cp,d,own,is_static);
                    },fr->method->handlers,[&](int cp){
                        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==7&&cp_class(cls,cp)=="java/lang/Exception";
                    });
            }
        }
        if(p.valid()){fr->method->compensated_sleep_patterns.push_back(p);site.compensated_sleep=int(fr->method->compensated_sleep_patterns.size());}
    }
    if(!site.compensated_sleep){s.cancel();return;}
    const auto p=fr->method->compensated_sleep_patterns[site.compensated_sleep-1];
    if(s.method!=fr->method||s.pattern.sleep!=p.sleep){
        s.reset();s.method=fr->method;s.pattern=p;
        if(!p.midlet_deadline)return;
    }
    if(p.midlet_deadline){midlet_feedback_submission(*fr,t,s,requested);return;}
    if(p.feedback()) {
        const auto* anchor=adaptive_sleep_field_value(*fr,p.feedback_start,"J",true);
        const auto* request=adaptive_sleep_field_value(*fr,p.feedback_sleep,"J",true);
        const auto* period=adaptive_sleep_field_value(*fr,p.period_field,"I",false);
        const bool own=s.anchor_seen&&compensated_sleep_owner(*fr,s)&&adaptive_sleep_live(*fr,s)&&
            t.frame_due_us>0&&t.owned_draws==s.draws+1&&t.fixed_step_paint.draw==t.owned_draws&&
            t.fixed_step_paint.method==fr->method&&t.fixed_step_paint.service_pc==18&&
            s.feedback_disruptions!=UINT64_MAX&&
            s.feedback_disruptions==VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions&&
            anchor&&anchor->is_long&&anchor->l==s.anchor_ms&&request&&request->is_long&&request->l==requested&&
            period&&!period->is_long&&!period->ref&&period->i>=8&&period->i<=120&&
            period->i*1000>speed_period_us();
        s.pending=s.after_seen=false;s.cut_ms=0;
        if(!own){s.cancel();return;}
        s.feedback_period_ms=period->i;
        s.before_ms=s.anchor_ms;s.requested_ms=requested;s.started_us=paint_clock_us();s.pending=true;
        return;
    }
    auto value=[&](int slot,int64_t& out){if(slot<0||size_t(slot)>=fr->locals.size()||!fr->locals[slot].is_long)return false;out=as_long(fr->locals[slot]);return true;};
    int64_t now=0,anchor=0,elapsed=0,error=0,request=0,period=0;
    const auto& stamp=t.fixed_step_paint;
    const bool loop_draw=!p.earlier_anchor()||
        (stamp.method==fr->method&&stamp.service_pc==p.service_pc&&stamp.draw==t.owned_draws&&
         adaptive_sleep_live(*fr,s)&&s.feedback_disruptions!=UINT64_MAX&&
         s.feedback_disruptions==VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions);
    const bool own=s.anchor_seen&&compensated_sleep_owner(*fr,s)&&t.frame_due_us>0&&t.owned_draws==s.draws+1&&loop_draw&&
        value(p.now,now)&&value(p.anchor,anchor)&&value(p.error,error)&&value(p.request,request)&&
        cached_elapsed_static(*fr,p.period_field,period,p.earlier_anchor())&&period>=8&&period<=120&&period*1000>speed_period_us()&&
        anchor>=0&&anchor==s.anchor_ms&&now>=anchor&&now-anchor<=120&&
        (p.earlier_anchor()||(value(p.elapsed,elapsed)&&elapsed==now-anchor))&&error>=-120&&error<=120&&
        request==requested&&requested==period-(now-anchor)-error;
    s.pending=s.after_seen=false;s.cut_ms=0;
    if(!own){s.cancel();return;}
    s.before_ms=now;s.requested_ms=requested;s.started_us=paint_clock_us();s.pending=true;
}
static void speed_compensated_sleep_retimed(int64_t requested,int64_t effective) {
    auto& t=current_context();auto& s=t.compensated_sleep;
    accumulated_sleep_retimed(t,requested,effective);
    if(!s.pending||s.requested_ms!=requested)return;
    if((s.pattern.feedback()||s.pattern.earlier_anchor()||s.pattern.midlet_deadline)&&
       (!t.sleep_paced||!t.wake_us||t.frame_prep.sleep_method!=s.method||
       t.frame_prep.sleep_pc!=s.pattern.sleep||t.frame_prep.sleep_draws!=t.owned_draws)) {
        s.cancel();
        return;
    }
    if(s.pattern.midlet_deadline)return;
    // Retiming changes only this private pacing ledger, never a Java clock,
    // field, local variable, or the original argument passed to Thread.sleep.
    s.cut_ms=requested>effective?requested-effective:0;
}
static int64_t speed_compensated_subtract(const Frame& fr,int64_t a,int64_t b,int64_t result) {
    auto& t=current_context();auto& s=t.compensated_sleep;
    if(t.accumulated_sleep.cut&&fr.method==t.accumulated_sleep.method&&fr.op_pc==45)
        return accumulated_sleep_subtract(t,fr,a,b,result);
    if(!s.pending||s.method!=fr.method||s.pattern.subtract!=fr.op_pc)return result;
    if(s.pattern.carried_anchor_slot>=0)return carried_frame_elapsed(fr,t,s,a,b,result);
    if(s.pattern.midlet_deadline)return midlet_feedback_advance(fr,t,s,a,result);
    bool exact=b==s.requested_ms&&a==s.after_ms-s.before_ms;
    if(s.pattern.feedback()) {
        const auto* period=adaptive_sleep_field_value(fr,s.pattern.period_field,"I",false);
        exact=period&&!period->is_long&&!period->ref&&period->i==s.feedback_period_ms&&
            adaptive_sleep_live(fr,s)&&a==s.after_ms&&b==s.anchor_ms&&b>=0&&a>=b&&a-b<=120;
    }
    if(s.pattern.earlier_anchor())exact=exact&&adaptive_sleep_live(fr,s)&&
        s.feedback_disruptions==VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions;
    const bool valid=s.after_seen&&compensated_sleep_owner(fr,s)&&t.owned_draws==s.draws+1&&
        paint_clock_us()-s.started_us<=120000&&exact;
    if(valid&&s.cut_ms>0&&wait_trace_on) {
        if(s.pattern.feedback())log_line("ADAPTIVE_FRAME_FEEDBACK cut_ms="+std::to_string(s.cut_ms));
        if(s.pattern.earlier_anchor())log_line("LOCAL_FRAME_FEEDBACK cut_ms="+std::to_string(s.cut_ms));
    }
    const int64_t cut=s.cut_ms;s.pending=s.after_seen=false;s.cut_ms=0;
    return valid?long_bits(uint64_t(result)+uint64_t(cut)):result;
}


// A cooperative Canvas loop carries a signed correction through two clock
// remainders. A cut on the previous frame can make the same computed sleep
// exceed the ordinary 120 ms bound. Consume only an existing paint credit;
// the real clock, remainders, debt, and Thread.sleep operand remain untouched.
static bool remainder_debt_frame_sleep(const JavaThreadContext& t,int64_t requested) {
    if(speed_period_us()!=16667||requested<=120||requested>250||!t.frame_due_us||
       !t.owned_draws||!t.ref||t.interrupt_exception||thread_interrupted(t.ref)||
       !midlet_feedback_visible(VMS_RS(g_current))||t.auto_fps.verified_gate_seen||
       VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend)||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||!compounded_sleep_unlocked(t))return false;
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& fr=t.frames.back();
    const int canvas=VMS_RS(g_current);
    if(fr.op_pc!=381||fr.pc!=384||!fr.stack.empty()||fr.locals.size()<9||
       fr.locals[0].ref!=canvas||!fr.locals[2].is_long||fr.locals[2].l!=requested||
       !fr.locals[5].is_long||fr.locals[5].l!=requested||!fr.locals[7].is_long||
       !VMS_RS(g_repaint)||VMS_EXEC(g_repaint_owner_ref)!=t.ref||
       VMS_EXEC(g_repaint_yield_canvas)!=canvas)return false;
    const auto& method=*fr.method;
    const auto& code=method.code;
    if(code.size()!=403||method.flags!=0x11||method.name!="run"||method.desc!="()V")return false;
    constexpr int start=199;
    constexpr int16_t tail[]={
        0x2a,0xb4,-1,-1,0x99,0x0,0xc,0x2a,0x3,0xb5,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb8,-1,-1,
        0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0x59,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x71,0xb5,-1,
        -1,0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x65,0x37,0x5,0x4d,0x16,0x5,0x14,-1,-1,0x94,
        0x9c,0x0,0x1c,0x2c,0x59,0xb4,-1,-1,0x85,0x14,-1,-1,0x16,0x5,0x65,0x61,0x88,0xb5,-1,-1,
        0x14,-1,-1,0x37,0x5,0xa7,0x0,0x54,0x2c,0xb4,-1,-1,0x85,0x5c,0x37,0x7,0x2c,0xb4,-1,-1,
        0x14,-1,-1,0x6d,0x94,0x9e,0x0,0xd,0x2c,0xb4,-1,-1,0x14,-1,-1,0x6d,0x37,0x7,0x16,0x5,
        0x16,0x7,0x65,0x14,-1,-1,0x94,0x9c,0x0,0x16,0x16,0x7,0x16,0x5,0x14,-1,-1,0x65,0x65,0x37,
        0x7,0x14,-1,-1,0x37,0x5,0xa7,0x0,0xa,0x16,0x5,0x16,0x7,0x65,0x37,0x5,0x2c,0x59,0xb4,-1,
        -1,0x85,0x16,0x7,0x65,0x88,0xb5,-1,-1,0x16,0x5,0x41,0x2a,0xb8,-1,-1,0x20,0x61,0xb5,-1,
        -1,0x20,0xb8,-1,-1,0xa7,0xfe,0x82,
    };
    static_assert(start+sizeof(tail)/sizeof(tail[0])==387);
    for(size_t i=0;i<sizeof(tail)/sizeof(tail[0]);++i)
        if(tail[i]>=0&&tail[i]!=code[start+i])return false;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto cp=[&](int pc){return ru16(code.data()+pc+1);};
    auto number=[&](int pc,int64_t value){
        const int index=cp(pc);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    if(cp(200)!=cp(208)||!adaptive_sleep_field(method,cp(200),"Z",false)||
       !frame_wait_member(cls,cp(212),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_member(cls,cp(216),"java/lang/System","currentTimeMillis","()J")||
       cp(216)!=cp(372)||!frame_wait_member(cls,cp(381),"java/lang/Thread","sleep","(J)V"))return false;
    for(const int pc:{224,229,237,246,377})if(cp(pc)!=cp(220))return false;
    for(const int pc:{242,296,308})if(cp(pc)!=cp(233))return false;
    for(const int pc:{276,288,357,365})if(cp(pc)!=cp(264))return false;
    for(const int pc:{255,268,279,322,333,340})if(!number(pc,10))return false;
    if(!number(299,5)||!number(311,5)||!type_compatible(canvas,cls.name)||
       !frame_wait_canvas_native(VMS_HEAP(g_heap)[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    const auto* period=adaptive_sleep_field(method,cp(233),"J",false);
    const auto* anchor=adaptive_sleep_field(method,cp(220),"J",true);
    const auto* debt=adaptive_sleep_field(method,cp(264),"I",true);
    const auto& fields=VMS_HEAP(g_heap)[canvas].fields;
    if(!period||!anchor||!debt||period==anchor||size_t(period->slot)>=fields.size()||
       size_t(anchor->slot)>=fields.size()||size_t(debt->slot)>=fields.size())return false;
    const auto& p=fields[period->slot];
    const auto& a=fields[anchor->slot];
    const auto& d=fields[debt->slot];
    const auto correction=fr.locals[7].l;
    if(!p.is_long||p.l<60||p.l>120||requested>2*p.l||!a.is_long||a.l<requested||
       d.is_long||d.ref||d.i!=0||
       correction>=0||correction < -p.l||requested+correction<10||requested+correction>p.l)return false;
    const auto now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
    const auto sampled=a.l-requested;
    return now>=sampled&&now-sampled<=10;
}
