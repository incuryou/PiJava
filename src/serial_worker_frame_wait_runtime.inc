static bool serial_worker_owns_wake(const JavaThreadContext& t) {
    const auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    return s.phase==SerialWorkerWait::Paced&&s.worker==t.ref&&t.state==ThreadState::Sleeping&&
        t.wake==s.original_ms&&t.wake_us==s.deadline_us&&
        t.ref>0&&size_t(t.ref)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[t.ref].generation==s.worker_generation;
}

static void serial_worker_cancel() {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(s.phase==SerialWorkerWait::Paced) {
        if(auto* t=thread_context(s.worker);t&&serial_worker_owns_wake(*t)) {
            t->wake_us=0;
            g_device_diag.sleeps.retime(t->ref,diag_thread_generation(*t),paint_clock_us(),t->wake,0,runtime_cause::Route::Unpaced);
            if(wait_trace_on&&t->wait_trace.id)wait_trace_emit(*t,"retime","serial_worker_restore",paint_clock_us(),0);
        }
    }
    s={};
}

static int64_t serial_worker_end_wait(JavaThreadContext& t) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(!s.worker||s.worker!=t.ref)return 0;
    const int64_t due=serial_worker_owns_wake(t)?s.deadline_us:0;
    s={};
    return due;
}

static bool serial_worker_environment() {
    return speed_period_us()&&frame_wait_real_clock()&&!g_timer_clock_owner&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!startup_live()&&!VMS_RS(g_paint_depth)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed);
}

static bool serial_worker_frame_at(const Frame& frame,const Method* method,int pc,int receiver) {
    return frame.method==method&&frame.op_pc==pc&&frame.pc==pc+3&&
        !frame.sync_acquired&&!frame.locals.empty()&&frame.locals[0].ref==receiver;
}

static bool serial_worker_frame(const JavaThreadContext& t,const Method* method,int pc,size_t depth=1) {
    return t.ref>0&&size_t(t.ref)<VMS_HEAP(g_heap).size()&&t.frames.size()==depth&&
        serial_worker_frame_at(t.frames.back(),method,pc,t.ref);
}

static bool serial_worker_sleep_frame(const SerialWorkerWait& s,const JavaThreadContext& t) {
    const int site=serial_worker_sleep_site(s.layout);
    if(!s.sleep_helper)return serial_worker_frame(t,s.method,site);
    return serial_worker_frame(t,s.sleep_helper,site,2)&&
        serial_worker_frame_at(t.frames.front(),s.method,serial_worker_helper_call_pc,t.ref);
}

static const Field* serial_worker_field(const Class& cp_class,int cp,int owner,const std::string& desc,bool is_static) {
    std::string c,n,d;
    if(cp<=0||size_t(cp)>=cp_class.cp.size()||cp_class.cp[cp].tag!=9||
       !pacing_resolve_member(cp_class,cp,c,n,d)||c!=VMS_CL(g_classes)[owner].name||d!=desc)return nullptr;
    const auto* f=find_field(owner,n,d);
    return f&&f->owner==owner&&f->is_static==is_static&&!(f->flags&0x0040)&&f->slot>=0?f:nullptr;
}

static void serial_worker_enqueued(int display,int canvas) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(s.phase!=SerialWorkerWait::None)serial_worker_cancel();
    if(!speed_period_us()||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_serial_calls).size()!=1||g_cont.pending_seq.size()!=1)return;
    auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(stack!=&t.frames||stack->empty())return;
    const auto* m=stack->back().method;
    if(!m||(m->code.size()!=76&&m->code.size()!=80&&m->code.size()!=28)||m->name!="run"||m->desc!="()V"||m->native||
       t.ref<=0||size_t(t.ref)>=VMS_HEAP(g_heap).size()||t.state!=ThreadState::Runnable||
       !serial_worker_environment()||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !type_compatible(canvas,"javax/microedition/lcdui/Canvas")||g_cont.pending_seq.back().first==0)return;
    const auto& heap=VMS_HEAP(g_heap);const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[m->class_id];const int canvas_class=heap[canvas].cls;
    if(heap[t.ref].cls!=m->class_id||cls.super_id<0||classes[cls.super_id].name!="java/lang/Thread")return;
    auto caught=[&](int cp) {
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
        const int name=cls.cp[cp].a;
        return name>0&&size_t(name)<cls.cp.size()&&cls.cp[name].tag==1&&cls.cp[name].utf=="java/lang/Exception";
    };
    auto call=[&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);};
    auto pattern=recognize_serial_worker_wait(m->code,m->handlers,caught,call);
    if(!pattern||!serial_worker_frame(t,m,serial_worker_enqueue_site(pattern.layout)))return;
    const bool split=serial_worker_split(pattern.layout);
    if(pattern.layout==SerialWorkerLayout::EnqueueBeforeSleep?(m->flags&0x0039)!=0x0011:
       m->flags!=(split?0x0001:0x0011))return;

    const Method* helper=nullptr;
    if(split) {
        const int cp=pattern.helper;
        std::string owner,name,desc;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
           !pacing_resolve_member(cls,cp,owner,name,desc)||owner!=cls.name||desc!="()V")return;
        helper=find_method(m->class_id,name,desc,false);
        if(!helper||helper->class_id!=m->class_id||helper->native||helper->flags!=0x0002||
           !recognize_serial_worker_sleep_helper(pattern,helper->code,helper->handlers,caught,call))return;
    }
    const bool static_period=serial_worker_static_period(pattern.layout);
    if(static_period&&pattern.layout!=SerialWorkerLayout::EnqueueBeforeSleep&&VMS_EXEC(g_speed_cap)!=60)return;
    const auto* display_field=serial_worker_field(cls,pattern.display,m->class_id,"Ljavax/microedition/lcdui/Display;",false);
    const auto* canvas_field=serial_worker_field(cls,pattern.canvas,m->class_id,"L"+classes[canvas_class].name+";",false);
    const auto* now=serial_worker_field(cls,pattern.now,m->class_id,"J",false);
    const auto* last=serial_worker_field(cls,pattern.last,m->class_id,"J",false);
    const auto* running=serial_worker_field(cls,pattern.running,m->class_id,"Z",false);
    const auto* period=serial_worker_field(cls,pattern.period,canvas_class,"S",static_period);
    if(!display_field||!canvas_field||!now||!last||now==last||!running||!period||classes[canvas_class].init_state!=2)return;
    const auto& fields=heap[t.ref].fields;
    const auto& periods=static_period?classes[canvas_class].statics:heap[canvas].fields;
    if(size_t(std::max({display_field->slot,canvas_field->slot,now->slot,last->slot,running->slot}))>=fields.size()||
       size_t(period->slot)>=periods.size()||fields[display_field->slot].ref!=display||
       fields[canvas_field->slot].ref!=canvas||fields[running->slot].i!=1||periods[period->slot].i!=40)return;
    // The sleep-first layouts reach their next sleep through the proven loop back edge.
    s.phase=SerialWorkerWait::Queued;s.method=m;s.worker=t.ref;s.canvas=canvas;s.cap=speed_period_us();
    s.layout=pattern.layout;s.sleep_helper=helper;
    s.canvas_slot=canvas_field->slot;s.now_slot=now->slot;s.last_slot=last->slot;
    s.period_slot=period->slot;s.running_slot=running->slot;
    s.worker_generation=heap[t.ref].generation;s.canvas_generation=heap[canvas].generation;
    s.epoch=g_cont.epoch;s.resource_epoch=resver::g_epoch;s.clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.enqueue=g_cont.pending_seq.back().first;s.queued_us=g_cont.pending_seq.back().second;
}

static bool serial_worker_live(const SerialWorkerWait& s,const JavaThreadContext& t) {
    const auto& heap=VMS_HEAP(g_heap);
    if(!serial_worker_environment()||s.cap!=speed_period_us()||s.epoch!=g_cont.epoch||
       s.resource_epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       t.ref!=s.worker||!serial_worker_sleep_frame(s,t)||
       t.state!=ThreadState::Sleeping||t.interrupt_exception||thread_interrupted(t.ref)||
       heap[t.ref].generation!=s.worker_generation||heap[t.ref].cls!=s.method->class_id||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.canvas<=0||
       size_t(s.canvas)>=heap.size()||heap[s.canvas].generation!=s.canvas_generation||heap[s.canvas].cls<0)return false;
    const auto& fields=heap[t.ref].fields;
    const auto& canvas_cls=VMS_CL(g_classes)[heap[s.canvas].cls];
    const auto& periods=serial_worker_static_period(s.layout)?canvas_cls.statics:heap[s.canvas].fields;
    return size_t(std::max({s.canvas_slot,s.now_slot,s.last_slot,s.running_slot}))<fields.size()&&
        canvas_cls.init_state==2&&size_t(s.period_slot)<periods.size()&&
        periods[s.period_slot].i==40&&fields[s.canvas_slot].ref==s.canvas&&fields[s.running_slot].i==1;
}

static void serial_worker_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(!s.worker||s.worker!=t.ref)return;
    const int64_t age=paint_clock_us()-s.queued_us;
    if(s.phase!=SerialWorkerWait::Queued||join||requested<1||requested>40||t.wake_us||
       t.wake<=monotonic_ms()||age<0||age>40000||g_cont.pending_seq.size()!=1||
       g_cont.pending_seq.front().first!=s.enqueue||!serial_worker_live(s,t)){serial_worker_cancel();return;}
    const auto& fields=VMS_HEAP(g_heap)[t.ref].fields;
    const auto& now=fields[s.now_slot];const auto& last=fields[s.last_slot];
    if(!now.is_long||!last.is_long||last.l<0||now.l<last.l||now.l-last.l>=40||
       requested!=40-(now.l-last.l)){serial_worker_cancel();return;}
    s.phase=SerialWorkerWait::Sleeping;s.original_ms=t.wake;s.requested_ms=requested;s.now_ms=now.l;s.last_ms=last.l;
}

static bool serial_worker_pending(const SerialWorkerWait& s,const JavaThreadContext& t) {
    if(!serial_worker_live(s,t)||t.wake!=s.original_ms||!VMS_EXEC(g_serial_calls).empty())return false;
    const auto& fields=VMS_HEAP(g_heap)[t.ref].fields;
    return fields[s.now_slot].is_long&&fields[s.now_slot].l==s.now_ms&&
        fields[s.last_slot].is_long&&fields[s.last_slot].l==s.last_ms;
}

static bool serial_worker_instance_callback(const Frame& fr,int cls,SerialWorkerLayout layout) {
    const auto& method=*fr.method;
    const auto& owner=VMS_CL(g_classes)[cls];
    const bool split=layout==SerialWorkerLayout::SleepHelper;
    const int actor_read=split?50:47,actor_receiver=split?57:54,update=split?60:57,repaint=split?66:61;
    const int repeated_clock=split?42:40,last_store=split?45:43;
    if(fr.op_pc!=repaint||fr.pc!=repaint+3||!method.handlers.empty()||
       !serial_worker_instance_callback_shape(method.code,layout))return false;
    auto cp=[&](int pc){return int(method.code[pc+1])<<8|method.code[pc+2];};
    auto actor_call=[&](int pc,const char* desc,std::string& actor) {
        const int member=cp(pc);
        std::string name,type;
        return member>0&&size_t(member)<owner.cp.size()&&owner.cp[member].tag==(split?11:10)&&
            pacing_resolve_member(owner,member,actor,name,type,split)&&type==desc;
    };
    std::string input_actor,update_actor;
    return cp(6)==cp(33)&&cp(13)==cp(last_store)&&cp(22)==cp(repeated_clock)&&
        cp(30)==cp(actor_read)&&cp(30)==cp(actor_receiver)&&
        serial_worker_field(owner,cp(0),cls,"Z",true)&&serial_worker_field(owner,cp(6),cls,"I",true)&&
        serial_worker_field(owner,cp(13),cls,"J",false)&&serial_worker_field(owner,cp(17),cls,"S",false)&&
        frame_wait_member(owner,cp(22),"java/lang/System","currentTimeMillis","()J")&&
        actor_call(36,"(I)V",input_actor)&&actor_call(update,"()V",update_actor)&&input_actor==update_actor&&
        serial_worker_field(owner,cp(30),cls,"L"+update_actor+";",false)&&
        (!split||serial_worker_field(owner,cp(71),cls,"Z",false))&&
        frame_wait_member(owner,cp(repaint),"javax/microedition/lcdui/Canvas","repaint","()V");
}

static bool serial_worker_callback(const Frame& fr,int canvas,SerialWorkerLayout layout) {
    const auto* m=fr.method;
    const int cls=VMS_HEAP(g_heap)[canvas].cls;
    if(!m||m->class_id!=cls||m->name!="run"||m->desc!="()V"||m->native||
       (m->flags&0x0039)!=0x0011||fr.locals.empty()||fr.locals[0].ref!=canvas)return false;
    if(!serial_worker_static_period(layout))return serial_worker_instance_callback(fr,cls,layout);
    const bool padded=layout==SerialWorkerLayout::StaticSleepHelper;
    const int start=serial_worker_callback_tail(m->code,m->handlers,jvm_op_length,padded);
    if(start<0||fr.op_pc!=start+9||fr.pc!=start+12)return false;
    const auto& owner=VMS_CL(g_classes)[cls];
    auto cp=[&](int pc){return int(m->code[pc+1])<<8|m->code[pc+2];};
    auto tag=[&](int index,int kind){return index>0&&size_t(index)<owner.cp.size()&&owner.cp[index].tag==kind;};
    const int update=cp(start+3);
    if(!tag(update,11))return false;
    const auto& member=owner.cp[update];
    if(!tag(member.a,7)||!tag(member.b,12))return false;
    const int interface_name=owner.cp[member.a].a;
    const auto& signature=owner.cp[member.b];
    if(!tag(interface_name,1)||!tag(signature.a,1)||!tag(signature.b,1)||owner.cp[signature.b].utf!="()V"||
       !serial_worker_field(owner,cp(start),cls,"L"+owner.cp[interface_name].utf+";",true))return false;
    constexpr char canvas_owner[]="javax/microedition/lcdui/Canvas";
    if(frame_wait_member(owner,cp(fr.op_pc),canvas_owner,"repaint","()V"))return true;
    // A superclass-qualified repaint reaches this hook only when the actual
    // dispatch resolves to native Canvas.repaint.
    return padded&&owner.super_id>=0&&
        frame_wait_member(owner,cp(fr.op_pc),VMS_CL(g_classes)[owner.super_id].name.c_str(),"repaint","()V")&&
        frame_wait_canvas_native(cls,"repaint","()V",canvas_owner);
}

static void serial_worker_repaint(int canvas) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(s.phase==SerialWorkerWait::None)return;
    const auto* stack=VMS_EXEC(g_active_stack);
    const auto* c=g_cont.running.size()==1?g_cont.running.back():nullptr;
    const auto token=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto* t=thread_context(s.worker);
    auto& main=VMS_EXEC(g_main_thread);
    if(s.phase!=SerialWorkerWait::Sleeping||!c||c->kind!=ContKind::SerialRun||c->phase!=ContPhase::Running||
       c->enqueueSeq!=s.enqueue||c->suiteEpoch!=s.epoch||c->runnableRef!=canvas||canvas!=s.canvas||
       &current_context()!=&main||VMS_EXEC(g_exec_ctx).event_callback_owner!=&main||
       VMS_EXEC(g_can_suspend)||VMS_EXEC(g_run_depth)!=1||!stack||stack->size()!=1||
       VMS_RS(g_repaint)||!token||token==UINT64_MAX||!t||!serial_worker_pending(s,*t)||
       !serial_worker_callback(stack->back(),canvas,s.layout)){serial_worker_cancel();return;}
    s.phase=SerialWorkerWait::Requested;s.repaint=token;s.draws=main.owned_draws;
}

static void serial_worker_callback_done(uint64_t epoch,uint64_t enqueue,bool succeeded) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(s.phase==SerialWorkerWait::None||s.epoch!=epoch||s.enqueue!=enqueue)return;
    if(!succeeded||s.phase!=SerialWorkerWait::Requested){serial_worker_cancel();return;}
    s.phase=SerialWorkerWait::Completed;
}

static uint64_t serial_worker_paint_token(JavaThreadContext* owner,int canvas) {
    const auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    return s.phase==SerialWorkerWait::Completed&&owner==&VMS_EXEC(g_main_thread)&&s.canvas==canvas&&
        s.repaint==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&VMS_EXEC(g_repaint_yield_canvas)==canvas&&
        VMS_EXEC(g_repaint_owner_ref)==owner->ref&&s.draws==owner->owned_draws?s.repaint:0;
}

static void serial_worker_painted(JavaThreadContext* owner,uint64_t token,bool completed) {
    auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(!token||s.phase!=SerialWorkerWait::Completed||token!=s.repaint)return;
    auto* t=thread_context(s.worker);
    const int64_t now=paint_clock_us();
    if(!completed||token!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint)||
       owner!=&VMS_EXEC(g_main_thread)||owner!=VMS_EXEC(g_speed_budget_owner)||owner->owned_draws!=s.draws+1||
       !t||t->wake_us||!serial_worker_pending(s,*t)||t->wake>INT64_MAX/1000||
       owner->frame_due_us<=now||owner->frame_due_us>=t->wake*1000){serial_worker_cancel();return;}
    int64_t cut=0,added=0;
    const int64_t deadline=speed_owned_frame_deadline(owner->frame_due_us,now,s.requested_ms,cut,added);
    if(deadline<=now||deadline>=t->wake*1000){serial_worker_cancel();return;}
    VMS_EXEC(g_speed_cut_us)+=cut;VMS_EXEC(g_speed_add_us)+=added;
    s.deadline_us=deadline;s.phase=SerialWorkerWait::Paced;
    t->wake_us=deadline;owner->frame_due_us=0;
    g_device_diag.sleeps.retime(t->ref,diag_thread_generation(*t),now,t->wake,t->wake_us,runtime_cause::Route::Frame);
    if(wait_trace_on&&t->wait_trace.id) {
        const auto extra=" enqueue="+std::to_string(s.enqueue)+" repaint="+std::to_string(s.repaint)+
            " original_deadline_ms="+std::to_string(s.original_ms)+" paced_deadline_us="+std::to_string(s.deadline_us);
        wait_trace_emit(*t,"retime","serial_worker_frame",now,0,extra.c_str());
    }
}

static void serial_worker_refresh(JavaThreadContext& t) {
    const auto& s=VMS_EXEC(g_exec_ctx).serial_worker_wait;
    if(s.phase==SerialWorkerWait::Paced&&s.worker==t.ref&&
       (!serial_worker_owns_wake(t)||s.repaint!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||!serial_worker_pending(s,t)))
        serial_worker_cancel();
}
