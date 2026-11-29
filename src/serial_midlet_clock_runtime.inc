#include "serial_midlet_clock.h"
#include "serial_prepaint.h"

// Draw credit follows the Java repaint request, its completed paint and the
// subsequent CallSerially enqueue. The wait branch and callback body still
// run in Java. No other callback can spend this credit.
static const Continuation* serial_midlet_context(const Frame& fr) {
    const auto* stack=VMS_EXEC(g_active_stack);
    auto& main=VMS_EXEC(g_main_thread);
    const int midlet=VMS_EXEC(g_midlet);
    if(VMS_EXEC(g_speed_cap)!=60||r4::state.active||VMS_EXEC(g_can_suspend)||
       &current_context()!=&main||VMS_EXEC(g_exec_ctx).event_callback_owner!=&main||
       VMS_EXEC(g_run_depth)!=1||VMS_EXEC(g_pump_depth)||VMS_RS(g_paint_depth)||
       !VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||startup_live()||
       !stack||stack->size()!=1||&stack->back()!=&fr||fr.locals.empty()||
       fr.locals[0].ref!=midlet||midlet<=0||g_cont.running.size()!=1)return nullptr;
    const auto* task=g_cont.running.back();
    return task&&task->kind==ContKind::SerialRun&&task->phase==ContPhase::Running&&
        task->suiteEpoch==g_cont.epoch&&task->enqueueSeq&&!task->ownerThreadRef&&task->runnableRef==midlet?task:nullptr;
}

static const Field* serial_midlet_field(const Class& cls,int cid,int cp,const char* desc,bool is_static) {
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
    const auto* field=find_field(cid,name,desc);
    return field&&field->owner==cid&&field->is_static==is_static&&field->slot>=0&&!(field->flags&0x0040)?field:nullptr;
}
static const Method* serial_midlet_graphics_method(const Class& cls,int cid,int cp) {
    static constexpr char desc[]="(Ljavax/microedition/lcdui/Graphics;)V";
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
       !pacing_resolve_member(cls,cp,owner,name,type)||owner!=VMS_CL(g_classes)[cid].name||type!=desc)return nullptr;
    const auto* method=find_method(cid,name,desc,false);
    return method&&method->class_id==cid&&!method->native&&(method->flags&0x0428)==0x0008?method:nullptr;
}
static bool serial_midlet_bind(const Frame& fr,int canvas,SerialMidletClockState& state) {
    const auto& method=*fr.method;
    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    const int midlet=VMS_EXEC(g_midlet);
    if(method.code.size()!=788||method.name!="run"||method.desc!="()V"||(method.flags&0x0028)||
       midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls!=cid||
       canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0)return false;
    const auto& cls=classes[cid];
    auto field=[&](int cp,const char* desc,bool is_static) {
        const auto* f=serial_midlet_field(cls,cid,cp,desc,is_static);
        return f?f->slot+1:0;
    };
    const auto binding=recognize_serial_midlet_clock(method.code,
        [&](int cp,const char* owner,const char* name,const char* desc) {
            return frame_wait_member(cls,cp,owner,name,desc);
        },field,[&](int cp) {
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);
        },method.handlers);
    if(!binding.valid())return false;
    const auto* paint=find_method(heap[canvas].cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->native||(paint->flags&0x0028)||!paint->handlers.empty()||
       paint->code.size()!=5||paint->code[0]!=0x2b||paint->code[1]!=0xb8||paint->code[4]!=0xb1)return false;
    const auto* render=serial_midlet_graphics_method(classes[paint->class_id],cid,pure_wait_detail::u2(paint->code,1));
    // Check the real state-0 world renderer and its pending-repaint acknowledgement.
    if(!render||render->code.size()!=701||!frame_wait_bytes(*render,0,{0xb2,-1,-1,0xaa})||
       field(pure_wait_detail::u2(render->code,0),"I",true)!=field(binding.phase_cp,"I",true)||
       !frame_wait_bytes(*render,12,{0,0,0,10,0,0,0,64})||
       !frame_wait_bytes(*render,67,{0x2a,0xb8,-1,-1,0xa7,2,0x71})||
       !frame_wait_bytes(*render,696,{0x03,0xb3,-1,-1,0xb1})||
       field(pure_wait_detail::u2(render->code,697),"Z",true)!=field(binding.queue_cp,"Z",true))return false;
    const auto* world=serial_midlet_graphics_method(cls,cid,pure_wait_detail::u2(render->code,68));
    if(!world||world->code.size()!=256||
       !frame_wait_bytes(*world,0,{0xb2,-1,-1,0x02,0xa0,0,10,0x2a,0xb8,-1,-1,0xa7,0,64})||
       !serial_midlet_graphics_method(cls,cid,pure_wait_detail::u2(world->code,8)))return false;
    const int menu=field(pure_wait_detail::u2(world->code,0),"B",true)-1;
    if(menu<0)return false;
    state.anchor=field(binding.anchor_cp,"J",false)-1;
    state.phase=field(binding.phase_cp,"I",true)-1;
    state.queue=field(binding.queue_cp,"Z",true)-1;
    state.canvas_slot=field(binding.canvas_cp,"Ljavax/microedition/lcdui/Canvas;",true)-1;
    state.menu=menu;
    state.paint=paint;
    state.canvas_type=heap[canvas].cls;
    return true;
}
static bool serial_prepaint_bind(const Frame& fr,int canvas,SerialMidletClockState& state) {
    const auto& method=*fr.method;
    if(method.code.size()!=653||method.native||method.name!="run"||method.desc!="()V"||
       method.flags!=0x0011||method.max_stack!=6||method.max_locals!=4)return false;
    const int cid=method.class_id,midlet=VMS_EXEC(g_midlet);
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cls=classes[cid];
    if(midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls!=cid||cls.super_id<0||
       classes[cls.super_id].name!="javax/microedition/midlet/MIDlet"||
       canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0)return false;
    const int canvas_type=heap[canvas].cls;
    if(!frame_wait_canvas_native(canvas_type,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    auto field=[&](int cp,const char* desc,bool static_field) {
        const auto* f=serial_midlet_field(cls,cid,cp,desc,static_field);
        return f?f->slot+1:0;
    };
    const auto binding=recognize_serial_prepaint(method.code,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},field,
        [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
        method.handlers,[&](int cp,const char* type){return frame_wait_catch_is(cls,cp,type);});
    if(!binding.valid())return false;
    const auto* paint=find_method(canvas_type,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=canvas_type||paint->native||paint->flags!=0x0014||
       !paint->handlers.empty()||paint->code.size()!=5||!frame_wait_bytes(*paint,0,{0x2b,0xb8,-1,-1,0xb1}))return false;
    const auto* render=serial_midlet_graphics_method(classes[canvas_type],cid,pure_wait_detail::u2(paint->code,1));
    // Phase zero renders the world when no menu is selected.
    if(!render||render->code.size()!=575||!frame_wait_bytes(*render,0,{0xb2,-1,-1,0xaa})||
       field(pure_wait_detail::u2(render->code,0),"I",true)!=field(binding.phase,"I",true)||
       !frame_wait_bytes(*render,8,{0,0,0,0,0,0,0,10,0,0,0,62})||
       !frame_wait_bytes(*render,65,{0xb2,-1,-1,0x02,0xa0,0,10,0x2a,0xb8,-1,-1,0xa7,0,64})||
       !serial_midlet_graphics_method(cls,cid,pure_wait_detail::u2(render->code,73)))return false;
    const int menu=field(pure_wait_detail::u2(render->code,65),"B",true)-1;
    if(menu<0)return false;
    state.anchor=field(binding.anchor,"J",false)-1;
    state.phase=field(binding.phase,"I",true)-1;
    state.running=field(binding.running,"Z",true)-1;
    state.paused=field(binding.paused,"Z",true)-1;
    state.canvas_slot=field(binding.canvas,"Ljavax/microedition/lcdui/Canvas;",true)-1;
    state.menu=menu;
    state.paint=paint;
    state.canvas_type=canvas_type;
    return true;
}
static uint64_t serial_prepaint_clock_offset() {
    const auto& clock=VMS_EXEC(g_game_clock);
    return uint64_t(clock.game_us)-uint64_t(clock.real_us);
}
static bool serial_prepaint_queued(uint64_t sequence,int midlet) {
    const auto& queue=VMS_EXEC(g_serial_calls);
    return sequence&&queue.size()==1&&queue.front()==midlet&&g_cont.pending_seq.size()==1&&
        g_cont.pending_seq.front().first==sequence;
}
static bool serial_midlet_values(const SerialMidletClockState& s,int canvas,bool queued,int64_t& anchor) {
    const auto* method=s.method;
    const auto& heap=VMS_HEAP(g_heap);
    const int midlet=VMS_EXEC(g_midlet);
    if(!method||!s.paint||s.epoch!=g_cont.epoch||
       VMS_EXEC(g_speed_cap)!=60||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       size_t(canvas)>=heap.size()||heap[canvas].cls!=s.canvas_type||
       midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls!=method->class_id)return false;
    const auto& cls=VMS_CL(g_classes)[method->class_id];
    auto get=[&](int slot)->const Value* {
        return slot>=0&&size_t(slot)<cls.statics.size()?&cls.statics[slot]:nullptr;
    };
    auto is=[&](int slot,int expected) {
        const auto* v=get(slot);
        return v&&!v->is_long&&!v->ref&&v->i==expected;
    };
    auto* shown=get(s.canvas_slot);
    const bool phase=s.enqueue_first()?
        is(s.running,1)&&is(s.paused,0)&&frame_wait_real_clock()&&!VMS_PLAT(g_host_frozen236)&&
        s.midlet_generation==heap[midlet].generation&&s.clock_offset==serial_prepaint_clock_offset():
        is(s.queue,queued?1:0);
    if(cls.init_state!=2||!shown||shown->ref!=canvas||!is(s.phase,0)||!is(s.menu,-1)||
       !phase||s.anchor<0||size_t(s.anchor)>=heap[midlet].fields.size())return false;
    const auto& value=heap[midlet].fields[s.anchor];
    if(!value.is_long||value.ref||value.l<0||value.l>(INT64_MAX/1000)-30)return false;
    anchor=value.l;
    return true;
}
static void speed_serial_midlet_repaint(int canvas) {
    auto& main=VMS_EXEC(g_main_thread);
    auto& s=main.serial_midlet_clock;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->empty()||canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size())return;
    const auto& fr=stack->back();
    if(s.enqueue_first()&&fr.op_pc==644&&fr.method==s.method) {
        const auto* task=serial_midlet_context(fr);
        const uint64_t token=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
        int64_t anchor=0;
        if(!task||task->enqueueSeq!=s.origin_enqueue||!serial_prepaint_queued(s.enqueue,task->runnableRef)||
           !token||token==UINT64_MAX||VMS_RS(g_repaint)||s.draws_before!=main.owned_draws||
           s.canvas_generation!=VMS_HEAP(g_heap)[canvas].generation||
           !serial_midlet_values(s,canvas,true,anchor)||anchor!=s.request_anchor)return;
        s.request=token;
        return;
    }
    if(fr.op_pc!=757||fr.method->code.size()!=788||!serial_midlet_context(fr))return;
    if(s.method!=fr.method||s.epoch!=g_cont.epoch||s.canvas_type!=VMS_HEAP(g_heap)[canvas].cls) {
        s={};
        s.method=fr.method;
        s.epoch=g_cont.epoch;
        if(!serial_midlet_bind(fr,canvas,s))return;
    }
    const auto token=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    int64_t anchor=0;
    if(!token||token==UINT64_MAX||!serial_midlet_values(s,canvas,true,anchor))return;
    s.request=token;s.enqueue=0;s.completed_us=0;s.draws_before=main.owned_draws;s.request_anchor=anchor;
    s.canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
}
static void speed_serial_midlet_enqueued(int runnable) {
    auto& s=VMS_EXEC(g_main_thread).serial_midlet_clock;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->empty()||VMS_EXEC(g_serial_calls).size()!=1||g_cont.pending_seq.size()!=1)return;
    const auto& fr=stack->back();
    if(fr.op_pc==638&&fr.method->code.size()==653&&runnable==VMS_EXEC(g_midlet)) {
        const auto* task=serial_midlet_context(fr);
        const int canvas=VMS_RS(g_current);
        const auto& heap=VMS_HEAP(g_heap);
        if(!task||canvas<=0||size_t(canvas)>=heap.size()||VMS_RS(g_repaint))return;
        if(s.method!=fr.method||s.epoch!=g_cont.epoch||s.canvas_type!=heap[canvas].cls) {
            s={};
            if(!serial_prepaint_bind(fr,canvas,s))return;
            s.method=fr.method;
            s.epoch=g_cont.epoch;
        }
        s.request=0;s.completed_us=0;s.enqueue=0;
        s.midlet_generation=heap[runnable].generation;
        s.clock_offset=serial_prepaint_clock_offset();
        int64_t anchor=0;
        if(!serial_midlet_values(s,canvas,true,anchor))return;
        s.origin_enqueue=task->enqueueSeq;
        s.enqueue=g_cont.pending_seq.front().first;
        s.request_anchor=anchor;
        s.draws_before=VMS_EXEC(g_main_thread).owned_draws;
        s.canvas_generation=heap[canvas].generation;
        return;
    }
    if(!s.request||s.enqueue||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)return;
    if(fr.method==s.method&&fr.op_pc==771&&runnable==VMS_EXEC(g_midlet)&&serial_midlet_context(fr))
        s.enqueue=g_cont.pending_seq.back().first;
}
static uint64_t speed_serial_midlet_paint_token(const JavaThreadContext* owner,int canvas,const Method* paint) {
    const auto& main=VMS_EXEC(g_main_thread);
    const auto& s=main.serial_midlet_clock;
    int64_t anchor=0;
    return owner==&main&&s.request&&s.enqueue&&!s.completed_us&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
       (!s.enqueue_first()||serial_prepaint_queued(s.enqueue,VMS_EXEC(g_midlet)))&&
       s.paint==paint&&s.draws_before==main.owned_draws&&serial_midlet_values(s,canvas,true,anchor)&&
       anchor==s.request_anchor&&s.canvas_generation==VMS_HEAP(g_heap)[canvas].generation?s.request:0;
}
static void speed_serial_midlet_painted(int canvas,uint64_t token) {
    auto& main=VMS_EXEC(g_main_thread);
    auto& s=main.serial_midlet_clock;
    int64_t anchor=0;
    if(token&&token==s.request&&token==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
       main.owned_draws==s.draws_before+1&&VMS_EXEC(g_speed_budget_owner)==&main&&main.frame_due_us>0&&
       (!s.enqueue_first()||serial_prepaint_queued(s.enqueue,VMS_EXEC(g_midlet)))&&
       serial_midlet_values(s,canvas,false,anchor)&&anchor==s.request_anchor)
        s.completed_us=paint_clock_us();
}
static int64_t speed_serial_midlet_clock(const Frame& fr,int64_t now_ms) {
    const auto* task=serial_midlet_context(fr);
    auto& main=VMS_EXEC(g_main_thread);
    auto& s=main.serial_midlet_clock;
    auto& clock=VMS_EXEC(g_game_clock);
    const int canvas=VMS_RS(g_current);
    const int64_t host=paint_clock_us();
    int64_t anchor=0;
    if(s.enqueue_first()||!task||fr.method!=s.method||!s.request||!s.completed_us||task->enqueueSeq!=s.enqueue||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||s.draws_before+1!=main.owned_draws||
       VMS_EXEC(g_speed_budget_owner)!=&main||main.frame_due_us<=0||owned_clock_timer_conflict(main)||
       !clock.initialized||clock.paused||host<s.completed_us||host-s.completed_us>33334||
       !fr.stack.empty()||fr.locals.size()<4||fr.locals[2].ref!=VMS_EXEC(g_midlet)||
       !fr.locals[3].is_long||fr.locals[3].l||
       !serial_midlet_values(s,canvas,false,anchor)||anchor!=s.request_anchor||
       s.canvas_generation!=VMS_HEAP(g_heap)[canvas].generation||now_ms<anchor)return now_ms;
    const int64_t target=(anchor+30)*1000;
    s.request=0;s.completed_us=0;
    const auto game=clock.value_us(host);
    if(target<=game||target-game>30000)return now_ms;
    main.frame_due_us=0;
    clock.game_us=target;clock.real_us=host;
    if(wait_trace_on)log_line("SERIAL_FRAME_CLOCK pc=92 period_ms=30 from_ms="+std::to_string(now_ms)+
        " target_ms="+std::to_string(anchor+30)+" canvas="+std::to_string(canvas));
    return anchor+30;
}

static bool speed_serial_prepaint_compare(const Frame& fr,const Value& left,const Value& right) {
    if(!left.is_long||left.ref||!right.is_long||right.ref||right.l!=25||left.l<0||left.l>=right.l)return false;
    const auto* task=serial_midlet_context(fr);
    auto& main=VMS_EXEC(g_main_thread);
    auto& s=main.serial_midlet_clock;
    const int canvas=VMS_RS(g_current);
    const int64_t now=paint_clock_us();
    int64_t anchor=0;
    if(!task||fr.method!=s.method||!s.request||!s.completed_us||task->enqueueSeq!=s.enqueue||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||main.owned_draws!=s.draws_before+1||
       VMS_EXEC(g_speed_budget_owner)!=&main||main.frame_due_us<=0||owned_clock_timer_conflict(main)||
       now<s.completed_us||now-s.completed_us>speed_period_us()||VMS_RS(g_repaint)||!fr.stack.empty()||
       fr.locals.size()!=4||fr.locals[1].ref!=task->runnableRef||!fr.locals[2].is_long||fr.locals[2].l!=0||
       !serial_midlet_values(s,canvas,false,anchor)||s.canvas_generation!=VMS_HEAP(g_heap)[canvas].generation||
       anchor!=s.request_anchor||left.l>VMS_EXEC(g_game_clock).value_us(now)/1000-anchor)return false;
    // Only this comparison advances. The subsequent elapsed sample, timestamp
    // publication, callback body and successor enqueue all execute as written.
    s.request=0;s.completed_us=0;
    main.frame_due_us=0;
    if(wait_trace_on)log_line("SERIAL_PREPAINT_POLL compare_bci=53 period_ms=25 elapsed_ms="+
        std::to_string(left.l)+" enqueue="+std::to_string(s.enqueue));
    return true;
}
