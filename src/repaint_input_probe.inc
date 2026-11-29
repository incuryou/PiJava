// At 60, give a pending Canvas repaint back to the normal host scheduler.
// The next interpreter turn resumes at the original PC, runs both original
// flag writers and calls any original input handler which becomes applicable.
static void repaint_input_probe(int canvas,const Method* repaint) {
    auto* ctx=VMS_EXEC(g_running_thread);
    if(!ctx||ctx->frames.empty())return;
    const auto& fr=ctx->frames.back();
    if(fr.op_pc!=8||fr.pc!=11||fr.method->code.size()!=40)return;
    const auto& exec=VMS_EXEC(g_exec_ctx);
    const auto& draw=VMS_DIAG(g_p1);
    if(VMS_EXEC(g_speed_cap)!=60||!ctx->ref||!ctx->owned_draws||!VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_run_depth)!=1||VMS_EXEC(g_pump_depth)!=1||exec.native_call_depth!=1||
       VMS_EXEC(g_active_stack)!=&ctx->frames||canvas<=0||canvas!=VMS_RS(g_current)||
       canvas!=VMS_RS(g_shown)||VMS_RS(g_paint_depth)||VMS_RS(g_fb_dirty)||
       VMS_EXEC(g_speed_budget_owner)!=ctx||!(draw.draw_canvas==resource_key_of(canvas))||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_speed_frame_open)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_game_clock).paused||VMS_EXEC(g_game_clock).scale!=1.0||
       !VMS_EXEC(g_serial_calls).empty()||
       !exec.startup.inputs.empty()||!VMS_PLAT(g_pressed_keys).empty()||VMS_PLAT(g_key_states)||r4::state.active||startup_live()||
       VMS_DIAG(g_p1_profile).active||jit236::active_code_calls()||
       !fr.entry_checked||fr.init_class>=0||fr.sync_acquired||fr.cooperative_poll.frame_paced||
       fr.method->name!="run"||fr.method->desc!="()V"||(fr.method->flags&0x0028)||
       !fr.method->handlers.empty()||!fr.stack.empty()||fr.locals.empty()||fr.locals[0].is_long||
       fr.locals[0].ref!=canvas||!repaint->native||repaint->desc!="()V"||
       VMS_CL(g_classes)[repaint->class_id].name!="javax/microedition/lcdui/Canvas")return;
    const auto deadline=exec.native_poll_host_deadline_us;
    if(deadline<=0||repaint_input_probe_deadline==deadline)return;
    repaint_input_probe_deadline=deadline;
    if(ctx->state!=ThreadState::Runnable||ctx->unhandled||ctx->service_repaints_deferred||
       ctx->interrupt_exception||thread_interrupted(ctx->ref)||ctx->owned_clock_wait.origin||
       ctx->auto_fps.verified_gate_seen||ctx->auto_fps.grouped_update()||p7_pending_ends()||
       thread_field(ctx->ref,"target","Ljava/lang/Runnable;").ref!=canvas)return;
    for(const auto& t:VMS_EXEC(g_threads))if(&t!=ctx&&t.state!=ThreadState::Terminated)return;
    const auto& main=VMS_EXEC(g_main_thread);
    if(!main.frames.empty()&&main.state!=ThreadState::Terminated)return;
    for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==ctx&&m.second.depth>0)return;

    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto& method=*fr.method;
    const auto& code=method.code;
    const auto& owner=classes[method.class_id];
    ++repaint_input_probe_checked;
    if(!repaint_input_run_shape(code))return;
    auto cp=[](const auto& c,int pc){return (int(c[pc+1])<<8)|c[pc+2];};
    auto object_type=[&](int ref){
        if(ref<=0||size_t(ref)>=heap.size()||heap[ref].is_array||heap[ref].cls<0||size_t(heap[ref].cls)>=classes.size())return -1;
        return heap[ref].cls;
    };
    const auto field=[&](const Class& origin,int index,int object,bool boolean)->const Value* {
        if(index<=0||size_t(index)>=origin.cp.size()||origin.cp[index].tag!=9)return nullptr;
        std::string cls,name,sig;
        if(!pacing_resolve_member(origin,index,cls,name,sig)||
           (boolean?sig!="Z":(sig.size()<3||sig.front()!='L'||sig.back()!=';')))return nullptr;
        const auto found=VMS_CL(g_class_index).find(cls);
        const auto type=object_type(object);
        if(type<0||found==VMS_CL(g_class_index).end()||!class_assignable(type,found->second))return nullptr;
        const auto* f=find_field(found->second,name,sig);
        if(!f||f->is_static||(f->flags&0x0040)||f->slot<0||size_t(f->slot)>=heap[object].fields.size())return nullptr;
        return &heap[object].fields[f->slot];
    };
    const auto* guard_receiver=field(owner,cp(code,1),canvas,false);
    if(!guard_receiver||guard_receiver->is_long)return;
    const auto target=object_type(guard_receiver->ref);
    if(target<0)return;
    const auto resolve=[&](int index,const char* sig,int type)->const Method* {
        if(index<=0||size_t(index)>=owner.cp.size()||owner.cp[index].tag!=10)return nullptr;
        std::string cls,name,desc;
        if(!pacing_resolve_member(owner,index,cls,name,desc)||desc!=sig)return nullptr;
        const auto found=VMS_CL(g_class_index).find(cls);
        if(found==VMS_CL(g_class_index).end()||(type>=0&&!class_assignable(type,found->second)))return nullptr;
        return find_method(type<0?found->second:type,name,desc,true);
    };
    const auto* guard=resolve(cp(code,4),"()V",target);
    if(!guard||guard->native||(guard->flags&0x0028)||!repaint_input_guard_shape(guard->code))return;
    for(const auto& h:guard->handlers)if(h.pc<7||h.pc==41||h.start<7||h.end>41)return;
    const auto* done=field(classes[guard->class_id],cp(guard->code,1),guard_receiver->ref,true);
    if(!done||done->ref||done->is_long||done->i!=1)return;
    const Field* last=nullptr;
    for(int at:{11,24}){
        const auto* helper=resolve(cp(code,at),"()Z",-1);
        if(!helper||helper->native||(helper->flags&0x0028)!=8||!helper->handlers.empty()||
           helper->max_locals<1||!repaint_input_flag_shape(helper->code))return;
        const auto& cl=classes[helper->class_id];
        if(cl.init_state!=2)return;
        const auto index=cp(helper->code,0);
        std::string cln,fn,desc;
        if(!pacing_resolve_member(cl,index,cln,fn,desc)||desc!="Z")return;
        const auto* f=pacing_loaded_static_integral(cl,index);
        if(!f||(f->flags&0x0010)||classes[f->owner].init_state!=2||
           (last&&last->owner==f->owner&&last->slot==f->slot))return;
        const auto& v=classes[f->owner].statics[f->slot];
        if(v.ref||v.is_long||v.i!=0)return;
        last=f;
    }
    ++repaint_input_probe_hits;
    VMS_EXEC(g_yield)=true;
    VMS_EXEC(g_repaint_yield_handoff)=true;
}
