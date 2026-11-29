static bool repeat_sync_live(const JavaThreadContext& t,const Frame& fr,const RepeatedFrameSleep& s) {
    const auto& f=VMS_HEAP(g_heap)[s.canvas].fields;
    if(s.cap!=16667||fr.locals[0].ref!=s.canvas||fr.sync_monitor||
       VMS_EXEC(g_midlet_resume)||!f[s.active_slot].i||f[s.pause_slot].i!=0||
       !f[s.anchor_slot].is_long||f[s.anchor_slot].ref||f[s.anchor_slot].l!=s.anchor||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.canvas)return false;
    for(const auto& entry:VMS_EXEC(g_monitors))
        if(entry.second.owner==&t&&entry.second.depth>0)return false;
    return true;
}

static void speed_repeat_sync_painted(JavaThreadContext& t,int canvas) {
    if(speed_period_us()!=16667||!t.frame_due_us||!t.owned_draws||t.owned_draws==UINT64_MAX||
       t.state!=ThreadState::Runnable||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       t.frames.size()<2||t.ref<=0||size_t(t.ref)>=VMS_HEAP(g_heap).size()||
       canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size())return;
    const auto& helper=t.frames.back();
    const size_t depth=t.frames.size()-1;
    const auto& parent=t.frames[depth-1];
    const auto* method=parent.method;
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    if(!method||method->native||method->name!="run"||method->desc!="()V"||method->flags!=0x0011||
       parent.op_pc<1||parent.pc!=parent.op_pc+3||!parent.stack.empty()||parent.locals.empty()||
       !helper.method||helper.method->flags!=0x0011||helper.method->native||helper.method->code.size()!=9||
       helper.op_pc!=5||helper.pc!=8||helper.locals.empty()||helper.locals[0].ref!=canvas||!helper.stack.empty()||
       !helper.method->handlers.empty()||!frame_wait_bytes(*helper.method,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1})||
       parent.locals[0].ref!=canvas||find_method(heap[canvas].cls,"run","()V",true)!=method)return;
    const auto& helper_class=classes[helper.method->class_id];
    const char* cv="javax/microedition/lcdui/Canvas";
    if(!wrapped_wait_canvas_call(helper_class,frame_wait_operand(*helper.method,1,0xb6),"repaint","()V")||
       !wrapped_wait_canvas_call(helper_class,frame_wait_operand(*helper.method,5,0xb6),"serviceRepaints","()V")||
       !frame_wait_canvas_native(heap[canvas].cls,"repaint","()V",cv)||
       !frame_wait_canvas_native(heap[canvas].cls,"serviceRepaints","()V",cv))return;

    const auto& cls=classes[method->class_id];
    const int draw=parent.op_pc-1;
    const auto shape=recognize_sync_retry_sleep(method->code,draw,jvm_op_length,method->handlers,[&](int cp){
        return frame_wait_catch_is(cls,cp,"java/lang/Exception")||frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");
    });
    if(!shape.valid()||size_t(shape.elapsed_local+1)>=parent.locals.size()||
       wrapped_wait_method(cls,frame_wait_operand(*method,draw+1,0xb6),nullptr,"()V",true)!=helper.method)return;
    const auto member=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,frame_wait_operand(*method,pc,method->code[pc]),owner,name,desc);
    };
    const int tail=shape.tail;
    const int anchor_cp=frame_wait_operand(*method,8,0xb5);
    const auto* anchor=wrapped_wait_field(cls,method->class_id,anchor_cp,"J",false,true);
    if(!anchor||anchor->flags!=2||frame_wait_operand(*method,tail+13,0xb4)!=anchor_cp||
       frame_wait_operand(*method,tail+65,0xb5)!=anchor_cp||
       !member(5,"java/lang/System","currentTimeMillis","()J")||
       !member(tail+6,"java/lang/System","currentTimeMillis","()J")||
       !member(tail+36,"java/lang/Math","max","(II)I")||
       !member(shape.sleep_pc(),"java/lang/Thread","sleep","(J)V")||
       !member(draw+58,"java/lang/Object","wait","()V"))return;

    const auto flag=[&](int pc,const char* desc)->const Field* {
        std::string owner,name,type;
        const int cp=frame_wait_operand(*method,pc,0xb4);
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
           !pacing_resolve_member(cls,cp,owner,name,type)||type!=desc)return nullptr;
        const auto loaded=VMS_CL(g_class_index).find(owner);
        if(loaded==VMS_CL(g_class_index).end())return nullptr;
        const auto* field=find_field(heap[canvas].cls,name,type);
        return field&&field->owner==loaded->second&&!field->is_static&&field->flags==0x0040&&field->slot>=0?field:nullptr;
    };
    const auto* live=flag(21,"Z");
    const auto* pause=flag(draw+30,"I");
    const int state_cp=frame_wait_operand(*method,draw+30,0xb4);
    const auto& fields=heap[canvas].fields;
    if(!live||!pause||frame_wait_operand(*method,draw+45,0xb5)!=state_cp||
       frame_wait_operand(*method,draw+102,0xb4)!=state_cp||frame_wait_operand(*method,draw+154,0xb5)!=state_cp||
       size_t(std::max({anchor->slot,live->slot,pause->slot}))>=fields.size()||
       !fields[anchor->slot].is_long||fields[anchor->slot].l<=0)return;

    RepeatedFrameSleep proof;
    proof.loop=method;proof.sync=shape;proof.anchor_slot=anchor->slot;proof.anchor=fields[anchor->slot].l;
    proof.active_slot=live->slot;proof.pause_slot=pause->slot;
    proof.canvas=canvas;proof.cap=16667;proof.depth=depth;proof.request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    proof.draws=t.owned_draws-1;proof.due=t.frame_due_us;
    proof.canvas_generation=heap[canvas].generation;proof.worker_generation=heap[t.ref].generation;
    proof.epoch=resver::g_epoch;proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.started=paint_clock_us();
    if(!proof.request||proof.request==UINT64_MAX||!repeat_sync_live(t,parent,proof))return;
    speed_repeat_frame_cancel(t);
    t.repeated_frame_sleep=proof;
}

static bool repeat_sync_sample(const Frame& fr,const RepeatedFrameSleep& s,int64_t elapsed) {
    // The original sample remains in Java local 5 and becomes the next
    // anchor. Validate its relationship to the private elapsed operand.
    const auto& stamp=fr.locals[5];
    return stamp.is_long&&!stamp.ref&&stamp.l>=s.anchor&&stamp.l-s.anchor==elapsed&&
        stamp.l<=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
}
