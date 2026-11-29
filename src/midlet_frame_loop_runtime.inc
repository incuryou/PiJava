#include "midlet_frame_loop.h"

static int64_t speed_midlet_frame_clock(Frame& fr,int64_t now_ms){
    if(!fr.midlet_step_updated)return now_ms;
    fr.midlet_step_updated=false;
    const auto& method=*fr.method;
    const auto& clock=VMS_EXEC(g_game_clock);
    const int cap_period=speed_period_us();
    if(!cap_period||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||!clock.initialized||clock.paused||clock.scale!=1.0||
       !fr.stack.empty()||fr.locals.empty()||method.native||(method.flags&0x0028)||
       method.name!="run"||method.desc!="()V"||method.code.size()!=328)return now_ms;
    auto& t=current_context();auto& stamp=t.fixed_step_paint;
    if(!t.ref||t.state!=ThreadState::Runnable||VMS_EXEC(g_active_stack)!=&t.frames||stamp.method!=&method||
       stamp.service_pc!=239||stamp.draw!=t.owned_draws||!t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_RS(g_repaint)||t.interrupt_exception||thread_interrupted(t.ref)||owned_clock_timer_conflict(t)||
       t.auto_fps.verified_gate_seen)return now_ms;
    const int midlet=fr.locals[0].ref,canvas=VMS_RS(g_current);
    auto& prep=t.frame_prep;
    if(midlet<=0||midlet!=VMS_EXEC(g_midlet)||size_t(midlet)>=VMS_HEAP(g_heap).size()||canvas<=0||
       size_t(canvas)>=VMS_HEAP(g_heap).size()||canvas!=VMS_RS(g_shown)||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas))||prep.canvas!=canvas||prep.period!=cap_period||
       prep.sleep_method!=&method||prep.sleep_pc!=288||prep.awaiting_wake||prep.awaiting_draw||prep.woke_us<=0||
       !prep.sleep_draws||prep.sleep_draws!=t.owned_draws-1)return now_ms;
    if(VMS_HEAP(g_heap)[midlet].cls!=method.class_id||VMS_HEAP(g_heap)[canvas].cls<0||
       std::any_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& m){return m.second.owner==&t;}))
        return now_ms;

    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto valid=[&](int cp,int tag){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==tag;};
    auto call=[&](int cp,const char* owner,const char* name,const char* desc){
        std::string c,n,d;
        return valid(cp,10)&&pacing_resolve_member(cls,cp,c,n,d)&&c==owner&&n==name&&d==desc;
    };
    const auto p=recognize_midlet_frame_loop(method.code,call,[&](int cp){return valid(cp,5)?cls.cp[cp].l:int64_t(0);},method.handlers);
    if(!p.valid()||method.handlers[0].catch_cp||method.handlers[1].catch_cp)return now_ms;
    for(int i=2;i<6;++i){
        const int cp=method.handlers[i].catch_cp;
        if(!valid(cp,7)||!valid(cls.cp[cp].a,1)||cls.cp[cls.cp[cp].a].utf!=
            (i==4?"java/lang/InterruptedException":"java/lang/Exception"))return now_ms;
    }
    for(const char* name:{"repaint","serviceRepaints"}){
        const auto* m=find_method(VMS_HEAP(g_heap)[canvas].cls,name,"()V",true);
        if(!m||!m->native||(m->flags&0x0008)||VMS_CL(g_classes)[m->class_id].name!="javax/microedition/lcdui/Canvas")return now_ms;
    }

    auto field=[&](int cp,const char* desc)->const Field*{
        std::string owner,name,d;
        if(!valid(cp,9)||!pacing_resolve_member(cls,cp,owner,name,d)||
           (desc?(owner!=cls.name||d!=desc):d.empty()||d[0]!='L'))return nullptr;
        const auto found=VMS_CL(g_class_index).find(owner);
        if(found==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[found->second].init_state!=2)return nullptr;
        const auto* f=find_field(found->second,name,d);
        return f&&f->owner==found->second&&f->is_static&&!(f->flags&0x0040)&&f->slot>=0&&
            size_t(f->slot)<VMS_CL(g_classes)[f->owner].statics.size()?f:nullptr;
    };
    const auto* anchor=field(p.anchor_cp,"J");const auto* period=field(p.period_cp,"I");
    const auto* count=field(p.count_cp,"I");const auto* stop=field(p.stop_cp,"Z");const auto* hold=field(p.hold_cp,"Z");
    const auto* screen=field(p.canvas_cp,nullptr);
    const auto* sample=field(p.sample_cp,"J");const auto* draw_count=field(p.draw_count_cp,"I");
    if(!anchor||!period||!count||!stop||!hold||!screen||!sample||!draw_count||sample->slot==anchor->slot||
       period->slot==count->slot||draw_count->slot==count->slot||draw_count->slot==period->slot||
       !owned_clock_wait_field(method.class_id,count->slot,false,1)||!owned_clock_wait_field(method.class_id,stop->slot,false,0)||
       !owned_clock_wait_field(method.class_id,hold->slot,false,0)||VMS_CL(g_classes)[screen->owner].statics[screen->slot].ref!=canvas)
        return now_ms;
    const auto a=cls.statics[anchor->slot],p_value=cls.statics[period->slot];const int64_t ms=p_value.i;
    if(!a.is_long||a.l<=0||p_value.is_long||p_value.ref||ms<8||ms>120||ms*1000<=cap_period||
       now_ms<a.l||a.l>INT64_MAX/1000-ms)return now_ms;

    // Pay only the outstanding time at the actual post-draw sample. A late
    // frame keeps its original elapsed time and catch-up decision.
    const int64_t goal=a.l+ms,host=paint_clock_us(),current=clock.value_us(host);
    if(current>=goal*1000)return now_ms;
    VMS_EXEC(g_game_clock).game_us=goal*1000;
    VMS_EXEC(g_game_clock).real_us=host;
    stamp={};prep.sleep_draws=0;
    return goal;
}
