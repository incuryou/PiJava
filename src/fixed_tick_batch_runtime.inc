#include "fixed_tick_batch.h"

static bool fixed_tick_batch_environment() {
    return speed_period_us()&&frame_wait_real_clock()&&!startup_live()&&!g_timer_clock_owner&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_RS(g_paint_depth);
}

static const Value* fixed_tick_batch_static(const Method& method,int pc,const char* desc) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const int cp=frame_wait_operand(method,pc,method.code[pc]);
    const auto* field=wrapped_wait_field(cls,method.class_id,cp,desc,true,false);
    if(!field)return nullptr;
    const auto& owner=VMS_CL(g_classes)[field->owner];
    if(owner.init_state!=2||size_t(field->slot)>=owner.statics.size())return nullptr;
    return &owner.statics[field->slot];
}

static void speed_record_fixed_tick_batch(JavaThreadContext& t,int canvas) {
    if(!fixed_tick_batch_environment()||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       size_t(canvas)>=VMS_HEAP(g_heap).size()||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()<2||
       !t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||!t.ref)return;
    const auto& call=t.frames.back();
    const auto& loop=t.frames[t.frames.size()-2];
    const auto* m=loop.method;const auto* wrapper=call.method;
    if(!m||!wrapper||loop.op_pc!=507||loop.pc!=510||loop.locals.empty()||loop.locals[0].ref!=canvas||
       call.op_pc!=35||call.pc!=38||call.locals.empty()||call.locals[0].ref!=canvas||
       m->name!="run"||m->desc!="()V"||m->flags!=0x0011||m->native||m->handlers.size()!=5||
       wrapper->name.empty()||wrapper->desc!="()V"||wrapper->flags!=0x0011||wrapper->native||
       !wrapper->handlers.empty()||wrapper->code.size()!=39||
       !frame_wait_bytes(*wrapper,34,{0x2a,0xb6,-1,-1,0xb1})||!recognize_fixed_tick_batch(m->code))return;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cls=VMS_CL(g_classes)[m->class_id];
    if(heap[canvas].cls!=m->class_id||find_method(heap[canvas].cls,"run","()V",true)!=m||
       wrapped_wait_method(cls,frame_wait_operand(*m,507,0xb6),nullptr,"()V",true)!=wrapper)return;
    const auto& wp=VMS_CL(g_classes)[wrapper->class_id];
    const char* game="javax/microedition/lcdui/game/GameCanvas";
    if(!frame_wait_member(wp,frame_wait_operand(*wrapper,35,0xb6),game,"flushGraphics","()V")||
       !frame_wait_canvas_native(heap[canvas].cls,"flushGraphics","()V",game))return;
    auto constant=[&](int pc,int64_t value) {
        const int index=frame_wait_operand(*m,pc,0x14);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    if(!constant(251,16)||!constant(301,7)||!constant(291,112)||!constant(343,112))return;
    const auto* ticks=fixed_tick_batch_static(*m,496,"J");
    const auto* stamp=fixed_tick_batch_static(*m,247,"J");
    if(!ticks||!stamp||!ticks->is_long||ticks->l<=0||ticks->l>7||!stamp->is_long||stamp->l<=0)return;
    t.fixed_tick_batch={m,canvas,speed_period_us(),heap[canvas].generation,
        t.frames.size()-1,t.owned_draws,resver::g_epoch,paint_clock_us()};
    t.auto_fps.reset();
}

static bool speed_fixed_tick_batch_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=current_context();
    const auto& s=t.fixed_tick_batch;
    if(s.method!=fr.method||!fixed_tick_batch_environment()||s.period!=speed_period_us()||
       !left.is_long||!right.is_long||!fixed_tick_batch_due(s.period,left.l,right.l)||
       s.epoch!=resver::g_epoch||s.draw!=t.owned_draws||&t!=VMS_EXEC(g_speed_budget_owner)||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=s.depth||
       fr.locals.empty()||fr.locals[0].ref!=s.canvas||s.canvas<=0||s.canvas!=VMS_RS(g_current)||
       s.canvas!=VMS_RS(g_shown)||size_t(s.canvas)>=VMS_HEAP(g_heap).size()||
       VMS_HEAP(g_heap)[s.canvas].generation!=s.generation||t.interrupt_exception||thread_interrupted(t.ref))return false;
    const int64_t now=paint_clock_us();
    if(now<s.drawn_us||now-s.drawn_us>150000)return false;
    const auto* count=fixed_tick_batch_static(*fr.method,496,"J");
    const auto* allow=fixed_tick_batch_static(*fr.method,490,"Z");
    const auto* force=fixed_tick_batch_static(*fr.method,360,"Z");
    if(!count||!count->is_long||count->l!=left.l||!allow||allow->is_long||allow->ref||allow->i!=1||
       !force||force->is_long||force->ref||force->i)return false;
    if(wait_trace_on&&fr.op_pc==502)log_line("FIXED_TICK_BATCH ticks="+std::to_string(left.l));
    return true;
}
