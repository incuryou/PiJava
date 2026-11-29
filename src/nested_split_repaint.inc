// An outer static frame loop and its inner synchronous Canvas updater
// account for one drawing. Hidden-Canvas sleeps keep their authored delay.
static LongFrameSleepPattern nested_split_repaint_pattern(const Frame& entry,const Frame& outer,const Frame& inner,const Frame& paint,int canvas) {
    constexpr int cp=-1;
    const auto& classes=VMS_CL(g_classes);
    const auto& m=*outer.method;const auto& update=*inner.method;const auto& sync=*paint.method;
    const auto& cls=classes[m.class_id];const auto& runner=classes[entry.method->class_id];
    const char* cv="javax/microedition/lcdui/Canvas";
    if(entry.method->native||entry.method->name!="run"||entry.method->desc!="()V"||entry.method->flags!=1||
       entry.method->code.size()!=4||!entry.method->handlers.empty()||
       !frame_wait_bytes(*entry.method,0,{0xb8,cp,cp,0xb1})||
       wrapped_wait_method(runner,frame_wait_operand(*entry.method,0,0xb8),nullptr,"()V",false)!=&m||
       m.flags!=9||m.native||m.desc!="()V"||m.code.size()!=102||m.max_locals!=5||m.max_stack!=4||m.handlers.size()!=2||
       !frame_wait_bytes(m,0,{0xb8,cp,cp,0x3f,0xb2,cp,cp,0x99,0,25,0x14,cp,cp,0xb8,cp,cp,0xb2,cp,cp,
           0xb6,cp,cp,0x99,0,45,0x03,0xb3,cp,cp,0xa7,0,42,0xb2,cp,cp,0xb6,cp,cp,0x9a,0,23,0xb2,cp,cp,
           0xc6,0,8,0x02,0xb8,cp,cp,0x57,0x14,cp,cp,0xb8,cp,cp,0xa7,0,13,0xb2,cp,cp,0xb7,cp,cp,
           0xa7,0,4,0x57,0x1e,0x14,cp,cp,0x61,0xb8,cp,cp,0x65,0x5c,0x41,0x09,0x94,0x9c,0,7,
           0x14,cp,cp,0x41,0x20,0xb8,cp,cp,0xa7,0xff,0xa1,0x57,0xa7,0xff,0x9d})||
       update.class_id!=m.class_id||update.flags!=2||update.native||update.code.size()!=1104||update.handlers.size()!=4||
       !frame_wait_bytes(update,0,{0xb2,cp,cp,0x3c})||
       !frame_wait_bytes(update,192,{0xb2,cp,cp,0xaa,0,0,0x03,0x4e,0,0,0,0,0,0,0,29})||
       !frame_wait_bytes(update,1041,{0x1b,0xb2,cp,cp,0xa0,0,56,0xb8,cp,cp,0x5c,0x42,0xb2,cp,cp,0xb2,cp,cp,
           0x85,0x61,0x94,0x9e,0,10,0x21,0xb3,cp,cp,0xa7,0,27,0xb2,cp,cp,0x85,0x21,0xb2,cp,cp,
           0x65,0x65,0x88,0x59,0x36,5,0x85,0xb8,cp,cp,0xb8,cp,cp,0xb3,cp,cp,0x2a,0x04,0xb7,cp,cp,0xb1,0x57,0xb1})||
       sync.class_id!=m.class_id||sync.flags!=2||sync.native||sync.desc!="(Z)V"||sync.code.size()!=14||!sync.handlers.empty()||
       !frame_wait_bytes(sync,0,{0x2a,0xb6,cp,cp,0x1b,0x04,0xa0,0,7,0x2a,0xb6,cp,cp,0xb1}))return {};
    const auto operand=[&](const Method& f,int pc){return frame_wait_operand(f,pc,f.code[pc]);};
    const auto member=[&](const Method& f,int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(f,pc),owner,name,desc);
    };
    const auto catches=[&](const auto& h,int start,int end,int target) {
        return h.start==start&&h.end==end&&h.pc==target&&frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception");
    };
    const auto constant=[&](int pc,int64_t value){
        const int index=operand(m,pc);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    const auto clock=[&](const Method& f,int pc){return member(f,pc,"java/lang/System","currentTimeMillis","()J");};
    const auto sleep=[&](const Method& f,int pc){return member(f,pc,"java/lang/Thread","sleep","(J)V");};
    if(!catches(m.handlers[0],4,67,70)||!catches(m.handlers[1],91,95,98)||
       !catches(update.handlers[0],4,380,1102)||!catches(update.handlers[1],381,435,1102)||
       !catches(update.handlers[2],436,682,1102)||!catches(update.handlers[3],683,1101,1102)||
       !constant(10,150)||!constant(52,150)||!constant(72,40)||!constant(87,5)||
       !clock(m,0)||!clock(m,76)||!clock(update,1048)||!clock(update,1090)||
       !sleep(m,13)||!sleep(m,55)||!sleep(m,92)||!sleep(update,1087)||
       !member(m,19,"javax/microedition/lcdui/Displayable","isShown","()Z")||operand(m,19)!=operand(m,35)||
       !member(sync,1,cv,"repaint","()V")||!member(sync,10,cv,"serviceRepaints","()V")||
       !frame_wait_canvas_native(m.class_id,"repaint","()V",cv)||!frame_wait_canvas_native(m.class_id,"serviceRepaints","()V",cv)||
       wrapped_wait_method(cls,operand(m,64),nullptr,"()V",false)!=&update||
       wrapped_wait_method(cls,operand(update,1098),nullptr,"(Z)V",false)!=&sync)return {};
    const int surface=operand(m,16),guard=operand(m,4),scene=operand(update,0),anchor=operand(update,1053),period=operand(update,1056);
    if(operand(m,32)!=surface||operand(m,61)!=surface||operand(m,26)!=guard||
       !wrapped_wait_field(cls,entry.method->class_id,surface,("L"+cls.name+";").c_str(),true,true)||
       !wrapped_wait_field(cls,entry.method->class_id,guard,"Z",true,true)||
       operand(update,192)!=scene||operand(update,1042)!=scene||!wrapped_wait_field(cls,m.class_id,scene,"I",true,true)||
       operand(update,1066)!=anchor||operand(update,1077)!=anchor||operand(update,1093)!=anchor||
       operand(update,1072)!=period||!static_repaint_deadline_field(update,anchor)||
       !wrapped_wait_field(cls,m.class_id,period,"I",true,true)||VMS_HEAP(g_heap)[canvas].cls!=m.class_id)return {};
    LongFrameSleepPattern p;
    p.kind=17;p.sleep_pc=92;p.start_pc=1087;p.period_ms=40;p.step_ms=5;
    p.anchor_field=surface;p.guard_field=guard;p.scene_field=scene;p.sample_field=anchor;p.period_field=period;
    p.repaint_helper=&update;
    return p;
}

static bool nested_split_repaint_live(JavaThreadContext& t,const LongFrameSleepState& s,bool sleeping) {
    const auto& p=s.pattern;const auto& heap=VMS_HEAP(g_heap);const auto& frames=t.frames;
    const int canvas=s.canvas,midlet=VMS_EXEC(g_midlet);
    const int64_t now=paint_clock_us();
    if(!p.nested_split_remainder()||!s.active||!long_frame_environment(t,sleeping)||speed_period_us()!=16667||
       !frame_wait_real_clock()||g_timer_clock_owner||startup_live()||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_midlet_resume)||
       t.ref<=0||size_t(t.ref)>=heap.size()||t.interrupt_exception||thread_interrupted(t.ref)||
       s.epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||now<s.start_us||now-s.start_us>120000||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||canvas<=0||size_t(canvas)>=heap.size()||
       heap[canvas].generation!=s.generation||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       (VMS_RS(g_repaint)&&(s.split_frame_due_us||VMS_EXEC(g_repaint_owner_ref)!=t.ref||
                            VMS_EXEC(g_repaint_yield_canvas)!=canvas))||
       (s.split_frame_due_us&& &t!=VMS_EXEC(g_speed_budget_owner))||t.owned_draws!=s.draws||
       frames.size()<3||frames.size()>5)return false;
    const auto& root=frames[0];const auto& entry=frames[1];const auto& outer=frames[2];
    if(midlet<=0||size_t(midlet)>=heap.size()||!root.method||root.method->name!="run"||root.method->desc!="()V"||
       VMS_CL(g_classes)[root.method->class_id].name!="java/lang/Thread"||root.locals.empty()||root.locals[0].ref!=t.ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=midlet||!entry.method||entry.op_pc!=0||entry.pc!=3||
       entry.locals.empty()||entry.locals[0].ref!=midlet||find_method(heap[midlet].cls,"run","()V",true)!=entry.method||
       outer.method!=s.method||outer.locals.size()<4||!outer.locals[0].is_long||outer.locals[0].l<s.start_ms||
       outer.locals[0].l-s.start_ms>120)return false;
    const auto& cls=VMS_CL(g_classes)[outer.method->class_id];
    const auto* surface=wrapped_wait_field(cls,entry.method->class_id,p.anchor_field,("L"+cls.name+";").c_str(),true,true);
    const auto& holder=VMS_CL(g_classes)[entry.method->class_id];
    int64_t hidden=1,scene=0;
    return surface&&holder.init_state==2&&size_t(surface->slot)<holder.statics.size()&&holder.statics[surface->slot].ref==canvas&&
        frame_wait_static_int(outer,p.guard_field,hidden,"Z")&&!hidden&&
        frame_wait_static_int(outer,p.scene_field,scene)&&scene==p.scene_value&&
        std::none_of(VMS_EXEC(g_monitors).begin(),VMS_EXEC(g_monitors).end(),[&](const auto& lock) {
            return lock.second.owner==&t&&lock.second.depth>0;
        });
}

static bool nested_split_repaint_site(JavaThreadContext& t,const LongFrameSleepState& s,int64_t request,bool sleeping) {
    if(!nested_split_repaint_live(t,s,sleeping))return false;
    const auto& p=s.pattern;const auto& outer=t.frames[2];
    if(!s.complete||!s.elapsed_ms) {
        if(t.frames.size()==3&&outer.op_pc==p.sleep_pc&&outer.pc==p.sleep_pc+3&&outer.stack.empty()&&
           outer.locals[0].l==s.start_ms&&outer.locals[2].is_long&&outer.locals[2].l==request&&
           request>0&&request<=p.period_ms)return true;
        if(!s.complete)return false;
    }
    if(t.frames.size()!=4||outer.op_pc!=64||outer.pc!=67||!outer.stack.empty())return false;
    const auto& frame=t.frames.back();
    if(frame.method!=p.repaint_helper||frame.op_pc!=p.start_pc||frame.pc!=p.start_pc+3||!frame.stack.empty()||
       frame.locals.size()<6||frame.locals[0].ref!=s.canvas||frame.locals[1].i!=p.scene_value||
       !frame.locals[3].is_long||frame.locals[5].is_long||frame.locals[5].ref||frame.locals[5].i!=request)return false;
    int64_t anchor=0,period=0;
    return static_repaint_deadline_value(frame,p.sample_field,anchor)&&anchor>0&&(!s.elapsed_ms||anchor==s.elapsed_ms)&&
        frame_wait_static_int(frame,p.period_field,period)&&period>=17&&period<=120&&
        frame.locals[3].l>=anchor&&frame.locals[3].l-anchor<=period&&request==period-(frame.locals[3].l-anchor)&&request>0;
}

static bool speed_nested_split_repaint_requested(JavaThreadContext& t,int canvas,uint64_t serial) {
    const auto& stack=t.frames;
    if(speed_period_us()!=16667||VMS_RS(g_repaint)||stack.size()!=5||VMS_EXEC(g_active_stack)!=&stack||
       !long_frame_environment(t)||canvas<=0||canvas!=VMS_RS(g_current)||size_t(canvas)>=VMS_HEAP(g_heap).size())return false;
    const auto& entry=stack[1];const auto& outer=stack[2];const auto& inner=stack[3];const auto& sync=stack[4];
    if(!entry.method||!outer.method||!inner.method||!sync.method||outer.op_pc!=64||outer.pc!=67||!outer.stack.empty()||
       outer.locals.empty()||!outer.locals[0].is_long||outer.locals[0].l<=0||
       inner.op_pc!=1098||inner.pc!=1101||!inner.stack.empty()||inner.locals.size()<2||inner.locals[0].ref!=canvas||
       sync.op_pc!=1||sync.pc!=4||!sync.stack.empty()||sync.locals.size()<2||sync.locals[0].ref!=canvas||sync.locals[1].i!=1)return false;
    auto p=nested_split_repaint_pattern(entry,outer,inner,sync,canvas);
    if(!p.valid())return false;
    const auto scene=inner.locals[1].i;
    if(scene!=0&&scene!=1&&scene!=2&&scene!=9)return false;
    p.scene_value=scene;
    LongFrameSleepState s;
    s.method=outer.method;s.pattern=p;s.canvas=canvas;s.cap=60;s.generation=VMS_HEAP(g_heap)[canvas].generation;
    s.start_us=paint_clock_us();s.start_ms=outer.locals[0].l;s.clock_epoch=VMS_EXEC(g_game_clock).real_us;s.epoch=resver::g_epoch;
    s.request=serial;s.draws=t.owned_draws;s.active=true;
    if(!s.request||!nested_split_repaint_live(t,s,false))return false;
    t.long_frame_sleep=s;
    return true;
}

static bool speed_nested_split_original_sleep(JavaThreadContext& t,int64_t request) {
    const auto& s=t.long_frame_sleep;
    return s.pattern.nested_split_remainder()&&VMS_EXEC(g_active_stack)==&t.frames&&
        ((s.complete&&!t.frame_due_us)||(!s.complete&&t.frame_due_us&&t.frame_due_us==s.split_frame_due_us))&&
        nested_split_repaint_site(t,s,request,false);
}
