// A periodic callback may replace its local zero with the Canvas after it
// dispatches on the current scene. Bind the task retained by TimerQueue.run.
static bool timer_dispatch_match(const Method& m,int pc,std::initializer_list<int> bytes) {
    if(pc<0||size_t(pc)+bytes.size()>m.code.size())return false;
    for(int byte:bytes) {
        if(byte>=0&&m.code[pc]!=byte)return false;
        ++pc;
    }
    return true;
}
static int timer_dispatch_operand(const Method& m,int pc) {
    return (int(m.code[pc+1])<<8)|m.code[pc+2];
}
static const Field* timer_dispatch_field(const Method& m,int pc,int cls,const std::string& desc) {
    const auto& from=VMS_CL(g_classes)[m.class_id];
    if(cls<0)return nullptr;
    const auto& to=VMS_CL(g_classes)[cls];
    const int cp=timer_dispatch_operand(m,pc);
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=from.cp.size()||from.cp[cp].tag!=9||
       !pacing_resolve_member(from,cp,owner,name,type)||owner!=to.name||type!=desc)return nullptr;
    const auto* field=find_field(cls,name,type);
    return field&&field->owner==cls&&!field->is_static&&!(field->flags&0x0040)&&field->slot>=0?field:nullptr;
}
static bool timer_dispatched_current(const TimerFrameTask& task) {
    if(task.static_owner<0&&task.dispatch_mode_slot<0)return true;
    if(VMS_EXEC(g_speed_cap)!=60||startup_live()||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236))return false;
    const auto& heap=VMS_HEAP(g_heap);
    if(task.static_owner>=0) {
        const auto& classes=VMS_CL(g_classes);
        if(size_t(task.static_owner)>=classes.size())return false;
        const auto& binding=classes[task.static_owner];
        int64_t signed_period=0;
        const auto receiver=task.dispatch_receiver;
        return binding.init_state==2&&size_t(task.static_receiver_slot)<binding.statics.size()&&
            size_t(task.static_canvas_slot)<binding.statics.size()&&
            receiver>0&&size_t(receiver)<heap.size()&&heap[receiver].generation==task.dispatch_receiver_generation&&
            binding.statics[task.static_receiver_slot].ref==receiver&&
            binding.statics[task.static_canvas_slot].ref==task.async_canvas&&
            timer_field_long(task.task,"period",signed_period,true)&&signed_period==100;
    }
    const Obj* state=&heap[task.task];
    if(task.dispatch_holder_slot>=0) {
        const auto& midlet=heap[task.async_midlet];
        if(size_t(task.dispatch_holder_slot)>=midlet.fields.size())return false;
        const auto& holder=midlet.fields[task.dispatch_holder_slot];
        if(holder.is_long||holder.ref<=0||size_t(holder.ref)>=heap.size()||
           heap[holder.ref].cls!=task.dispatch_holder_class)return false;
        state=&heap[holder.ref];
    }
    if(size_t(task.dispatch_mode_slot)>=state->fields.size())return false;
    const auto& mode=state->fields[task.dispatch_mode_slot];
    return !mode.ref&&!mode.is_long&&mode.i==task.dispatch_mode;
}
static bool timer_bind_dispatched_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                         int canvas,const Method& native,TimerFrameTask& out) {
    if(VMS_EXEC(g_speed_cap)!=60||&stack!=&t.frames||
       (stack.size()!=3&&stack.size()!=4)||startup_live())return false;
    const auto& caller=stack[2];
    const auto& leaf=stack.back();
    const bool rectangle=stack.size()==4;
    const auto& queue=stack[1];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto* run=caller.method;
    if(!run||run->name!="run"||run->desc!="()V"||run->flags!=0x0011||!run->handlers.empty()||
       caller.pc!=caller.op_pc+3||!caller.stack.empty()||caller.locals.empty()||caller.locals[0].ref!=canvas||
       !queue.method||queue.op_pc!=289||queue.pc!=292||queue.locals.size()<2||!queue.stack.empty()||
       classes[queue.method->class_id].name!="java/util/TimerQueue"||queue.method->name!="run"||
       queue.method->desc!="()V")return false;
    const int q=queue.locals[0].ref,tick=queue.locals[1].ref,midlet=VMS_EXEC(g_midlet);
    auto live=[&](int ref){return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls>=0&&!heap[ref].is_array;};
    if(!live(q)||!live(tick)||!live(midlet)||!live(canvas)||!live(t.ref)||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=q||heap[q].cls!=queue.method->class_id)return false;
    const int tc=heap[tick].cls,mc=heap[midlet].cls,cc=heap[canvas].cls;
    const auto& cls=classes[tc];
    if(run->class_id!=tc||cls.super_id<0||classes[cls.super_id].name!="java/util/TimerTask"||
       find_method(tc,"run","()V",true)!=run||!native.native||native.name!="repaint"||
       classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(cc,"repaint","()V",true)!=&native)return false;
    if(rectangle) {
        if(!leaf.method||leaf.method->name!="repaint"||leaf.method->desc!="(IIII)V"||
           classes[leaf.method->class_id].name!="javax/microedition/lcdui/Canvas"||
           find_method(cc,"repaint","(IIII)V",true)!=leaf.method||leaf.op_pc!=48||leaf.pc!=51||
           leaf.method->max_locals!=5||leaf.locals.size()<5||leaf.locals[0].ref!=canvas||
           !leaf.stack.empty())return false;
        // Frame storage reserves VM scratch locals beyond the classfile slots.
        constexpr int requested[]{0,0,240,320};
        for(size_t i=0;i<std::size(requested);++i) {
            const auto& arg=leaf.locals[i+1];
            if(arg.is_long||arg.ref||arg.i!=requested[i])return false;
        }
    }

    constexpr int cp=-1;
    int midlet_op=-1,canvas_op=-1,mode_op=1,mode=-1,holder_op=-1;
    if(!rectangle&&run->code.size()==120&&timer_dispatch_match(*run,0,
       {0x2a,0xb4,cp,cp,0xaa,0,0,0,0,0,0,115,0,0,0,0,0,0,0,3,0,0,0,32,0,0,0,92,
        0,0,0,105,0,0,0,115})) {
        if(caller.op_pc==92&&timer_dispatch_match(*run,36,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x4b})&&
           timer_dispatch_match(*run,91,{0x2a,0xb6,cp,cp,0xb1})) {
            midlet_op=37;canvas_op=40;mode=0;
        } else if(caller.op_pc==105&&timer_dispatch_match(*run,96,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4b,0xb6,cp,cp,0xb1})) {
            midlet_op=97;canvas_op=100;mode=1;
        }
    } else if(rectangle&&run->code.size()==86&&caller.op_pc==55&&timer_dispatch_match(*run,24,
       {0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb4,cp,cp,0x05,0xa0,0,24,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4b,0x03,0x03,0x11,0,240,0x11,1,64,0xb6,cp,cp,0xb1})&&
       timer_dispatch_operand(*run,25)==timer_dispatch_operand(*run,39)) {
        midlet_op=39;canvas_op=42;holder_op=28;mode_op=31;mode=2;
    } else if(!rectangle&&run->code.size()==86&&caller.op_pc==82&&timer_dispatch_match(*run,59,
       {0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb4,cp,cp,0x06,0xa0,0,15,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4b,0xb6,cp,cp,0xb1})&&
       timer_dispatch_operand(*run,60)==timer_dispatch_operand(*run,74)) {
        midlet_op=74;canvas_op=77;holder_op=63;mode_op=66;mode=3;
    }
    if(midlet_op<0)return false;
    const auto* binding=timer_dispatch_field(*run,midlet_op,tc,"L"+classes[mc].name+";");
    const auto* target=timer_dispatch_field(*run,canvas_op,mc,"L"+classes[cc].name+";");
    const int repaint_op=timer_dispatch_operand(*run,caller.op_pc);
    std::string owner,name,desc;
    if(!binding||!target||!pacing_resolve_member(cls,repaint_op,owner,name,desc)||
       owner!="javax/microedition/lcdui/Canvas"||name!="repaint"||desc!=(rectangle?"(IIII)V":"()V"))return false;

    int holder_cls=tc,holder_slot=-1;
    if(holder_op>=0) {
        const auto& midlet_fields=heap[midlet].fields;
        std::string holder_owner,holder_name,holder_type;
        if(!pacing_resolve_member(cls,timer_dispatch_operand(*run,holder_op),holder_owner,holder_name,holder_type)||
           holder_type.size()<3||holder_type.front()!='L'||holder_type.back()!=';')return false;
        const auto* field=timer_dispatch_field(*run,holder_op,mc,holder_type);
        if(!field||size_t(field->slot)>=midlet_fields.size())return false;
        const int holder=midlet_fields[field->slot].ref;
        if(!live(holder)||holder_type!="L"+classes[heap[holder].cls].name+";")return false;
        holder_slot=field->slot;holder_cls=heap[holder].cls;
    }
    const auto* state=timer_dispatch_field(*run,mode_op,holder_cls,"I");
    int64_t signed_period=0,scheduled=0;
    if(!state||!timer_field_long(tick,"period",signed_period,true)||signed_period!=-100||
       !timer_field_long(tick,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    out={q,tick,heap[q].generation,heap[tick].generation,100,scheduled};
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.async_midlet=midlet;out.midlet_generation=heap[midlet].generation;
    out.task_midlet_slot=binding->slot;out.midlet_canvas_slot=target->slot;
    out.dispatch_holder_slot=holder_slot;out.dispatch_holder_class=holder_cls;
    out.dispatch_mode_slot=state->slot;out.dispatch_mode=mode;
    if(rectangle) {
        // The display selector also points at this Canvas during loading
        // and results. Bind the paint and directional input to one live round.
        const auto* paint=find_method(cc,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
        const auto* key=find_method(cc,"keyPressed","(I)V",true);
        if(!paint||paint->class_id!=cc||!key||key->class_id!=cc||
           !timer_dispatch_match(*paint,0,{0x2a,0xb4,cp,cp,0x9a,0x58,0xcd})||
           !timer_dispatch_match(*paint,14,{0x2a,0xb4,cp,cp,0xab})||
           !timer_dispatch_match(*paint,808,{0x2a,0xb4,cp,cp,0x05,0xa0,0x01,0xfe})||
           !timer_dispatch_match(*key,408,{0x2a,0xb4,cp,cp,0x9a,0,0xe8,0x2a,0xb4,cp,cp,0xaa,
              0,0,0,33,0,0,0,0,0,0,0,0,0,0,0,17,0x2a,0xb4,cp,cp,0x05,0xa0,0,0xcb}))return false;
        const auto* paused=timer_dispatch_field(*paint,1,cc,"Z");
        const auto* screen=timer_dispatch_field(*paint,15,cc,"I");
        const auto* round=timer_dispatch_field(*paint,809,cc,"I");
        if(!paused||paused!=timer_dispatch_field(*key,409,cc,"Z")||
           !screen||screen!=timer_dispatch_field(*key,416,cc,"I")||
           !round||round!=timer_dispatch_field(*key,437,cc,"I"))return false;
        out.scene_guards[0]={canvas,cc,paused->slot,0,heap[canvas].generation,false};
        out.scene_guards[1]={canvas,cc,screen->slot,0,heap[canvas].generation,false};
        out.scene_guards[2]={canvas,cc,round->slot,2,heap[canvas].generation,false};
    }
    return async_timer_isolated(out,t);
}

static bool timer_bind_static_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                      int canvas,const Method& native,TimerFrameTask& out) {
    if(VMS_EXEC(g_speed_cap)!=60||&stack!=&t.frames||stack.size()!=4||startup_live())return false;
    const auto& caller=stack.back();
    const auto& tick=stack[2];
    const auto& queue=stack[1];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto* run=tick.method;
    const auto* update=caller.method;
    if(!run||run->flags!=0x0011||run->code.size()!=13||!run->handlers.empty()||
       tick.op_pc!=9||tick.pc!=12||!tick.stack.empty()||
       !update||update->code.size()!=1273||update->flags!=0x0010||update->desc!="()V"||!update->handlers.empty()||
       caller.op_pc!=1269||caller.pc!=1272||!caller.stack.empty()||caller.locals.empty()||
       !queue.method||queue.op_pc!=289||queue.pc!=292||!queue.stack.empty()||
       queue.locals.size()<2||!native.native||native.name!="repaint"||
       classes[native.class_id].name!="javax/microedition/lcdui/Canvas")return false;
    constexpr int cp=-1;
    if(!timer_dispatch_match(*run,0,{0xb2,cp,cp,0xc6,0,9,0xb2,cp,cp,0xb6,cp,cp,0xb1})||
       !timer_dispatch_match(*update,0,{0x2a,0x59,0xb4,cp,cp,0x04,0x60,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x10,24,
           0xa0,0,8,0x2a,0x03,0xb5,cp,cp})||
       !timer_dispatch_match(*update,1244,{0x2a,0x59,0xb4,cp,cp,0x04,0x64,0xb5,cp,cp,0x2a,0xb4,cp,cp,
           0x9a,0,8,0x2a,0x04,0xb5,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0xb1})||
       timer_dispatch_operand(*run,0)!=timer_dispatch_operand(*run,6)||
       timer_dispatch_operand(*update,2)!=timer_dispatch_operand(*update,7)||
       timer_dispatch_operand(*update,2)!=timer_dispatch_operand(*update,11)||
       timer_dispatch_operand(*update,2)!=timer_dispatch_operand(*update,21)||
       timer_dispatch_operand(*update,1246)!=timer_dispatch_operand(*update,1251)||
       timer_dispatch_operand(*update,1246)!=timer_dispatch_operand(*update,1255))return false;
    const int receiver=caller.locals[0].ref;
    if(receiver<=0||size_t(receiver)>=heap.size()||canvas<=0||size_t(canvas)>=heap.size()||
       heap[receiver].cls!=update->class_id||heap[canvas].cls<0||
       find_method(heap[canvas].cls,"repaint","()V",true)!=&native||
       !timer_dispatch_field(*update,2,update->class_id,"I")||
       !timer_dispatch_field(*update,1246,update->class_id,"I")||
       !timer_dispatch_field(*update,1263,update->class_id,"Z"))return false;
    std::string owner,name,desc;
    if(!pacing_resolve_member(classes[run->class_id],timer_dispatch_operand(*run,0),owner,name,desc)||
       desc!="L"+owner+";")return false;
    const auto cls=VMS_CL(g_class_index).find(owner);
    if(cls==VMS_CL(g_class_index).end()||!class_assignable(update->class_id,cls->second))return false;
    const auto* selected=find_field(cls->second,name,desc);
    if(!selected||selected->owner!=cls->second||!selected->is_static||(selected->flags&0x0040)||selected->slot<0||
       !pacing_resolve_member(classes[run->class_id],timer_dispatch_operand(*run,9),owner,name,desc)||
       owner!=classes[cls->second].name||name!=update->name||desc!="()V"||
       find_method(update->class_id,name,desc,true)!=update)return false;
    if(!pacing_resolve_member(classes[update->class_id],timer_dispatch_operand(*update,1266),owner,name,desc)||
       owner!=classes[cls->second].name||desc!="L"+classes[heap[canvas].cls].name+";")return false;
    const auto* current=find_field(cls->second,name,desc);
    if(!current||current->owner!=cls->second||!current->is_static||(current->flags&0x0040)||current->slot<0||
       !pacing_resolve_member(classes[update->class_id],timer_dispatch_operand(*update,1269),owner,name,desc)||
       owner!="javax/microedition/lcdui/Canvas"||name!="repaint"||desc!="()V")return false;
    if(!timer_drawing_task(t,out,true)||out.period_ms!=100||out.task!=queue.locals[1].ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=out.queue)return false;
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.static_owner=cls->second;out.static_receiver_slot=selected->slot;out.static_canvas_slot=current->slot;
    out.dispatch_receiver=receiver;out.dispatch_receiver_generation=heap[receiver].generation;
    return async_timer_isolated(out,t);
}
