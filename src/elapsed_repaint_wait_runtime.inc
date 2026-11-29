// Compiler variants with an original asynchronous repaint followed by
// elapsed = clock() - frameStart and synchronized(this).wait(period - elapsed).
// Unlike a monitor-only heuristic, this ties the wait to one specific paint.
static FrameWaitPattern bind_elapsed_repaint_wait(const Method& m,int repaint) {
    constexpr int cp=-1;
    struct Layout {int size,repaint,clock;bool static_period;};
    constexpr Layout layouts[]={{218,94,161,true},{215,94,158,true},
        {1809,1743,1747,false},{1176,1110,1114,false}};
    const Layout* layout=nullptr;
    for(const auto& x:layouts)if(x.size==int(m.code.size())&&x.repaint==repaint)layout=&x;
    if(!layout||m.native||m.flags!=0x0011||m.name!="run"||m.desc!="()V")return {};
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const int clock=layout->clock;
    const auto operand=[&](int pc){return int(ru16(m.code.data()+pc+1));};
    const auto jump=[&](int pc){return pc+int16_t(operand(pc));};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(pc),owner,name,desc);
    };
    if(!frame_wait_bytes(m,0,{0xb8,cp,cp,0x4c,0x2b,0x2a,0xb4,cp,cp,0xa6,cp,cp,0xb8,cp,cp,0x41})||
       !frame_wait_bytes(m,repaint-1,{0x2a,0xb6,cp,cp})||
       !frame_wait_bytes(m,clock-1,{0x2a,0xb8,cp,cp,0x20,0x65,0xb5,cp,cp,0x2a,0xb4,cp,cp})||
       !call(0,"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !call(12,"java/lang/System","currentTimeMillis","()J")||operand(clock)!=operand(12)||
       !wrapped_wait_canvas_call(cls,operand(repaint),"repaint","()V")||
       !frame_wait_canvas_native(m.class_id,"repaint","()V","javax/microedition/lcdui/Canvas")||
       !frame_wait_canvas_native(m.class_id,"wait","(J)V","java/lang/Object"))return {};
    const auto* thread=wrapped_wait_field(cls,m.class_id,operand(6),"Ljava/lang/Thread;",false,true);
    const auto* elapsed=wrapped_wait_field(cls,m.class_id,operand(clock+5),"J",false,true);
    if(!thread||!elapsed||elapsed->flags&0x0040||operand(clock+9)!=operand(clock+5))return {};
    const bool is_static=layout->static_period;
    const int period_pc=clock+(is_static?12:13),wait=clock+(is_static?34:36);
    const bool tail=is_static?
        frame_wait_bytes(m,clock+12,{0xb2,cp,cp,0x85,0x94,0x9c,0,30,0x2a,0x59,0x4d,0xc2,0x2a,
            0xb2,cp,cp,0x85,0x2a,0xb4,cp,cp,0x65,0xb6,cp,cp,0x2c,0xc3,0xa7,cp,cp,
            0x4c,0x2c,0xc3,0x2b,0xbf,0xa7,cp,cp,0xb1}):
        frame_wait_bytes(m,clock+12,{0x2a,0xb4,cp,cp,0x85,0x94,0x9c,0,31,0x2a,0x59,0x4d,0xc2,0x2a,
            0x2a,0xb4,cp,cp,0x85,0x2a,0xb4,cp,cp,0x65,0xb6,cp,cp,0x2c,0xc3,0xa7,0,11,
            0x4c,0x2c,0xc3,0x2b,0xbf,0xb8,cp,cp,0xa7,cp,cp,0xb1});
    const int return_pc=wait+(is_static?16:19);
    if(!tail||jump(9)!=return_pc||jump(wait+5)!=(is_static?4:wait+16)||jump(return_pc-3)!=4||
       operand(wait-4)!=operand(clock+5)||operand(period_pc)!=operand(wait-9)||
       !call(wait,"java/lang/Object","wait","(J)V")||
       (!is_static&&!call(wait+13,"java/lang/Thread","yield","()V"))||
       !frame_wait_safe_handlers(m,clock-1,wait+6,wait-(is_static?11:12),wait+4,2))return {};
    const auto* period=wrapped_wait_field(cls,m.class_id,operand(period_pc),"I",is_static,!is_static);
    if(!period||period->flags&0x0040)return {};

    // These handlers protect the original wait and the separate UI path
    // after repaint. The UI path is never admitted by the live state check.
    int scene_cp=0;
    if(is_static) {
        const int ui=repaint+3;
        const bool separate_jump=m.code.size()==218;
        if(!frame_wait_bytes(m,ui,{0xb2,cp,cp,4,0xa0,0,separate_jump?17:14,3,0xb3,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp}))
            return {};
        const int next=ui+(separate_jump?21:18);
        if((separate_jump&&(!frame_wait_bytes(m,ui+18,{0xa7,cp,cp})||jump(ui+18)!=clock-1))||
           !frame_wait_bytes(m,next,{0xb2,cp,cp,5,0xa0,cp,cp,3,0xb3,cp,cp})||
           operand(ui)!=operand(next)||jump(next+4)!=clock-1)return {};
        const auto* scene=wrapped_wait_field(cls,m.class_id,operand(ui),"I",true,false);
        if(!scene||(scene->flags&0x0040))return {};
        scene_cp=operand(ui);
    } else if(clock!=repaint+4)return {};
    FrameWaitPattern p;
    p.async_elapsed=true;p.async_elapsed_scene_cp=scene_cp;
    p.wait_pc=wait;p.repaint_pc=repaint;p.end_pc=clock;p.start.local=2;p.elapsed.field=operand(clock+5);
    p.visible_thread_slot=thread->slot;
    if(is_static)p.static_period_cp=operand(period_pc);
    else p.period.field=operand(period_pc);
    return p;
}

static bool elapsed_repaint_wait_live(const Frame& fr,const JavaThreadContext& t) {
    const auto& s=t.wait_frame;
    TimerFrameTask timer;
    if(!s.pattern.async_elapsed||VMS_EXEC(g_speed_cap)!=60||!t.ref||!frame_wait_real_clock()||
       s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us||VMS_PLAT(g_host_frozen236)||
       t.interrupt_exception||thread_interrupted(t.ref)||(g_timer_clock_owner||t.timer.queue_wait||timer_drawing_task(t,timer))||
       t.auto_fps.verified_gate_seen||t.frames.size()!=2||fr.method!=s.method||fr.locals.size()<4||
       (fr.op_pc==s.pattern.wait_pc?(fr.locals[2].is_long||fr.locals[2].ref!=s.canvas):
        (!fr.locals[2].is_long||fr.locals[2].l!=s.started_ms))||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.canvas||
       !frame_wait_owner_live(fr,t,s.canvas)||VMS_HEAP(g_heap)[s.canvas].generation!=s.wrapped_canvas_generation)return false;
    int64_t scene=0;
    return !s.pattern.async_elapsed_scene_cp||
        (frame_wait_static_int(fr,s.pattern.async_elapsed_scene_cp,scene)&&scene!=1&&scene!=2);
}

static bool elapsed_repaint_wait_values(const Frame& fr,const FrameWaitState& s,int64_t& elapsed,bool entering=true) {
    int64_t period=0;
    if(fr.op_pc!=s.pattern.wait_pc||fr.pc!=s.pattern.wait_pc+3||!fr.stack.empty()||
       !frame_wait_period_value(fr,s.pattern,period)||period!=s.observed_period||
       !frame_wait_value(fr,s.pattern.elapsed,elapsed)||elapsed<0||elapsed>=period||
       (entering?!s.complete:!s.paced)||elapsed!=s.elapsed_ms)return false;
    if(!entering)return true;
    const auto sample=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
    return sample>=s.started_ms&&sample-s.started_ms>=elapsed&&sample-s.started_ms-elapsed<=12;
}

static bool arm_elapsed_repaint_wait(JavaThreadContext& t,const std::vector<Frame>* stack,int canvas) {
    if(VMS_EXEC(g_speed_cap)!=60||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       stack!=&t.frames||stack->size()!=2||!t.ref||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return false;
    const auto& fr=stack->back();
    if(!fr.method||(fr.op_pc!=94&&fr.op_pc!=1743&&fr.op_pc!=1110)||fr.pc!=fr.op_pc+3||!fr.stack.empty()||
       fr.locals.size()<4||fr.locals[0].ref!=canvas||fr.locals[1].ref!=t.ref||!fr.locals[2].is_long||
       fr.locals[2].l<0||size_t(canvas)>=VMS_HEAP(g_heap).size()||
       VMS_HEAP(g_heap)[canvas].cls!=fr.method->class_id)return false;
    auto& s=t.wait_frame;
    auto pattern=s.method==fr.method&&s.pattern.async_elapsed?s.pattern:bind_elapsed_repaint_wait(*fr.method,fr.op_pc);
    int64_t period=0;
    if(!pattern.valid()||s.request==UINT64_MAX||!frame_wait_period_value(fr,pattern,period)||period<=17||period>120)return false;
    s.reset();s.pattern=pattern;s.method=fr.method;s.depth=stack->size();s.canvas=canvas;s.cap_period=16667;
    s.started_ms=fr.locals[2].l;s.started_us=paint_clock_us();s.draws=t.owned_draws;
    s.pattern.period_ms=s.observed_period=period;
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.wrapped_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    if(!elapsed_repaint_wait_live(fr,t)){s.cancel();return false;}
    s.active=s.requested=true;++s.request;
    VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
    return true;
}
