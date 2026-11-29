static bool timer_bind_delegated_repaint(const JavaThreadContext& thread,const std::vector<Frame>& frames,int canvas,
                                         const Method& native,TimerFrameTask& out) {
    if(speed_period_us()!=16667||startup_live()||&frames!=&thread.frames||frames.size()!=4||
       !native.native||native.name!="repaint"||native.desc!="()V")return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto& update=frames.back();
    const auto& dispatch=frames[2];
    const auto& queue=frames[1];
    const int midlet=VMS_EXEC(g_midlet);
    if(midlet<=0||size_t(midlet)>=heap.size()||!update.method||!dispatch.method||!queue.method||
       update.locals.empty()||update.locals[0].ref!=canvas||dispatch.locals.empty()||queue.locals.size()<2||
       update.method->flags!=0x0011||update.method->desc!="()V"||!update.method->handlers.empty()||
       dispatch.method->flags!=0x0011||!dispatch.method->handlers.empty()||
       update.pc!=update.op_pc+3||dispatch.pc!=dispatch.op_pc+3||queue.op_pc!=289||queue.pc!=292)return false;
    const int cc=heap[canvas].cls,mc=heap[midlet].cls;
    if(cc<0||mc<0||update.method->class_id!=cc||find_method(cc,"repaint","()V",true)!=&native||
       classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       !timer_drawing_task(thread,out,true)||out.period_ms!=60||out.task!=dispatch.locals[0].ref||
       out.task!=queue.locals[1].ref||out.queue!=queue.locals[0].ref)return false;
    const int tc=heap[out.task].cls;
    if(tc!=dispatch.method->class_id||find_method(tc,"run","()V",true)!=dispatch.method)return false;
    const auto& owner=classes[tc];
    constexpr int cp=-1;
    const bool singleton=update.op_pc==7148;
    const int helper=singleton?60:50;
    if(dispatch.op_pc!=helper||
       !frame_wait_member(owner,frame_wait_operand(*dispatch.method,helper,0xb6),classes[cc].name.c_str(),
                          update.method->name.c_str(),"()V")||
       !frame_wait_bytes(*update.method,update.op_pc-1,{0x2a,0xb6,cp,cp,0xb1}))return false;
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.async_midlet=midlet;out.midlet_generation=heap[midlet].generation;

    auto slot=[&](const Method& m,int pc,int op,int c,const std::string& desc) {
        const auto* field=timer_counter_field(m,pc,op,c,desc);
        return field?field->slot:-1;
    };
    out.midlet_canvas_slot=slot(*dispatch.method,helper-3,0xb4,mc,"L"+classes[cc].name+";");
    if(out.midlet_canvas_slot<0)return false;
    if(singleton) {
        if(dispatch.method->code.size()!=81||
           !frame_wait_bytes(*dispatch.method,41,{0x2a,0xb4,cp,cp,0xb2,cp,cp,0xb4,cp,cp,0xa6,0,13,0xb2,
                                               cp,cp,0xb4,cp,cp,0xb6,cp,cp,0xb1})||
           frame_wait_operand(*dispatch.method,45,0xb2)!=frame_wait_operand(*dispatch.method,54,0xb2)||
           frame_wait_operand(*dispatch.method,48,0xb4)!=frame_wait_operand(*dispatch.method,57,0xb4)||
           frame_wait_operand(*dispatch.method,13,0xb5)!=frame_wait_operand(*dispatch.method,42,0xb4)||
           !frame_wait_bytes(*update.method,25,{0x2a,0xb4,cp,cp,0x9a,cp,cp,0x2a,0xb4,cp,cp,0x9a,cp,cp,
                                              0x2a,0xb4,cp,cp,0x99,cp,cp}))return false;
        out.delegated_singleton_slot=slot(*dispatch.method,54,0xb2,mc,"L"+classes[mc].name+";");
        out.delegated_current_slot=slot(*dispatch.method,42,0xb4,tc,"Ljavax/microedition/lcdui/Canvas;");
        if(out.delegated_singleton_slot<0||out.delegated_current_slot<0)return false;
        for(int i=0;i<3;++i) {
            out.delegated_slots[i]=slot(*update.method,26+7*i,0xb4,cc,"Z");
            if(out.delegated_slots[i]<0)return false;
        }
    } else {
        if(dispatch.method->code.size()!=54||
           !frame_wait_bytes(*dispatch.method,0,{0x2a,0xb4,cp,cp,0xab})||
           !frame_wait_bytes(*dispatch.method,43,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb6,cp,cp,0xb1})||
           !frame_wait_bytes(*update.method,0,{0x2a,0xb4,cp,cp,0x99,0,6,0xa7,cp,cp,
                                             0x2a,0xb4,cp,cp,0x99,0,6,0xa7,cp,cp,
                                             0x2a,0xb4,cp,cp,0x99,0,6,0xa7,cp,cp})||
           !frame_wait_bytes(*update.method,159,{0x2a,0xb4,cp,cp,0x05,0xa0,cp,cp}))return false;
        out.update_mode_slot=slot(*dispatch.method,1,0xb4,tc,"I");
        out.task_midlet_slot=slot(*dispatch.method,44,0xb4,tc,"L"+classes[mc].name+";");
        if(out.update_mode_slot<0||out.task_midlet_slot<0)return false;
        for(int i=0;i<3;++i) {
            out.delegated_slots[i]=slot(*update.method,1+10*i,0xb4,cc,"Z");
            if(out.delegated_slots[i]<0)return false;
        }
        const auto* key=find_method(cc,"keyPressed","(I)V",false);
        if(!key||!frame_wait_bytes(*key,1409,{0x2a,0x04,0xb5,cp,cp,0x2a,0x03,0xb5,cp,cp,
                                             0x2a,0x03,0xb5,cp,cp,0x2a,0x05,0xb5,cp,cp})||
           frame_wait_operand(*key,1426,0xb5)!=frame_wait_operand(*update.method,160,0xb4))return false;
        out.delegated_slots[3]=slot(*key,1411,0xb5,cc,"Z");
        out.delegated_slots[4]=slot(*update.method,160,0xb4,cc,"I");
        if(out.delegated_slots[3]<0||out.delegated_slots[4]<0)return false;
        out.delegated_active_mask=1u<<3;
    }
    return async_timer_isolated(out,thread);
}
