// Closed Canvas worker: a real paint and its wraparound sleep buy one
// eligible transition through the next iteration's elapsed-time gate.
static LongFrameSleepPattern wrapped_repaint_gate_pattern(const Method& m,const Frame& runner,int canvas) {
    constexpr int cp=-1;
    const char* cv="javax/microedition/lcdui/Canvas";
    const char* thr="java/lang/Thread";
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[m.class_id];
    const int display=VMS_HEAP(g_heap)[canvas].cls;
    const auto* entry=runner.method;
    if(display<0||!entry||entry->class_id!=display||entry->native||entry->flags!=0x0011||entry->name!="run"||
       entry->desc!="()V"||entry->code.size()!=4||!entry->handlers.empty()||
       !frame_wait_bytes(*entry,0,{0xb8,cp,cp,0xb1})||
       wrapped_wait_method(classes[display],frame_wait_operand(*entry,0,0xb8),nullptr,"()V",false)!=&m||
       !frame_wait_canvas_native(display,"repaint","()V",cv)||
       m.native||m.flags!=9||m.desc!="()V"||m.code.size()!=142||m.max_locals!=6||m.max_stack!=4||m.handlers.size()!=1||
       !frame_wait_bytes(m,0,{0xb8,cp,cp,0x4b,0xb2,cp,cp,0xc6,0,17,0x14,cp,cp,0xb8,cp,cp,0xb2,cp,cp,
           0x2a,0xa5,0xff,0xf0,0xb1,0x2a,0xb3,cp,cp,0xb2,cp,cp,0xb2,cp,cp,0xa6,0,0x67,
           0xb8,cp,cp,0x5c,0x3f,0xb2,cp,cp,0x65,0x5c,0x41,0xb2,cp,cp,0x94,0x9b,0,9,0xb8,cp,cp,0xb8,cp,cp,
           0x20,0xb2,cp,cp,0x94,0x9b,0,0x24,0x1e,0xb3,cp,cp,0xb2,cp,cp,0xc6,0,0x10,
           0xb2,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0x01,0xb3,cp,cp,0x04,0xb3,cp,cp,0xb2,cp,cp,0xb6,cp,cp,
           0xb2,cp,cp,0x20,0x65,0x14,cp,cp,0xb8,cp,cp,0x5c,0x37,4,0x09,0x94,0x9e,0,8,
           0x16,4,0xb8,cp,cp,0xa7,0xff,0x9e,0x57,0x01,0xb3,cp,cp,0xa7,0xff,0x96,0x01,0xb3,cp,cp,0xb1}))return {};
    const auto operand=[&](int pc){return int(ru16(m.code.data()+pc+1));};
    const auto member=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,operand(pc),owner,name,desc);
    };
    const auto own=[&](int pc,const char* desc) {
        return wrapped_wait_field(cls,m.class_id,operand(pc),desc,true,true);
    };
    const auto worker_field=[&](int pc)->const Field* {
        const int index=operand(pc);
        std::string owner,name,desc;
        if(index<=0||size_t(index)>=cls.cp.size()||cls.cp[index].tag!=9||
           !pacing_resolve_member(cls,index,owner,name,desc)||owner!=cls.name||desc!="Ljava/lang/Thread;")return nullptr;
        const auto* field=find_field(m.class_id,name,desc);
        return field&&field->owner==m.class_id&&field->flags==0x000a&&field->slot>=0?field:nullptr;
    };
    const auto& h=m.handlers.front();
    if(h.start!=37||h.end!=126||h.pc!=129||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
       !member(0,thr,"currentThread","()Ljava/lang/Thread;")||!member(37,"java/lang/System","currentTimeMillis","()J")||
       !member(85,"javax/microedition/lcdui/Display","setCurrent","(Ljavax/microedition/lcdui/Displayable;)V")||
       !member(99,cv,"repaint","()V")||!member(110,"java/lang/Math","max","(JJ)J"))return {};
    const auto* period=own(62,"J");
    const auto* anchor=own(42,"J");
    const auto* owner=worker_field(16);
    const auto* running=worker_field(4);
    const auto* pending=own(73,"Ljavax/microedition/lcdui/Displayable;");
    const auto* surface=own(96,("L"+classes[display].name+";").c_str());
    const int floor=operand(107);
    if(!period||period!=own(102,"J")||!anchor||anchor==period||anchor!=own(70,"J")||
       !owner||owner!=worker_field(28)||owner!=worker_field(131)||
       !running||running==owner||running!=worker_field(25)||running!=worker_field(31)||
       running!=worker_field(138)||!pending||pending!=own(82,"Ljavax/microedition/lcdui/Displayable;")||
       pending!=own(89,"Ljavax/microedition/lcdui/Displayable;")||!surface||!own(93,"Z")||!own(48,"J")||
       floor<=0||size_t(floor)>=cls.cp.size()||cls.cp[floor].tag!=5||cls.cp[floor].l!=25||
       operand(13)!=operand(123))return {};
    const auto* wrapper=wrapped_wait_method(cls,operand(123),nullptr,"(J)V",false);
    if(!wrapper||wrapper->native||wrapper->flags!=9||wrapper->code.size()!=7||wrapper->handlers.size()!=1||
       !frame_wait_bytes(*wrapper,0,{0x1e,0xb8,cp,cp,0xb1,0x57,0xb1}))return {};
    const auto& caught=wrapper->handlers.front();
    const auto& wrappers=classes[wrapper->class_id];
    if(caught.start!=0||caught.end!=4||caught.pc!=5||!frame_wait_catch_is(wrappers,caught.catch_cp,"java/lang/InterruptedException")||
       !frame_wait_member(wrappers,frame_wait_operand(*wrapper,1,0xb8),thr,"sleep","(J)V"))return {};
    const auto* paint=find_method(display,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=display||paint->native||paint->flags!=0x0011||paint->code.size()!=11||
       !frame_wait_bytes(*paint,0,{0x2b,0xb8,cp,cp,0xb1}))return {};
    const auto* body=wrapped_wait_method(classes[display],frame_wait_operand(*paint,1,0xb8),nullptr,paint->desc.c_str(),false);
    if(!body||body->class_id!=m.class_id||body->native||!(body->flags&8)||
       !frame_wait_bytes(*body,72,{0xb2,cp,cp,0x99,0,12,0x14,cp,cp,0xb8,cp,cp,0xa7,0,0xf7})||
       !frame_wait_bytes(*body,239,{0xb2,cp,cp,0xaa}))return {};
    const int pause=frame_wait_operand(*body,72,0xb2),scene=frame_wait_operand(*body,239,0xb2);
    if(!wrapped_wait_field(cls,m.class_id,pause,"Z",true,true)||
       !wrapped_wait_field(cls,m.class_id,scene,"I",true,true))return {};
    LongFrameSleepPattern p;
    p.kind=16;p.repaint_pc=99;p.sleep_pc=123;p.period_ms=33;p.step_ms=25;p.end_pc=65;
    p.anchor_field=operand(42);p.period_field=operand(62);p.guard_field=pause;p.scene_field=scene;p.scene_value=2;
    p.option_slot=owner->slot;p.running_slot=running->slot;p.pause_slot=pending->slot;p.scene_slot=surface->slot;
    p.sleep_wrapper=wrapper;
    return p;
}

static bool wrapped_repaint_gate_live(JavaThreadContext& t,const LongFrameSleepState& s,bool sleeping) {
    const auto& p=s.pattern;
    const int canvas=s.canvas;
    const auto& frames=t.frames;
    const auto& heap=VMS_HEAP(g_heap);
    if(!p.wrapped_repaint_gate()||!s.active||!long_frame_environment(t,sleeping)||speed_period_us()!=16667||
       !frame_wait_real_clock()||g_timer_clock_owner||startup_live()||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_resume)||
       t.ref<=0||size_t(t.ref)>=heap.size()||t.interrupt_exception||thread_interrupted(t.ref)||
       s.epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||canvas<=0||size_t(canvas)>=heap.size()||
       heap[canvas].generation!=s.generation||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       frames.size()!=size_t(sleeping?4:3)||!long_frame_entry(t,frames,frames.size()-2)||
       frames[1].op_pc!=0||frames[1].pc!=3||frames[2].method!=s.method||frames[2].locals.size()!=6)return false;
    const auto now=paint_clock_us();
    if(now<s.start_us||now-s.start_us>120000)return false;
    const auto& loop=frames[2];
    const auto& cls=VMS_CL(g_classes)[loop.method->class_id];
    if(cls.init_state!=2)return false;
    const auto ref=[&](int slot,int expected) {
        return slot>=0&&size_t(slot)<cls.statics.size()&&cls.statics[slot].ref==expected;
    };
    int64_t scene=0,pause=1,period=0,anchor=0;
    return ref(p.option_slot,t.ref)&&ref(p.running_slot,t.ref)&&ref(p.pause_slot,0)&&ref(p.scene_slot,canvas)&&
        frame_wait_static_int(loop,p.scene_field,scene)&&scene==p.scene_value&&
        frame_wait_static_int(loop,p.guard_field,pause,"Z")&&!pause&&
        static_repaint_deadline_value(loop,p.period_field,period)&&period==p.period_ms&&
        static_repaint_deadline_value(loop,p.anchor_field,anchor)&&anchor==s.start_ms&&
        std::none_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& lock) {
            return lock.second.owner==&t&&lock.second.depth>0;
        });
}

static bool wrapped_repaint_gate_sleep_site(JavaThreadContext& t,const LongFrameSleepState& s,int64_t requested) {
    if(!wrapped_repaint_gate_live(t,s,true))return false;
    const auto& loop=t.frames[2];
    const auto& wrapper=t.frames[3];
    const auto& p=s.pattern;
    return loop.op_pc==p.sleep_pc&&loop.pc==p.sleep_pc+3&&loop.stack.empty()&&
        loop.locals[0].is_long&&loop.locals[0].l==s.start_ms&&loop.locals[2].is_long&&
        loop.locals[2].l>=0&&loop.locals[2].l<=120&&loop.locals[4].is_long&&loop.locals[4].l==requested&&
        requested==std::max<int64_t>(p.period_ms-loop.locals[2].l,p.step_ms)&&
        wrapper.method==p.sleep_wrapper&&wrapper.op_pc==1&&wrapper.pc==4&&wrapper.stack.empty()&&
        wrapper.locals.size()>=2&&wrapper.locals[0].is_long&&wrapper.locals[0].l==requested;
}

static bool wrapped_repaint_gate_begin(JavaThreadContext& t,int canvas,uint64_t serial) {
    if(VMS_EXEC(g_speed_cap)!=60||VMS_RS(g_repaint)||t.frames.size()!=3||t.frames[2].op_pc!=99||
       canvas<=0||canvas!=VMS_RS(g_current)||size_t(canvas)>=VMS_HEAP(g_heap).size())return false;
    const auto& f=t.frames[2];
    if(!f.method||f.pc!=102||!f.stack.empty()||f.locals.size()!=6||!f.locals[0].is_long||f.locals[0].l<=0)return false;
    const auto p=wrapped_repaint_gate_pattern(*f.method,t.frames[1],canvas);
    if(!p.valid())return false;
    LongFrameSleepState proof;
    proof.method=f.method;proof.pattern=p;proof.depth=3;proof.canvas=canvas;proof.cap=60;
    proof.generation=VMS_HEAP(g_heap)[canvas].generation;proof.epoch=resver::g_epoch;
    proof.request=serial;proof.draws=t.owned_draws;proof.start_us=paint_clock_us();proof.start_ms=f.locals[0].l;
    proof.period_ms=p.period_ms;proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;proof.active=true;
    if(!wrapped_repaint_gate_live(t,proof,false))return false;
    t.long_frame_sleep=proof;
    return true;
}

static bool wrapped_repaint_gate_compare(const Frame& fr,int pc,const Value& left,const Value& right) {
    if(pc!=65||!left.is_long||!right.is_long)return false;
    auto& t=current_context();
    auto& s=t.long_frame_sleep;
    if(!s.pattern.wrapped_repaint_gate()||!s.complete||s.split_wake_us||s.split_frame_due_us<=0||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=3||&t.frames.back()!=&fr||
       left.l<0||left.l>=s.period_ms||right.l!=s.period_ms||!fr.locals[0].is_long||fr.locals[0].l<s.start_ms||
       fr.locals[0].l-s.start_ms!=left.l||!fr.locals[2].is_long||fr.locals[2].l!=left.l||
       paint_clock_us()<s.split_frame_due_us||VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||
       &t!=VMS_EXEC(g_speed_budget_owner)||!wrapped_repaint_gate_live(t,s,false))return false;
    s.reset();
    if(wait_trace_on)log_line("WRAPPED_GATE_SLEEP realized elapsed="+std::to_string(left.l));
    return true;
}
