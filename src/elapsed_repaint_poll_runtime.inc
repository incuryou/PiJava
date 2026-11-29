#include "elapsed_repaint_poll.h"

static const Value* elapsed_repaint_anchor(int cid,int slot) {
    const auto& classes=VMS_CL(g_classes);
    if(cid<0||size_t(cid)>=classes.size())return nullptr;
    const auto& cls=classes[cid];
    if(cls.init_state!=2||slot<0||size_t(slot)>=cls.statics.size()||!cls.statics[slot].is_long)return nullptr;
    return &cls.statics[slot];
}

static int64_t elapsed_repaint_clock_offset() {
    const auto& clock=VMS_EXEC(g_game_clock);
    return clock.game_us-clock.real_us;
}

static bool elapsed_repaint_environment(int canvas) {
    return speed_period_us()&&frame_wait_real_clock()&&!startup_live()&&!g_timer_clock_owner&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        size_t(canvas)<VMS_HEAP(g_heap).size()&&!VMS_RS(g_paint_depth);
}

static void speed_elapsed_repaint_request(int canvas) {
    auto& t=current_context();
    auto& s=t.elapsed_repaint_poll;
    s={};
    if(!elapsed_repaint_environment(canvas)||VMS_RS(g_repaint)||!t.ref||!VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty())return;
    const auto& fr=t.frames.back();
    const auto* m=fr.method;
    if(!m||m->name!="run"||m->desc!="()V"||m->flags!=0x0011||m->native||fr.op_pc!=98||fr.pc!=101||
       fr.locals.empty()||fr.locals[0].ref!=canvas||!fr.stack.empty()||m->handlers.size()!=1||
       !elapsed_repaint_poll_shape(m->code))return;
    const auto& heap=VMS_HEAP(g_heap);
    const int cid=m->class_id;
    if(heap[canvas].cls!=cid)return;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* cv="javax/microedition/lcdui/Canvas";
    const char* clock="java/lang/System";
    auto member=[&](const Method& method,int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,frame_wait_operand(method,pc,method.code[pc]),owner,name,desc);
    };
    const auto* paint=find_method(cid,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=cid||paint->native||paint->flags!=0x0011||paint->code.size()!=321||
       !frame_wait_bytes(*paint,26,{0xb8,-1,-1,0x5c,0xb3,-1,-1,0xb2,-1,-1,0x65,0x88,0xb3,-1,-1,
           0xb2,-1,-1,0xb3,-1,-1,0xb2,-1,-1,0x11,3,51,0xa4,0,9,0x11,3,51,0xb3,-1,-1,
           0xb2,-1,-1,0xb2,-1,-1,0x85,0x61,0xb3,-1,-1})||
       !member(*paint,26,clock,"currentTimeMillis","()J")||!member(*m,91,clock,"currentTimeMillis","()J")||
       !member(*m,98,cv,"repaint","()V")||!member(*m,115,"java/lang/Thread","yield","()V")||
       !frame_wait_canvas_native(cid,"repaint","()V",cv))return;
    auto field=[&](int pc,const char* desc) {
        return wrapped_wait_field(cls,cid,frame_wait_operand(*paint,pc,paint->code[pc]),desc,true,true);
    };
    const auto* sample=field(30,"J");
    const auto* previous=field(33,"J");
    const auto* delta=field(38,"I");
    const auto* total=field(62,"J");
    if(!sample||!previous||sample==previous||!delta||!total||total==sample||total==previous||
       field(41,"J")!=sample||field(44,"J")!=previous||field(47,"I")!=delta||
       field(59,"I")!=delta||field(65,"I")!=delta||field(70,"J")!=total)return;
    const auto& h=m->handlers.front();
    if(h.start!=0||h.end!=121||h.pc!=124)return;
    const int period=frame_wait_operand(*m,108,0x14);
    if(period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||cls.cp[period].l!=66)return;
    const auto* anchor=pacing_loaded_static_long(cls,frame_wait_operand(*m,94,0xb3));
    if(!anchor||anchor->owner!=cid||(anchor->flags&0x0040))return;
    const auto* value=elapsed_repaint_anchor(cid,anchor->slot);
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!value||value->l<=0||!request||request==UINT64_MAX)return;
    s={m,paint,canvas,anchor->slot,speed_period_us(),heap[canvas].generation,t.frames.size(),t.owned_draws,
       resver::g_epoch,request,elapsed_repaint_clock_offset(),value->l,0};
}

static void speed_elapsed_repaint_drawn(JavaThreadContext& t,int canvas,const Method* paint) {
    auto& s=t.elapsed_repaint_poll;
    if(!s.method||s.due||s.canvas!=canvas||s.paint!=paint||s.draws+1!=t.owned_draws||
       s.cap_period!=speed_period_us()||s.epoch!=resver::g_epoch||s.clock_offset!=elapsed_repaint_clock_offset()||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint)||
       !elapsed_repaint_environment(canvas)||VMS_HEAP(g_heap)[canvas].generation!=s.generation||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.frames.size()!=s.depth||t.frames.empty()||
       t.frames.back().method!=s.method||!t.frame_due_us)return;
    s.due=t.frame_due_us;
}

static bool speed_elapsed_repaint_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=current_context();
    auto& s=t.elapsed_repaint_poll;
    if(!s.due||s.method!=fr.method||!left.is_long||!right.is_long||
       s.cap_period!=speed_period_us()||s.epoch!=resver::g_epoch||s.clock_offset!=elapsed_repaint_clock_offset()||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||VMS_RS(g_repaint)||
       !elapsed_repaint_environment(s.canvas)||VMS_HEAP(g_heap)[s.canvas].generation!=s.generation||
       s.draws+1!=t.owned_draws||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=s.depth||t.frames.empty()||
       &t.frames.back()!=&fr||fr.pc!=112||t.interrupt_exception||thread_interrupted(t.ref))return false;
    const auto* anchor=elapsed_repaint_anchor(fr.method->class_id,s.anchor_slot);
    const int64_t now=paint_clock_us();
    if(!anchor||anchor->l!=s.anchor_ms||now<s.due-s.cap_period||now-s.due>35000||
       !elapsed_repaint_poll_due(VMS_EXEC(g_speed_cap),now,s.due,left.l,right.l))return false;
    s={};
    // This host-paced exit is not evidence of a Java-requested clock ratio.
    t.auto_fps.reset();
    if(wait_trace_on)log_line("ELAPSED_REPAINT_POLL configured=66 elapsed="+std::to_string(left.l));
    return true;
}
