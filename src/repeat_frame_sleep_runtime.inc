#include "flush_repeat_wait.h"

// A repeated sleep is bounded by a completed repaint from the same worker.
// Keep the authored wake for restoration and use the frame deadline only for
// this loop's elapsed comparison.
static bool repeat_frame_bind(RepeatedFrameSleep& proof,const Method& loop) {
    const auto& classes=VMS_CL(g_classes);
    const int owner=loop.class_id;
    const auto& cls=classes[owner];
    if(loop.native||loop.flags!=0x0011||loop.name!="run"||loop.desc!="()V"||
       loop.code.size()!=156||loop.max_locals!=2||loop.max_stack!=4||loop.handlers.size()!=2||
       cls.super_id<0||classes[cls.super_id].name!="com/nokia/mid/ui/FullCanvas"||
       !frame_wait_bytes(loop,0,{0x2a,0xb4,-1,-1,0x99,0x00,0x90,0x2a,0xb8,-1,-1,0xb5,-1,-1,0xb2,-1,-1,0xb2,-1,-1,0x80,0xb3,-1,-1,
           0x03,0xb3,-1,-1,0xb2,-1,-1,0xb2,-1,-1,0x02,0x82,0x7e,0xb3,-1,-1,0xb2,-1,-1,0xb2,-1,-1,0x9f,0x00,
           0x07,0x07,0xa7,0x00,0x10,0xb2,-1,-1,0x04,0x64,0x59,0xb3,-1,-1,0x9a,0x00,0x07,0x04,0xb3,-1,-1,0xb2,-1,-1,
           0xb3,-1,-1,0x2a,0xb7,-1,-1,0xa7,0x00,0x21,0x4c,0xb2,-1,-1,0xbb,-1,-1,0x59,0xb7,-1,-1,0x13,-1,-1,
           0xb6,-1,-1,0x2b,0xb6,-1,-1,0xb6,-1,-1,0xb6,-1,-1,0xb6,-1,-1,0xb8,-1,-1,0x57,0x14,-1,-1,0xb8,
           -1,-1,0xa7,0x00,0x04,0x57,0xb8,-1,-1,0x2a,0xb4,-1,-1,0x65,0x14,-1,-1,0x94,0x9b,0xff,0xe6,0x2a,0xb6,-1,
           -1,0xa7,0xff,0x6f,0x2a,0xb4,-1,-1,0xb6,-1,-1,0xb1}))return false;

    auto field=[&](const Method& m,int pc,int op,const char* desc,uint16_t flags) {
        const auto* f=wrapped_wait_field(cls,owner,frame_wait_operand(m,pc,op),desc,false,true);
        return f&&f->flags==flags?f:nullptr;
    };
    auto called=[&](const Method& m,int pc,int op,const char* desc) {
        return wrapped_wait_method(cls,frame_wait_operand(m,pc,op),nullptr,desc,false);
    };
    auto native=[&](int pc,const char* owner_name,const char* name,const char* desc) {
        return frame_wait_member(cls,frame_wait_operand(loop,pc,0xb8),owner_name,name,desc);
    };
    auto constant=[&](int pc,int ms) {
        const int cp=frame_wait_operand(loop,pc,0x14);
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==ms;
    };
    auto handler=[&](const auto& h,int first,int last,int target) {
        return h.start==first&&h.end==last&&h.pc==target&&frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception");
    };
    const auto* live=field(loop,1,0xb4,"Z",1);
    const auto* anchor=field(loop,11,0xb5,"J",2);
    const auto* update=called(loop,76,0xb7,"()V");
    if(!live||!anchor||field(loop,130,0xb4,"J",2)!=anchor||
       !handler(loop.handlers[0],75,79,82)||!handler(loop.handlers[1],112,122,125)||
       !native(8,"java/lang/System","currentTimeMillis","()J")||
       !native(126,"java/lang/System","currentTimeMillis","()J")||
       !native(112,"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !native(119,"java/lang/Thread","sleep","(J)V")||!constant(116,30)||!constant(134,50)||
       !frame_wait_member(cls,frame_wait_operand(loop,142,0xb6),cls.name.c_str(),"repaint","()V")||
       !frame_wait_canvas_native(owner,"repaint","()V","javax/microedition/lcdui/Canvas")||
       !update||update->native||update->class_id!=owner||update->flags!=2||
       update->code.size()!=104||!update->handlers.empty()||
       !frame_wait_bytes(*update,0,{0x2a,0xb4,-1,-1,0xaa,0x00,0x00,0x00,0x00,0x00,0x00,0x63,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x07,0x00,0x00,0x00,0x2c,
           0x00,0x00,0x00,0x42,0x00,0x00,0x00,0x47,0x00,0x00,0x00,0x5a,0x00,0x00,0x00,0x5f,0x00,0x00,0x00,0x63,0x00,0x00,0x00,0x3d,
           0x2a,0xb4,-1,-1,0xc7,0x00,0x08,0x2a,0xb7,-1,-1,0xb1,0x2a,0xb7,-1,-1,0xb1,0x2a,0xb7,-1,-1,0xb1,0x2a,0xb7,
           -1,-1,0xb1,0x2a,0xb4,-1,-1,0xc6,0x00,0x18,0x2a,0xb4,-1,-1,0xc6,0x00,0x11,0x2a,0xb7,-1,-1,0xb1,0x2a,0xb7,
           -1,-1,0xb1,0x2a,0xb7,-1,-1,0xb1}))return false;

    const auto* scene=field(*update,1,0xb4,"B",1);
    const auto* first=field(*update,76,0xb4,"[B",1);
    const auto* second=field(*update,83,0xb4,"[B",1);
    const auto* tick=called(*update,90,0xb7,"()V");
    constexpr auto graphics="(Ljavax/microedition/lcdui/Graphics;)V";
    const auto* paint=find_method(owner,"paint",graphics,false);
    if(!scene||!first||!second||first==second||!tick||tick->native||tick->class_id!=owner||
       tick->flags!=2||tick->code.size()!=290||!tick->handlers.empty()||
       !frame_wait_bytes(*tick,0,{0x2a,0xb4,-1,-1,0x99,0,8,0x2a,0xb7,-1,-1,0xb1,0x2a})||
       !paint||paint->native||paint->flags!=0x0014||paint->code.size()!=298||paint->handlers.size()!=1||
       !handler(paint->handlers[0],5,266,267)||field(*paint,89,0xb4,"B",1)!=scene||
       !frame_wait_bytes(*paint,88,{0x2a,0xb4,-1,-1,0xaa,0x00,0x00,0x00,0x00,0x00,0x00,0xa9,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x0c,0x00,0x00,0x00,0x40,
           0x00,0x00,0x00,0x7e,0x00,0x00,0x00,0x86,0x00,0x00,0x00,0x95,0x00,0x00,0x00,0xa4,0x00,0x00,0x00,0xa9,0x00,0x00,0x00,0x4f,
           0x00,0x00,0x00,0x59,0x00,0x00,0x00,0x63,0x00,0x00,0x00,0x74,0x00,0x00,0x00,0xa9,0x00,0x00,0x00,0x6d})||
       !frame_wait_bytes(*paint,226,{0x2a,0xb4,-1,-1,0xc6,0,0x1f,0x2a,0x2b,0xb7,-1,-1,0xa7,0,0x17}))
        return false;
    const auto* paused=field(*tick,1,0xb4,"Z",1);
    const auto* image=field(*paint,227,0xb4,"Ljavax/microedition/lcdui/Image;",1);
    const auto* draw=called(*paint,235,0xb7,graphics);
    if(!paused||paused==live||!image||!draw||draw->native||draw->class_id!=owner||draw->flags!=2||
       draw->code.size()!=660||!draw->handlers.empty()||field(*draw,1,0xb4,"Z",1)!=paused||
       !frame_wait_bytes(*draw,0,{0x2a,0xb4,-1,-1,0x99,0,9,0x2a,0x2b,0xb7,-1,-1,0xb1,0x2b}))
        return false;

    proof.loop=&loop;proof.paint=paint;
    proof.active_slot=live->slot;proof.anchor_slot=anchor->slot;proof.scene_slot=scene->slot;
    proof.pause_slot=paused->slot;proof.first_slot=first->slot;proof.second_slot=second->slot;proof.image_slot=image->slot;
    return true;
}

static const Value* repeat_flush_value(const RepeatedFrameSleep& proof,int slot) {
    const auto& classes=VMS_CL(g_classes);
    if(proof.stamp_owner<0||size_t(proof.stamp_owner)>=classes.size())return nullptr;
    const auto& cls=classes[proof.stamp_owner];
    if(cls.init_state!=2||slot<0||size_t(slot)>=cls.statics.size())return nullptr;
    return &cls.statics[slot];
}

static bool repeat_flush_live(const JavaThreadContext& t,const Frame& fr,const RepeatedFrameSleep& proof) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto* canvas=repeat_flush_value(proof,proof.canvas_slot);
    const auto* anchor=repeat_flush_value(proof,proof.anchor_slot);
    return canvas&&!canvas->is_long&&canvas->ref==proof.canvas&&anchor&&anchor->is_long&&!anchor->ref&&
        anchor->l==proof.anchor&&proof.receiver>0&&size_t(proof.receiver)<heap.size()&&
        heap[proof.receiver].cls==fr.method->class_id&&heap[proof.receiver].generation==proof.receiver_generation&&
        fr.locals[0].ref==proof.receiver&&thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==proof.receiver;
}

static bool repeat_flush_bind(RepeatedFrameSleep& proof,const Method& loop,const Method& helper,int canvas) {
    if(loop.native||loop.name!="run"||loop.desc!="()V"||helper.native||helper.flags!=8||
       helper.code.size()!=10||!helper.handlers.empty()||
       !frame_wait_bytes(helper,0,{0xb2,-1,-1,0xc0,-1,-1,0xb6,-1,-1,0xb1}))return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[loop.class_id];
    const auto pattern=recognize_flush_repeat_wait(loop.code,loop.flags,
        [&](int cp,const char* o,const char* n,const char* d){return frame_wait_member(cls,cp,o,n,d);},
        [&](int cp)->int64_t{return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;},
        loop.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException")||
            frame_wait_catch_is(cls,cp,"java/lang/Exception");});
    if(!pattern.valid()||wrapped_wait_method(cls,pattern.flush_cp,nullptr,"()V",false)!=&helper)return false;
    const auto& owner=classes[helper.class_id];
    const auto* canvas_field=wrapped_wait_field(owner,helper.class_id,frame_wait_operand(helper,0,0xb2),
        "Ljavax/microedition/lcdui/Canvas;",true,true);
    const auto* flush=wrapped_wait_method(owner,frame_wait_operand(helper,6,0xb6),"flushGraphics","()V",true);
    if(!canvas_field||!flush||!flush->native||
       classes[flush->class_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       find_method(VMS_HEAP(g_heap)[canvas].cls,"flushGraphics","()V",true)!=flush)return false;
    auto stamp=[&](int read_cp,int write_cp)->const Field* {
        const auto* read=wrapped_wait_method(cls,read_cp,nullptr,"()J",false);
        const auto* write=wrapped_wait_method(cls,write_cp,nullptr,"(J)V",false);
        if(!read||!write||read->class_id!=helper.class_id||write->class_id!=helper.class_id||
           read->native||write->native||read->flags!=8||write->flags!=8||
           read->code.size()!=4||write->code.size()!=5||!read->handlers.empty()||!write->handlers.empty()||
           !frame_wait_bytes(*read,0,{0xb2,-1,-1,0xad})||
           !frame_wait_bytes(*write,0,{0x1e,0xb3,-1,-1,0xb1}))return nullptr;
        const auto* f=wrapped_wait_field(owner,helper.class_id,frame_wait_operand(*read,0,0xb2),"J",true,true);
        return f==wrapped_wait_field(owner,helper.class_id,frame_wait_operand(*write,1,0xb3),"J",true,true)?f:nullptr;
    };
    const auto* anchor=stamp(pattern.before_cp,pattern.anchor_cp);
    const auto* elapsed=stamp(pattern.after_cp,pattern.publish_cp);
    if(!anchor||!elapsed||anchor==elapsed)return false;
    proof.loop=&loop;proof.stamp_owner=helper.class_id;proof.canvas_slot=canvas_field->slot;
    proof.anchor_slot=anchor->slot;proof.elapsed_slot=elapsed->slot;
    return true;
}

static bool repeat_frame_owns_wake(const JavaThreadContext& t) {
    const auto& s=t.repeated_frame_sleep;
    return s.waiting&&t.state==ThreadState::Sleeping&&t.wake==s.original_wake&&t.wake_us==s.wake_us;
}

static void speed_repeat_frame_cancel(JavaThreadContext& t) {
    if(repeat_frame_owns_wake(t)){
        t.wake_us=0;
        if(t.repeated_frame_sleep.sync.valid())t.frame_prep.reset();
    }
    t.repeated_frame_sleep={};
}

#include "sync_retry_sleep_runtime.inc"

static bool repeat_frame_live(const JavaThreadContext& t,const RepeatedFrameSleep& s) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto now=paint_clock_us();
    if(!s.request||(!s.flushed()&&s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial)||
       (s.flushed()&&s.request!=t.owned_draws)||!s.cap||s.cap!=speed_period_us()||
       s.epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||now<s.started||now-s.started>120000||
       r4::state.active||!frame_wait_real_clock()||startup_live()||g_timer_clock_owner||
       VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       s.canvas<=0||size_t(s.canvas)>=heap.size()||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||
       t.ref<=0||size_t(t.ref)>=heap.size()||t.frames.empty()||t.frames.size()!=s.depth||
       heap[s.canvas].generation!=s.canvas_generation||heap[t.ref].generation!=s.worker_generation||
       t.unhandled||t.interrupt_exception||thread_interrupted(t.ref)||t.auto_fps.verified_gate_seen||
       (s.due>0&&(VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t)))
        return false;
    const auto& fr=t.frames.back();
    if(fr.method!=s.loop||fr.locals.empty())return false;
    if(s.sync.valid())return repeat_sync_live(t,fr,s);
    if(s.flushed())return repeat_flush_live(t,fr,s);
    if(fr.locals[0].ref!=s.canvas||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.canvas)return false;
    const auto& f=heap[s.canvas].fields;
    const auto exact_int=[&](int slot,int value){return !f[slot].is_long&&!f[slot].ref&&f[slot].i==value;};
    return exact_int(s.active_slot,1)&&exact_int(s.scene_slot,3)&&exact_int(s.pause_slot,0)&&
        f[s.first_slot].ref&&f[s.second_slot].ref&&f[s.image_slot].ref&&
        (!s.anchor||(f[s.anchor_slot].is_long&&f[s.anchor_slot].l==s.anchor));
}

static void speed_repeat_frame_repaint(int canvas) {
    auto& t=current_context();
    auto& s=t.repeated_frame_sleep;
    if(s.request)speed_repeat_frame_cancel(t);
    const auto& heap=VMS_HEAP(g_heap);
    const auto period=speed_period_us();
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!period||!request||request==UINT64_MAX||t.owned_draws==UINT64_MAX||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||t.state!=ThreadState::Runnable||
       canvas<=0||size_t(canvas)>=heap.size()||t.ref<=0||size_t(t.ref)>=heap.size())return;
    const auto& fr=t.frames.back();
    if(!fr.method||fr.method->class_id!=heap[canvas].cls||!fr.entry_checked||fr.op_pc!=142||fr.pc!=145||
       fr.locals.empty()||fr.locals[0].ref!=canvas||!fr.stack.empty())return;
    RepeatedFrameSleep proof;
    if(!repeat_frame_bind(proof,*fr.method))return;
    const auto& fields=heap[canvas].fields;
    if(size_t(std::max({proof.active_slot,proof.anchor_slot,proof.scene_slot,proof.pause_slot,
                       proof.first_slot,proof.second_slot,proof.image_slot}))>=fields.size())return;
    const auto& start=fields[proof.anchor_slot];
    if(!start.is_long||start.l<=0)return;
    proof.previous_anchor=start.l;
    proof.canvas=canvas;proof.cap=period;proof.request=request;proof.draws=t.owned_draws;proof.depth=t.frames.size();
    proof.canvas_generation=heap[canvas].generation;proof.worker_generation=heap[t.ref].generation;
    proof.epoch=resver::g_epoch;proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.started=paint_clock_us();
    if(repeat_frame_live(t,proof))s=proof;
}

static void speed_repeat_frame_flush(JavaThreadContext& t,int canvas) {
    if(!speed_period_us()||t.frame_due_us<=0||VMS_EXEC(g_speed_budget_owner)!=&t||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||VMS_RS(g_paint_depth)||
       t.frames.size()!=3||t.state!=ThreadState::Runnable||!t.owned_draws)return;
    const auto& runner=t.frames[1];
    const auto& helper=t.frames.back();
    const auto& heap=VMS_HEAP(g_heap);
    if(!runner.method||runner.method->code.size()!=395||!helper.method||runner.op_pc!=312||runner.pc!=315||
       helper.op_pc!=6||helper.pc!=9||!helper.stack.empty()||runner.locals.empty()||
       canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0||t.ref<=0||size_t(t.ref)>=heap.size())return;
    const int receiver=runner.locals[0].ref;
    if(receiver<=0||size_t(receiver)>=heap.size())return;
    RepeatedFrameSleep proof;
    if(!repeat_flush_bind(proof,*runner.method,*helper.method,canvas))return;
    const auto* anchor=repeat_flush_value(proof,proof.anchor_slot);
    if(!anchor||!anchor->is_long||anchor->ref||anchor->l<0)return;
    proof.anchor=anchor->l;proof.canvas=canvas;proof.cap=speed_period_us();
    proof.request=t.owned_draws;proof.draws=t.owned_draws-1;proof.depth=2;
    proof.receiver=receiver;proof.receiver_generation=heap[receiver].generation;
    proof.canvas_generation=heap[canvas].generation;proof.worker_generation=heap[t.ref].generation;
    proof.epoch=resver::g_epoch;proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;
    proof.started=paint_clock_us();proof.due=t.frame_due_us;
    // The Java flush wrapper has one return instruction left.
    if(!repeat_flush_live(t,runner,proof)||VMS_RS(g_repaint)||!frame_wait_real_clock())return;
    speed_repeat_frame_cancel(t);
    t.repeated_frame_sleep=proof;
    t.frame_due_us=0;
}

static uint64_t speed_repeat_frame_token(const JavaThreadContext* t,int canvas,const Method* paint) {
    if(!t)return 0;
    const auto& s=t->repeated_frame_sleep;
    return !s.due&&s.canvas==canvas&&s.paint==paint&&s.request==VMS_EXEC(g_exec_ctx).long_frame_repaint_serial&&
        VMS_EXEC(g_repaint_owner_ref)==t->ref&&VMS_EXEC(g_repaint_yield_canvas)==canvas?s.request:0;
}

static void repeat_frame_retime(JavaThreadContext& t) {
    auto& s=t.repeated_frame_sleep;
    if(s.due<=0||s.wake_us||!repeat_frame_owns_wake(t))return;
    const auto now=paint_clock_us();
    const auto due=std::max(now+1000,s.due);
    // The 30 FPS slot can be later than this 30 ms chunk. Let the original
    // compare retry, then spend the remainder of the same slot on its next sleep.
    if(due/1000>=s.original_wake)return;
    t.wake_us=s.wake_us=due;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,due,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime",s.sync.valid()?"sync_retry_sleep":"repeated_frame_sleep",now,0);
}

static void speed_repeat_frame_painted(JavaThreadContext& t,uint64_t token,bool completed) {
    auto& s=t.repeated_frame_sleep;
    if(s.request!=token||s.due)return;
    if(!completed||VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||
       VMS_EXEC(g_speed_budget_owner)!=&t||t.frame_due_us<=0||!repeat_frame_live(t,s)) {
        speed_repeat_frame_cancel(t);return;
    }
    s.due=t.frame_due_us;t.frame_due_us=0;
    repeat_frame_retime(t);
}

static bool speed_repeat_frame_sleep_site(JavaThreadContext& t,int64_t requested) {
    auto& s=t.repeated_frame_sleep;
    if(!s.request)return false;
    const auto* stack=VMS_EXEC(g_active_stack);
    if((s.sync.valid()?(requested<=0||requested>50):requested!=(s.flushed()?10:30))||
       s.waiting||stack!=&t.frames||t.frames.empty()||!VMS_EXEC(g_can_suspend)||
       VMS_RS(g_paint_depth)||!repeat_frame_live(t,s))return false;
    const auto& fr=t.frames.back();
    if(s.sync.valid()) {
        if(fr.op_pc!=s.sync.sleep_pc()||fr.pc!=fr.op_pc+3||!fr.stack.empty())return false;
        const auto& elapsed=fr.locals[s.sync.elapsed_local];
        const auto& residual=fr.locals[4];
        if(!elapsed.is_long||elapsed.ref||elapsed.l<0||elapsed.l>=50||!repeat_sync_sample(fr,s,elapsed.l)||
           residual.ref||residual.is_long||residual.i!=requested||requested!=50-elapsed.l)return false;
        if(t.frame_due_us){
            if(t.frame_due_us!=s.due)return false;
            const auto now=paint_clock_us();
            t.frame_prep.arm(s.canvas,s.cap,fr.method,fr.op_pc);
            t.frame_prep.sleep_draws=t.owned_draws;
            s.due=t.frame_prep.wake_deadline(s.due,now,s.cap);
            t.frame_due_us=0;
        }
        return true;
    }
    if(s.flushed()) {
        const auto now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
        return fr.op_pc==318&&fr.pc==321&&fr.stack.empty()&&now>=s.anchor&&now-s.anchor<80;
    }
    const auto& anchor=VMS_HEAP(g_heap)[s.canvas].fields[s.anchor_slot];
    if(fr.op_pc!=119||fr.pc!=122||!fr.stack.empty()||!anchor.is_long||anchor.l<=s.previous_anchor)return false;
    const auto now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
    if(now<anchor.l||now-anchor.l>=50)return false;
    s.anchor=anchor.l;return true;
}

static void speed_repeat_frame_sleep(JavaThreadContext& t,bool matched) {
    auto& s=t.repeated_frame_sleep;
    if(!s.request)return;
    if(!matched||t.state!=ThreadState::Sleeping||t.wake_us||!repeat_frame_live(t,s)){
        speed_repeat_frame_cancel(t);return;
    }
    s.original_wake=t.wake;s.waiting=true;s.ready=false;
    repeat_frame_retime(t);
}

static void speed_repeat_frame_refresh(JavaThreadContext& t) {
    if(t.repeated_frame_sleep.waiting&&(!repeat_frame_owns_wake(t)||!repeat_frame_live(t,t.repeated_frame_sleep)))
        speed_repeat_frame_cancel(t);
}

static int64_t speed_repeat_frame_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.repeated_frame_sleep;
    if(!s.waiting)return 0;
    if(!deadline||!repeat_frame_owns_wake(t)||!repeat_frame_live(t,s)){
        speed_repeat_frame_cancel(t);return 0;
    }
    const auto actual=s.wake_us;
    if(actual)VMS_EXEC(g_speed_cut_us)+=s.original_wake*1000-s.wake_us;
    s.waiting=false;s.wake_us=0;s.original_wake=0;s.ready=true;
    return actual;
}

static int speed_repeat_frame_compare(Frame& fr,int64_t elapsed,int64_t limit,int result) {
    auto& t=current_context();
    auto& s=t.repeated_frame_sleep;
    const int site=s.flushed()?359:137;
    if(fr.op_pc!=site||fr.pc!=site+1||limit!=(s.flushed()?80:50)||!fr.stack.empty())return result;
    if(!s.ready||s.loop!=fr.method||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||
       &t.frames.back()!=&fr||t.state!=ThreadState::Runnable||!VMS_EXEC(g_can_suspend)||
       VMS_RS(g_paint_depth)||!repeat_frame_live(t,s))return result;
    s.ready=false;
    if(elapsed>=limit){speed_repeat_frame_cancel(t);return result;}
    if(elapsed<0||s.due<=0||paint_clock_us()<s.due)return result;
    if(s.flushed()) {
        const auto* stamp=repeat_flush_value(s,s.elapsed_slot);
        if(!stamp||!stamp->is_long||stamp->ref||stamp->l<s.anchor||stamp->l-s.anchor!=elapsed)return result;
    }
    // The clock read, arithmetic and all later game code remain in the VM.
    t.auto_fps.reset();
    speed_repeat_frame_cancel(t);
    return 0;
}

static int64_t speed_repeat_sync_budget(Frame& fr,const Value& left,const Value& right,int64_t result) {
    auto& t=current_context();
    auto& s=t.repeated_frame_sleep;
    if(!s.sync.valid()||!s.ready||fr.method!=s.loop||fr.op_pc!=s.sync.budget_pc()||fr.pc!=fr.op_pc+1||
       !fr.stack.empty()||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.empty()||&t.frames.back()!=&fr||
       !VMS_EXEC(g_can_suspend)||t.state!=ThreadState::Runnable)return result;
    s.ready=false;
    if(!repeat_frame_live(t,s)){speed_repeat_frame_cancel(t);return result;}
    if(!left.is_long||left.ref||left.l!=50||!right.is_long||right.ref||right.l<0||!repeat_sync_sample(fr,s,right.l))return result;
    if(result<=0){speed_repeat_frame_cancel(t);return result;}
    if(s.due<=0||paint_clock_us()<s.due)return result;
    // Keep the real clock value, anchor write, exception handler and each
    // Java call in place. Only the verified residual wait budget expires.
    t.sleep_paced=true;
    t.auto_fps.reset();
    if(wait_trace_on)log_line("SYNC_RETRY_SLEEP budget_bci="+std::to_string(fr.op_pc)+
        " sleep_bci="+std::to_string(s.sync.sleep_pc())+" residual_ms="+std::to_string(result));
    speed_repeat_frame_cancel(t);
    return 0;
}
