// Pair an existing dirty-loop repaint with the timer tick still waiting on
// that Canvas. Both Java loops retain their original computations and sleep
// invocations. A visible request must be presented before it can pay a tick.
static bool dirty_paint_environment() {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    return speed_period_us()==16667&&frame_wait_real_clock()&&!startup_live()&&!r4::state.active&&
        !g_timer_clock_owner&&!VMS_EXEC(g_lifecycle_busy)&&!VMS_EXEC(g_notify_paused)&&
        !VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_RS(g_paint_depth)&&
        !VMS_EXEC(g_exec_ctx).event_callback_owner&&VMS_EXEC(g_serial_calls).empty();
}

struct DirtyPaintBinding {
    int receiver=-1,stop=-1,delay=-1,dirty=-1,scene=-1;
    bool valid() const { return receiver>=0; }
};

static DirtyPaintBinding dirty_paint_bind(const Method& m,int canvas_class,bool painter) {
    constexpr int cp=-1;
    const int sleep=painter?72:53,elapsed=painter?42:23;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const auto& canvas=VMS_CL(g_classes)[canvas_class];
    if(m.name!="run"||m.desc!="()V"||m.native||m.flags!=1||m.code.size()!=size_t(sleep+15)||
       m.handlers.size()!=1||cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="java/lang/Thread"||
       !frame_wait_bytes(m,0,{9,0x40,0x2a,0xb4,cp,cp,0xb8,cp,cp,0x9a,0,sleep+5,
                              0xb8,cp,cp,0x40,0x2a,0xb4,cp,cp})||
       !frame_wait_bytes(m,elapsed,{0xb8,cp,cp,0x1f,0x65,0x40,0x1f,0x2a,0xb4,cp,cp,
           0xb8,cp,cp,0x85,0x94,0x9c,0,17,0x2a,0xb4,cp,cp,0xb8,cp,cp,0x1f,0x88,0x64,0x85,
           0xb8,cp,cp,0xa7,0xff,painter?183:202,0x4e,0x2d,0xb6,cp,cp,0xa7,0xff,painter?175:194,0xb1}))return {};
    auto operand=[&](int bci,int op){return frame_wait_operand(m,bci,op);};
    auto time=[&](int bci){
        return frame_wait_member(cls,operand(bci,0xb8),"java/lang/System","currentTimeMillis","()J");
    };
    const auto& caught=m.handlers.front();
    if(caught.start!=elapsed+6||caught.end!=sleep+3||caught.pc!=sleep+6||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/InterruptedException")||
       !frame_wait_member(cls,operand(sleep+8,0xb6),"java/lang/InterruptedException","printStackTrace","()V")||
       !frame_wait_member(cls,operand(sleep,0xb8),"java/lang/Thread","sleep","(J)V")||
       !time(12)||!time(elapsed))return {};
    const int receiver=operand(3,0xb4);
    const auto type="L"+canvas.name+";";
    const auto* outer=wrapped_wait_field(cls,m.class_id,receiver,type.c_str(),false,true);
    if(!outer||!(outer->flags&0x0010)||operand(17,0xb4)!=receiver||
       operand(elapsed+8,0xb4)!=receiver||operand(elapsed+20,0xb4)!=receiver)return {};
    auto read=[&](int bci,const char* result,int ret)->int {
        const std::string signature="("+type+")"+result;
        const auto* helper=wrapped_wait_method(cls,operand(bci,0xb8),nullptr,signature.c_str(),false);
        if(!helper||helper->class_id!=canvas_class||helper->native||(helper->flags&0x0028)!=8||
           helper->code.size()!=5||!helper->handlers.empty()||!frame_wait_bytes(*helper,0,{0x2a,0xb4,cp,cp,ret}))
            return -1;
        const auto* f=wrapped_wait_field(canvas,canvas_class,frame_wait_operand(*helper,1,0xb4),result,false,true);
        return f?f->slot:-1;
    };
    const int stop=read(6,"Z",0xac),delay=read(elapsed+11,"I",0xac);
    if(stop<0||delay<0||operand(elapsed+11,0xb8)!=operand(elapsed+23,0xb8))return {};
    if(!painter) {
        const auto* update=wrapped_wait_method(cls,operand(20,0xb6),nullptr,"()V",true);
        if(!update||update->class_id!=canvas_class||update->native||update->flags!=1||
           update->code.size()!=2570||!update->handlers.empty()||
           !frame_wait_bytes(*update,0,{0x2a,0xb4,cp,cp,0xaa,0,0,0,
              0,0,10,5,0,0,0,0,0,0,0,10,
              0,0,9,238,0,0,9,235,0,0,9,232,0,0,8,1,0,0,3,165,
              0,0,3,162,0,0,3,149,0,0,3,136,0,0,3,133,0,0,2,156,0,0,0,60}))return {};
        const auto* scene=wrapped_wait_field(canvas,canvas_class,frame_wait_operand(*update,1,0xb4),"I",false,true);
        if(!scene||scene->slot==delay)return {};
        // The only eligible states enter one of these card-motion step loops.
        // Idle/menus and settlement-only ticks retain their ordinary deadlines.
        for(int step:{64,672,937,2053})
            if(!frame_wait_bytes(*update,step,{0x2a,0x59,0xb4,cp,cp,4,0x60,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x10,10,0xa2,0,74})||
               frame_wait_operand(*update,step+2,0xb4)!=frame_wait_operand(*update,step+7,0xb5)||
               frame_wait_operand(*update,step+2,0xb4)!=frame_wait_operand(*update,step+11,0xb4))return {};
        return {outer->slot,stop,delay,-1,scene->slot};
    }
    if(!frame_wait_bytes(m,20,{0xb8,cp,cp,0x99,0,19,0x2a,0xb4,cp,cp,0xb6,cp,cp,
                              0x2a,0xb4,cp,cp,3,0xb8,cp,cp,0x57})||
       operand(27,0xb4)!=receiver||operand(34,0xb4)!=receiver||
       !wrapped_wait_canvas_call(cls,operand(30,0xb6),"repaint","()V"))return {};
    const int dirty=read(20,"Z",0xac);
    const std::string signature="("+type+"Z)Z";
    const auto* clear=wrapped_wait_method(cls,operand(38,0xb8),nullptr,signature.c_str(),false);
    if(dirty<0||stop==dirty||!clear||clear->class_id!=canvas_class||clear->native||
       (clear->flags&0x0028)!=8||clear->code.size()!=7||!clear->handlers.empty()||
       !frame_wait_bytes(*clear,0,{0x2a,0x1b,0x5a,0xb5,cp,cp,0xac}))return {};
    const auto* latch=wrapped_wait_field(canvas,canvas_class,frame_wait_operand(*clear,3,0xb5),"Z",false,true);
    return latch&&latch->slot==dirty?DirtyPaintBinding{outer->slot,stop,delay,dirty}:DirtyPaintBinding{};
}

static bool dirty_paint_is(const JavaThreadContext& t,int bci,int canvas,bool painter,
                           DirtyPaintBinding& binding) {
    const auto& heap=VMS_HEAP(g_heap);
    if(t.ref<=0||size_t(t.ref)>=heap.size()||t.frames.size()!=1||t.unhandled||t.interrupt_exception||
       thread_interrupted(t.ref)||startup_worker_holds_monitor(t)||
       !frame_wait_floor_uncontended(canvas,t))return false;
    const auto& fr=t.frames.back();
    if(!fr.method||fr.op_pc!=bci||fr.pc!=bci+3||fr.locals.size()!=4||fr.locals[0].ref!=t.ref||
       fr.method->class_id!=heap[t.ref].cls||fr.sync_acquired||
       fr.method->code.size()!=size_t(painter?87:68))return false;
    binding=dirty_paint_bind(*fr.method,heap[canvas].cls,painter);
    if(!binding.valid())return false;
    const auto& owner=heap[t.ref].fields;
    const auto& fields=heap[canvas].fields;
    return size_t(binding.receiver)<owner.size()&&owner[binding.receiver].ref==canvas&&
        size_t(binding.stop)<fields.size()&&!fields[binding.stop].i&&
        size_t(binding.delay)<fields.size()&&fields[binding.delay].i==(painter?25:100)&&
        (!painter||size_t(binding.dirty)<fields.size());
}

static void dirty_paint_sleep(JavaThreadContext& t,int64_t requested,bool join) {
    auto& s=t.dirty_paint_sleep;
    s={};
    const int canvas=VMS_RS(g_current);
    if(join||requested<85||requested>100||!canvas||canvas!=VMS_RS(g_shown)||
       t.state!=ThreadState::Sleeping||t.wake_us||VMS_RS(g_repaint)||!dirty_paint_environment())return;
    DirtyPaintBinding timer;
    if(!dirty_paint_is(t,53,canvas,false,timer))return;
    const auto& canvas_fields=VMS_HEAP(g_heap)[canvas].fields;
    if(size_t(timer.scene)>=canvas_fields.size())return;
    const int scene=canvas_fields[timer.scene].i;
    if(scene!=3&&scene!=4&&scene!=9&&scene!=10)return;
    const auto& fr=t.frames.back();
    if(!fr.stack.empty()||!fr.locals[1].is_long||fr.locals[1].l!=100-requested)return;
    const auto& p1=VMS_DIAG(g_p1);
    s.canvas=resource_key_of(canvas);s.deadline=t.wake;s.draw=p1.draw_id;s.before=p1.request_id;
    s.clock_epoch=VMS_EXEC(g_game_clock).real_us;s.stop=timer.stop;
    s.timer=resource_key_of(t.ref);s.scene=timer.scene;s.scene_value=scene;
    s.delay=timer.delay;s.receiver=timer.receiver;
}

static bool dirty_paint_live(const JavaThreadContext& t,int canvas) {
    const auto& s=t.dirty_paint_sleep;
    if(!s.deadline||canvas<=0||canvas!=VMS_RS(g_shown)||!dirty_paint_environment()||
       !resource_key_valid(s.canvas)||!resource_key_valid(s.timer)||s.timer.slot!=t.ref||
       s.canvas.slot!=canvas||t.state!=ThreadState::Sleeping||
       t.wake!=s.deadline||t.wake_us||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       t.ref<=0||t.interrupt_exception||thread_interrupted(t.ref)||startup_worker_holds_monitor(t))return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& fields=heap[canvas].fields;
    return !fields[s.stop].i&&fields[s.delay].i==100&&fields[s.scene].i==s.scene_value&&
        heap[t.ref].fields[s.receiver].ref==canvas;
}

static JavaThreadContext* dirty_paint_timer(int canvas,int stop) {
    JavaThreadContext* timer=nullptr;
    for(auto& peer:VMS_EXEC(g_threads)) {
        if(peer.dirty_paint_sleep.stop!=stop||!dirty_paint_live(peer,canvas))continue;
        if(timer)return nullptr;
        timer=&peer;
    }
    return timer;
}

static void dirty_paint_request(int canvas) {
    if(!dirty_paint_environment()||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       VMS_RS(g_repaint))return;
    auto& painter=current_context();
    DirtyPaintBinding binding;
    if(!dirty_paint_is(painter,30,canvas,true,binding))return;
    auto* timer=dirty_paint_timer(canvas,binding.stop);
    if(!timer)return;
    auto& s=timer->dirty_paint_sleep;
    const auto& p1=VMS_DIAG(g_p1);
    if(s.painter.slot||p1.request_id!=s.before||p1.draw_id!=s.draw||
       VMS_HEAP(g_heap)[canvas].fields[binding.dirty].i!=1)return;
    s.painter=resource_key_of(painter.ref);s.painter_draws=painter.owned_draws;s.dirty=binding.dirty;
}

static const char* dirty_paint_ready(JavaThreadContext& t) {
    const int canvas=VMS_RS(g_current);
    if(!canvas||canvas!=VMS_RS(g_shown)||t.state!=ThreadState::Sleeping||t.wake_us||
       t.wake<=monotonic_ms()||VMS_RS(g_repaint)||!dirty_paint_environment())return nullptr;
    // The scheduler refreshes peers before any of them can claim the dirty
    // flag in Java. Admit only the original two-worker topology.
    const auto exclusive_pair=[&](const JavaThreadContext* other) {
        if(!other||!VMS_EXEC(g_main_thread).frames.empty())return false;
        for(const auto& peer:VMS_EXEC(g_threads))
            if(&peer!=&t&&&peer!=other&&peer.state!=ThreadState::Terminated)return false;
        return true;
    };
    const auto& p1=VMS_DIAG(g_p1);
    const auto& s=t.dirty_paint_sleep;
    if(s.deadline) {
        if(!dirty_paint_live(t,canvas)||!s.painter.slot||!resource_key_valid(s.painter)||
           p1.request_id!=s.before+1||p1.completed_id!=p1.request_id||p1.present_id!=p1.completed_id||
           p1.completed_first_id!=p1.request_id||p1.draw_id!=s.draw+1||
           p1.present_draw_id!=p1.draw_id||!(s.canvas==p1.draw_canvas)||
           VMS_HEAP(g_heap)[canvas].fields[s.dirty].i!=0)return nullptr;
        const auto* painter=thread_context(s.painter.slot);
        if(exclusive_pair(painter)&&painter->owned_draws==s.painter_draws+1)return "dirty_paint_timer_presented";
        return nullptr;
    }
    if(t.frames.empty()||t.frames.back().op_pc!=72)return nullptr;
    DirtyPaintBinding painter;
    if(!dirty_paint_is(t,72,canvas,true,painter)||VMS_HEAP(g_heap)[canvas].fields[painter.dirty].i!=1)
        return nullptr;
    const auto* timer=dirty_paint_timer(canvas,painter.stop);
    if(exclusive_pair(timer)&&!timer->dirty_paint_sleep.painter.slot&&p1.request_id==timer->dirty_paint_sleep.before)
        return "dirty_paint_poller_ready";
    return nullptr;
}
