static bool locked_ack_bind(const Method& method,LockedAckFrame& proof) {
    if(method.code.size()!=957||method.name!="run"||method.desc!="()V"||
       method.native||method.flags!=0x0011||method.max_stack!=5||method.max_locals!=4)return false;
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return false;
    auto field=[&](int cp,const char* type) {
        const auto* f=wrapped_wait_field(cls,cid,cp,type,false,true);
        return f&&!(f->flags&0x0040)&&f->slot>=0?f->slot+1:0;
    };
    const auto binding=recognize_locked_ack(method.code,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        field,method.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception");});
    if(!binding.valid())return false;
    const auto* paint=find_method(cid,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
    constexpr int any=-1;
    if(!paint||paint->class_id!=cid||paint->native||paint->flags!=0x0014||paint->code.size()!=162||
       !frame_wait_bytes(*paint,0,{0x2a,0x2b,0xb5,any,any,0x2a,0x59,0xb4,any,any,4,0x60,0xb5,any,any,
                                  0x2a,0xb4,any,any,0x99,0,142})||
       !frame_wait_bytes(*paint,29,{0x2a,0xb4,any,any,0x9a,0,79})||
       !frame_wait_bytes(*paint,112,{0x2a,0xb4,any,any,0x2b,0xb6,any,any,0xb1}))return false;
    auto cp=[&](int pc){return pure_wait_detail::u2(paint->code,pc);};
    if(field(cp(7),"I")!=field(binding.ack,"I")||field(cp(12),"I")!=field(binding.ack,"I")||
       field(cp(30),"I")!=field(binding.scene,"I")||!field(cp(16),"Z"))return false;
    proof.method=&method;proof.paint=paint;
    proof.anchor=field(binding.anchor,"J")-1;proof.elapsed=field(binding.elapsed,"J")-1;
    proof.period=field(binding.period,"J")-1;proof.ack=field(binding.ack,"I")-1;
    proof.running=field(binding.run,"Z")-1;proof.scene=field(binding.scene,"I")-1;
    proof.visible=field(cp(16),"Z")-1;
    return true;
}
static bool locked_ack_live(const JavaThreadContext& t,const Frame& fr,int canvas,bool drawn) {
    const auto& s=t.locked_ack_frame;
    const auto& heap=VMS_HEAP(g_heap);
    if(!s.method||fr.method!=s.method||!speed_period_us()||s.cap!=VMS_EXEC(g_speed_cap)||
       s.epoch!=resver::g_epoch||canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].generation!=s.generation||
       fr.method->class_id!=heap[canvas].cls||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       r4::state.active||startup_live()||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       !VMS_EXEC(g_game_clock).initialized||VMS_EXEC(g_game_clock).paused||
       owned_clock_timer_conflict(t)||t.interrupt_exception||thread_interrupted(t.ref)||
       t.frames.size()!=2||fr.locals.size()!=4||fr.locals[0].ref!=canvas||fr.locals[1].ref!=canvas||
       !local_repaint_yield_owner(t,fr,canvas)||!frame_wait_unshared_monitor(canvas,t)||
       !frame_wait_floor_uncontended(canvas,t))return false;
    const auto& fields=heap[canvas].fields;
    auto valid=[&](int slot){return slot>=0&&size_t(slot)<fields.size();};
    for(int slot:{s.running,s.scene,s.visible,s.ack,s.anchor,s.elapsed,s.period})if(!valid(slot))return false;
    return fields[s.running].i==1&&fields[s.scene].i!=0&&fields[s.visible].i==1&&
        fields[s.ack].i==int(drawn)&&fields[s.anchor].is_long&&fields[s.anchor].l==s.start_ms&&
        fields[s.period].is_long&&fields[s.period].l==100;
}
static void speed_locked_ack_repaint(int canvas) {
    if(!speed_period_us()||canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size())return;
    auto& t=current_context();auto& s=t.locked_ack_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(stack!=&t.frames||stack->size()!=2||stack->back().op_pc!=881)return;
    const auto& fr=stack->back();
    if(s.method!=fr.method||s.epoch!=resver::g_epoch) {
        s={};
        if(!locked_ack_bind(*fr.method,s))return;
    }
    s.request=0;s.completed_us=0;s.canvas=canvas;s.cap=VMS_EXEC(g_speed_cap);s.epoch=resver::g_epoch;
    const auto& heap=VMS_HEAP(g_heap);
    s.generation=heap[canvas].generation;
    if(s.anchor<0||size_t(s.anchor)>=heap[canvas].fields.size()||VMS_RS(g_repaint))return;
    s.start_ms=heap[canvas].fields[s.anchor].l;
    if(!locked_ack_live(t,fr,canvas,false))return;
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!serial||serial==UINT64_MAX)return;
    s.started_us=paint_clock_us();s.draws=t.owned_draws;s.request=serial;
}
static bool speed_locked_ack_yield(const JavaThreadContext& t) {
    const auto& s=t.locked_ack_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    return s.request&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&stack==&t.frames&&
        !stack->empty()&&stack->back().op_pc==887&&locked_ack_live(t,stack->back(),s.canvas,false);
}
static uint64_t speed_locked_ack_paint_token(const JavaThreadContext* t,int canvas,const Method* paint) {
    if(!t)return 0;
    const auto& s=t->locked_ack_frame;
    return s.request&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&s.canvas==canvas&&
        s.paint==paint&&t->owned_draws==s.draws&&!t->frames.empty()&&
        locked_ack_live(*t,t->frames.back(),canvas,false)?s.request:0;
}
static void speed_locked_ack_painted(JavaThreadContext* owner,uint64_t token) {
    if(!token||!owner)return;
    auto& s=owner->locked_ack_frame;
    if(s.request==token&&token==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
       owner->owned_draws==s.draws+1&&!owner->frames.empty()&&
       owner==VMS_EXEC(g_speed_budget_owner)&&owner->frame_due_us>0&&!VMS_RS(g_repaint)&&
       locked_ack_live(*owner,owner->frames.back(),s.canvas,true))s.completed_us=paint_clock_us();
}
static bool speed_locked_ack_compare(const Frame& fr,int pc,const Value& left,const Value& right) {
    if(pc!=935||!left.is_long||!right.is_long||left.l<0||left.l>=right.l)return false;
    auto& owner=current_context();auto& s=owner.locked_ack_frame;
    if(s.method!=fr.method||!s.request||!s.completed_us||VMS_RS(g_repaint)||
       VMS_EXEC(g_active_stack)!=&owner.frames||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       owner.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&owner||owner.frame_due_us<=0||
       paint_clock_us()-s.completed_us>speed_period_us()||paint_clock_us()-s.started_us>100000||
       !locked_ack_live(owner,fr,s.canvas,true))return false;
    const auto& fields=VMS_HEAP(g_heap)[s.canvas].fields;
    if(!fields[s.elapsed].is_long||fields[s.elapsed].l!=left.l||fields[s.period].l!=right.l)return false;
    // Keep the real elapsed field and clock mapping. Only the comparison
    // between the acknowledgement and the original monitor exit spends credit.
    s.request=0;s.completed_us=0;owner.frame_due_us=0;owner.auto_fps.reset();
    if(wait_trace_on)log_line("LOCKED_ACK_FRAME compare_bci=935 elapsed_ms="+std::to_string(left.l)+
        " period_ms="+std::to_string(right.l));
    return true;
}
