// A Canvas owns both the task receiver and the actual Timer queue. Only a
// settled display mode may use completed paints to pace that queue.
static constexpr int timer_canvas_task_mode=6;

static bool timer_canvas_task_current(const TimerFrameTask& task) {
    if(speed_period_us()!=16667||startup_live()||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_game_clock).paused||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed))return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& bind=task.canvas_task;
    const auto& canvas=heap[task.async_canvas];
    auto value=[](const Obj& obj,int slot) {
        return size_t(slot)<obj.fields.size()?&obj.fields[slot]:nullptr;
    };
    auto matches=[&](const Obj& obj,int slot,int expected) {
        const auto* v=value(obj,slot);
        return v&&!v->is_long&&!v->ref&&v->i==expected;
    };
    const auto* recv=value(heap[task.task],bind.receiver_slot);
    const auto* tick=value(canvas,bind.canvas_task_slot);
    const auto* timer=value(canvas,bind.canvas_timer_slot);
    if(!recv||recv->ref!=task.async_canvas||!tick||tick->ref!=task.task||!timer||
       timer->ref<=0||size_t(timer->ref)>=heap.size()||heap[timer->ref].cls<0||
       VMS_CL(g_classes)[heap[timer->ref].cls].name!="java/util/Timer")return false;
    const auto* queue=value(heap[timer->ref],bind.queue_slot);
    const auto& statics=VMS_CL(g_classes)[bind.transition_class].statics;
    int64_t period=0;
    return queue&&queue->ref==task.queue&&timer_field_long(task.task,"period",period,true)&&period==-80&&
        matches(canvas,bind.pause_slot,0)&&matches(canvas,bind.discard_slot,0)&&matches(canvas,bind.input_block_slot,0)&&
        matches(canvas,bind.mode_slot,timer_canvas_task_mode)&&matches(canvas,bind.next_mode_slot,timer_canvas_task_mode)&&
        size_t(bind.transition_slot)<statics.size()&&!statics[bind.transition_slot].i&&
        size_t(bind.suspend_slot)<statics.size()&&!statics[bind.suspend_slot].i;
}

static bool timer_bind_canvas_task_repaint(const JavaThreadContext& thread,const std::vector<Frame>& frames,
                                           int canvas,const Method& native,TimerFrameTask& task) {
    if(speed_period_us()!=16667||startup_live()||&frames!=&thread.frames||frames.size()!=3||
       !native.native||native.name!="repaint"||native.desc!="()V")return false;
    const auto& run=frames.back();
    const auto& queue=frames[1];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    constexpr int cp=-1;
    if(!run.method||run.method->flags!=0x0011||!run.method->handlers.empty()||run.locals.empty()||
       !queue.method||queue.locals.size()<2||queue.op_pc!=289||queue.pc!=292||
       !frame_wait_bytes(*run.method,0,{0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,0xb8,cp,cp,0xb1})||
       frame_wait_operand(*run.method,1,0xb4)!=frame_wait_operand(*run.method,8,0xb4)||
       !timer_drawing_task(thread,task,true)||task.task!=run.locals[0].ref||
       task.task!=queue.locals[1].ref||task.queue!=queue.locals[0].ref||task.period_ms!=80)return false;
    const int cc=heap[canvas].cls,tc=heap[task.task].cls;
    if(cc<0||tc<0||run.method->class_id!=tc||find_method(cc,"repaint","()V",true)!=&native||
       classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_member(classes[tc],frame_wait_operand(*run.method,14,0xb8),"java/lang/Thread","yield","()V"))return false;

    auto app_call=[&](const Method& method,int pc,int opcode,const char* desc) -> const Method* {
        std::string owner,name,type;
        if(!pacing_resolve_member(classes[method.class_id],frame_wait_operand(method,pc,opcode),owner,name,type)||
           owner!=classes[cc].name||type!=desc)return nullptr;
        const auto* target=find_method(cc,name,type,false);
        return target&&!target->native&&!(target->flags&0x0028)?target:nullptr;
    };
    auto slot=[&](const Method& method,int pc,int opcode,int cls,const std::string& desc) {
        const auto* field=timer_counter_field(method,pc,opcode,cls,desc);
        return field?field->slot:-1;
    };
    auto& bind=task.canvas_task;
    bind.receiver_slot=slot(*run.method,1,0xb4,tc,"L"+classes[cc].name+";");
    const auto* guard=app_call(*run.method,4,0xb6,"()V");
    if(bind.receiver_slot<0||!guard||guard->code.size()!=15||!guard->handlers.empty()||
       !frame_wait_bytes(*guard,0,{0x2a,0xb4,cp,cp,0x99,0,10,0x2a,0xb4,cp,cp,0xb6,cp,cp,0xb1}))return false;
    bind.pause_slot=slot(*guard,1,0xb4,cc,"Z");

    const auto* paint=find_method(cc,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
    if(!paint||paint->code.size()!=46||!paint->handlers.empty()||
       !frame_wait_bytes(*paint,0,{0x2a,0xb4,cp,cp,0x99,0,9,0x2a,0x03,0xb5,cp,cp,0xb1})||
       frame_wait_operand(*paint,1,0xb4)!=frame_wait_operand(*paint,9,0xb5)||
       frame_wait_operand(*paint,22,0xb7)!=frame_wait_operand(*paint,31,0xb7))return false;
    bind.discard_slot=slot(*paint,1,0xb4,cc,"Z");
    const auto* draw=app_call(*paint,22,0xb7,"(Ljavax/microedition/lcdui/Graphics;)V");
    if(!draw||!frame_wait_bytes(*draw,28,{0xb2,cp,cp,0x99,0,119})||
       !frame_wait_bytes(*draw,150,{0xb2,cp,cp,0x99,0,161})||
       !frame_wait_bytes(*draw,379,{0x2a,0xb7,cp,cp,0x99,cp,cp,0x2a,0x2b,0xb7,cp,cp}))return false;
    const auto* stage=app_call(*draw,380,0xb7,"()Z");
    if(!stage||!frame_wait_bytes(*stage,0,{0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0xa0,0,5,0x04,0xac}))return false;
    bind.mode_slot=slot(*stage,1,0xb4,cc,"I");
    bind.next_mode_slot=slot(*stage,5,0xb4,cc,"I");
    const auto* dispatch=app_call(*draw,388,0xb7,"(Ljavax/microedition/lcdui/Graphics;)V");
    if(!dispatch||!frame_wait_bytes(*dispatch,9,{0x2a,0xb4,cp,cp,0xaa})||
       frame_wait_operand(*dispatch,10,0xb4)!=frame_wait_operand(*stage,1,0xb4)||
       dispatch->code.size()<52||ru32(dispatch->code.data()+20)!=1||ru32(dispatch->code.data()+24)!=27||
       ru32(dispatch->code.data()+28+4*(timer_canvas_task_mode-1))!=152)return false;
    const auto* visible=app_call(*dispatch,167,0xb7,"(Ljavax/microedition/lcdui/Graphics;)V");
    const auto* input=visible?app_call(*visible,1,0xb7,"()V"):nullptr;
    if(!input||!frame_wait_bytes(*input,0,{0x2a,0xb4,cp,cp,0x99,0,4,0xb1})||
       frame_wait_operand(*input,1,0xb4)!=frame_wait_operand(*draw,404,0xb4))return false;
    bind.input_block_slot=slot(*input,1,0xb4,cc,"Z");

    std::string state_class,name,desc;
    if(!pacing_resolve_member(classes[cc],frame_wait_operand(*draw,28,0xb2),state_class,name,desc))return false;
    const auto loaded=VMS_CL(g_class_index).find(state_class);
    if(loaded==VMS_CL(g_class_index).end())return false;
    bind.transition_class=loaded->second;
    bind.transition_slot=slot(*draw,28,0xb2,bind.transition_class,"Z");
    bind.suspend_slot=slot(*draw,150,0xb2,bind.transition_class,"Z");
    if(bind.pause_slot<0||bind.discard_slot<0||bind.input_block_slot<0||bind.mode_slot<0||bind.next_mode_slot<0||
       bind.transition_slot<0||bind.suspend_slot<0)return false;

    const auto& timer_class=VMS_CL(g_class_index).find("java/util/Timer");
    if(timer_class==VMS_CL(g_class_index).end())return false;
    const auto* queue_field=find_field(timer_class->second,"queue","Ljava/util/TimerQueue;");
    if(!queue_field||queue_field->owner!=timer_class->second||queue_field->is_static)return false;
    bind.queue_slot=queue_field->slot;

    for(const auto& cancel:classes[cc].methods) {
        if(cancel.desc!="()V"||cancel.code.size()!=40||cancel.flags!=0x0011||!cancel.handlers.empty()||
           !frame_wait_bytes(cancel,0,{0x2a,0xb4,cp,cp,0xc6,0,10,0x2a,0xb4,cp,cp,0xb6,cp,cp,
                                     0x2a,0xb4,cp,cp,0xc7,0,11,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x57,
                                     0x2a,0x01,0xb5,cp,cp,0x2a,0x01,0xb5,cp,cp,0xb1})||
           !frame_wait_member(classes[cc],frame_wait_operand(cancel,11,0xb6),"java/util/Timer","cancel","()V")||
           !frame_wait_member(classes[cc],frame_wait_operand(cancel,25,0xb6),"java/util/TimerTask","cancel","()Z")||
           frame_wait_operand(cancel,1,0xb4)!=frame_wait_operand(cancel,8,0xb4)||
           frame_wait_operand(cancel,1,0xb4)!=frame_wait_operand(cancel,31,0xb5)||
           frame_wait_operand(cancel,15,0xb4)!=frame_wait_operand(cancel,22,0xb4)||
           frame_wait_operand(cancel,15,0xb4)!=frame_wait_operand(cancel,36,0xb5))continue;
        bind.canvas_timer_slot=slot(cancel,1,0xb4,cc,"Ljava/util/Timer;");
        bind.canvas_task_slot=slot(cancel,15,0xb4,cc,"Ljava/util/TimerTask;");
        if(bind.canvas_timer_slot>=0&&bind.canvas_task_slot>=0)break;
    }
    if(bind.canvas_timer_slot<0||bind.canvas_task_slot<0)return false;
    task.async_canvas=canvas;
    task.canvas_generation=heap[canvas].generation;
    return async_timer_isolated(task,thread);
}
