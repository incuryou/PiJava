// A fixed-delay Timer callback can tick a different Java thread's frame gate.
// Bind that queue only after consecutive visible flushes read its real counter.
static constexpr int timer_counter_period_ms=100;
static constexpr int timer_counter_dispatch_lead_us=400;

static const Field* timer_counter_field(const Method& method,int pc,int op,int owner,const std::string& desc) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const int cp=frame_wait_operand(method,pc,op);
    std::string c,n,d;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,c,n,d)||c!=VMS_CL(g_classes)[owner].name||d!=desc)return nullptr;
    const auto* f=find_field(owner,n,d);
    return f&&f->owner==owner&&f->is_static==(op==0xb2)&&
        !(f->flags&0x0040)&&f->slot>=0?f:nullptr;
}

static bool timer_counter_environment(int canvas) {
    return speed_period_us()==16667&&!startup_live()&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_game_clock).paused;
}

static bool timer_counter_current(const JavaThreadContext& timer) {
    const auto& proof=timer.timer.counter;
    const auto& draw=timer.timer.draw;
    if(!proof.loop||!timer_counter_environment(draw.async_canvas)||!async_timer_visible(draw)||
       paint_clock_us()-timer.timer.draw_us>120000)return false;
    const auto* reader=thread_context(proof.reader);
    const auto& heap=VMS_HEAP(g_heap);
    if(!reader||reader->state!=ThreadState::Runnable||proof.reader<=0||size_t(proof.reader)>=heap.size()||
       heap[proof.reader].generation!=proof.reader_generation||int(reader->frames.size())<proof.depth)return false;
    if(draw.task<=0||size_t(draw.task)>=heap.size()||heap[draw.task].generation!=draw.task_generation||
       size_t(proof.target_slot)>=heap[draw.task].fields.size()||
       heap[draw.task].fields[proof.target_slot].ref!=draw.async_canvas)return false;
    const auto& frame=reader->frames[proof.depth-1];
    const auto& statics=VMS_CL(g_classes)[proof.loop->class_id].statics;
    return frame.method==proof.loop&&!frame.locals.empty()&&frame.locals[0].ref==draw.async_canvas&&
        frame.pc>=proof.restart&&frame.pc<=proof.flush+20&&
        size_t(proof.mode_slot)<statics.size()&&statics[proof.mode_slot].i==proof.mode;
}

static bool timer_counter_waiting(const JavaThreadContext& timer,int queue) {
    if(timer.state!=ThreadState::Waiting||timer.monitor!=queue||!timer.wake||timer.frames.empty())return false;
    const auto& fr=timer.frames.back();
    return fr.method&&fr.op_pc==264&&fr.pc==267&&!fr.locals.empty()&&fr.locals[0].ref==queue&&
        fr.method->name=="run"&&fr.method->desc=="()V"&&
        VMS_CL(g_classes)[fr.method->class_id].name=="java/util/TimerQueue";
}

// Convert the queue's Java deadline back into host time, also when this
// authority ends while the queue is already asleep.
static void timer_counter_retime(JavaThreadContext& timer) {
    const auto& draw=timer.timer.draw;
    int64_t due=0;
    if(!timer_counter_waiting(timer,draw.queue)||!timer_task_queued(draw,due,true)||due<=0||due>INT64_MAX/1000)return;
    const auto now=paint_clock_us();
    const auto& clock=VMS_EXEC(g_game_clock);
    timer.wake_us=now+std::max<int64_t>(1,int64_t(std::ceil(double(due*1000-clock.value_us(now))/clock.scale)));
}

static bool timer_counter_writer(JavaThreadContext& timer,int queue,int canvas,int counter,TimerFrameTask& draw,int& target_slot) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto& q=heap[queue];
    const auto* closed=find_field(q.cls,"closed","Z");
    const auto* count=find_field(q.cls,"count","I");
    const auto* tasks=find_field(q.cls,"tasks","[Ljava/util/TimerTask;");
    if(!closed||size_t(closed->slot)>=q.fields.size()||q.fields[closed->slot].i||
       !count||!tasks||count->slot<0||tasks->slot<0||size_t(count->slot)>=q.fields.size()||
       size_t(tasks->slot)>=q.fields.size()||q.fields[count->slot].i!=1)return false;
    const int arr=q.fields[tasks->slot].ref;
    if(arr<=0||size_t(arr)>=heap.size()||!heap[arr].is_array||!heap[arr].elems.size())return false;
    const int task=heap[arr].elems.get(0).ref;
    if(task<=0||size_t(task)>=heap.size()||heap[task].cls<0||heap[task].is_array)return false;
    const int cls=heap[task].cls,cc=heap[canvas].cls;
    if(!type_compatible(task,"java/util/TimerTask"))return false;
    const auto* run=find_method(cls,"run","()V",false);
    constexpr int op=-1;
    if(!run||run->flags!=0x0011||!run->handlers.empty()||run->code.size()!=11||
       !frame_wait_bytes(*run,0,{0x2a,0xb4,op,op,0x10,7,0x03,0xb6,op,op,0xb1}))return false;
    const auto* ref=timer_counter_field(*run,1,0xb4,cls,"L"+classes[cc].name+";");
    if(!ref||size_t(ref->slot)>=heap[task].fields.size()||heap[task].fields[ref->slot].ref!=canvas)return false;
    const int cp=frame_wait_operand(*run,7,0xb6);
    std::string owner,name,desc;
    if(!pacing_resolve_member(classes[cls],cp,owner,name,desc)||owner!=classes[cc].name||desc!="(II)V")return false;
    const auto* increment=find_method(cc,name,desc,false);
    if(!increment||increment->flags!=0x0011||!increment->handlers.empty()||
       !frame_wait_bytes(*increment,0,{0x1b,0x10,7,0xa0,0,14,0x2a,0x59,0xb4,op,op,0x04,0x60,0xb5,op,op,0xb1})||
       frame_wait_operand(*increment,13,0xb5)!=frame_wait_operand(*increment,8,0xb4))return false;
    const auto* field=timer_counter_field(*increment,8,0xb4,cc,"I");
    int64_t period=0,scheduled=0;
    if(!field||field->slot!=counter||!timer_field_long(task,"period",period,true)||period!=-timer_counter_period_ms||
       !timer_field_long(task,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    draw={queue,task,q.generation,heap[task].generation,timer_counter_period_ms,scheduled};
    draw.async_canvas=canvas;draw.canvas_generation=heap[canvas].generation;
    target_slot=ref->slot;
    return async_timer_isolated(draw,timer);
}

static bool speed_timer_counter_flush(JavaThreadContext& reader,int canvas,const Method* native) {
    if(!timer_counter_environment(canvas)||native->desc!="()V"||reader.ref<=0||
       reader.auto_fps.helper_drawing()||reader.auto_fps.verified_gate_seen||
       reader.sleep_paced||reader.frame_sleep_bridge||
       VMS_EXEC(g_active_stack)!=&reader.frames||reader.frames.size()!=4)return false;
    const auto& fr=reader.frames.back();
    const auto& parent=reader.frames[2];
    const auto& thread=reader.frames.front();
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const int cls=heap[canvas].cls,flush=fr.op_pc;
    constexpr int op=-1;
    if(size_t(reader.ref)>=heap.size()||!thread.method||thread.locals.empty()||
       thread.locals[0].ref!=reader.ref||thread.method->name!="run"||thread.method->desc!="()V"||
       classes[thread.method->class_id].name!="java/lang/Thread"||
       thread_field(reader.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return false;
    if(!fr.method||fr.method->class_id!=cls||fr.method->desc!="(II)V"||fr.method->flags!=2||
       !fr.method->handlers.empty()||!parent.method||parent.method->class_id!=cls||
       fr.pc!=flush+3||fr.locals.size()<4||fr.locals[0].ref!=canvas||
       !frame_wait_bytes(*fr.method,flush,{0xb6,op,op,0xa7,0,6,0xb8,op,op,0x1d,0x2a,0xb4,op,op,0x9f,0xff,0xf8,0xa7,op,op})||
       !frame_wait_member(classes[cls],frame_wait_operand(*fr.method,flush+6,0xb8),"java/lang/Thread","yield","()V")||
       find_method(cls,"flushGraphics","()V",true)!=native)return false;
    const int restart=flush+17+int16_t(ru16(fr.method->code.data()+flush+18));
    if(restart<0||restart+61>=flush||
       !frame_wait_bytes(*fr.method,restart+56,{0x2a,0xb4,op,op,0x3e})||
       frame_wait_operand(*fr.method,restart+57,0xb4)!=frame_wait_operand(*fr.method,flush+11,0xb4))return false;
    const int call=parent.op_pc;
    if(parent.pc!=call+3||parent.locals.empty()||parent.locals[0].ref!=canvas||
       !frame_wait_bytes(*parent.method,call-17,{0xb2,op,op,0x10,10,0xa0,0,15,0x03,0xb3,op,op,0x2a,0x11,1,244,0x03,0xb7,op,op})||
       !frame_wait_member(classes[cls],frame_wait_operand(*parent.method,call,0xb7),classes[cls].name.c_str(),fr.method->name.c_str(),"(II)V")||
       fr.locals[1].i!=500||fr.locals[2].i!=0)return false;
    const auto* mode=timer_counter_field(*parent.method,call-17,0xb2,cls,"I");
    const auto* counter=timer_counter_field(*fr.method,flush+11,0xb4,cls,"I");
    if(!mode||size_t(mode->slot)>=classes[cls].statics.size()||classes[cls].statics[mode->slot].i!=10||
       !counter||size_t(counter->slot)>=heap[canvas].fields.size()||
       heap[canvas].fields[counter->slot].i!=fr.locals[3].i||!worker_idle_not_locked(reader))return false;

    for(auto& timer:VMS_EXEC(g_threads)) {
        if(&timer==&reader||timer.state!=ThreadState::Waiting||timer.ref<=0)continue;
        const int queue=thread_field(timer.ref,"target","Ljava/lang/Runnable;").ref;
        if(queue<=0||size_t(queue)>=heap.size()||heap[queue].cls<0||
           classes[heap[queue].cls].name!="java/util/TimerQueue"||!timer_counter_waiting(timer,queue))continue;
        TimerFrameTask draw;
        int target_slot=-1;
        if(!timer_counter_writer(timer,queue,canvas,counter->slot,draw,target_slot))continue;
        auto& p=timer.timer;
        const int value=fr.locals[3].i;
        const auto now=paint_clock_us();
        const bool continuing=now-p.draw_us<=120000&&p.draw.same_task(draw)&&p.counter.loop==fr.method&&p.counter.flush==flush&&
            p.counter.reader==reader.ref&&p.counter.reader_generation==heap[reader.ref].generation&&
            p.draw.scheduled_ms<draw.scheduled_ms&&uint32_t(value)-uint32_t(p.counter.count)==1;
        if(!continuing&&g_timer_clock_owner==&timer)return false;
        if(g_timer_clock_owner&&g_timer_clock_owner!=&timer)return false;
        p.stable=continuing?std::min(p.stable+1,5u):1;
        p.counter={fr.method,reader.ref,int(reader.frames.size()),flush,restart,mode->slot,10,target_slot,
                   heap[reader.ref].generation,value};
        p.draw=draw;p.draw_us=now;
        if(p.stable<5||(!g_timer_clock_owner&&VMS_EXEC(g_game_clock).scale>1.01))return false;
        if(!g_timer_clock_owner&&wait_trace_on)log_line("TIMER_COUNTER_FRAME period=100");
        g_timer_clock_owner=&timer;
        VMS_EXEC(g_game_clock).rate(p.draw_us,timer_counter_period_ms*1000.0/(speed_period_us()-timer_counter_dispatch_lead_us));
        timer_counter_retime(timer);
        return true;
    }
    return false;
}
