#include "sync_sleep_anchor.h"

static bool sync_sleep_private_fields(const Method& run,const Field& first,const Field& second,bool zero_init,
                                      int run_begin=0,int run_end=-1) {
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    for(const auto& m:cls.methods){
        if(&m==&run&&run_end<0)continue;
        for(size_t pc=0;pc<m.code.size();){
            const int size=jvm_op_length(m.code,pc);
            if(size<=0||size_t(size)>m.code.size()-pc)return false;
            const auto op=m.code[pc];
            if(size==3&&op>=0xb2&&op<=0xb5&&(&m!=&run||int(pc)<run_begin||int(pc)>=run_end)){
                const int cp=(int(m.code[pc+1])<<8)|m.code[pc+2];
                std::string owner,name,type;
                if(!pacing_resolve_member(cls,cp,owner,name,type))return false;
                if(type=="J"&&(name==first.name||name==second.name)){
                    // Comparing symbolic names covers duplicate field references.
                    if(owner!=cls.name||m.name!="<init>"||op!=0xb5||
                       (zero_init&&(pc<2||m.code[pc-2]!=0x2a||m.code[pc-1]!=0x09)))return false;
                }
            }
            pc+=size;
        }
    }
    return true;
}

static bool bind_sync_sleep_feedback(const Method& run,SyncSleepFeedbackState& state,int service_pc) {
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    const char* canvas="javax/microedition/lcdui/Canvas";
    auto call=[&](int cp,const char* name){
        const std::string_view n(name);
        if(n=="currentTimeMillis")return frame_wait_member(cls,cp,"java/lang/System",name,"()J");
        if(n=="yield"||n=="sleep")return frame_wait_member(cls,cp,"java/lang/Thread",name,n=="yield"?"()V":"(J)V");
        return (frame_wait_member(cls,cp,cls.name.c_str(),name,"()V")||frame_wait_member(cls,cp,canvas,name,"()V"))&&
            frame_wait_canvas_native(run.class_id,name,"()V",canvas);
    };
    if(service_pc==SyncSleepAnchor::paint_pc){
        const auto p=recognize_sync_sleep_anchor(run.code,run.flags,call,[&](int cp)->int64_t{
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;
        },jvm_op_length,run.handlers,[&](int cp){
            if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
            const auto type=cp_class(cls,cp);
            return type=="java/lang/Exception"||type=="java/lang/InterruptedException"||type=="java/lang/Throwable";
        });
        if(!p.anchor)return false;
        const auto* anchor=adaptive_sleep_field(run,p.anchor,"J",true);
        const auto* elapsed=adaptive_sleep_field(run,p.elapsed,"J",true);
        if(!anchor||!elapsed||anchor->slot==elapsed->slot||
           !sync_sleep_private_fields(run,*anchor,*elapsed,false,96,185))return false;
        state.before=anchor->slot;state.elapsed=elapsed->slot;
        state.nominal_ms=SyncSleepAnchor::period_ms;
        state.service_pc=service_pc;state.sleep_pc=SyncSleepAnchor::sleep_pc;state.publishes_anchor=true;
        return true;
    }
    const auto p=recognize_sync_sleep_feedback(run.code,run.flags,call,run.handlers,[&](int cp){
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
        const auto caught=cp_class(cls,cp);
        return caught=="java/lang/Exception"||caught=="java/lang/InterruptedException";
    });
    if(!p.debt)return false;
    const auto* debt=adaptive_sleep_field(run,p.debt,"J",true);
    const auto* error=adaptive_sleep_field(run,p.error,"J",true);
    const auto* before=adaptive_sleep_field(run,p.before,"J",false);
    const auto* after=adaptive_sleep_field(run,p.after,"J",false);
    const auto* elapsed=adaptive_sleep_field(run,p.elapsed,"J",false);
    const auto* period=adaptive_sleep_field(run,p.period,"I",false);
    const Field* fields[]={debt,error,before,after,elapsed,period};
    for(size_t i=0;i<6;++i){
        if(!fields[i])return false;
        for(size_t j=0;j<i;++j)if(fields[i]->slot==fields[j]->slot)return false;
    }
    if(!sync_sleep_private_fields(run,*debt,*error,true))return false;
    state.debt=debt->slot;state.before=before->slot;state.after=after->slot;
    state.elapsed=elapsed->slot;state.period=period->slot;
    state.service_pc=service_pc;state.sleep_pc=SyncSleepFeedback::sleep_pc;
    return true;
}

static bool sync_sleep_feedback_owner(const JavaThreadContext& t,const Frame& fr,const SyncSleepFeedbackState& s) {
    return s.draw&&s.draw==t.owned_draws&&s.method==fr.method&&t.frames.size()==s.depth&&
        accumulated_sleep_owner(t,fr,s.canvas)&&!t.auto_fps.verified_gate_seen&&
        !thread_interrupted(t.ref)&&VMS_HEAP(g_heap)[s.canvas].generation==s.generation&&
        s.epoch==resver::g_epoch&&s.clock_epoch==VMS_EXEC(g_game_clock).real_us&&
        s.disruptions==VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions&&
        t.fixed_step_paint.method==fr.method&&t.fixed_step_paint.draw==s.draw&&
        t.fixed_step_paint.service_pc==s.service_pc;
}

static void speed_sync_sleep_feedback_drawn(JavaThreadContext& t,int canvas,uint64_t disruptions) {
    auto& s=t.sync_sleep_feedback;
    s.cancel();
    if(t.frames.empty())return;
    const auto& fr=t.frames.back();
    const auto bytes=fr.method->code.size();
    if(!((fr.op_pc==SyncSleepFeedback::paint_pc&&bytes==185)||(fr.op_pc==SyncSleepAnchor::paint_pc&&bytes==276))||
       fr.method->name!="run"||
       fr.method->desc!="()V"||!accumulated_sleep_owner(t,fr,canvas))return;
    if(s.method!=fr.method){
        s={};s.method=fr.method;
        if(!bind_sync_sleep_feedback(*fr.method,s,fr.op_pc))return;
    }
    if(s.service_pc!=fr.op_pc)return;
    const auto& object=VMS_HEAP(g_heap)[canvas];
    if(size_t(s.before)>=object.fields.size()||size_t(s.elapsed)>=object.fields.size())return;
    const auto& anchor=object.fields[s.before];
    if(!anchor.is_long||anchor.l<0)return;
    if(!s.publishes_anchor){
        if(size_t(s.after)>=object.fields.size()||size_t(s.debt)>=object.fields.size()||size_t(s.period)>=object.fields.size())return;
        const auto& period=object.fields[s.period];
        if(period.is_long||period.ref||period.i<17||period.i>120)return;
        s.nominal_ms=period.i;
    }
    s.canvas=canvas;s.depth=t.frames.size();s.generation=object.generation;
    s.draw=t.owned_draws;s.epoch=resver::g_epoch;s.disruptions=disruptions;
    s.clock_epoch=VMS_EXEC(g_game_clock).real_us;s.anchor_ms=anchor.l;
}

static bool sync_sleep_anchor_operands(const Frame& fr,const SyncSleepFeedbackState& s,int64_t requested) {
    const auto& fields=VMS_HEAP(g_heap)[s.canvas].fields;
    const auto& anchor=fields[s.before];
    const auto& elapsed=fields[s.elapsed];
    return fr.locals.size()>=4&&fr.locals[2].is_long&&fr.locals[2].l>=0&&
        anchor.is_long&&anchor.l==s.anchor_ms&&elapsed.is_long&&elapsed.l==fr.locals[2].l-anchor.l&&
        elapsed.l==s.nominal_ms-requested;
}

static void speed_sync_sleep_feedback_begin(JavaThreadContext& t,const Frame* fr,int64_t requested,
                                            int64_t now,int64_t due) {
    auto& s=t.sync_sleep_feedback;
    if(!s.draw)return;
    if(!fr||fr->op_pc!=s.sleep_pc||fr->pc!=s.sleep_pc+3||!fr->stack.empty()||
       !sync_sleep_feedback_owner(t,*fr,s)||due<=now||due-now>=requested*1000){s.cancel();return;}
    const auto& fields=VMS_HEAP(g_heap)[s.canvas].fields;
    const bool operands=s.publishes_anchor?sync_sleep_anchor_operands(*fr,s,requested):
        fields[s.debt].is_long&&fields[s.debt].l==requested;
    if(!operands){s.cancel();return;}
    s.start_us=now;s.due_us=due;s.requested_ms=requested;
}

static void speed_sync_sleep_feedback_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.sync_sleep_feedback;
    if(!s.due_us)return;
    const auto& prep=t.frame_prep;
    if(!deadline||t.state!=ThreadState::Sleeping||t.wake_us!=s.due_us||!t.sleep_paced||
       prep.sleep_draws!=s.draw||prep.sleep_method!=s.method||prep.sleep_pc!=s.sleep_pc){s.cancel();return;}
    const int64_t now=paint_clock_us();
    if(now<s.due_us||now-s.start_us>=s.requested_ms*1000){s.cancel();return;}
    s.waited_us=now-s.start_us;s.due_us=0;
}

static int64_t speed_sync_sleep_feedback_subtract(const Frame& fr,int64_t a,int64_t b,int64_t result) {
    auto& t=current_context();
    auto& s=t.sync_sleep_feedback;
    const bool shortfall=fr.op_pc==SyncSleepFeedback::shortfall_pc;
    const bool operand=s.publishes_anchor?fr.op_pc==SyncSleepAnchor::publish_operand_pc:
        shortfall||fr.op_pc==SyncSleepFeedback::overrun_pc;
    if(!s.waited_us||fr.method!=s.method||!operand)return result;
    const bool owned=sync_sleep_feedback_owner(t,fr,s);
    const int64_t waited_us=s.waited_us;
    const int64_t actual_ms=(waited_us+999)/1000;
    s.cancel();
    if(!owned||paint_clock_us()-s.start_us>120000)return result;
    if(s.publishes_anchor){
        if(a!=SyncSleepAnchor::period_ms||result!=s.requested_ms||b!=a-result||
           !sync_sleep_anchor_operands(fr,s,result))return result;
        const auto& clock=VMS_EXEC(g_game_clock);
        const int64_t wake_ms=clock.value_us(s.start_us+waited_us)/1000;
        const int64_t elapsed=wake_ms-fr.locals[2].l;
        if(elapsed<0||elapsed>=result)return result;
        if(wait_trace_on)log_line("SYNC_SLEEP_ANCHOR requested_ms="+std::to_string(result)+
            " waited_us="+std::to_string(waited_us)+" anchor_addend_ms="+std::to_string(elapsed));
        return elapsed;
    }
    if(actual_ms>=s.requested_ms)return result;
    const auto& fields=VMS_HEAP(g_heap)[s.canvas].fields;
    const auto& before=fields[s.before];
    const auto& after=fields[s.after];
    const auto& elapsed=fields[s.elapsed];
    const auto& period=fields[s.period];
    const auto& debt=fields[s.debt];
    if(!before.is_long||before.l!=s.anchor_ms||!after.is_long||after.l<before.l||!elapsed.is_long||
       elapsed.l!=after.l-before.l||elapsed.l>120||period.is_long||period.ref||period.i!=s.nominal_ms||
       !debt.is_long||debt.l!=s.requested_ms||a!=(shortfall?period.i:elapsed.l)||b!=(shortfall?elapsed.l:period.i))return result;
    const int64_t cut_ms=s.requested_ms-actual_ms;
    if(wait_trace_on)log_line("SYNC_SLEEP_FEEDBACK requested_ms="+std::to_string(s.requested_ms)+
        " waited_us="+std::to_string(waited_us)+" cut_ms="+std::to_string(cut_ms)+
        " elapsed_ms="+std::to_string(elapsed.l));
    return shortfall?result-cut_ms:result+cut_ms;
}
