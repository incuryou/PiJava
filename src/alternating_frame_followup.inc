static bool alternating_render_sleep_site(const JavaThreadContext& t,int canvas,int64_t requested) {
    const auto& heap=VMS_HEAP(g_heap);
    if(requested!=25||canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0||
       t.ref<=0||t.frames.empty())return false;
    const auto& current=t.frames.back();
    const auto* m=current.method;
    if(!m||current.pc!=current.op_pc+3||
       current.locals.empty()||!current.stack.empty()||current.init_class>=0)return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& cl=classes[m->class_id];
    constexpr int cp=-1;
    const auto sleep=[&](int at,int literal,int ms) {
        const int k=frame_wait_operand(*m,literal,0x14);
        return k>0&&size_t(k)<cl.cp.size()&&cl.cp[k].tag==5&&cl.cp[k].l==ms&&
            frame_wait_member(cl,frame_wait_operand(*m,at,0xb8),"java/lang/Thread","sleep","(J)V");
    };
    const int target=thread_field(t.ref,"target","Ljava/lang/Runnable;").ref;
    if(t.frames.size()!=3||current.locals[0].ref!=canvas||target!=canvas||!current.sync_acquired||
       m->flags!=0x0031||m->code.size()!=251||current.op_pc!=241||
       !frame_wait_bytes(*m,225,{0x2a,0xb8,cp,cp,0x2a,0xb4,cp,cp,0x65,0x88,0xb5,cp,cp,0x14,cp,cp,
            0xb8,cp,cp,0xb1,0x59,0x4d,0xb6,cp,cp,0xb1})||!sleep(241,238,25))return false;
    const auto& run=t.frames[1];
    if(!run.method||run.op_pc!=8||run.pc!=11||run.locals.empty()||run.locals[0].ref!=canvas||
       find_method(heap[canvas].cls,"run","()V",true)!=run.method||run.method->class_id!=m->class_id||
       run.method->code.size()!=17||!frame_wait_bytes(*run.method,0,{0x2a,0xb4,cp,cp,0x9a,0,7,
            0x2a,0xb6,cp,cp,0xb8,cp,cp,0xa7,255,242})||
       wrapped_wait_method(cl,frame_wait_operand(*run.method,8,0xb6),nullptr,"()V",true)!=m)return false;
    const auto& monitors=VMS_EXEC(g_monitors);
    const auto lock=monitors.find(canvas);
    return lock!=monitors.end()&&lock->second.owner==&t&&lock->second.depth==1&&
        std::none_of(monitors.begin(),monitors.end(),[&](const auto& item){
            return item.first!=canvas&&item.second.owner==&t&&item.second.depth>0;
        });
}

// Reuse one actual frame's completed wait for an immediately following
// update of the same Java loop. The ordinary paint path still enforces the cap.
static bool alternating_frame_followup_paid(const JavaThreadContext& t,int64_t requested) {
    const auto& prep=t.frame_prep;
    constexpr int cap=16667;
    if(requested!=25||speed_period_us()!=cap||prep.period!=cap||
       !prep.sleep_draws||prep.sleep_draws!=t.owned_draws||!prep.awaiting_draw||
       prep.awaiting_wake||prep.woke_us<=0||t.frame_due_us||!t.sleep_paced||
       prep.canvas!=VMS_RS(g_current)||prep.canvas!=VMS_RS(g_shown)||t.state!=ThreadState::Runnable||
       t.ref<=0||&t!=VMS_EXEC(g_speed_budget_owner)||VMS_EXEC(g_active_stack)!=&t.frames||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||g_timer_clock_owner||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||VMS_EXEC(g_lifecycle_busy)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236)||r4::state.active||!VMS_EXEC(g_game_clock).initialized||
       VMS_EXEC(g_game_clock).paused||t.interrupt_exception||thread_interrupted(t.ref))return false;
    const int canvas=prep.canvas;
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0||
       VMS_RS(g_repaint)||!(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)))return false;
    const auto now=paint_clock_us();
    if(now<prep.woke_us||now-prep.woke_us>cap||t.frames.empty())return false;
    const auto& current=t.frames.back();
    const auto* m=current.method;
    if(!m||current.pc!=current.op_pc+3||
       current.locals.empty()||!current.stack.empty()||current.init_class>=0)return false;
    return m==prep.sleep_method&&current.op_pc==prep.sleep_pc&&alternating_render_sleep_site(t,canvas,requested);
}
