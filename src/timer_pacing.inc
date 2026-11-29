#include "stateful_timer_repaint.h"

// Timer frames have their own evidence. Never certify them into auto_fps:
// its verified gate belongs to the existing clock-polling classifier.
// Timers read private fields owned by TimerTask even when an application
// subclass declares a field with the same name and descriptor.
static const Field* timer_task_declared_field(const char* name,const char* desc) {
    const auto cls=VMS_CL(g_class_index).find("java/util/TimerTask");
    if(cls==VMS_CL(g_class_index).end())return nullptr;
    const Field* f=find_field(cls->second,name,desc);
    return f&&f->owner==cls->second?f:nullptr;
}
static bool timer_field_long(int ref,const char* name,int64_t& value,bool declared_task=false) {
    if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;
    const auto& o=VMS_HEAP(g_heap)[ref];if(o.cls<0||o.is_array)return false;
    const Field* f=declared_task?timer_task_declared_field(name,"J"):find_field(o.cls,name,"J");
    if(!f||f->slot<0||size_t(f->slot)>=o.fields.size())return false;
    value=as_long(o.fields[size_t(f->slot)]);return true;
}
static bool timer_drawing_task(const JavaThreadContext& t,TimerFrameTask& out,bool declared_task=false) {
    if(!VMS_CL(g_class_index).count("java/util/TimerQueue"))return false;
    auto inspect=[&](const std::vector<Frame>& frames) {
        for(size_t i=1;i<frames.size();++i) {
            const auto& parent=frames[i-1];const auto& task=frames[i];
            if(!parent.method||!task.method||parent.locals.empty()||task.locals.empty()||
               parent.method->name!="run"||parent.method->desc!="()V"||
               VMS_CL(g_classes)[parent.method->class_id].name!="java/util/TimerQueue"||
               task.method->name!="run"||task.method->desc!="()V")continue;
            const int q=parent.locals[0].ref,r=task.locals[0].ref;
            if(q<=0||r<=0||size_t(q)>=VMS_HEAP(g_heap).size()||size_t(r)>=VMS_HEAP(g_heap).size()||
               !type_compatible(r,"java/util/TimerTask"))continue;
            int64_t period=0,scheduled=0;
            if(!timer_field_long(r,"period",period,declared_task)||!timer_field_long(r,"scheduledTime",scheduled,declared_task)||period==INT64_MIN)return false;
            out={q,r,VMS_HEAP(g_heap)[q].generation,VMS_HEAP(g_heap)[r].generation,period<0?-period:period,scheduled};return true;
        }
        return false;
    };
    if(inspect(t.frames))return true;
    for(const auto& root:VMS_HEAP(g_root_stacks))if(root.second==&t&&root.first&&root.first!=&t.frames&&inspect(*root.first))return true;
    return false;
}
static bool timer_counter_current(const JavaThreadContext& t);
static void timer_counter_retime(JavaThreadContext& t);
static void speed_timer_release(JavaThreadContext& t) {
    t.timer.slept_prefix={};
    if(t.timer.coalesced_original_wake_ms&&t.state==ThreadState::Waiting&&
       t.wake_us==t.timer.coalesced_wake_us&&t.monitor==t.timer.draw.queue) {
        t.wake=t.timer.coalesced_original_wake_ms;
        t.wake_us=0;
    }
    t.timer.coalesced_original_wake_ms=t.timer.coalesced_wake_us=0;
    if(t.timer.notified.paced)t.timer.notified={};
    t.timer.clear_proof();
    if(g_timer_clock_owner==&t) {
        VMS_EXEC(g_game_clock).rate(paint_clock_us(),1.0);g_timer_clock_owner=nullptr;
        if(t.timer.counter.loop)timer_counter_retime(t);
    }
    t.timer.counter={};
}
static void speed_timer_block(JavaThreadContext& t) {
    TimerFrameTask call;
    if(timer_drawing_task(t,call)){t.timer.enter(call);t.timer.blocked=true;}
    speed_timer_release(t);
}
static void speed_timer_expire_clock() {
    if(!g_timer_clock_owner)return;
    JavaThreadContext* live=g_timer_clock_owner==&VMS_EXEC(g_main_thread)?g_timer_clock_owner:nullptr;
    if(!live)for(auto& t:VMS_EXEC(g_threads))if(&t==g_timer_clock_owner){live=&t;break;}
    if(!live) {g_timer_clock_owner=nullptr;VMS_EXEC(g_game_clock).rate(paint_clock_us(),1.0);return;}
    if(live->state==ThreadState::Blocked||live->state==ThreadState::Joining||live->state==ThreadState::Terminated||
       (live->timer.counter.loop&&!timer_counter_current(*live))||
       paint_clock_us()-live->timer.draw_us>std::max<int64_t>(120000,int64_t(speed_period_us())*4))speed_timer_release(*live);
}
static bool timer_task_queued(const TimerFrameTask& task,int64_t& next_due,bool sole=false) {
    if(task.queue<=0||task.task<=0||size_t(task.queue)>=VMS_HEAP(g_heap).size()||size_t(task.task)>=VMS_HEAP(g_heap).size())return false;
    const auto& q=VMS_HEAP(g_heap)[task.queue];const auto& tk=VMS_HEAP(g_heap)[task.task];
    if(q.generation!=task.queue_generation||tk.generation!=task.task_generation||q.cls<0||tk.cls<0||q.is_array||tk.is_array||
       VMS_CL(g_classes)[q.cls].name!="java/util/TimerQueue")return false;
    const Field* tasks=find_field(q.cls,"tasks","[Ljava/util/TimerTask;");const Field* count=find_field(q.cls,"count","I");
    const Field* cancelled=sole?timer_task_declared_field("cancelled","Z"):find_field(tk.cls,"cancelled","Z");
    if(!tasks||!count||!cancelled||tasks->slot<0||count->slot<0||cancelled->slot<0||
       size_t(tasks->slot)>=q.fields.size()||size_t(count->slot)>=q.fields.size()||
       size_t(cancelled->slot)>=tk.fields.size()||tk.fields[size_t(cancelled->slot)].i)return false;
    int64_t period=0;if(!timer_field_long(task.task,"period",period,sole)||period==INT64_MIN||
        (period<0?-period:period)!=task.period_ms||task.period_ms<8||task.period_ms>120)return false;
    const int ar=q.fields[size_t(tasks->slot)].ref,n=q.fields[size_t(count->slot)].i;
    if(ar<=0||size_t(ar)>=VMS_HEAP(g_heap).size()||n<=0||(sole&&n!=1)||size_t(n)>VMS_HEAP(g_heap)[ar].elems.size())return false;
    bool found=false;for(int i=0;i<n;++i)if(VMS_HEAP(g_heap)[ar].elems.get(size_t(i)).ref==task.task)found=true;
    return found&&timer_field_long(VMS_HEAP(g_heap)[ar].elems.get(0).ref,"nextTime",next_due,sole);
}
static bool async_timer_visible(const TimerFrameTask& task) {
    return task.async_canvas>0&&task.async_canvas==VMS_RS(g_current)&&task.async_canvas==VMS_RS(g_shown)&&
        size_t(task.async_canvas)<VMS_HEAP(g_heap).size()&&
        VMS_HEAP(g_heap)[task.async_canvas].generation==task.canvas_generation;
}
static bool timer_canvas_uncovered(const TimerFrameTask& task) {
    if(task.canvas_scene_clear_slots.front()<0)return true;
    if(VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236))return false;
    const auto& fields=VMS_HEAP(g_heap)[task.async_canvas].fields;
    const auto check=[&](int slot,int value) {
        return slot<0||(size_t(slot)<fields.size()&&!fields[slot].is_long&&
            !fields[slot].ref&&fields[slot].i==value);
    };
    int64_t period=0;
    return std::all_of(task.canvas_scene_clear_slots.begin(),task.canvas_scene_clear_slots.end(),
                      [&](int slot){return check(slot,0);})&&check(task.canvas_scene_ready_slot,1)&&
        timer_field_long(task.task,"period",period,true)&&period==-task.period_ms;
}
static bool timer_replacement_environment(int canvas) {
    return VMS_EXEC(g_speed_cap)==60&&!r4::state.active&&!startup_live()&&
        VMS_EXEC(g_game_clock).scale==1.0&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown);
}

static bool timer_replacement_live(const TimerReplacement& proof) {
    const auto& active=proof.active;
    const auto& heap=VMS_HEAP(g_heap);
    if(!timer_replacement_environment(active.async_canvas)||!async_timer_visible(active)||
       active.queue<=0||proof.task<=0||size_t(active.queue)>=heap.size()||size_t(proof.task)>=heap.size())
        return false;
    const auto& queue=heap[active.queue];
    const auto& task=heap[proof.task];
    if(queue.generation!=active.queue_generation||task.generation!=proof.task_generation||
       queue.cls<0||task.cls<0||queue.is_array||task.is_array)return false;
    auto read=[](const Obj& object,const Field* field) {
        return field&&field->slot>=0&&size_t(field->slot)<object.fields.size()?object.fields[field->slot]:Value{};
    };
    const auto tasks=read(queue,find_field(queue.cls,"tasks","[Ljava/util/TimerTask;")).ref;
    if(read(queue,find_field(queue.cls,"closed","Z")).i||
       read(queue,find_field(queue.cls,"count","I")).i!=1||
       tasks<=0||size_t(tasks)>=heap.size()||heap[tasks].elems.empty()||heap[tasks].elems.get(0).ref!=proof.task||
       read(task,timer_task_declared_field("state","I")).i!=1||
       read(task,timer_task_declared_field("cancelled","Z")).i||
       proof.canvas_slot<0||size_t(proof.canvas_slot)>=task.fields.size()||
       task.fields[proof.canvas_slot].ref!=active.async_canvas)return false;
    int64_t nominal=0,period=0;
    return timer_field_long(proof.task,"nextTime",nominal,true)&&nominal==proof.original_ms&&
        timer_field_long(proof.task,"period",period,true)&&period==0;
}

// Observe the actual successor offered to TimerQueue.add from a one-shot
// callback forwarding run() directly to the active Canvas. Queue insertion
// and the subsequent repaint both have to succeed before this receipt is used.
static void speed_timer_replacement_add(const std::vector<Frame>& stack,const Method& method,int queue,int task) {
    const auto& classes=VMS_CL(g_classes);
    if(g_timer_clock_owner&&g_timer_clock_owner->timer.draw.fixed_rate_delegate&&
       (g_timer_clock_owner->timer.draw.queue!=queue||g_timer_clock_owner->timer.draw.task!=task)&&
       classes[method.class_id].name=="java/util/TimerQueue")
        speed_timer_release(*g_timer_clock_owner);
    auto& t=current_context();
    if(stack.size()<5||&stack!=&t.frames||classes[method.class_id].name!="java/util/TimerQueue")return;
    const auto& enqueue=stack[stack.size()-1];
    const auto& schedule=stack[stack.size()-2];
    const auto& canvas_run=stack[stack.size()-3];
    const auto& wrapper=stack[stack.size()-4];
    const auto& queue_run=stack[stack.size()-5];
    if(enqueue.method->name!="enqueue"||enqueue.method->desc!="(Ljava/util/TimerTask;JJ)V"||
       schedule.method->name!="schedule"||schedule.method->desc!="(Ljava/util/TimerTask;J)V"||
       schedule.locals.size()<3||!schedule.locals[2].is_long||schedule.locals[2].l<17||schedule.locals[2].l>120||
       classes[enqueue.method->class_id].name!="java/util/Timer"||schedule.method->class_id!=enqueue.method->class_id||
       canvas_run.method->name!="run"||canvas_run.method->desc!="()V"||canvas_run.locals.empty()||
       queue_run.method->class_id!=method.class_id||queue_run.op_pc!=289||
       wrapper.op_pc!=4||wrapper.pc!=7||wrapper.locals.empty())return;
    const auto& code=wrapper.method->code;
    if(code.size()!=8||code[0]!=0x2a||code[1]!=0xb4||code[4]!=0xb6||code[7]!=0xb1||
       (wrapper.method->flags&0x0028)||!wrapper.method->handlers.empty())return;
    const int canvas=canvas_run.locals[0].ref;
    if(!timer_replacement_environment(canvas))return;
    TimerFrameTask active;
    const auto& heap=VMS_HEAP(g_heap);
    if(!timer_drawing_task(t,active,true)||active.period_ms||active.queue!=queue||
       active.task!=wrapper.locals[0].ref||task<=0||task==active.task||size_t(task)>=heap.size()||
       heap[task].cls!=wrapper.method->class_id||heap[active.task].cls!=heap[task].cls||
       size_t(canvas)>=heap.size()||heap[canvas].cls!=canvas_run.method->class_id)return;
    const auto& cls=classes[wrapper.method->class_id];
    std::string owner,name,desc;
    const int cp=(int(code[2])<<8)|code[3];
    if(!pacing_resolve_member(cls,cp,owner,name,desc)||owner!=cls.name||
       desc!="L"+classes[canvas_run.method->class_id].name+";")return;
    const auto* field=find_field(wrapper.method->class_id,name,desc);
    int64_t due=0;
    const auto now=game_current_ms();
    if(!field||field->owner!=wrapper.method->class_id||field->is_static||field->slot<0||
       size_t(field->slot)>=heap[task].fields.size()||size_t(field->slot)>=heap[active.task].fields.size()||
       heap[task].fields[field->slot].ref!=canvas||heap[active.task].fields[field->slot].ref!=canvas||
       !timer_field_long(task,"nextTime",due,true)||due<now||due-now<17||due-now>120)return;
    active.async_canvas=canvas;
    active.canvas_generation=heap[canvas].generation;
    active.replacement=true;
    t.timer.replacement={active,task,field->slot,heap[task].generation,due,0,0,t.owned_draws};
}

static bool timer_replacement_queue_frame(const Frame& fr,const TimerReplacement& proof,int pc) {
    return fr.method&&fr.op_pc==pc&&fr.method->name=="run"&&fr.method->desc=="()V"&&
        fr.method->code.size()==332&&VMS_CL(g_classes)[fr.method->class_id].name=="java/util/TimerQueue"&&
        fr.locals.size()>5&&fr.locals[0].ref==proof.active.queue&&fr.locals[3].ref==proof.task;
}

static bool speed_timer_replacement_compare(JavaThreadContext& t,const Frame& fr,int64_t& now) {
    speed_sync_clock();
    auto& proof=t.timer.replacement;
    const int64_t host=paint_clock_us();
    if(!timer_replacement_queue_frame(fr,proof,fr.op_pc)||t.owned_draws!=proof.drawn||
       host-proof.ready_us>120000||!timer_replacement_live(proof))return false;
    // Read the clock for this queue without training the Canvas poll learner.
    now=VMS_EXEC(g_game_clock).value_us(host)/1000;
    if(fr.op_pc==248||host<proof.ready_us)return true;
    const auto due=proof.original_ms;
    proof={};
    // For a single one-shot head, TimerQueue's first clock sample only decides
    // eligibility; the scheduled timestamp remains the unmodified nextTime.
    if(wait_trace_on&&due>now)log_line("TIMER_REPLACEMENT_DISPATCH lead_ms="+std::to_string(due-now));
    now=std::max(now,due);
    return true;
}

static bool timer_scene_current(const TimerFrameTask& task) {
    if(task.scene_guards.front().slot<0)return true;
    if(VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236))return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    for(const auto& guard:task.scene_guards) {
        if(guard.slot<0)break;
        if(guard.cls<0||size_t(guard.cls)>=classes.size())return false;
        const auto& cls=classes[guard.cls];
        if(guard.ref>0) {
            if(size_t(guard.ref)>=heap.size())return false;
            const auto& obj=heap[guard.ref];
            if(obj.cls!=guard.cls||obj.generation!=guard.generation||obj.is_array||
               size_t(guard.slot)>=obj.fields.size())return false;
        } else if(cls.init_state!=2||size_t(guard.slot)>=cls.statics.size())return false;
        const auto& field=guard.ref?heap[guard.ref].fields[guard.slot]:cls.statics[guard.slot];
        if(field.is_long||(guard.reference?field.ref!=guard.value:field.ref||field.i!=guard.value))return false;
    }
    int64_t period=0;
    if(!timer_field_long(task.task,"period",period,true))return false;
    if(!task.fixed_rate_delegate)return period==-task.period_ms;
    int64_t scheduled=0,next=0;
    return !startup_live()&&period==task.period_ms&&task.scheduled_ms>0&&
        timer_field_long(task.task,"scheduledTime",scheduled,true)&&
        scheduled>=task.scheduled_ms&&
        (scheduled==task.scheduled_ms||scheduled-task.scheduled_ms==period)&&
        scheduled<=INT64_MAX-period&&timer_field_long(task.task,"nextTime",next,true)&&
        next==scheduled+period;
}
// Called after timer_task_queued has verified the timer and task generations.
static bool async_timer_midlet_current(const TimerFrameTask& task) {
    if(!task.async_midlet)return true;
    const auto& heap=VMS_HEAP(g_heap);
    if(task.async_midlet!=VMS_EXEC(g_midlet)||size_t(task.async_midlet)>=heap.size()||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236))return false;
    const auto& midlet=heap[task.async_midlet];
    const auto& tick=heap[task.task];
    auto refers_to=[](const Obj& object,int slot,int ref) {
        return slot>=0&&size_t(slot)<object.fields.size()&&!object.fields[slot].is_long&&
            object.fields[slot].ref==ref;
    };
    const bool update=task.update_mode_slot>=0;
    auto integral=[](const Obj& object,int slot,int expected) {
        return slot>=0&&size_t(slot)<object.fields.size()&&!object.fields[slot].is_long&&
            !object.fields[slot].ref&&object.fields[slot].i==expected;
    };
    if(update&&task.delegated_slots[0]<0&&(!speed_period_us()||!async_timer_visible(task)||
       !integral(tick,task.update_mode_slot,1)||!integral(heap[task.async_canvas],task.canvas_pause_slot,0)))return false;
    const auto* period=timer_task_declared_field("period","J");
    const bool delegated=task.delegated_slots[0]>=0;
    const bool singleton=task.delegated_singleton_slot>=0;
    if(delegated) {
        if(speed_period_us()!=16667||!async_timer_visible(task))return false;
        const auto& canvas=heap[task.async_canvas];
        for(size_t i=0;i<task.delegated_slots.size();++i) {
            const int slot=task.delegated_slots[i];
            if(slot>=0&&!integral(canvas,slot,(task.delegated_active_mask>>i)&1))return false;
        }
        if(singleton) {
            const auto& statics=VMS_CL(g_classes)[midlet.cls].statics;
            if(size_t(task.delegated_singleton_slot)>=statics.size()||
               statics[task.delegated_singleton_slot].ref!=task.async_midlet||
               !refers_to(tick,task.delegated_current_slot,task.async_canvas))return false;
        } else if(!integral(tick,task.update_mode_slot,1))return false;
    }
    return midlet.generation==task.midlet_generation&&
        (singleton||refers_to(tick,task.task_midlet_slot,task.async_midlet))&&
        refers_to(midlet,task.midlet_canvas_slot,task.async_canvas)&&
        period&&!period->is_static&&period->slot>=0&&size_t(period->slot)<tick.fields.size()&&
        tick.fields[period->slot].is_long&&tick.fields[period->slot].l==(update||delegated?-60:-100);
}
static bool timer_dispatched_current(const TimerFrameTask&);
static bool timer_canvas_task_current(const TimerFrameTask&);

static bool timer_queue_idle(const JavaThreadContext& peer,int queue) {
    if(peer.state!=ThreadState::Waiting||peer.monitor!=queue||peer.wake||peer.wake_us||
       !peer.reacquire||peer.restore_depth!=1||peer.frames.size()!=3)return false;
    const auto& run=peer.frames[1];
    const auto& wait=peer.frames[2];
    const auto& obj=VMS_HEAP(g_heap)[queue];
    if(!run.method||run.method->class_id!=obj.cls||run.method->name!="run"||run.method->desc!="()V"||
       run.op_pc!=21||run.pc!=24||run.locals.empty()||run.locals[0].ref!=queue||
       !wait.method||wait.method->name!="wait"||wait.method->desc!="()V"||
       VMS_CL(g_classes)[wait.method->class_id].name!="java/lang/Object"||
       wait.locals.empty()||wait.locals[0].ref!=queue)return false;
    const auto* count=find_field(obj.cls,"count","I");
    const auto* closed=find_field(obj.cls,"closed","Z");
    return count&&closed&&count->owner==obj.cls&&closed->owner==obj.cls&&
        size_t(count->slot)<obj.fields.size()&&size_t(closed->slot)<obj.fields.size()&&
        !obj.fields[count->slot].i&&!obj.fields[closed->slot].i;
}

// Java time is shared. Only the fixed-rate delegate also certifies an empty
// peer's indefinite wait and releases the clock before that queue acquires work.
static bool async_timer_isolated(const TimerFrameTask& task,const JavaThreadContext& owner) {
    int64_t due=0;
    if(!async_timer_visible(task)||!timer_task_queued(task,due,true)||
       !async_timer_midlet_current(task)||!timer_canvas_uncovered(task)||!timer_dispatched_current(task)||!timer_scene_current(task)||
       (task.canvas_task.bound()&&!timer_canvas_task_current(task)))return false;
    if(task.coalesced_canvas) {
        const auto& heap=VMS_HEAP(g_heap);
        if(size_t(task.coalesced_canvas)>=heap.size()||
           heap[task.coalesced_canvas].generation!=task.coalesced_generation)return false;
    }
    for(const auto& t:VMS_EXEC(g_threads)) {
        if(&t==&owner||t.state==ThreadState::Terminated||t.ref<=0)continue;
        const int target=thread_field(t.ref,"target","Ljava/lang/Runnable;").ref;
        if(target>0&&size_t(target)<VMS_HEAP(g_heap).size()&&
           VMS_HEAP(g_heap)[target].cls==VMS_HEAP(g_heap)[task.queue].cls&&
           (!task.fixed_rate_delegate||target==task.queue||!timer_queue_idle(t,target)))return false;
    }
    return true;
}

// A fixed-delay task can start with an already frame-owned sleep and finish
// by submitting and servicing the same visible Canvas. Bind the sleep to the
// actual queue invocation and recheck the active scene at paint and dispatch.
static bool timer_bind_prefix_sleep(JavaThreadContext& t,int64_t duration,TimerFrameTask& out) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(VMS_EXEC(g_speed_cap)!=60||r4::state.active||startup_live()||!t.frame_due_us||
       duration<17||duration>120||stack!=&t.frames||stack->size()<2)return false;
    const auto& frame=stack->back();
    const auto* method=frame.method;
    if(!method||frame.op_pc!=20||frame.pc!=23||frame.locals.empty()||
       method->name!="run"||method->desc!="()V"||(method->flags&0x0028))return false;
    const auto& code=method->code;
    if(code.size()!=8523)return false;
    constexpr int16_t start[]={0x2a,0xb4,-1,-1,0xb4,-1,-1,0x04,0xa0,0,4,0xb1,
        0x2a,0xb4,-1,-1,0xb4,-1,-1,0x85,0xb8,-1,-1,0x2a,0xb4,-1,-1,0xb4,-1,-1,0x9a,0,39};
    constexpr int16_t scene[]={0x2a,0xb4,-1,-1,0xb4,-1,-1,0x10,-1,0x9f,-1,-1};
    constexpr int16_t tail[]={0x2a,0xb4,-1,-1,0xb6,-1,-1,0x2a,0xb4,-1,-1,0xb6,-1,-1,
        0x2a,0xb4,-1,-1,0xb4,-1,-1,0x06,0xa0,0,11,0x2a,0xb4,-1,-1,0x04,0xb5,-1,-1,0xb1};
    const auto match=[&](size_t pc,const auto& pattern) {
        return std::equal(std::begin(pattern),std::end(pattern),code.begin()+pc,
            [](int16_t expected,uint8_t byte){return expected<0||expected==byte;});
    };
    const auto tail_pc=code.size()-std::size(tail);
    if(!match(0,start)||!match(303,scene)||!match(tail_pc,tail))return false;
    const auto cp=[&](size_t pc){return (int(code[pc+1])<<8)|code[pc+2];};
    if(cp(1)!=cp(13)||cp(1)!=cp(24)||cp(1)!=cp(304)||cp(1)!=cp(tail_pc+1)||
       cp(1)!=cp(tail_pc+8)||cp(1)!=cp(tail_pc+15)||cp(1)!=cp(tail_pc+26))return false;
    if(!timer_drawing_task(t,out,true)||out.task!=frame.locals[0].ref||out.period_ms!=70)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const int canvas=VMS_RS(g_current),task_class=heap[out.task].cls;
    if(canvas<=0||size_t(canvas)>=heap.size()||task_class!=method->class_id||
       (!timer_replacement_environment(canvas)&&g_timer_clock_owner!=&t))return false;
    const int canvas_class=heap[canvas].cls;
    if(canvas_class<0)return false;
    const auto field=[&](size_t pc,int declaring,const std::string& type) {
        std::string owner,name,desc;
        if(!pacing_resolve_member(classes[task_class],cp(pc),owner,name,desc)||
           owner!=classes[declaring].name||desc!=type)return static_cast<const Field*>(nullptr);
        const auto* f=find_field(declaring,name,desc);
        return f&&f->owner==declaring&&!f->is_static&&f->slot>=0&&!(f->flags&0x0040)?f:nullptr;
    };
    const auto method_is=[&](size_t pc,const char* expected_owner,const char* expected_name,const char* expected_desc) {
        std::string owner,name,desc;
        return pacing_resolve_member(classes[task_class],cp(pc),owner,name,desc)&&
            owner==expected_owner&&name==expected_name&&desc==expected_desc;
    };
    const auto* receiver=field(1,task_class,"L"+classes[canvas_class].name+";");
    const auto* pause=field(4,canvas_class,"Z");
    const auto* delay=field(16,canvas_class,"I");
    const auto* ready=field(27,canvas_class,"Z");
    const auto* mode=field(307,canvas_class,"I");
    if(!receiver||!pause||!delay||!ready||!mode||
       size_t(receiver->slot)>=heap[out.task].fields.size()||size_t(delay->slot)>=heap[canvas].fields.size()||
       heap[out.task].fields[receiver->slot].ref!=canvas||heap[canvas].fields[delay->slot].i!=duration||
       !method_is(20,"java/lang/Thread","sleep","(J)V")||
       !method_is(tail_pc+4,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !method_is(tail_pc+11,"javax/microedition/lcdui/Canvas","serviceRepaints","()V"))return false;
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.prefix_sleep=true;
    out.scene_guards[0]={canvas,canvas_class,pause->slot,0,heap[canvas].generation,false};
    out.scene_guards[1]={canvas,canvas_class,ready->slot,1,heap[canvas].generation,false};
    out.scene_guards[2]={canvas,canvas_class,mode->slot,int(int8_t(code[311])),heap[canvas].generation,false};
    out.scene_guards[3]={canvas,canvas_class,delay->slot,int(duration),heap[canvas].generation,false};
    out.scene_guards[4]={out.task,task_class,receiver->slot,canvas,out.task_generation,true};
    return async_timer_isolated(out,t);
}
static void speed_timer_revoke_replacement(JavaThreadContext& t) {
    const auto& proof=t.timer.replacement;
    if(proof.original_wake_ms&&t.state==ThreadState::Waiting&&t.wake_us==proof.ready_us&&
       t.monitor==proof.active.queue) {
        t.wake=proof.original_wake_ms;
        t.wake_us=0;
    }
    t.timer.replacement={};
}
static void speed_timer_refresh_replacement(JavaThreadContext& t) {
    const auto& proof=t.timer.replacement;
    if(t.wake_us!=proof.ready_us||t.monitor!=proof.active.queue)return;
    if(t.owned_draws!=proof.drawn||paint_clock_us()-proof.ready_us>120000||
       t.frames.empty()||!timer_replacement_queue_frame(t.frames.back(),proof,264)||
       !timer_replacement_live(proof))speed_timer_revoke_replacement(t);
}
static void speed_timer_async_canvas_changed(JavaThreadContext& t) {
    t.timer.async_request={};
    speed_timer_revoke_replacement(t);
    if(t.timer.draw.async_canvas){speed_timer_release(t);t.timer={};}
}
static void speed_timer_check_async_clock() {
    auto& t=*g_timer_clock_owner;
    if(!async_timer_isolated(t.timer.draw,t)||(t.timer.counter.loop&&!timer_counter_current(t))||
       (t.timer.notified.paced&&!timer_notify_live(t,t.timer.notified)))speed_timer_release(t);
}
static void speed_timer_refresh_coalesced_wait(JavaThreadContext& t) {
    if(t.wake_us!=t.timer.coalesced_wake_us||t.monitor!=t.timer.draw.queue)return;
    if(g_timer_clock_owner!=&t||!async_timer_isolated(t.timer.draw,t))speed_timer_release(t);
}
static bool timer_bind_midlet_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                     TimerFrameTask& task,const Method& native) {
    if(&stack!=&t.frames||stack.size()<2)return false;
    const auto& caller=stack.back();
    const auto& parent=stack[stack.size()-2];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const int midlet=VMS_EXEC(g_midlet);
    if(midlet<=0||size_t(midlet)>=heap.size()||t.ref<=0||size_t(t.ref)>=heap.size()||
       caller.pc!=10||!parent.method||parent.method->class_id!=heap[task.queue].cls||
       parent.op_pc!=289||parent.pc!=292||parent.locals.empty()||parent.locals[0].ref!=task.queue||
       heap[t.ref].cls<0||classes[heap[t.ref].cls].name!="java/lang/Thread"||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=task.queue)return false;
    const int tick_class=heap[task.task].cls,midlet_class=heap[midlet].cls,canvas_class=heap[task.async_canvas].cls;
    const auto midlet_base=VMS_CL(g_class_index).find("javax/microedition/midlet/MIDlet");
    if(tick_class!=caller.method->class_id||midlet_class<0||canvas_class<0||
       midlet_base==VMS_CL(g_class_index).end()||!class_assignable(midlet_class,midlet_base->second)||
       !native.native||native.name!="repaint"||classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(canvas_class,"repaint","()V",true)!=&native)return false;

    const auto& code=caller.method->code;
    const auto& cls=classes[tick_class];
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto field_slot=[&](int pc,int declaring,int value,uint16_t flags) {
        const int index=cp(pc);
        std::string owner,name,desc;
        if(index<=0||size_t(index)>=cls.cp.size()||cls.cp[index].tag!=9||
           !pacing_resolve_member(cls,index,owner,name,desc)||owner!=classes[declaring].name||
           desc!="L"+classes[value].name+";")return -1;
        const auto* field=find_field(declaring,name,desc);
        return field&&field->owner==declaring&&!field->is_static&&field->flags==flags?field->slot:-1;
    };
    const int repaint=cp(7);
    std::string owner,name,desc;
    if(repaint<=0||size_t(repaint)>=cls.cp.size()||cls.cp[repaint].tag!=10||
       !pacing_resolve_member(cls,repaint,owner,name,desc)||owner!=classes[canvas_class].name||
       name!="repaint"||desc!="()V")return false;

    task.async_midlet=midlet;
    task.midlet_generation=heap[midlet].generation;
    task.task_midlet_slot=field_slot(1,tick_class,midlet_class,0x0012);
    task.midlet_canvas_slot=field_slot(4,midlet_class,canvas_class,0x0000);
    return async_timer_midlet_current(task);
}
struct StatefulTimerScene {
    int start=-1;
    std::array<int,4> clear{{-1,-1,-1,-1}};
    int ready=-1;
};

static StatefulTimerScene stateful_timer_scene(const Method& run,int repaint) {
    const auto& code=run.code;
    if(repaint==4538&&run.handlers.empty()&&stateful_timer_repaint_shape(code))
        return {39,{{48,-1,-1,-1}},-1};
    if(VMS_EXEC(g_speed_cap)!=60)return {};
    int start=0,high=0;
    size_t size=0;
    bool dup=true;
    switch(repaint) {
        case 4539:start=96;high=3;size=4574;dup=false;break;
        case 1745:start=53;high=4;size=1779;break;
        case 3605:start=131;high=3;size=3648;break;
        default:return {};
    }
    if(code.size()!=size)return {};
    const auto i32=[&](int pc) {
        return (uint32_t(code[pc])<<24)|(uint32_t(code[pc+1])<<16)|(uint32_t(code[pc+2])<<8)|code[pc+3];
    };
    if(code[0]!=0x2a||code[1]!=0xb4||code[4]!=0xaa||code[5]||code[6]||code[7]||
       i32(8)!=size-5||i32(12)!=0||i32(16)!=uint32_t(high)||i32(24)!=uint32_t(start-4)||
       code[start]!=0x2a||code[start+1]!=0xb4||code[start+4]!=0xb4||
       (dup?code[start+7]!=0x59||code[start+8]!=0x4b:code[start+7]!=0x4b)||
       code[repaint-1]!=0x2a||code[repaint]!=0xb6||code[repaint+3]!=0xb1)return {};
    const auto branch=[&](int getfield,int opcode,int destination) {
        const int pc=getfield+3;
        return code[getfield]==0xb4&&code[pc]==opcode&&pc+((int(code[pc+1])<<8)|code[pc+2])==destination;
    };
    if(repaint==4539&&run.handlers.empty()&&branch(109,0x99,202)&&branch(203,0x99,339)&&
       branch(340,0x99,466)&&branch(467,0x99,679))
        return {start,{{109,203,340,467}},-1};
    if(repaint==1745&&branch(62,0x9a,1744)&&branch(69,0x99,265)&&branch(266,0x99,1164))
        return {start,{{62,69,266,-1}},-1};
    if(repaint==3605&&branch(140,0x9a,3604)&&branch(147,0x99,3604)&&branch(154,0x99,226))
        return {start,{{140,154,-1,-1}},147};
    return {};
}

static bool timer_bind_stateful_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                       int canvas,const Method& native,const StatefulTimerScene& scene,TimerFrameTask& out) {
    if(!speed_period_us()||&stack!=&t.frames||stack.size()<2||t.ref<=0||
       startup_live()||VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236))return false;
    const auto& caller=stack.back();
    const auto& parent=stack[stack.size()-2];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    if(caller.locals.empty()||caller.locals[0].ref!=canvas||caller.pc!=caller.op_pc+3||
       !caller.stack.empty()||!parent.method||parent.op_pc!=289||parent.pc!=292||parent.locals.size()<2||
       !parent.stack.empty()||parent.method->name!="run"||parent.method->desc!="()V"||
       classes[parent.method->class_id].name!="java/util/TimerQueue")return false;
    // TimerQueue keeps 'ready' in its own local across the virtual run() call.
    // The callback's local zero can already be the Canvas by the time it repaints.
    const int q=parent.locals[0].ref,task=parent.locals[1].ref,midlet=VMS_EXEC(g_midlet);
    const auto java_ref=[&](int ref) {return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls>=0&&!heap[ref].is_array;};
    if(!java_ref(q)||!java_ref(task)||!java_ref(midlet)||!java_ref(canvas)||!java_ref(t.ref)||
       heap[q].cls!=parent.method->class_id||classes[heap[t.ref].cls].name!="java/lang/Thread"||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=q)return false;
    const int tc=heap[task].cls,mc=heap[midlet].cls,cc=heap[canvas].cls;
    const auto& cls=classes[tc];
    if(caller.method->class_id!=tc||cls.super_id<0||classes[cls.super_id].name!="java/util/TimerTask"||
       find_method(tc,"run","()V",true)!=caller.method||
       !native.native||native.name!="repaint"||classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(cc,"repaint","()V",true)!=&native)return false;
    auto field=[&](int pc,int owner,const char* dtype) {
        const auto& code=caller.method->code;
        const int cp=(int(code[pc+1])<<8)|code[pc+2];
        std::string c,n,d;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
           !pacing_resolve_member(cls,cp,c,n,d)||c!=classes[owner].name||d!=dtype)return -1;
        const auto* f=find_field(owner,n,d);
        return f&&f->owner==owner&&!f->is_static&&!(f->flags&0x0040)?f->slot:-1;
    };
    const auto& code=caller.method->code;
    const int repaint=(int(code[caller.op_pc+1])<<8)|code[caller.op_pc+2];
    std::string owner,name,desc;
    if(repaint<=0||size_t(repaint)>=cls.cp.size()||cls.cp[repaint].tag!=10||
       !pacing_resolve_member(cls,repaint,owner,name,desc)||owner!="javax/microedition/lcdui/Canvas"||
       name!="repaint"||desc!="()V")return false;
    int64_t period=0,scheduled=0;
    if(!timer_field_long(task,"period",period,true)||period!=-60||
       !timer_field_long(task,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    out={q,task,heap[q].generation,heap[task].generation,60,scheduled};
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.async_midlet=midlet;out.midlet_generation=heap[midlet].generation;
    // The active MIDlet may be launched through a subclass. Both executed
    // Fieldrefs must identify the same loaded declaration in its hierarchy.
    const auto canvas_type="L"+classes[cc].name+";";
    const bool allow_inherited=VMS_EXEC(g_speed_cap)==60;
    for(int declaring=mc;declaring>=0;declaring=allow_inherited?classes[declaring].super_id:-1) {
        const int midlet_slot=field(scene.start+1,tc,("L"+classes[declaring].name+";").c_str());
        if(midlet_slot<0)continue;
        const int canvas_slot=field(scene.start+4,declaring,canvas_type.c_str());
        if(canvas_slot<0)continue;
        out.task_midlet_slot=midlet_slot;
        out.midlet_canvas_slot=canvas_slot;
        break;
    }
    if(out.task_midlet_slot<0||out.midlet_canvas_slot<0)return false;
    out.update_mode_slot=field(1,tc,"I");
    out.canvas_pause_slot=field(scene.clear.front(),cc,"Z");
    if(caller.op_pc!=4538) {
        for(size_t i=0;i<scene.clear.size();++i)if(scene.clear[i]>=0) {
            out.canvas_scene_clear_slots[i]=field(scene.clear[i],cc,"Z");
            if(out.canvas_scene_clear_slots[i]<0)return false;
        }
        if(scene.ready>=0) {
            out.canvas_scene_ready_slot=field(scene.ready,cc,"Z");
            if(out.canvas_scene_ready_slot<0)return false;
        }
    }
    int64_t next=0;
    return out.update_mode_slot>=0&&out.canvas_pause_slot>=0&&timer_task_queued(out,next,true)&&
        async_timer_midlet_current(out)&&async_timer_isolated(out,t);
}

#include "dispatched_timer_repaint.inc"
#include "coalesced_timer_repaint.inc"
#include "timer_scene_repaint.inc"
static bool timer_bind_delegated_repaint(const JavaThreadContext&,const std::vector<Frame>&,int,
                                         const Method&,TimerFrameTask&);
#include "timer_guarded_repaint.inc"

static bool timer_bind_canvas_task_repaint(const JavaThreadContext&,const std::vector<Frame>&,int,
                                           const Method&,TimerFrameTask&);
static bool timer_bind_fixed_rate_delegate(const JavaThreadContext&,const std::vector<Frame>&,int,
                                           const Method&,TimerFrameTask&);

// Capture the actual native call of an asynchronous timer. Its
// callback may have returned to TimerQueue.wait by the time the host paints.
static void speed_timer_repaint_request(int canvas,const Method* native) {
    auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(VMS_EXEC(g_speed_cap)==60&&stack&&!stack->empty()&&stack->back().method) {
        const auto& caller=stack->back();
        const auto& pending=t.timer.async_request;
        if((!VMS_RS(g_repaint)&&(caller.op_pc==49||caller.op_pc==51||caller.op_pc==54))||
           (VMS_RS(g_repaint)&&pending.coalesced_canvas==canvas)) {
            TimerFrameTask paired;
            if(timer_bind_coalesced_repaint(t,*stack,canvas,*native,pending,paired)) {
                t.timer.async_request=paired;
                if(wait_trace_on&&paired.requested_us&&t.timer.draw.coalesced_canvas!=paired.coalesced_canvas)
                    log_line("TIMER_COALESCED_REPAINT period=100");
                return;
            }
        }
    }
    t.timer.async_request={};
    if(!speed_period_us()||r4::state.active||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       canvas<=0||canvas!=VMS_RS(g_shown)||canvas!=VMS_RS(g_current)||native->desc!="()V")return;
    if(!stack||stack->empty())return;
    const Frame& caller=stack->back();
    const auto* m=caller.method;
    if(!m)return;
    auto& proof=t.timer.replacement;
    TimerFrameTask active;
    if(proof.task&&!proof.ready_us&&proof.active.async_canvas==canvas&&
       proof.drawn==t.owned_draws&&!caller.locals.empty()&&caller.locals[0].ref==canvas&&
       timer_drawing_task(t,active,true)&&active.task==proof.active.task&&
       active.task_generation==proof.active.task_generation&&active.scheduled_ms==proof.active.scheduled_ms&&
       timer_replacement_live(proof)) {
        proof.active.requested_us=paint_clock_us();
        t.timer.async_request=proof.active;
        return;
    }
    const auto& code=m->code;
    if(caller.op_pc==74&&code.size()==78) {
        TimerFrameTask delegated;
        if(timer_bind_fixed_rate_delegate(t,*stack,canvas,*native,delegated)) {
            delegated.requested_us=paint_clock_us();
            t.timer.async_request=delegated;
            if(wait_trace_on)log_line("TIMER_FIXED_RATE_DELEGATE period="+std::to_string(delegated.period_ms));
            return;
        }
    }
    const auto prefix=t.timer.slept_prefix;
    t.timer.slept_prefix={};
    const auto& prep=t.frame_prep;
    if(prefix.prefix_sleep&&paint_clock_us()-prefix.requested_us<=120000&&
       prep.sleep_method==m&&prep.sleep_pc==20&&prep.sleep_draws==t.owned_draws&&
       prep.awaiting_draw&&prep.woke_us>=prefix.requested_us&&
       prefix.async_canvas==canvas&&code.size()>=30&&
       size_t(caller.op_pc)==code.size()-30&&native->native&&native->name=="repaint"&&
       VMS_CL(g_classes)[native->class_id].name=="javax/microedition/lcdui/Canvas"&&
       timer_drawing_task(t,active,true)&&active.queue==prefix.queue&&
       active.queue_generation==prefix.queue_generation&&active.task==prefix.task&&
       active.task_generation==prefix.task_generation&&active.period_ms==prefix.period_ms&&
       active.scheduled_ms==prefix.scheduled_ms&&
       async_timer_isolated(prefix,t)) {
        t.timer.enter(prefix);
        t.timer.async_request=prefix;
        t.timer.async_request.requested_us=paint_clock_us();
        if(wait_trace_on)log_line("TIMER_PREFIX_REPAINT period="+std::to_string(prefix.period_ms)+
            " mode="+std::to_string(prefix.scene_guards[2].value));
        return;
    }
    if(caller.op_pc==9||caller.op_pc==47||caller.op_pc==104) {
        TimerFrameTask dispatched;
        if(timer_bind_guarded_repaint(t,*stack,canvas,*native,dispatched)) {
            dispatched.requested_us=paint_clock_us();
            t.timer.async_request=dispatched;
            if(wait_trace_on)log_line("TIMER_GUARDED_REPAINT bci="+std::to_string(caller.op_pc)+
                " period="+std::to_string(dispatched.period_ms));
            return;
        }
    }
    if(caller.op_pc==80) {
        TimerFrameTask uncovered;
        if(timer_bind_uncovered_repaint(t,*stack,canvas,*native,uncovered)) {
            uncovered.requested_us=paint_clock_us();
            t.timer.async_request=uncovered;
            if(wait_trace_on)log_line("TIMER_UNCOVERED_REPAINT period="+std::to_string(uncovered.period_ms));
            return;
        }
    }
    if((caller.op_pc==4538||caller.op_pc==4539||caller.op_pc==1745||caller.op_pc==3605)&&
       m->flags==0x0011&&m->name=="run"&&m->desc=="()V") {
        const auto scene=stateful_timer_scene(*m,caller.op_pc);
        TimerFrameTask update;
        if(scene.start>=0&&timer_bind_stateful_repaint(t,*stack,canvas,*native,scene,update)) {
            update.requested_us=paint_clock_us();
            t.timer.async_request=update;
            if(wait_trace_on)log_line("TIMER_UPDATE_REPAINT period=60");
        }
        return;
    }
    const bool static_dispatch=code.size()==1273&&caller.op_pc==1269;
    const auto route=stack->size()==4?(*stack)[2].method:m;
    if(VMS_EXEC(g_speed_cap)==60&&(static_dispatch||(route&&(route->code.size()==86||route->code.size()==120)))) {
        TimerFrameTask dispatched;
        const bool bound=static_dispatch?timer_bind_static_repaint(t,*stack,canvas,*native,dispatched):
            timer_bind_dispatched_repaint(t,*stack,canvas,*native,dispatched);
        if(bound) {
            dispatched.requested_us=paint_clock_us();
            t.timer.async_request=dispatched;
        }
        return;
    }
    if(stack->size()>=3&&((caller.op_pc==7148&&code.size()==7152)||(caller.op_pc==1521&&code.size()==1525))) {
        TimerFrameTask delegated;
        if(timer_bind_delegated_repaint(t,*stack,canvas,*native,delegated)) {
            delegated.requested_us=paint_clock_us();
            t.timer.async_request=delegated;
            if(wait_trace_on)log_line("TIMER_DELEGATED_REPAINT period=60");
        }
        return;
    }
    if(caller.op_pc==11&&code.size()==18) {
        TimerFrameTask canvas_task;
        if(timer_bind_canvas_task_repaint(t,*stack,canvas,*native,canvas_task)) {
            canvas_task.requested_us=paint_clock_us();
            t.timer.async_request=canvas_task;
            if(wait_trace_on)log_line("TIMER_CANVAS_TASK_REPAINT period=80");
        }
        return;
    }
    const bool midlet=code.size()==11&&code[0]==0x2a&&code[1]==0xb4&&code[4]==0xb4&&code[7]==0xb6&&
        code[10]==0xb1&&caller.op_pc==7&&m->flags==0x0011;
    if((!midlet&&(code.size()!=8||code[0]!=0x2a||code[1]!=0xb4||code[4]!=0xb6||
       code[7]!=0xb1||caller.op_pc!=4))||m->name!="run"||m->desc!="()V"||
       (m->flags&0x0028)||!m->handlers.empty()||caller.locals.empty())return;
    TimerFrameTask task;
    int64_t next_due=0;
    if(!timer_drawing_task(t,task,true)||task.task!=caller.locals[0].ref||
       !timer_task_queued(task,next_due,true))return;
    task.async_canvas=canvas;
    task.canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    if(midlet&&!timer_bind_midlet_repaint(t,*stack,task,*native))return;
    task.requested_us=paint_clock_us();
    t.timer.async_request=task;
}
static TimerFrameTask speed_timer_take_request(JavaThreadContext* owner,int canvas) {
    if(!owner||!owner->timer.async_request.queue)return {};
    const auto request=owner->timer.async_request;
    owner->timer.async_request={};
    if(request.replacement) {
        const auto& proof=owner->timer.replacement;
        if(VMS_EXEC(g_repaint_yield_canvas)==canvas&&request.async_canvas==canvas&&
           request.same_call(proof.active)&&proof.drawn==owner->owned_draws&&
           paint_clock_us()-request.requested_us<=120000&&timer_replacement_live(proof))return request;
        return {};
    }
    int64_t scheduled=0;
    const int latest_canvas=request.coalesced_canvas?request.coalesced_canvas:canvas;
    if(VMS_EXEC(g_repaint_yield_canvas)!=latest_canvas||request.async_canvas!=canvas||
       (request.coalesced_canvas&&(!request.requested_us||VMS_EXEC(g_repaint_owner_ref)!=owner->ref))||
       paint_clock_us()-request.requested_us>120000||!async_timer_isolated(request,*owner)||
       !timer_field_long(request.task,"scheduledTime",scheduled,true)||
       scheduled!=request.scheduled_ms)return {};
    return request;
}
static bool speed_timer_helper(JavaThreadContext& t) {
    if(!speed_period_us()||!t.timer.group||t.timer.stable<5)return false;
    TimerFrameTask active;
    if(paint_clock_us()-t.timer.group_us>std::max<int64_t>(120000,int64_t(speed_period_us())*4)) {
        speed_timer_release(t);return false;
    }
    if(!timer_drawing_task(t,active)||!t.timer.draw.same_call(active))return false;
    if(t.sleep_paced||t.frame_sleep_bridge||t.auto_fps.polling_cycle(VMS_EXEC(g_game_clock).value_us(paint_clock_us()),VMS_EXEC(g_game_clock).scale)) {
        speed_timer_release(t);return false;
    }
    return &t==VMS_EXEC(g_speed_budget_owner);
}
static double speed_timer_drawing(JavaThreadContext& t,int64_t now,bool legacy_timing,const TimerFrameTask* async_timer) {
    if(async_timer&&async_timer->replacement) {
        auto& proof=t.timer.replacement;
        if(!VMS_RS(g_repaint)&&async_timer->same_call(proof.active)&&t.owned_draws==proof.drawn+1&&
           t.frame_due_us>now&&timer_replacement_live(proof)) {
            proof.drawn=t.owned_draws;
            // Allow the next callback's Java work to start before the paint
            // slot. Both original Thread.sleep calls still run normally.
            proof.ready_us=t.frame_due_us-5000;
            if(wait_trace_on)log_line("TIMER_REPLACEMENT_PAINT cap=60");
        }
        speed_timer_release(t);
        return 0;
    }
    TimerFrameTask active;
    int64_t scheduled=0;
    const bool async=async_timer&&async_timer->queue&&!VMS_RS(g_repaint)&&
        paint_clock_us()-async_timer->requested_us<=120000&&async_timer_isolated(*async_timer,t)&&
        timer_field_long(async_timer->task,"scheduledTime",scheduled,true)&&scheduled==async_timer->scheduled_ms;
    if(async)active=*async_timer;
    if(!speed_period_us()||(!async&&!timer_drawing_task(t,active))||active.period_ms<8||active.period_ms>120) {
        speed_timer_revoke_replacement(t);speed_timer_release(t);t.timer={};return 0;
    }
    const bool completed=t.timer.draw.same_task(active)&&!t.timer.draw.same_call(active)&&!t.timer.blocked&&
        t.timer.drawn!=t.timer.consumed&&paint_clock_us()-t.timer.draw_us<=std::max<int64_t>(120000,int64_t(speed_period_us())*4);
    t.timer.enter(active);
    if(legacy_timing||t.timer.blocked) {speed_timer_release(t);return 0;}
    const bool same=t.timer.draw.same_task(active);
    // A returned callback followed by this task's next scheduled invocation is
    // also a real Timer boundary. Multiple paints or cap waits may have made
    // the queue overdue, so requiring Object.wait would never bootstrap it.
    if(completed&&!t.timer.fresh_wait) {
        t.timer.consumed=t.timer.drawn;t.timer.fresh_wait=true;
        if(t.timer.stable<1000000)++t.timer.stable;
    }
    double target=0;
    if(same&&t.timer.fresh_wait) {
        t.timer.fresh_wait=false;
        if(t.timer.stable>=5) {
            t.timer.group=true;t.timer.group_us=now;
            // A live legacy clock remains authoritative, including another
            // drawing thread. Timer evidence cannot replace its learner.
            if(g_timer_clock_owner==&t||(!g_timer_clock_owner&&VMS_EXEC(g_game_clock).scale<=1.01)) {
                // Fixed-delay scheduling includes dispatch cost in every interval.
                // The host paint deadline still enforces the requested frame cap.
                constexpr int dispatch_lead_us=500;
                const int interval=speed_period_us()-
                    (!active.fixed_rate_delegate&&(active.async_midlet||active.canvas_scene_clear_slots.front()>=0||
                     active.scene_guards.front().slot>=0||active.canvas_task.bound())?dispatch_lead_us:0);
                target=std::max(1.0,std::min(8.0,active.period_ms*1000.0/interval));
                g_timer_clock_owner=&t;
            }
        }
    } else if(!t.timer.draw.same_call(active)) speed_timer_release(t);
    if(!same)t.timer.stable=0;
    t.timer.draw=active;t.timer.drawn=t.owned_draws;t.timer.draw_us=now;
    return target;
}
static int64_t speed_timer_wait_ms(int queue_ref,int64_t timeout_ms,JavaThreadContext& t) {
    t.wake_us=0;t.timer.queue_wait=false;
    t.timer.coalesced_original_wake_ms=t.timer.coalesced_wake_us=0;
    const auto& notified=t.timer.notified;
    if(notified.paced&&notified.awaiting&&queue_ref==notified.task.queue) {
        // Only the matching present can release this cycle's timed wait.
        t.timer.queue_wait=true;
        return timeout_ms;
    }
    auto& proof=t.timer.replacement;
    if(proof.ready_us&&queue_ref==proof.active.queue&&t.owned_draws==proof.drawn&&
       !t.frames.empty()&&timer_replacement_queue_frame(t.frames.back(),proof,264)&&
       timer_replacement_live(proof)&&timeout_ms>0&&timeout_ms<=120) {
        const int64_t left=proof.ready_us-paint_clock_us();
        if(left>0&&left<timeout_ms*1000) {
            proof.original_wake_ms=thread_deadline(timeout_ms);
            t.wake_us=proof.ready_us;t.timer.queue_wait=true;
            ++g_frame_sleep_stats.timer_paced;
            return (left+999)/1000;
        }
    }
    int64_t head_due=0;
    TimerFrameTask active;
    if(!speed_period_us()||timeout_ms<=0||timeout_ms>120||r4::state.active||queue_ref!=t.timer.draw.queue||
       t.timer.blocked||timer_drawing_task(t,active)||!timer_task_queued(t.timer.draw,head_due,t.timer.draw.async_canvas!=0)||
       (t.timer.draw.async_canvas&&!async_timer_isolated(t.timer.draw,t))||
       (t.timer.counter.loop&&!timer_counter_current(t))||
       paint_clock_us()-t.timer.draw_us>std::max<int64_t>(120000,int64_t(speed_period_us())*4)) {
        speed_timer_block(t);return timeout_ms;
    }
    if(t.timer.drawn!=t.timer.consumed&&t.frame_due_us) {
        if(!t.timer.draw.prefix_sleep)t.frame_due_us=0;
        t.timer.consumed=t.timer.drawn;t.timer.fresh_wait=true;
        if(t.timer.stable<1000000)++t.timer.stable;
        ++g_frame_sleep_stats.timer_paced;
    }
    t.timer.queue_wait=true;
    const double scale=VMS_EXEC(g_game_clock).scale;
    if(t.timer.stable>=5&&scale>1.01&&g_timer_clock_owner==&t&&head_due<=INT64_MAX/1000) {
        const int64_t now=paint_clock_us(),game=VMS_EXEC(g_game_clock).value_us(now);
        const int64_t left=std::max<int64_t>(1,int64_t(std::ceil(double(head_due*1000-game)/scale)));
        const bool restore_wait=t.timer.draw.prefix_sleep||t.timer.draw.fixed_rate_delegate;
        const int64_t original_wake_ms=restore_wait?thread_deadline(timeout_ms):0;
        if(restore_wait&&(original_wake_ms>INT64_MAX/1000||
           left>=original_wake_ms*1000-now))return timeout_ms;
        if(t.timer.notified.paced&&left>=timeout_ms*1000)return timeout_ms;
        t.wake_us=now+left;
        if(original_wake_ms||((t.timer.draw.coalesced_canvas||t.timer.notified.paced)&&left<timeout_ms*1000)) {
            t.timer.coalesced_wake_us=t.wake_us;
            t.timer.coalesced_original_wake_ms=original_wake_ms?original_wake_ms:thread_deadline(timeout_ms);
        }
        ++g_frame_sleep_stats.timer_scaled;
        return std::max<int64_t>(1,(left+999)/1000);
    }
    return timeout_ms;
}
