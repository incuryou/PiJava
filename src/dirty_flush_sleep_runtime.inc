static bool dirty_flush_environment() {
    return speed_period_us()==16667&&board_elapsed_presentation_supported()&&
        worker_idle_lifecycle_active()&&VMS_EXEC(g_game_clock).initialized&&!startup_live()&&
        !VMS_RS(g_repaint)&&!VMS_EXEC(g_exec_ctx).event_callback_owner&&
        VMS_EXEC(g_serial_calls).empty();
}

static int dirty_flush_target(const Method& m,int pc,int opcode) {
    return frame_wait_bytes(m,pc,{opcode,-1,-1})?pc+int16_t(frame_wait_operand(m,pc,opcode)):-1;
}

static int dirty_flush_local(const Method& m,int pc,int opcode,int short_base) {
    if(!frame_wait_bytes(m,pc,{-1}))return -1;
    const int op=m.code[pc];
    if(op>=short_base&&op<short_base+4)return op-short_base;
    return op==opcode&&frame_wait_bytes(m,pc+1,{-1})?m.code[pc+1]:-1;
}

static bool dirty_flush_wrapper(const Frame& callee) {
    const auto& m=*callee.method;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    if(callee.op_pc!=1||callee.pc!=4||!callee.stack.empty()||m.desc!="(J)V"||m.native||
       (m.flags&0x0028)!=0x0008||m.handlers.size()!=1||
       !frame_wait_bytes(m,0,{0x1e,0xb8,-1,-1}))return false;
    const auto& h=m.handlers.front();
    return h.start==0&&h.end==4&&
        ((h.pc==5&&m.code.size()==7&&frame_wait_bytes(m,4,{0xb1,0x57,0xb1}))||
         (h.pc==7&&m.code.size()==9&&frame_wait_bytes(m,4,{0xa7,0,4,0x4d,0xb1})))&&
        frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")&&
        frame_wait_member(cls,frame_wait_operand(m,1,0xb8),"java/lang/Thread","sleep","(J)V");
}

static bool dirty_flush_loop_frame(const Frame& fr,const Method* wrapper,int canvas) {
    if(!fr.method||fr.method->desc!="()V"||fr.method->flags!=0x0011||fr.method->native||
       !fr.method->handlers.empty()||fr.locals.empty()||fr.locals[0].ref!=canvas||
       fr.pc!=fr.op_pc+3||!fr.stack.empty()||fr.sync_acquired)return false;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    return wrapped_wait_method(cls,frame_wait_operand(*fr.method,fr.op_pc,0xb8),nullptr,"(J)V",false)==wrapper;
}

static bool dirty_flush_constant(const Class& cls,int cp,int64_t value) {
    return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==value;
}

static const Field* dirty_flush_field(const Method& m,int pc,int opcode,const char* type) {
    return wrapped_wait_field(VMS_CL(g_classes)[m.class_id],m.class_id,
                              frame_wait_operand(m,pc,opcode),type,false,true);
}

// Match the real consumer loop: scene guard, dirty==1 branch, native flush,
// dirty=0, shared clock sample and an unchanged Java five-millisecond poll.
static bool dirty_flush_consumer(const Frame& fr,int canvas,DirtyFlushSleep& proof,
                                 const Field*& stamp,const Field*& dirty,const Field*& scene) {
    const auto& m=*fr.method;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const int poll=fr.op_pc,flush=poll-18;
    const auto cp=[&](int pc,int opcode){return frame_wait_operand(m,pc,opcode);};
    if(poll+7!=int(m.code.size())||
       !frame_wait_bytes(m,0,{0x2a,0xb4,-1,-1,0x10,10,0x9f,-1,-1,0x2a,0xb4,-1,-1,0x04,0xa0,-1,-1})||
       !frame_wait_bytes(m,flush-1,{0x2a,0xb6,-1,-1,0x2a,0x03,0xb5,-1,-1,0x2a,0xb8,-1,-1,
                                  0xb5,-1,-1,0x14,-1,-1,0xb8,-1,-1,0xa7,-1,-1,0xb1})||
       dirty_flush_target(m,6,0x9f)!=poll+6||dirty_flush_target(m,14,0xa0)!=flush+8||
       dirty_flush_target(m,poll+3,0xa7)!=0||!dirty_flush_constant(cls,cp(poll-3,0x14),5)||
       !frame_wait_member(cls,cp(flush+9,0xb8),"java/lang/System","currentTimeMillis","()J"))return false;
    const auto* native=wrapped_wait_method(cls,cp(flush,0xb6),"flushGraphics","()V",true);
    const auto& heap=VMS_HEAP(g_heap);
    if(!native||!native->native||VMS_CL(g_classes)[native->class_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       find_method(heap[canvas].cls,"flushGraphics","()V",true)!=native)return false;
    stamp=dirty_flush_field(m,flush+12,0xb5,"J");
    dirty=dirty_flush_field(m,10,0xb4,"I");
    scene=dirty_flush_field(m,1,0xb4,"I");
    if(!stamp||!dirty||!scene||scene==dirty||dirty!=dirty_flush_field(m,flush+5,0xb5,"I"))return false;
    proof.consumer=&m;proof.flush_pc=flush;proof.poll_pc=poll;
    proof.dirty_slot=dirty->slot;proof.scene_slot=scene->slot;
    return true;
}

// Accept the producer only at its original max(30 - (now - previous), 0)
// sleep. The checked suffix must be entered through its own dirty assignment.
static bool dirty_flush_producer(const Frame& fr,int64_t requested,const Field* stamp,
                                 const Field* dirty,const Field* scene) {
    const auto& m=*fr.method;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const int sleep=fr.op_pc,loop=dirty_flush_target(m,sleep+3,0xa7);
    if(loop<0||sleep+7!=int(m.code.size())||
       !frame_wait_bytes(m,loop,{0x2a,0xb4,-1,-1,0x10,10,0x9f,-1,-1})||
       !frame_wait_bytes(m,sleep+6,{0xb1})||dirty_flush_target(m,loop+6,0x9f)!=sleep+6||
       dirty_flush_field(m,loop+1,0xb4,"I")!=scene)return false;
    const bool local=frame_wait_bytes(m,sleep-32,{0x1b,0x85,0x2a,0xb8,-1,-1,0x5d,0xb5,-1,-1,
        0x16,-1,0x65,0x65,0x09,0xb8,-1,-1,0x41,0x2a,0xb4,-1,-1,0x37,-1,0x20,0x09,0x94,0x9e,-1,-1,0x20,0xb8});
    const bool constant=frame_wait_bytes(m,sleep-31,{0x14,-1,-1,0x2a,0xb8,-1,-1,0x5d,0xb5,-1,-1,
        0x21,0x65,0x65,0x09,0xb8,-1,-1,0x40,0x2a,0xb4,-1,-1,0x42,0x1f,0x09,0x94,0x9e,-1,-1,0x1f,0xb8})&&
        dirty_flush_constant(cls,frame_wait_operand(m,sleep-31,0x14),30);
    if(!local&&!constant)return false;
    if(local) {
        const int period=1,previous=m.code[sleep-21];
        if(!frame_wait_bytes(m,0,{0x10,30,-1})||dirty_flush_local(m,2,0x36,0x3b)!=period||
           size_t(period)>=fr.locals.size()||fr.locals[period].is_long||fr.locals[period].ref||
           fr.locals[period].i!=30||previous!=m.code[sleep-8])return false;
    }
    const int clock=sleep-(local?29:27),compare=sleep-4;
    const int remainder=local?2:1;
    if(dirty_flush_field(m,clock+4,0xb5,"J")!=stamp||
       dirty_flush_field(m,sleep-(local?12:11),0xb4,"J")!=stamp||
       dirty_flush_target(m,compare,0x9e)!=loop||
       !frame_wait_member(cls,frame_wait_operand(m,clock,0xb8),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(m,clock+(local?12:11),0xb8),"java/lang/Math","max","(JJ)J")||
       size_t(remainder)>=fr.locals.size()||!fr.locals[remainder].is_long||fr.locals[remainder].l!=requested)return false;
    int publish=-1;
    for(int pc=loop;pc<clock;) {
        const int length=jvm_op_length(m.code,size_t(pc));
        if(length<=0)return false;
        if(frame_wait_bytes(m,pc,{0x2a,0x04,0xb5,-1,-1})&&dirty_flush_field(m,pc+2,0xb5,"I")==dirty) {
            if(publish>=0)return false;
            publish=pc;
        }
        pc+=length;
    }
    return publish>=loop&&clock-publish<=64&&
        frame_wait_control_flow(m,[&](int from,int to){
            return to<=publish||to>=sleep+6||
                (to<clock&&from>=publish&&from<clock);
        },true);
}

static const Value* dirty_flush_value(int canvas,int slot) {
    const auto& fields=VMS_HEAP(g_heap)[canvas].fields;
    if(slot<0||size_t(slot)>=fields.size()||fields[slot].is_long||fields[slot].ref)return nullptr;
    return &fields[slot];
}

static void dirty_flush_sleep_committed(JavaThreadContext& t,int64_t requested,bool join) {
    t.dirty_flush_sleep={};
    if(join||requested<18||requested>30||t.wake_us||t.state!=ThreadState::Sleeping||
       !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()<2||
       !dirty_flush_environment()||!worker_idle_not_locked(t))return;
    const int canvas=VMS_RS(g_current);
    const auto& heap=VMS_HEAP(g_heap);
    const auto& prior=VMS_DIAG(g_p1);
    if(canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_shown)||!prior.draw_id||
       prior.draw_id!=prior.present_draw_id)return;
    const auto canvas_key=resource_key_of(canvas);
    auto& conflict=VMS_EXEC(g_exec_ctx).dirty_flush_conflict;
    if(!(prior.draw_canvas==canvas_key)||conflict.blocks(canvas_key,prior.draw_id))return;
    const auto& wrapper=t.frames.back();
    const auto& producer=t.frames[t.frames.size()-2];
    if(!dirty_flush_wrapper(wrapper)||!dirty_flush_loop_frame(producer,wrapper.method,canvas))return;
    for(const auto& peer:VMS_EXEC(g_threads)) {
        if(&peer!=VMS_EXEC(g_speed_budget_owner)||&peer==&t||peer.executing||
           peer.state!=ThreadState::Sleeping||peer.frames.size()<2||!peer.owned_draws||
           peer.interrupt_exception||!worker_idle_not_locked(peer))continue;
        const auto& consumer=peer.frames[peer.frames.size()-2];
        if(peer.frames.back().method!=wrapper.method||!dirty_flush_wrapper(peer.frames.back())||
           !dirty_flush_loop_frame(consumer,wrapper.method,canvas)||consumer.method==producer.method)continue;
        DirtyFlushSleep s;
        const Field *stamp=nullptr,*dirty=nullptr,*scene=nullptr;
        if(!dirty_flush_consumer(consumer,canvas,s,stamp,dirty,scene)||
           !dirty_flush_producer(producer,requested,stamp,dirty,scene))return;
        const auto* flag=dirty_flush_value(canvas,s.dirty_slot);
        const auto* state=dirty_flush_value(canvas,s.scene_slot);
        if(!flag||flag->i!=1||!state||state->i==10)return;
        // A single buffer presentation cannot acknowledge competing updates.
        // When both try to hand off this canvas, keep both original sleeps.
        bool contested=false;
        for(auto& other:VMS_EXEC(g_threads)) {
            if(other.dirty_flush_sleep.canvas!=canvas)continue;
            other.dirty_flush_sleep={};
            contested=true;
        }
        if(contested) {
            // Keep the conflict after either original timeout expires. A
            // third publisher needs a new, actually presented draw first.
            conflict={canvas_key,prior.draw_id};
            return;
        }
        s.wrapper=wrapper.method;s.canvas=canvas;s.thread=peer.ref;s.scene=state->i;
        s.generation=heap[canvas].generation;s.thread_generation=diag_thread_generation(peer);
        s.epoch=resver::g_epoch;s.prior_draw=prior.draw_id;s.prior_owned=peer.owned_draws;
        s.clock_epoch=VMS_EXEC(g_game_clock).real_us;
        t.dirty_flush_sleep=s;
        return;
    }
}

static void dirty_flush_record(JavaThreadContext& consumer,int canvas) {
    if(speed_period_us()!=16667||consumer.frames.empty())return;
    const auto& fr=consumer.frames.back();
    const auto& p1=VMS_DIAG(g_p1);
    // Called only after the original full-buffer native submission completes.
    for(auto& producer:VMS_EXEC(g_threads)) {
        auto& s=producer.dirty_flush_sleep;
        if(s.consumer!=fr.method||s.thread!=consumer.ref||s.canvas!=canvas||s.flush_pc!=fr.op_pc||
           fr.pc!=fr.op_pc+3||producer.state!=ThreadState::Sleeping||s.flushed||
           p1.draw_id!=s.prior_draw+1||consumer.owned_draws!=s.prior_owned+1)continue;
        s.flushed=p1.draw_id;
        break;
    }
}

static void dirty_flush_refresh(JavaThreadContext& t) {
    auto& s=t.dirty_flush_sleep;
    if(!s.consumer)return;
    const auto& heap=VMS_HEAP(g_heap);
    if(t.state!=ThreadState::Sleeping||t.wake_us||!dirty_flush_environment()||
       s.epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||size_t(s.canvas)>=heap.size()||
       s.generation!=heap[s.canvas].generation||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)) {
        s={};return;
    }
    if(!s.flushed||monotonic_ms()>=t.wake)return;
    const auto& p1=VMS_DIAG(g_p1);
    const auto* owner=thread_context(s.thread);
    const auto* flag=dirty_flush_value(s.canvas,s.dirty_slot);
    const auto* scene=dirty_flush_value(s.canvas,s.scene_slot);
    if(!owner||owner->executing||owner!=VMS_EXEC(g_speed_budget_owner)||owner->frames.size()<2||
       diag_thread_generation(*owner)!=s.thread_generation||owner->owned_draws!=s.prior_owned+1||
       !flag||flag->i!=0||!scene||scene->i!=s.scene||p1.draw_id!=s.flushed||
       p1.present_draw_id!=s.flushed||!(p1.draw_canvas==resource_key_of(s.canvas))||
       owner->frames.back().method!=s.wrapper||!dirty_flush_wrapper(owner->frames.back()))return;
    const auto& loop=owner->frames[owner->frames.size()-2];
    if(loop.method!=s.consumer||loop.op_pc!=s.poll_pc||!dirty_flush_loop_frame(loop,s.wrapper,s.canvas)||
       thread_interrupted(t.ref)||t.interrupt_exception)return;
    const auto now=paint_clock_us();
    t.wake_us=now;
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,now,runtime_cause::Route::Frame);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","dirty_flush_presented",now,owner->ref);
    s={};
}
