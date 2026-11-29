// Local deadline/elapsed loops keep their original Java comparisons. Only a
// completed owned frame may fund one wait and its logical-clock repayment.
static void speed_local_sleep_cancel(JavaThreadContext& t) {
    auto& s=t.local_sleep_gate;
    if(s.ack_wake_us&&t.state==ThreadState::Sleeping&&t.wake_us==s.ack_wake_us)t.wake_us=0;
    s.cancel();
    if(t.owned_clock_wait.local_anchor>=0)t.owned_clock_wait.reset();
}

// These Canvas workers publish a real clock sample after requesting a
// repaint and poll its 50 ms interval. Some layouts yield in the poll.
static LocalSleepGatePattern published_repaint_pattern(const Method& m) {
    constexpr int cp_byte=-1;
    constexpr int16_t counted_prefix[]={
        0xb2,cp_byte,cp_byte,0x99,0,95,0xb8,cp_byte,cp_byte,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x99,0,11,
        0x2a,0xb7,cp_byte,cp_byte,0x03,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x9a,0,18,0x2a,0xb6,cp_byte,cp_byte,
        0xb2,cp_byte,cp_byte,0x04,0x60,0xb3,cp_byte,cp_byte,0xa7,0,28,
    };
    constexpr int16_t plain_prefix[]={
        0xb2,cp_byte,cp_byte,0x99,0,cp_byte,0xb8,cp_byte,cp_byte,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x99,0,9,
        0xb8,cp_byte,cp_byte,0xa7,0,41,0xb2,cp_byte,cp_byte,0x9a,0,10,0x2a,0xb6,cp_byte,cp_byte,0xa7,0,28,
    };
    constexpr int16_t tail[]={
        0xb2,cp_byte,cp_byte,0x9a,0,22,0xb2,cp_byte,cp_byte,0x10,16,0x9f,0,9,0xb2,cp_byte,cp_byte,0xb3,cp_byte,cp_byte,
        0x10,16,0xb8,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0xb3,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,
        0x65,0x14,cp_byte,cp_byte,0x94,0x9c,0xff,cp_byte,
    };
    constexpr int16_t yield_tail[]={0xb8,cp_byte,cp_byte,0xa7,0xff,0xef,0xb1};
    constexpr int16_t busy_tail[]={0xa7,0xff,0xf2,0xb1};
    const auto& code=m.code;
    if((code.size()!=86&&code.size()!=89&&code.size()!=99)||m.flags!=0x0011||m.name!="run"||m.max_stack!=4||
       m.max_locals!=1||!m.handlers.empty())return {};
    const bool counted=code.size()==99,busy=code.size()==86;
    const int draw=counted?33:31,anchor=counted?72:62,poll=anchor+6,compare=poll+10;
    const auto same=[](int16_t a,uint8_t b){return a==cp_byte||a==b;};
    if(code[5]!=code.size()-4||
       (counted?!std::equal(std::begin(counted_prefix),std::end(counted_prefix),code.begin(),same):
                !std::equal(std::begin(plain_prefix),std::end(plain_prefix),code.begin(),same)))return {};
    if(!std::equal(std::begin(tail),std::end(tail),code.begin()+anchor-25,same)||
       compare+1+pure_wait_detail::s2(code,compare+1)!=0)return {};
    const auto rest=code.begin()+compare+4;
    if(busy?!std::equal(std::begin(busy_tail),std::end(busy_tail),rest,same):
             !std::equal(std::begin(yield_tail),std::end(yield_tail),rest,same))return {};
    const int cid=m.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||!frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto cp=[&](int pc){return pure_wait_detail::u2(code,pc);};
    auto call=[&](int pc,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp(pc),c,n,d);};
    auto own=[&](int pc,const char* type){return wrapped_wait_field(cls,cid,cp(pc),type,true,true);};
    const char* system="java/lang/System";
    for(int pc:{6,anchor,poll})if(!call(pc,system,"currentTimeMillis","()J"))return {};
    const int period=cp(poll+7);
    if(!call(draw,canvas,"repaint","()V")||(!busy&&!call(poll+14,"java/lang/Thread","yield","()V"))||
       period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||cls.cp[period].l!=50)return {};
    const auto* stamp=own(anchor+3,"J");
    const auto* started=own(9,"J");
    const auto* running=own(0,"Z");
    const auto* draw_guard=own(draw-7,"Z");
    const auto* intro=own(12,"Z");
    const auto* other=own(anchor-25,"Z");
    const auto* input=own(anchor-19,"B");
    if(!stamp||stamp->flags!=8||!started||started==stamp||own(poll+3,"J")!=stamp||
       !running||running->flags!=8||!draw_guard||draw_guard->flags!=8||running==draw_guard||
       !intro||!other||!input||own(anchor-11,"B")!=input||!own(anchor-8,"B"))return {};
    const auto* opening=wrapped_wait_method(cls,cp(counted?19:18),nullptr,"()V",false);
    const auto* input_change=wrapped_wait_method(cls,cp(anchor-3),nullptr,"(B)V",false);
    if(!opening||opening->class_id!=cid||opening->native||bool(opening->flags&0x0008)!=!counted||
       !input_change||input_change->class_id!=cid||input_change->native||!(input_change->flags&0x0008))return {};
    if(counted&&(!own(36,"I")||own(36,"I")!=own(41,"I")||own(23,"Z")!=intro))return {};
    LocalSleepGatePattern p;
    p.kind=3;p.start_pc=6;p.repaint_pc=draw;p.anchor_store_pc=anchor+3;p.poll_pc=poll;
    p.poll_begin=poll;p.compare_pc=compare;p.yield_pc=busy?-1:poll+14;p.period_ms=50;
    p.published_anchor_slot=stamp->slot;p.published_run_slot=running->slot;p.published_draw_slot=draw_guard->slot;
    return p;
}

static LocalSleepGatePattern acknowledged_repaint_pattern(const Method& method) {
    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    if(cls.super_id<0||classes[cls.super_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_canvas_native(cid,"repaint","()V","javax/microedition/lcdui/Canvas"))return {};
    return recognize_acknowledged_repaint_gate(method.code,method.flags,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        [&](int cp,std::string_view type){
            const auto* f=wrapped_wait_field(cls,cid,cp,type.data(),true,true);
            return f&&!(f->flags&0x0040)&&f->slot>=0?f->slot+1:0;
        },[&](int cp)->int64_t {
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;
        },method.handlers,[&](int cp){
            return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException")||
                frame_wait_catch_is(cls,cp,"java/lang/Exception");
        });
}

static const LocalSleepGatePattern& local_sleep_pattern(Method& method) {
    if(method.local_sleep_scanned)return method.local_sleep_pattern;
    method.local_sleep_scanned=true;
    if(method.native||method.desc!="()V")return method.local_sleep_pattern;
    if(method.flags==0x0011&&method.name=="run"&&method.code.size()==156&&method.max_locals==3) {
        method.local_sleep_pattern=acknowledged_repaint_pattern(method);
        return method.local_sleep_pattern;
    }
    if(method.flags==0x0011&&(method.code.size()==86||method.code.size()==89||method.code.size()==99)) {
        method.local_sleep_pattern=published_repaint_pattern(method);
        return method.local_sleep_pattern;
    }
    if((method.flags&0x0028)!=0x0020)return method.local_sleep_pattern;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto call=[&](int cp,LocalSleepCall kind){
        if(kind==LocalSleepCall::Clock)return frame_wait_member(cls,cp,"java/lang/System","currentTimeMillis","()J");
        if(kind==LocalSleepCall::Sleep)return frame_wait_member(cls,cp,"java/lang/Thread","sleep","(J)V");
        if(kind==LocalSleepCall::Notify)return frame_wait_member(cls,cp,"java/lang/Object","notifyAll","()V");
        if(kind==LocalSleepCall::Yield)return frame_wait_member(cls,cp,"java/lang/Thread","yield","()V");
        std::string c,n,d;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||!pacing_resolve_member(cls,cp,c,n,d)||d!="()V")return false;
        if(kind==LocalSleepCall::Trace)return n=="printStackTrace"&&(c=="java/lang/Exception"||c=="java/lang/InterruptedException"||c=="java/lang/Throwable");
        if(n!="repaint")return false;
        const auto found=VMS_CL(g_class_index).find(c);
        const auto* m=found==VMS_CL(g_class_index).end()?nullptr:find_method(found->second,n,d,true);
        return m&&m->native&&VMS_CL(g_classes)[m->class_id].name=="javax/microedition/lcdui/Canvas";
    };
    auto field=[&](int cp,const char* desc){
        std::string c,n,d;
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==9&&pacing_resolve_member(cls,cp,c,n,d)&&d==desc;
    };
    auto constant=[&](int cp)->int64_t{return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:-1;};
    auto caught=[&](int cp){
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
        const int name=cls.cp[cp].a;
        if(name<=0||size_t(name)>=cls.cp.size()||cls.cp[name].tag!=1)return false;
        const auto& value=cls.cp[name].utf;
        return value=="java/lang/Exception"||value=="java/lang/InterruptedException";
    };
    if(method.max_locals>=4){
        const auto notified=recognize_notified_sleep_gate(method.code,call,field,constant,method.handlers,caught);
        if(notified.valid()){method.local_sleep_pattern=notified;return method.local_sleep_pattern;}
    }
    for(int pc=0;pc<int(method.code.size());){
        const int length=jvm_op_length(method.code,size_t(pc));if(length<=0||length>int(method.code.size())-pc)break;
        if(method.code[size_t(pc)]==0xb8){
            const auto p=recognize_local_sleep_gate(method.code,pc,jvm_op_length,call,
                [&](int cp){return field(cp,"Z");},constant,method.handlers,caught);
            if(p.valid()&&(!p.yield_deadline()||method.name=="run")){
                if(method.local_sleep_pattern.valid()){method.local_sleep_pattern={};break;}
                if(p.anchor_local+1>=method.max_locals||p.elapsed_local+1>=method.max_locals)break;
                method.local_sleep_pattern=p;
            }
        }
        pc+=length;
    }
    return method.local_sleep_pattern;
}
static bool local_sleep_lock(const JavaThreadContext& t,const Frame& fr,int canvas,bool uncontended=false) {
    if(!fr.sync_acquired||fr.sync_monitor!=canvas||(fr.method->flags&0x0028)!=0x0020)return false;
    bool held=false;
    for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&t&&m.second.depth>0){
        if(m.first!=canvas||m.second.depth!=1||(uncontended&&!m.second.waiters.empty()))return false;
        held=true;
    }
    if(!held||!uncontended)return held;
    // monitorenter contenders are Blocked outside the Object.wait queue.
    auto contends=[&](const JavaThreadContext& peer) {
        return &peer!=&t&&peer.state==ThreadState::Blocked&&peer.monitor==canvas;
    };
    if(contends(VMS_EXEC(g_main_thread)))return false;
    for(const auto& peer:VMS_EXEC(g_threads))if(contends(peer))return false;
    return true;
}
static bool local_sleep_environment(const JavaThreadContext& t,const Frame& fr,const LocalSleepGatePattern& p) {
    const auto& clock=VMS_EXEC(g_game_clock);
    const bool sampled_deadline=p.yield_deadline()||p.published_repaint();
    const bool rate_ok=sampled_deadline?std::isfinite(clock.scale)&&clock.scale>=1.0&&clock.scale<=8.0:clock.scale==1.0;
    // A naturally expired frame can teach the older observer this same
    // static poll. A real draw consumes its pending period while retaining
    // the method and site as evidence.
    const auto& learner=t.auto_fps;
    const bool same_published_gate=p.published_repaint()&&clock.scale==1.0&&learner.gate_method==fr.method&&
        (learner.gate_pc==p.poll_pc||learner.gate_pc==p.first_poll_pc)&&
        (!learner.verified_period_us||learner.verified_period_us==p.period_ms*1000);
    return speed_period_us()&&(!p.yield_60_only||VMS_EXEC(g_speed_cap)==60)&&
        !r4::state.active&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        clock.initialized&&!clock.paused&&rate_ok&&(!learner.verified_gate_seen||same_published_gate)&&
        !owned_clock_timer_conflict(t)&&!t.interrupt_exception&&!thread_interrupted(t.ref);
}
static bool local_repaint_yield_owner(const JavaThreadContext& t,const Frame& fr,int canvas,bool sleeping) {
    const auto& heap=VMS_HEAP(g_heap);
    if(t.state!=(sleeping?ThreadState::Sleeping:ThreadState::Runnable)||t.ref<=0||size_t(t.ref)>=heap.size()||
       !fr.entry_checked||fr.init_class>=0||fr.init_super_pending||t.unhandled||t.service_repaints_deferred||
       t.owned_clock_wait.active||t.sleep_paced||t.frame_sleep_bridge)return false;
    const auto& thread=heap[t.ref];
    const auto base=VMS_CL(g_class_index).find("java/lang/Thread");
    if(base==VMS_CL(g_class_index).end()||thread.cls!=base->second)return false;
    const auto* target=find_field(base->second,"target","Ljava/lang/Runnable;");
    return target&&target->owner==base->second&&!target->is_static&&target->slot>=0&&
        size_t(target->slot)<thread.fields.size()&&thread.fields[target->slot].ref==canvas;
}
static bool local_repaint_yield_owner(const JavaThreadContext& t,const Frame& fr,int canvas) {
    return local_repaint_yield_owner(t,fr,canvas,false);
}
static bool local_sleep_value(const Frame& fr,int slot,int64_t expected) {
    return slot>=0&&size_t(slot+1)<fr.locals.size()&&fr.locals[size_t(slot)].is_long&&fr.locals[size_t(slot)].l==expected;
}
static bool published_repaint_live(const JavaThreadContext& t,const Frame& fr,int canvas,
                                   const LocalSleepGatePattern& p) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const bool sleeping=p.acknowledged_repaint()&&t.state==ThreadState::Sleeping;
    if(!frame_wait_real_clock()||startup_live()||fr.sync_acquired||t.frames.size()!=2||
       !local_repaint_yield_owner(t,fr,canvas,sleeping))return false;
    const auto& parent=t.frames.front();
    if(!parent.method||parent.sync_acquired||parent.method->name!="run"||parent.method->desc!="()V"||
       VMS_CL(g_classes)[parent.method->class_id].name!="java/lang/Thread"||
       parent.locals.empty()||parent.locals[0].ref!=t.ref)return false;
    const auto& object=VMS_HEAP(g_heap)[canvas];
    if(object.cls!=fr.method->class_id)return false;
    const auto& cls=VMS_CL(g_classes)[object.cls];
    if(cls.init_state!=2||!owned_clock_wait_field(object.cls,p.published_draw_slot,false,0))return false;
    if(!p.acknowledged_repaint())return owned_clock_wait_field(object.cls,p.published_run_slot,false,1);
    const int slot=p.published_run_slot;
    return slot>=0&&size_t(slot)<cls.statics.size()&&!cls.statics[slot].is_long&&!cls.statics[slot].ref&&
        cls.statics[slot].i!=13;
}
static bool published_repaint_stamp(const Frame& fr,const LocalSleepGateState& s) {
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    const int slot=s.pattern.published_anchor_slot;
    if(cls.init_state!=2||slot<0||size_t(slot)>=cls.statics.size())return false;
    const auto& stamp=cls.statics[slot];
    return stamp.is_long&&!stamp.ref&&stamp.l==s.anchor;
}
static uint64_t published_repaint_clock_offset(const GameClock& clock) {
    return uint64_t(clock.game_us)-uint64_t(clock.real_us);
}
static bool local_sleep_identity(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.local_sleep_gate;const int64_t now=paint_clock_us(),age=now-s.start_us;
    const auto& clock=VMS_EXEC(g_game_clock);
    const bool yield_deadline=s.pattern.yield_deadline();
    // The legacy learner can reanchor a unit-rate clock between the poll and its yield.
    // An exact repaint receipt can survive only if that mapping is still continuous.
    const bool same_clock=s.pattern.published_repaint()?
        clock.real_us>=s.clock_epoch&&clock.real_us<=now&&published_repaint_clock_offset(clock)==s.published_clock_offset:
        clock.real_us==s.clock_epoch;
    return s.active&&local_sleep_environment(t,fr,s.pattern)&&s.method==fr.method&&fr.local_sleep_cycle==s.cycle&&
        t.frames.size()==s.depth&&!fr.locals.empty()&&fr.locals[0].ref==s.canvas&&s.cap==VMS_EXEC(g_speed_cap)&&
        s.epoch==resver::g_epoch&&same_clock&&s.canvas>0&&
        size_t(s.canvas)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[s.canvas].cls>=0&&
        VMS_HEAP(g_heap)[s.canvas].generation==s.canvas_generation&&s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&
        age>=0&&age<=240000&&(s.pattern.published_repaint()?published_repaint_live(t,fr,s.canvas,s.pattern):
            local_sleep_lock(t,fr,s.canvas,yield_deadline)&&local_sleep_value(fr,s.pattern.anchor_local,s.anchor))&&
        (!yield_deadline||s.pattern.published_repaint()||local_repaint_yield_owner(t,fr,s.canvas))&&
        (s.period_owner<0||owned_clock_wait_field(s.period_owner,s.period_slot,false,s.pattern.period_ms))&&
        (s.stop_owner<0||owned_clock_wait_field(s.stop_owner,s.stop_slot,false,0));
}
static void speed_local_sleep_clock(Frame& fr,int64_t now) {
    const auto& p=local_sleep_pattern(*fr.method);
    const bool published=p.published_repaint();
    const bool publish_sample=published&&fr.op_pc==p.anchor_store_pc-3;
    if(!p.valid()||(fr.op_pc!=p.start_pc&&fr.op_pc!=p.poll_pc&&fr.op_pc!=p.first_poll_pc&&!publish_sample))return;
    auto& t=current_context();auto& s=t.local_sleep_gate;const auto* stack=VMS_EXEC(g_active_stack);
    if(fr.op_pc==p.start_pc){
        speed_local_sleep_cancel(t);s.reset();
        const int canvas=VMS_RS(g_current);
        const bool yield_deadline=p.yield_deadline();
        if(!local_sleep_environment(t,fr,p)||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
           stack!=&t.frames||stack->empty()||!fr.stack.empty()||fr.locals.empty()||canvas<=0||
           size_t(canvas)>=VMS_HEAP(g_heap).size()||fr.locals[0].ref!=canvas||canvas!=VMS_RS(g_shown)||
           !(published?published_repaint_live(t,fr,canvas,p):local_sleep_lock(t,fr,canvas,yield_deadline))||s.cycle==UINT64_MAX||
           (yield_deadline&&(fr.pc!=p.start_pc+3||!local_repaint_yield_owner(t,fr,canvas))))return;
        int64_t period=p.period_ms;
        const Field* period_field=nullptr;
        const Field* stop_field=nullptr;
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        if(p.stop_cp){
            stop_field=pacing_loaded_static_integral(cls,p.stop_cp);
            if(!stop_field||!owned_clock_wait_field(stop_field->owner,stop_field->slot,false,0)||
               (yield_deadline&&(stop_field->owner!=fr.method->class_id||stop_field->desc!="Z")))return;
        }
        if(p.period_cp){
            period_field=pacing_loaded_static_integral(cls,p.period_cp);
            if(!period_field)return;
            const auto& period_class=VMS_CL(g_classes)[period_field->owner];
            const auto& value=period_class.statics[period_field->slot];
            if(period_class.init_state!=2||value.is_long||value.ref)return;
            period=value.i;
        }
        if(period<8||period>120||speed_period_us()>=period*1000||now<0||now>INT64_MAX/1000-period)return;
        // A virtual override is not a native Canvas request certificate.
        const auto* repaint=find_method(VMS_HEAP(g_heap)[canvas].cls,"repaint","()V",true);
        if(!repaint||!repaint->native||VMS_CL(g_classes)[repaint->class_id].name!="javax/microedition/lcdui/Canvas")return;
        if(p.period_cp){
            const auto* notify=find_method(VMS_HEAP(g_heap)[canvas].cls,"notifyAll","()V",true);
            if(!notify||!notify->native||(notify->flags&0x0008)||VMS_CL(g_classes)[notify->class_id].name!="java/lang/Object")return;
        }
        s.method=fr.method;s.pattern=p;s.canvas=canvas;s.cap=VMS_EXEC(g_speed_cap);s.depth=stack->size();
        s.pattern.period_ms=period;
        if(period_field){s.period_owner=period_field->owner;s.period_slot=period_field->slot;}
        if(stop_field){s.stop_owner=stop_field->owner;s.stop_slot=stop_field->slot;}
        s.epoch=resver::g_epoch;s.canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
        s.start_ms=now;s.deadline_ms=now+period;s.anchor=p.kind==1?s.deadline_ms:now;
        const auto& clock=VMS_EXEC(g_game_clock);
        if(published) {
            s.anchor=p.acknowledged_repaint()?now:0;
            if(!p.acknowledged_repaint())s.deadline_ms=0;
            s.published_clock_offset=published_repaint_clock_offset(clock);
        }
        s.start_us=paint_clock_us();s.clock_epoch=clock.real_us;s.draws=t.owned_draws;
        fr.local_sleep_cycle=++s.cycle;s.active=true;
    }else if(s.active){
        if(published) {
            if(stack!=&t.frames||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||!local_sleep_identity(t,fr)||
               fr.pc!=fr.op_pc+3||!fr.stack.empty()||!s.request||
               s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||now<s.start_ms) {
                speed_local_sleep_cancel(t);return;
            }
            if(publish_sample) {
                if(s.deadline_ms||now>INT64_MAX-p.period_ms){speed_local_sleep_cancel(t);return;}
                s.anchor=now;s.deadline_ms=now+p.period_ms;
            } else {
                if(!s.deadline_ms||!published_repaint_stamp(fr,s)||now<s.anchor){speed_local_sleep_cancel(t);return;}
                s.latest_ms=now;s.sampled=now<s.deadline_ms;
            }
            return;
        }
        const bool operands=p.kind==1?fr.stack.size()==1&&fr.stack[0].is_long&&fr.stack[0].l==s.anchor:fr.stack.empty();
        if(stack!=&t.frames||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||!local_sleep_identity(t,fr)||
           !s.request||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||!operands||now<s.start_ms||now>=s.deadline_ms){
            speed_local_sleep_cancel(t);return;
        }
        s.latest_ms=now;s.sampled=true;
    }
}
static void speed_local_sleep_repaint(int canvas) {
    auto& t=current_context();auto& s=t.local_sleep_gate;
    if(!s.active)return;
    const auto* stack=VMS_EXEC(g_active_stack);const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||stack!=&t.frames||stack->empty()||
       stack->back().op_pc!=s.pattern.repaint_pc||!local_sleep_identity(t,stack->back())||
       canvas!=s.canvas||t.owned_draws!=s.draws||serial==UINT64_MAX){speed_local_sleep_cancel(t);return;}
    if(s.pattern.acknowledged_repaint()&&
       (!published_repaint_stamp(stack->back(),s)||
        !owned_clock_wait_field(stack->back().method->class_id,s.pattern.published_ack_slot,false,0))) {
        speed_local_sleep_cancel(t);
        return;
    }
    s.request=serial;
}
static uint64_t speed_local_sleep_paint_token(JavaThreadContext* owner,int canvas) {
    if(!owner)return 0;const auto& s=owner->local_sleep_gate;
    return s.active&&!s.painted&&s.canvas==canvas&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial?s.request:0;
}
static void speed_local_sleep_paint_failed(JavaThreadContext* owner,int canvas,uint64_t token) {
    if(owner&&token&&owner->local_sleep_gate.canvas==canvas&&owner->local_sleep_gate.request==token)speed_local_sleep_cancel(*owner);
}
static bool acknowledged_repaint_sleep(const JavaThreadContext& t) {
    const auto& s=t.local_sleep_gate;
    if(!s.pattern.acknowledged_repaint()||t.state!=ThreadState::Sleeping||t.frames.empty()||!s.painted||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint)||
       t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t)return false;
    const auto& fr=t.frames.back();
    return fr.op_pc==s.pattern.flag_sleep_pc&&fr.pc==fr.op_pc+3&&fr.stack.empty()&&
        local_sleep_identity(t,fr)&&published_repaint_stamp(fr,s)&&
        owned_clock_wait_field(fr.method->class_id,s.pattern.published_ack_slot,false,1);
}

static void speed_acknowledged_repaint_refresh(JavaThreadContext& t) {
    const auto wake=t.local_sleep_gate.ack_wake_us;
    if(wake&&(t.wake_us!=wake||!acknowledged_repaint_sleep(t)))speed_local_sleep_cancel(t);
}

static int64_t speed_acknowledged_repaint_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.local_sleep_gate;
    if(!s.ack_wake_us)return 0;
    if(!deadline||s.ack_wake_us!=t.wake_us||!acknowledged_repaint_sleep(t)) {
        speed_local_sleep_cancel(t);
        return 0;
    }
    const auto wake=s.ack_wake_us;
    s.ack_wake_us=0;
    VMS_EXEC(g_speed_cut_us)+=t.wake*1000-wake;
    return wake;
}

static void speed_local_sleep_painted(JavaThreadContext* owner,int canvas,uint64_t token,bool independent=true) {
    if(!owner||!token)return;auto& s=owner->local_sleep_gate;
    if(s.request!=token||s.canvas!=canvas)return;
    if((s.pattern.published_repaint()&&!independent)||owner->frames.empty()||!local_sleep_identity(*owner,owner->frames.back())||
       token!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint)||
       owner->owned_draws!=s.draws+1||owner->frame_due_us<=0||owner!=VMS_EXEC(g_speed_budget_owner)){
        speed_local_sleep_cancel(*owner);return;
    }
    s.painted=true;
    if(s.pattern.published_repaint())s.paint_due_us=owner->frame_due_us;
    if(!owner->wake_us&&acknowledged_repaint_sleep(*owner)) {
        const int64_t now=paint_clock_us(),wake=std::max(now+1000,s.paint_due_us);
        if(wake/1000>=owner->wake)return;
        owner->wake_us=s.ack_wake_us=wake;
        g_device_diag.sleeps.retime(owner->ref,diag_thread_generation(*owner),now,owner->wake,wake,runtime_cause::Route::Frame);
        if(wait_trace_on&&owner->wait_trace.id)wait_trace_emit(*owner,"retime","acknowledged_repaint",now,0);
    }
}
static bool speed_local_yield_site(const JavaThreadContext& t) {
    const auto& s=t.local_sleep_gate;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!s.active||!s.pattern.yield_deadline()||!s.request||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||stack!=&t.frames||stack->empty()||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth))return false;
    const auto& fr=stack->back();
    return fr.op_pc==s.pattern.yield_pc&&fr.pc==fr.op_pc+3&&fr.stack.empty()&&local_sleep_identity(t,fr);
}
static int64_t speed_local_yield_compare(Frame& fr,int64_t now) {
    auto& owner=current_context();auto& s=owner.local_sleep_gate;
    if(s.pattern.published_repaint()||!s.painted||!s.sampled||s.latest_ms!=now||s.method!=fr.method||fr.op_pc!=s.pattern.poll_pc||
       fr.pc!=fr.op_pc+3||fr.stack.size()!=1||!fr.stack[0].is_long||fr.stack[0].l!=s.deadline_ms||
       VMS_EXEC(g_active_stack)!=&owner.frames||owner.frames.empty()||&owner.frames.back()!=&fr||
       !VMS_EXEC(g_can_suspend)||
       VMS_RS(g_paint_depth)||!local_sleep_identity(owner,fr)||s.request==0||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||owner.owned_draws!=s.draws+1||
       VMS_EXEC(g_speed_budget_owner)!=&owner||VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||
       owner.frame_due_us<=0||paint_clock_us()<owner.frame_due_us)return now;
    // Only the operand consumed by the certified lcmp sees the deadline.
    // The next frame's sample and every other clock reader use real game time.
    const auto deadline=s.deadline_ms;
    owner.frame_due_us=0;
    // An actually shortened poll cycle cannot teach a shared clock rate.
    owner.auto_fps.reset();
    s.cancel();
    if(wait_trace_on)log_line("REPAINT_YIELD_PACE pc="+std::to_string(fr.op_pc)+
        " cap="+std::to_string(VMS_EXEC(g_speed_cap))+" shortened_ms="+std::to_string(deadline-now));
    return deadline;
}
static bool speed_published_repaint_compare(const Frame& fr,int pc,const Value& left,const Value& right) {
    auto& owner=current_context();auto& s=owner.local_sleep_gate;
    const auto& p=s.pattern;
    if(pc!=p.compare_pc||!p.published_repaint()||!s.painted||!s.sampled||!s.deadline_ms||
       !left.is_long||left.ref||!right.is_long||right.ref||right.l!=p.period_ms||
       s.latest_ms<s.anchor||s.latest_ms>=s.deadline_ms||left.l!=s.latest_ms-s.anchor||
       VMS_EXEC(g_active_stack)!=&owner.frames||owner.frames.empty()||&owner.frames.back()!=&fr||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||!local_sleep_identity(owner,fr)||
       !published_repaint_stamp(fr,s)||!s.request||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       owner.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&owner||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas))||VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||
       s.paint_due_us<=0||paint_clock_us()<s.paint_due_us)return false;
    if(p.acknowledged_repaint()) {
        if(!owned_clock_wait_field(fr.method->class_id,p.published_ack_slot,false,1)||
           (owner.frame_due_us&&owner.frame_due_us!=s.paint_due_us))return false;
    } else if(owner.frame_due_us!=s.paint_due_us)return false;
    const bool same_gate_evidence=owner.auto_fps.verified_gate_seen;
    owner.frame_due_us=0;owner.auto_fps.reset();
    if(wait_trace_on)log_line("PUBLISHED_REPAINT_POLL compare_bci="+std::to_string(pc)+
        " clock_bci="+std::to_string(p.poll_pc)+" cap="+std::to_string(s.cap)+
        " request="+std::to_string(s.request)+" shortened_ms="+std::to_string(s.deadline_ms-s.latest_ms)+
        " prior_same_gate="+std::to_string(same_gate_evidence));
    s.cancel();
    return true;
}
static void speed_local_sleep_site(int64_t requested,bool join) {
    auto& t=current_context();const auto& s=t.local_sleep_gate;if(!s.active)return;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(join||!stack||stack!=&t.frames||stack->empty()||!local_sleep_identity(t,stack->back())||
       !((stack->back().op_pc==s.pattern.sleep_pc&&requested==s.pattern.sleep_ms)||
         (stack->back().op_pc==s.pattern.flag_sleep_pc&&requested==s.pattern.flag_sleep_ms)))speed_local_sleep_cancel(t);
}
static int64_t speed_local_sleep_wake_us(int64_t requested) {
    auto& t=current_context();auto& s=t.local_sleep_gate;const auto* stack=VMS_EXEC(g_active_stack);
    if(!s.active||!s.painted||!s.sampled||s.awaiting||!stack||stack!=&t.frames||stack->empty())return 0;
    const auto& fr=stack->back();const auto& p=s.pattern;
    if(fr.op_pc!=p.sleep_pc)return 0; // The separate paint-flag sleep is never retimed here.
    if(!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||!local_sleep_identity(t,fr)||
       fr.pc!=p.sleep_after||!fr.stack.empty()||requested!=p.sleep_ms||!s.request||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||t.owned_draws!=s.draws+1||
       (p.kind==2&&!local_sleep_value(fr,p.elapsed_local,s.latest_ms-s.start_ms))){speed_local_sleep_cancel(t);return 0;}
    auto proof=speed_owned_clock_prepare_impl(s.deadline_ms*1000,false,1);if(!proof.active)return 0;
    proof.origin=fr.method;proof.local_anchor=p.anchor_local;proof.anchor=s.anchor;
    proof.local_elapsed=p.elapsed_local;proof.local_elapsed_value=s.latest_ms-s.start_ms;
    proof.local_depth=s.depth;proof.local_cycle=s.cycle;proof.local_sleep_pc=p.sleep_pc;
    proof.period_owner=s.period_owner;proof.period_slot=s.period_slot;proof.period=p.period_ms;
    const int period=speed_period_us();const int64_t now=paint_clock_us(),due=t.frame_due_us;
    const int64_t remaining=proof.target_us-VMS_EXEC(g_game_clock).value_us(now);
    if(remaining<=0)return 0;
    t.frame_due_us=0;t.sleep_paced=true;t.frame_prep.arm(s.canvas,period,fr.method,fr.op_pc);
    // Delayed paint dispatch must not move this wait beyond the original
    // local deadline. The admitted game clock runs at exactly 1x here.
    const int64_t cap_due=t.frame_prep.wake_deadline(due,now,period);
    const int64_t wait=std::min(remaining,cap_due>now?cap_due-now:int64_t(1000));
    const int64_t wake=speed_owned_frame_deadline(now+wait,now,requested,
        VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    proof.wake_due_us=wake;t.owned_clock_wait=proof;s.awaiting=true;return wake;
}
static bool speed_local_sleep_receipt_valid(const JavaThreadContext& t,const OwnedClockWait& proof) {
    const auto& s=t.local_sleep_gate;
    if(!s.active||!s.awaiting||!s.painted||s.cycle!=proof.local_cycle||proof.canvas_lock_depth!=1||
       t.state!=ThreadState::Runnable||t.frames.size()!=proof.local_depth||t.frames.empty()||VMS_RS(g_repaint)||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)return false;
    const auto& fr=t.frames.back();
    return local_sleep_identity(t,fr)&&fr.method==proof.origin&&fr.op_pc==proof.local_sleep_pc&&
        fr.pc==proof.local_sleep_pc+3&&fr.stack.empty()&&s.deadline_ms*1000==proof.target_us&&
        local_sleep_value(fr,proof.local_anchor,proof.anchor)&&
        (proof.local_elapsed<0||local_sleep_value(fr,proof.local_elapsed,proof.local_elapsed_value));
}
