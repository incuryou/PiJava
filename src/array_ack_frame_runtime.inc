static bool array_ack_bind(const Method& method,ArrayAckState& proof) {
    if(method.native||method.name!="run"||method.desc!="()V"||method.flags!=0x0011||
       method.code.size()!=119)return false;
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return false;
    auto field=[&](int cp,const char* d) {
        const auto* f=wrapped_wait_field(cls,cid,cp,d,false,true);
        return f&&!(f->flags&0x0040)&&f->slot>=0?f->slot+1:0;
    };
    const auto binding=recognize_array_ack(method.code,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        field,method.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception")||
            frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");});
    if(!binding.valid())return false;
    const auto* paint=find_method(cid,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
    // The real paint completion must clear the same acknowledgement field.
    // Runtime ownership and a single newly completed draw establish the credit;
    // the paint body and its nested Java update callbacks run unchanged.
    if(!paint||paint->class_id!=cid||paint->native||!(paint->flags&0x0010))return false;
    proof.method=&method;proof.paint=paint;
    proof.period_index=binding.period_index;
    proof.array_slot=field(binding.array,"[I")-1;
    proof.ack_slot=field(binding.ack,"I")-1;
    return true;
}

static bool array_ack_live(const JavaThreadContext& t,const Frame& fr,const ArrayAckState& s,int ack) {
    const auto& heap=VMS_HEAP(g_heap);
    if(s.method!=fr.method||!speed_period_us()||s.cap!=VMS_EXEC(g_speed_cap)||
       s.epoch!=resver::g_epoch||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||
       s.canvas<=0||size_t(s.canvas)>=heap.size()||heap[s.canvas].cls!=fr.method->class_id||
       heap[s.canvas].generation!=s.generation||s.array<=0||size_t(s.array)>=heap.size()||
       heap[s.array].generation!=s.array_generation||!heap[s.array].is_array||heap[s.array].array_desc!="[I"||
       (s.period_index<0||heap[s.array].elems.size()<=size_t(s.period_index))||r4::state.active||startup_live()||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||t.interrupt_exception||thread_interrupted(t.ref)||
       !local_repaint_yield_owner(t,fr,s.canvas)||owned_clock_timer_conflict(t)||
       t.frames.size()!=2||fr.locals.size()<3||fr.locals[0].ref!=s.canvas)return false;
    const auto& fields=heap[s.canvas].fields;
    const auto& cells=heap[s.array].elems;
    return s.array_slot>=0&&size_t(s.array_slot)<fields.size()&&fields[s.array_slot].ref==s.array&&
        s.ack_slot>=0&&size_t(s.ack_slot)<fields.size()&&fields[s.ack_slot].i==ack&&
        cells.get(s.period_index).i==s.period&&s.period>8&&s.period<=120&&
        fr.locals[1].is_long&&fr.locals[1].l==s.anchor;
}

static void speed_array_ack_repaint(int canvas) {
    if(!speed_period_us()||canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size())return;
    auto& t=current_context();
    auto& s=t.array_ack;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(stack!=&t.frames||stack->size()!=2||stack->back().op_pc!=94)return;
    const auto& fr=stack->back();
    if(s.method!=fr.method||s.epoch!=resver::g_epoch) {
        s={};
        if(!array_ack_bind(*fr.method,s))return;
    }
    s.epoch=resver::g_epoch;s.canvas=canvas;s.cap=VMS_EXEC(g_speed_cap);
    s.request=0;s.completed_us=0;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& object=heap[canvas];
    if(s.array_slot<0||size_t(s.array_slot)>=object.fields.size()||fr.locals.size()<3||!fr.locals[1].is_long||
       VMS_RS(g_repaint))return;
    const int array=object.fields[s.array_slot].ref;
    if(array<=0||size_t(array)>=heap.size()||(s.period_index<0||heap[array].elems.size()<=size_t(s.period_index)))return;
    s.array=array;s.generation=object.generation;s.array_generation=heap[array].generation;
    s.period=heap[array].elems.get(s.period_index).i;s.anchor=fr.locals[1].l;
    if(!array_ack_live(t,fr,s,1))return;
    const auto serial=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!serial||serial==UINT64_MAX)return;
    s.request=serial;s.draws=t.owned_draws;
}
static void speed_array_ack_sleep_handoff(const JavaThreadContext& t) {
    const auto& s=t.array_ack;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(s.request&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&stack==&t.frames&&
       !stack->empty()&&stack->back().op_pc==101&&VMS_EXEC(g_can_suspend)&&
       VMS_EXEC(g_run_depth)==1&&VMS_EXEC(g_pump_depth)==1&&!VMS_RS(g_paint_depth)&&VMS_RS(g_repaint)&&
       VMS_EXEC(g_repaint_owner_ref)==t.ref&&VMS_EXEC(g_repaint_yield_canvas)==s.canvas&&
       array_ack_live(t,stack->back(),s,1))
        VMS_EXEC(g_repaint_yield_handoff)=true;
}
static uint64_t speed_array_ack_token(const JavaThreadContext* t,int canvas,const Method* paint) {
    if(!t)return 0;
    const auto& s=t->array_ack;
    return s.request&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&s.canvas==canvas&&
        s.paint==paint&&t->owned_draws==s.draws&&!s.completed_us&&!t->frames.empty()&&
        array_ack_live(*t,t->frames.back(),s,1)?s.request:0;
}
static void speed_array_ack_painted(JavaThreadContext* owner,uint64_t token) {
    if(!owner||!token)return;
    auto& s=owner->array_ack;
    if(s.request==token&&token==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
       owner->owned_draws==s.draws+1&&!owner->frames.empty()&&
       owner==VMS_EXEC(g_speed_budget_owner)&&owner->frame_due_us>0&&!VMS_RS(g_repaint)&&
       array_ack_live(*owner,owner->frames.back(),s,0))s.completed_us=paint_clock_us();
}
static bool speed_array_ack_compare(const Frame& fr,int pc,const Value& left,const Value& right) {
    if(pc!=61||!left.is_long||!right.is_long||left.l<0||left.l>=right.l)return false;
    auto& t=current_context();
    auto& s=t.array_ack;
    if(s.method!=fr.method||!s.request||!s.completed_us||VMS_RS(g_repaint)||
       VMS_EXEC(g_active_stack)!=&t.frames||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t||t.frame_due_us<=0||
       paint_clock_us()<s.completed_us||paint_clock_us()-s.completed_us>50000||!array_ack_live(t,fr,s,0)||right.l!=s.period)return false;
    // The real clock and the sample stored by Java remain visible. The host
    // still applies its own cap before running the next requested paint.
    s.request=0;s.completed_us=0;t.frame_due_us=0;t.auto_fps.reset();
    if(wait_trace_on||t.owned_draws%120==1)log_line("ARRAY_ACK_FRAME compare_bci=61 period_ms="+std::to_string(s.period));
    return true;
}
