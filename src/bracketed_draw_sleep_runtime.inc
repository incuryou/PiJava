static const Field* bracketed_sleep_field(const Class& cls,int cp,const char* desc,bool stat) {
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,type)||(desc?type!=desc:(type.size()<3||type.front()!='L')))return nullptr;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    if(loaded==VMS_CL(g_class_index).end())return nullptr;
    const auto* field=find_field(loaded->second,name,type);
    return field&&field->owner==loaded->second&&field->is_static==stat&&field->slot>=0?field:nullptr;
}

static const Value* bracketed_sleep_static(int owner,int slot) {
    const auto& cls=VMS_CL(g_classes)[owner];
    return cls.init_state==2&&slot>=0&&size_t(slot)<cls.statics.size()?&cls.statics[slot]:nullptr;
}

static bool bracketed_draw_sleep_owns_wake(const JavaThreadContext& t) {
    const auto& s=t.bracketed_draw_sleep;
    return s.waiting&&t.state==ThreadState::Sleeping&&t.wake==s.authored&&t.wake_us==s.wake_us;
}

static void bracketed_draw_sleep_cancel(JavaThreadContext& t) {
    if(bracketed_draw_sleep_owns_wake(t)&&t.wake_us) {
        t.wake_us=0;t.frame_prep.reset();t.sleep_paced=false;
    }
    t.bracketed_draw_sleep={};
}

static bool bracketed_draw_sleep_live(const JavaThreadContext& t,const BracketedDrawSleepReceipt& s) {
    const auto& heap=VMS_HEAP(g_heap);
    const int64_t now=paint_clock_us();
    auto identity=[&](int ref,uint32_t generation){return ref>0&&size_t(ref)<heap.size()&&heap[ref].generation==generation;};
    if(!s.method||!split_sleep_cycle_environment()||VMS_EXEC(g_midlet_resume)||VMS_EXEC(g_lifecycle_busy)||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.interrupt_exception||t.unhandled||thread_interrupted(t.ref)||
       t.auto_fps.verified_gate_seen||t.owned_draws!=s.draws||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       s.epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||now<s.draw_us||now-s.draw_us>120000||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.midlet!=VMS_EXEC(g_midlet)||
       !identity(s.canvas,s.canvas_generation)||!identity(s.actor,s.actor_generation)||!identity(s.lock,s.lock_generation)||
       !identity(s.midlet,s.midlet_generation)||!identity(t.ref,s.worker_generation)||t.frames.size()!=s.depth)return false;
    const auto& fr=t.frames.back();
    if(fr.method!=s.method||fr.locals[0].ref!=s.midlet||fr.locals[4].ref!=s.canvas||fr.locals[8].ref!=s.actor||
       heap[s.midlet].fields[s.stop_slot].i)return false;
    const auto* canvas=bracketed_sleep_static(s.globals,s.canvas_slot);
    const auto* lock=bracketed_sleep_static(s.globals,s.lock_slot);
    const auto* period=bracketed_sleep_static(s.globals,s.period_slot);
    const auto* rate=s.rate_owner>=0?bracketed_sleep_static(s.rate_owner,s.rate_slot):nullptr;
    return canvas&&canvas->ref==s.canvas&&lock&&lock->ref==s.lock&&period&&period->is_long&&period->l==s.post_period&&
        (s.rate_owner<0||(rate&&!rate->ref&&!rate->is_long&&rate->i==12));
}

static void bracketed_draw_sleep_painted(JavaThreadContext& t,int canvas) {
    if(!t.frame_due_us||!split_sleep_cycle_environment()||!VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty())return;
    const auto& fr=t.frames.back();
    const auto* method=fr.method;
    if(!method||method->native||method->flags!=1||method->name!="run"||method->desc!="()V"||fr.pc!=fr.op_pc+3||
       !fr.stack.empty()||fr.locals.size()<13||fr.locals[4].ref!=canvas)return;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[method->class_id];
    if(cls.super_id<0||classes[cls.super_id].name!="javax/microedition/midlet/MIDlet")return;
    const auto catch_sleep=[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception")||
        frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");};
    const auto pattern=recognize_bracketed_draw_sleep(method->code,fr.op_pc,method->handlers,catch_sleep,[&](int cp){
        return !cp||frame_wait_catch_is(cls,cp,"java/lang/Throwable");
    });
    if(!pattern.valid()||size_t(pattern.stamp+1)>=fr.locals.size())return;
    const auto cp=[&](int pc){return frame_wait_operand(*method,pc,method->code[pc]);};
    const auto member=[&](int pc,const char* owner,const char* name,const char* desc){return frame_wait_member(cls,cp(pc),owner,name,desc);};
    const char* cv="javax/microedition/lcdui/Canvas";
    const int pre=pattern.pre;
    const auto& heap=VMS_HEAP(g_heap);
    const int midlet=fr.locals[0].ref, actor=fr.locals[8].ref;
    if(canvas<=0||size_t(canvas)>=heap.size()||midlet<=0||size_t(midlet)>=heap.size()||
       actor<=0||size_t(actor)>=heap.size()||t.ref<=0||size_t(t.ref)>=heap.size()||
       find_method(heap[midlet].cls,"run","()V",true)!=method||
       !member(pre+160,cv,"repaint","()V")||!member(pattern.service(),cv,"serviceRepaints","()V")||
       !frame_wait_canvas_native(heap[canvas].cls,"repaint","()V",cv)||
       !frame_wait_canvas_native(heap[canvas].cls,"serviceRepaints","()V",cv)||
       !member(pre,"java/lang/Thread","sleep","(J)V")||!member(pattern.post(),"java/lang/Thread","sleep","(J)V")||
       !member(pre-(pattern.rate_pc?37:28),"java/lang/System","currentTimeMillis","()J")||
       !member(pre+9,"java/lang/System","currentTimeMillis","()J")||
       !member(pre+173,"java/lang/System","currentTimeMillis","()J"))return;
    const auto* visible=bracketed_sleep_field(cls,cp(pre+157),nullptr,true);
    const auto* lock=bracketed_sleep_field(cls,cp(pattern.enter-5),"Ljava/lang/Object;",true);
    const auto* period=bracketed_sleep_field(cls,cp(pre+181),"J",true);
    const auto* actor_anchor=bracketed_sleep_field(cls,cp(pattern.anchor_pc),"J",false);
    const auto* stop=bracketed_sleep_field(cls,cp(pre+105),"Z",false);
    if(!visible||!lock||!period||!actor_anchor||!stop||cp(pattern.enter+1)!=cp(pre+157)||cp(pre+163)!=cp(pre+157)||
       cp(pre+12)!=cp(pattern.anchor_pc)||visible->owner!=lock->owner||visible->owner!=period->owner||
       !type_compatible(canvas,visible->desc.substr(1,visible->desc.size()-2))||
       !type_compatible(actor,classes[actor_anchor->owner].name)||stop->owner!=method->class_id||
       size_t(actor_anchor->slot)>=heap[actor].fields.size()||size_t(stop->slot)>=heap[midlet].fields.size())return;
    const Field* rate=nullptr;
    if(pattern.rate_pc) {
        const auto* getter=wrapped_wait_method(cls,cp(pattern.rate_pc),nullptr,"()I",false);
        if(!getter||getter->native||getter->flags!=9||getter->code.size()!=4||!getter->handlers.empty()||
           !frame_wait_bytes(*getter,0,{0xb2,-1,-1,0xac}))return;
        rate=bracketed_sleep_field(classes[getter->class_id],frame_wait_operand(*getter,0,0xb2),"I",true);
        if(!rate)return;
    } else {
        const int constant=cp(pre-13);
        if(constant<=0||size_t(constant)>=cls.cp.size()||cls.cp[constant].tag!=5||cls.cp[constant].l!=83||cp(pre-6)!=constant)return;
    }
    const auto* lock_value=bracketed_sleep_static(lock->owner,lock->slot);
    const auto* period_value=bracketed_sleep_static(period->owner,period->slot);
    if(!lock_value||lock_value->ref<=0||size_t(lock_value->ref)>=heap.size()||!period_value||
       !period_value->is_long||period_value->l<1||period_value->l>120)return;
    BracketedDrawSleepReceipt s;
    s.method=method;s.pattern=pattern;s.depth=t.frames.size();s.actor=actor;s.canvas=canvas;s.midlet=midlet;s.lock=lock_value->ref;
    s.canvas_generation=heap[canvas].generation;s.actor_generation=heap[actor].generation;
    s.midlet_generation=heap[midlet].generation;s.worker_generation=heap[t.ref].generation;s.lock_generation=heap[s.lock].generation;
    s.globals=visible->owner;s.canvas_slot=visible->slot;s.lock_slot=lock->slot;s.period_slot=period->slot;
    s.stop_slot=stop->slot;s.actor_slot=actor_anchor->slot;
    if(rate){s.rate_owner=rate->owner;s.rate_slot=rate->slot;}
    s.post_period=period_value->l;s.due_us=t.frame_due_us;s.draw_us=paint_clock_us();s.draws=t.owned_draws;
    s.clock_epoch=VMS_EXEC(g_game_clock).real_us;s.epoch=resver::g_epoch;s.request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(s.request&&s.request!=UINT64_MAX&&bracketed_draw_sleep_live(t,s))t.bracketed_draw_sleep=s;
}

static bool bracketed_draw_sleep_lock(const JavaThreadContext& t,const BracketedDrawSleepReceipt& s) {
    if(s.post_done)return t.frames.back().locals[3].ref==s.lock&&frame_wait_unshared_monitor(s.lock,t)&&
        frame_wait_floor_uncontended(s.lock,t);
    for(const auto& entry:VMS_EXEC(g_monitors))if(entry.second.owner==&t&&entry.second.depth)return false;
    return true;
}

static bool bracketed_draw_sleep_site(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=t.bracketed_draw_sleep;
    if(!s.method)return false;
    if(join||requested<=0||requested>120||s.waiting||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       t.state!=ThreadState::Runnable||!bracketed_draw_sleep_live(t,s)||!bracketed_draw_sleep_lock(t,s))return false;
    const auto& fr=t.frames.back();
    if(fr.op_pc!=(s.post_done?s.pattern.pre:s.pattern.post())||fr.pc!=fr.op_pc+3||!fr.stack.empty())return false;
    if(s.post_done) {
        const auto& stamp=fr.locals[s.pattern.stamp];
        const auto& elapsed=fr.locals[s.pattern.elapsed];
        const auto& anchor=VMS_HEAP(g_heap)[s.actor].fields[s.actor_slot];
        return stamp.is_long&&anchor.is_long&&elapsed.is_long&&anchor.l>0&&stamp.l>=anchor.l&&
            stamp.l-anchor.l==elapsed.l&&elapsed.l<83&&requested==83-elapsed.l&&t.frame_due_us==0&&
            (s.pattern.rate_pc==0||(fr.locals[9].is_long&&fr.locals[9].l==83));
    }
    const auto& remaining=fr.locals[1];
    const auto& elapsed=fr.locals[5];
    if(!remaining.is_long||remaining.l!=requested||elapsed.is_long||elapsed.ref||elapsed.i<0||
       std::max<int64_t>(1,s.post_period-elapsed.i)!=requested||t.frame_due_us!=s.due_us)return false;
    t.frame_prep.arm(s.canvas,16667,fr.method,fr.op_pc);
    t.frame_prep.sleep_draws=t.owned_draws;
    s.due_us=t.frame_prep.wake_deadline(s.due_us,paint_clock_us(),16667);
    t.frame_due_us=0;
    return true;
}

static void bracketed_draw_sleep_commit(JavaThreadContext& t,bool matched) {
    auto& s=t.bracketed_draw_sleep;
    if(!s.method)return;
    if(!matched||t.state!=ThreadState::Sleeping||t.wake_us||!bracketed_draw_sleep_live(t,s)) {
        bracketed_draw_sleep_cancel(t);
        return;
    }
    s.waiting=true;s.authored=t.wake;
    const auto now=paint_clock_us(),due=std::max(now+1000,s.due_us);
    if(due/1000>=s.authored)return;
    t.wake_us=s.wake_us=due;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,due,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)
        wait_trace_emit(t,"retime",s.post_done?"bracketed_pre_draw_sleep":"bracketed_post_draw_sleep",now,0);
}

static void bracketed_draw_sleep_refresh(JavaThreadContext& t) {
    const auto& s=t.bracketed_draw_sleep;
    if(s.waiting&&(!bracketed_draw_sleep_owns_wake(t)||!bracketed_draw_sleep_live(t,s)||!bracketed_draw_sleep_lock(t,s)))
        bracketed_draw_sleep_cancel(t);
}

static int64_t bracketed_draw_sleep_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.bracketed_draw_sleep;
    if(!s.waiting)return 0;
    if(!deadline||!bracketed_draw_sleep_owns_wake(t)||!bracketed_draw_sleep_live(t,s)||!bracketed_draw_sleep_lock(t,s)) {
        bracketed_draw_sleep_cancel(t);
        return 0;
    }
    const int64_t wake=s.wake_us;
    if(wake){VMS_EXEC(g_speed_cut_us)+=s.authored*1000-wake;t.sleep_paced=true;}
    if(s.post_done)s={};
    else {s.post_done=true;s.waiting=false;s.authored=s.wake_us=0;}
    return wake;
}
