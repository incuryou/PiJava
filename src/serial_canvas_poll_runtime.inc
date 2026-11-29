using SerialCanvasPoll=JavaThreadContext::SerialCanvasPoll;

// A serial callback publishes its own clock and schedules its own successor.
// Only that successor can use the preceding completed repaint at the gate.
static bool serial_canvas_bind(SerialCanvasPoll& s,const Method& m,int midlet) {
    const int pc=m.code.size()==103?22:m.code.size()==118?37:0;
    if(!pc||m.native||m.flags!=0x0011||m.name!="run"||m.desc!="()V"||m.handlers.size()!=1)return false;
    constexpr int cp=-1;
    if(!frame_wait_bytes(m,0,{0xb8,cp,cp,0xb3,cp,cp,0xb2,cp,cp,0x9a,0,pc+61})||
       (pc==37&&!frame_wait_bytes(m,12,{0xb2,cp,cp,0x9a,0,12,0xb2,cp,cp,0xb6,cp,cp,0xa7,0,62}))||
       !frame_wait_bytes(m,pc-10,{
           0xb2,cp,cp,0xb2,cp,cp,0x14,cp,cp,0x61,0x94,0x9c,0,13,
           0xb2,cp,cp,0xb2,cp,cp,0x94,0x9c,0,38,0xb2,cp,cp,0x10,9,0xa0,0,20,
           0xb8,cp,cp,0x14,cp,cp,0x61,0x14,cp,cp,0x65,0xb3,cp,cp,0xa7,0,9,
           0xb8,cp,cp,0xb3,cp,cp,0x2a,0xb6,cp,cp,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,
           0x57,0xb2,cp,cp,0xb8,cp,cp,0x2a,0xb6,cp,cp,0xb1,0xb8,cp,cp,0xb2,cp,cp,
           0x04,0xb6,cp,cp,0xb1}))return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[m.class_id];
    constexpr char canvas[]="javax/microedition/lcdui/Canvas";
    constexpr char display[]="javax/microedition/lcdui/Display";
    constexpr char get_display[]="(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;";
    constexpr char enqueue[]="(Ljava/lang/Runnable;)V";
    const auto& h=m.handlers.front();
    if(h.start!=pc+49||h.end!=pc+55||h.pc!=pc+58||
       !frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException")||
       cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(m.class_id,"repaint","()V",canvas))return false;
    auto operand=[&](int at){return frame_wait_operand(m,at,m.code[at]);};
    auto member=[&](int at,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(at),owner,name,desc);
    };
    auto literal=[&](int at,int64_t value){
        const int index=operand(at);
        return index>0&&size_t(index)<cls.cp.size()&&cls.cp[index].tag==5&&cls.cp[index].l==value;
    };
    if(!literal(pc-4,80)||!literal(pc+25,5)||!literal(pc+29,80)||!literal(pc+49,20)||
       !member(0,"java/lang/System","currentTimeMillis","()J")||operand(pc+22)!=operand(0)||operand(pc+39)!=operand(0)||
       !member(pc+46,canvas,"repaint","()V")||!member(pc+52,"java/lang/Thread","sleep","(J)V")||
       !member(pc+62,display,"getDisplay",get_display)||!member(pc+66,display,"callSerially",enqueue))return false;
    auto field=[&](int at,const char* desc){return serial_midlet_field(cls,m.class_id,operand(at),desc,true);};
    const auto* now=field(3,"J");
    const auto* anchor=field(pc-7,"J");
    const auto* scene=field(pc+14,"I");
    const auto* exit=field(6,"Z");
    if(!now||!anchor||now==anchor||!scene||!exit||field(pc-10,"J")!=now||field(pc+4,"J")!=now||
       field(pc+7,"J")!=anchor||field(pc+33,"J")!=anchor||field(pc+42,"J")!=anchor)return false;
    const int midlet_cp=operand(pc+59);
    const auto& heap=VMS_HEAP(g_heap);
    if(midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls<0||midlet_cp<=0||size_t(midlet_cp)>=cls.cp.size()||
       cls.cp[midlet_cp].tag!=9||operand(pc+73)!=midlet_cp)return false;
    const int midlet_class=heap[midlet].cls;
    const auto& app=classes[midlet_class];
    std::string owner,name,desc;
    if(!pacing_resolve_member(cls,midlet_cp,owner,name,desc)||owner!=app.name||desc!="L"+owner+";"||
       !member(pc+77,owner.c_str(),"destroyApp","(Z)V"))return false;
    const auto* app_field=find_field(midlet_class,name,desc);
    if(!app_field||app_field->owner!=midlet_class||!app_field->is_static||(app_field->flags&0x0040)||
       app_field->slot<0||size_t(app_field->slot)>=app.statics.size()||app.init_state!=2||
       app.statics[app_field->slot].ref!=midlet)return false;
    const auto* paint=find_method(m.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    const int dispatch=pc==22?550:372, case_pc=pc==22?6008:7351;
    const int header=(dispatch+4)&~3;
    if(!paint||paint->native||paint->class_id!=m.class_id||paint->flags!=0x0014||
       paint->code.size()!=size_t(pc==22?6760:7856)||!frame_wait_bytes(*paint,dispatch-3,{0xb2,cp,cp,0xaa})||
       serial_midlet_field(cls,m.class_id,frame_wait_operand(*paint,dispatch-3,0xb2),"I",true)!=scene||
       ru32(&paint->code[header+4])!=0||ru32(&paint->code[header+8])!=uint32_t(pc==22?138:136)||
       ru32(&paint->code[header+12+40])!=uint32_t(case_pc-dispatch))return false;
    s.method=&m;s.paint=paint;s.compare_pc=pc;
    s.now_slot=now->slot;s.anchor_slot=anchor->slot;s.scene_slot=scene->slot;s.exit_slot=exit->slot;
    s.midlet_owner=midlet_class;s.midlet_slot=app_field->slot;
    return true;
}

static bool serial_canvas_bind_instance_yield(SerialCanvasPoll& s,const Method& m) {
    constexpr int cp=-1;
    if(m.code.size()!=180||m.flags!=0x0011||m.native||m.name!="run"||m.desc!="()V"||
       !frame_wait_bytes(m,11,{0x2a,0xb4,cp,cp,0x40})||
       !frame_wait_bytes(m,92,{0x2a,0xb8,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x1f,0x65,0x1d,0x85,0x94,
                              0x9c,0,9,0xb8,cp,cp,0xa7,0xff,0xea})||
       !frame_wait_bytes(m,157,{0x2a,0x03,0x03,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,
                               0x2a,0xb4,cp,cp,0x2a,0xb6,cp,cp,0xb1})||
       !native_deadline_flow_safe(m.code,92,117,!m.handlers.empty(),
           [&](int pc){return jvm_op_length(m.code,pc);})||
       !native_deadline_flow_safe(m.code,157,179,false,
           [&](int pc){return jvm_op_length(m.code,pc);}))return false;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    auto operand=[&](int at){return frame_wait_operand(m,at,m.code[at]);};
    auto member=[&](int at,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(at),owner,name,desc);
    };
    constexpr char canvas[]="javax/microedition/lcdui/Canvas";
    constexpr char display[]="javax/microedition/lcdui/Display";
    const auto* field=serial_midlet_field(cls,m.class_id,operand(12),"J",false);
    if(!field||!(field->flags&0x0002)||operand(12)!=operand(96)||operand(12)!=operand(100)||
       !member(93,"java/lang/System","currentTimeMillis","()J")||
       !member(111,"java/lang/Thread","yield","()V")||
       !member(168,canvas,"repaint","(IIII)V")||
       !member(176,display,"callSerially","(Ljava/lang/Runnable;)V")||
       !frame_wait_canvas_native(m.class_id,"repaint","()V",canvas)||
       !carried_anchor_closed_impl(const_cast<Method&>(m),field->slot,0,false,0,true))return false;
    const auto* paint=find_method(m.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->native||paint->class_id!=m.class_id)return false;
    s.method=&m;s.paint=paint;s.compare_pc=107;s.now_slot=field->slot;s.kind=SerialCanvasPoll::InstanceYield;
    return true;
}

// An instance clock is refreshed on every loop iteration before the
// comparison. Bind the active world arm and the guarded destruction edge.
static bool serial_canvas_bind_world_yield(SerialCanvasPoll& s,const Method& m,int canvas,int midlet) {
    constexpr int cp=-1;
    constexpr char cv[]="javax/microedition/lcdui/Canvas";
    constexpr char ml[]="javax/microedition/midlet/MIDlet";
    constexpr char ds[]="javax/microedition/lcdui/Display";
    constexpr char gfx[]="(Ljavax/microedition/lcdui/Graphics;)V";
    if(m.code.size()!=195||m.flags!=1||m.name!="run"||m.desc!="()V"||m.handlers.size()!=1||m.max_locals<5||
       !frame_wait_bytes(m,0,{0x2a,0xb4,cp,cp,0x40,0xb2,cp,cp,4,0x2e,0x3e,0x2a,0xb4,cp,cp,0xc6,0,41,
          0x2a,0xb4,cp,cp,4,0xa0,0,33,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x11,3,0xe8,0xa0,0,8,
          3,0x3e,0xa7,0,54,0xb2,cp,cp,0x2a,0xb4,cp,cp,0x2e,0x3e,0xa7,0,42})||
       !frame_wait_bytes(m,95,{0x2a,0xb4,cp,cp,0x9a,0,38,0x2a,0xb4,cp,cp,0x12,cp,0xb6,cp,cp,
          0x57,0xa7,0,5,0x3a,4,0x2a,4,0xb5,cp,cp,0x2a,0xb4,cp,cp,4,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xb6,cp,cp,
          0x2a,0xb8,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x1f,0x65,0x1d,0x85,0x94,0x9b,0,6,
          0xa7,0,9,0xb8,cp,cp,0xa7,0xff,0xbd,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,3,3,0x2a,0xb4,cp,cp,
          0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x2a,0xb6,cp,cp,0xb1}))return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cls=classes[m.class_id];
    const auto& h=m.handlers.front();
    auto operand=[&](int at){return frame_wait_operand(m,at,m.code[at]);};
    auto member=[&](int at,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(at),owner,name,desc);
    };
    if(h.start!=102||h.end!=112||h.pc!=115||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
       !member(108,ml,"platformRequest","(Ljava/lang/String;)Z")||!member(134,ml,"notifyDestroyed","()V")||
       !member(138,"java/lang/System","currentTimeMillis","()J")||!member(159,"java/lang/Thread","yield","()V")||
       !member(183,cv,"repaint","(IIII)V")||!frame_wait_canvas_native(m.class_id,"repaint","()V",cv)||
       !member(191,ds,"callSerially","(Ljava/lang/Runnable;)V")||
       operand(1)!=operand(141)||operand(1)!=operand(145)||operand(96)!=operand(119)||
       operand(12)!=operand(27)||operand(5)!=operand(44)||operand(103)!=operand(123)||operand(103)!=operand(131))return false;
    auto field=[&](int at,const char* desc,bool stat=false){return serial_midlet_field(cls,m.class_id,operand(at),desc,stat);};
    std::string owner,name,scene_desc;
    if(!pacing_resolve_member(cls,operand(12),owner,name,scene_desc)||scene_desc.empty()||scene_desc[0]!='L')return false;
    const auto* scene=field(12,scene_desc.c_str());
    const auto* mode=field(19,"I");
    const auto* anchor=field(1,"J");
    const auto* exit=field(96,"Z");
    const auto* display=field(187,"Ljavax/microedition/lcdui/Display;");
    if(!scene||!mode||!anchor||!exit||!display||!field(5,"[I",true)||!field(48,"B")||
       midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls<0)return false;
    const int app=heap[midlet].cls;
    const std::string app_desc="L"+classes[app].name+";";
    const auto* app_field=field(103,app_desc.c_str());
    if(!app_field||!member(127,classes[app].name.c_str(),"destroyApp","(Z)V"))return false;
    const auto& fields=heap[canvas].fields;
    if(size_t(scene->slot)>=fields.size())return false;
    const int world=fields[scene->slot].ref;
    if(world<=0||size_t(world)>=heap.size()||heap[world].cls<0)return false;
    const int world_class=heap[world].cls;
    const auto& world_cls=classes[world_class];
    if(scene_desc!="L"+world_cls.name+";"||!pacing_resolve_member(cls,operand(30),owner,name,scene_desc)||
       owner!=world_cls.name||scene_desc!="I")return false;
    const auto* stage=find_field(world_class,name,"I");
    const auto* paint=find_method(m.class_id,"paint",gfx,true);
    if(!stage||stage->owner!=world_class||stage->is_static||stage->slot<0||(stage->flags&0x0040)||!paint||
       paint->class_id!=m.class_id||paint->code.size()!=643||
       !frame_wait_bytes(*paint,457,{0x2a,0xb4,cp,cp,0xc7,0,6,0xa7,0,109,0x2a,0xb4,cp,cp,0x2b,0xb6,cp,cp})||
       frame_wait_operand(*paint,458,0xb4)!=operand(12)||frame_wait_operand(*paint,468,0xb4)!=operand(12)||
       !pacing_resolve_member(cls,frame_wait_operand(*paint,472,0xb6),owner,name,scene_desc)||
       owner!=world_cls.name||scene_desc!=gfx)return false;
    const auto* render=find_method(world_class,name,gfx,true);
    if(!render||render->class_id!=world_class||render->code.size()<5808||
       !frame_wait_bytes(*render,3,{0x2a,0xb4,cp,cp,0xab})||
       serial_midlet_field(world_cls,world_class,frame_wait_operand(*render,4,0xb4),"I",false)!=stage||
       !frame_wait_bytes(*render,3093,{0x2a,0xb4,cp,cp,0x9a,0,24}))return false;
    s.method=&m;s.paint=paint;s.compare_pc=152;s.midlet_owner=app;s.midlet_slot=app_field->slot;
    s.now_slot=anchor->slot;s.kind=SerialCanvasPoll::WorldYield;s.exit_slot=exit->slot;s.display_slot=display->slot;
    s.gameplay_ref=world;s.gameplay_generation=heap[world].generation;
    s.gameplay_slot=scene->slot;s.gameplay_class=world_class;s.mode_slot=mode->slot;s.stage_slot=stage->slot;
    return true;
}

static const Value* serial_canvas_world_stamp(const SerialCanvasPoll& s) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto& fields=heap[s.canvas].fields;
    const int world=fields[s.gameplay_slot].ref;
    if(fields[s.mode_slot].i!=1||fields[s.midlet_slot].ref!=s.midlet||
       fields[s.display_slot].ref!=VMS_RS(g_display)||!VMS_RS(g_display)||
       fields[s.exit_slot].i!=1||world<=0||size_t(world)>=heap.size()||
       world!=s.gameplay_ref||heap[world].generation!=s.gameplay_generation||heap[world].cls!=s.gameplay_class||size_t(s.stage_slot)>=heap[world].fields.size()||
       heap[world].fields[s.stage_slot].i!=1001)return nullptr;
    return &fields[s.now_slot];
}

static bool serial_canvas_live(const SerialCanvasPoll& s) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto& clock=VMS_EXEC(g_game_clock);
    if(VMS_EXEC(g_speed_cap)!=60||!s.method||g_timer_clock_owner||startup_live()||
       (s.world_yield()?(!board_elapsed_presentation_supported()||!clock.initialized||clock.paused||
                        r4::state.active||owned_clock_timer_conflict(VMS_EXEC(g_main_thread))):
        s.instance_yield()?(!clock.initialized||clock.paused||!std::isfinite(clock.scale)||
                         clock.scale<=1.0||clock.scale>8.0||clock.scale!=s.clock_scale):
                         !frame_wait_real_clock())||
       s.epoch!=resver::g_epoch||s.suite_epoch!=g_cont.epoch||s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||s.midlet!=VMS_EXEC(g_midlet)||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||VMS_RS(g_paint_depth)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||s.canvas<=0||s.midlet<=0||
       size_t(s.canvas)>=heap.size()||size_t(s.midlet)>=heap.size()||heap[s.canvas].generation!=s.canvas_generation||
       heap[s.midlet].generation!=s.midlet_generation||heap[s.canvas].cls!=s.method->class_id||
       heap[s.midlet].cls!=s.midlet_owner)return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& app=classes[s.midlet_owner];
    const auto& c=classes[s.method->class_id];
    if(s.world_yield()) {
        const auto* stamp=serial_canvas_world_stamp(s);
        return stamp&&stamp->is_long&&!stamp->ref&&stamp->l>=s.anchor&&s.anchor>=0;
    }
    if(s.instance_yield())return c.init_state==2&&app.init_state==2;
    const auto& values=c.statics;
    const auto& anchor=values[s.anchor_slot];
    return c.init_state==2&&app.init_state==2&&app.statics[s.midlet_slot].ref==s.midlet&&
        !values[s.exit_slot].is_long&&!values[s.exit_slot].ref&&!values[s.exit_slot].i&&
        !values[s.scene_slot].is_long&&!values[s.scene_slot].ref&&values[s.scene_slot].i==10&&
        anchor.is_long&&anchor.l==s.anchor&&s.anchor>=0&&s.anchor<=INT64_MAX-80;
}

static const Continuation* serial_canvas_context(const JavaThreadContext& t,const Frame& fr,int canvas,size_t depth=1) {
    const auto* task=owned_clock_serial_context(t,fr.method,depth);
    if(!task||task->runnableRef!=canvas||!task->enqueueSeq||&VMS_EXEC(g_active_stack)->front()!=&fr||
       fr.locals.empty()||fr.locals[0].ref!=canvas||fr.sync_acquired||!fr.stack.empty()||
       t.interrupt_exception||(t.ref&&thread_interrupted(t.ref)))return nullptr;
    return task;
}

static void speed_serial_canvas_repaint(int canvas) {
    auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->empty())return;
    const auto& fr=stack->front();
    if(!fr.method)return;
    const bool world=stack->size()==2&&fr.op_pc==183&&fr.method->code.size()==195;
    const bool instance=world||(stack->size()==2&&fr.op_pc==168&&fr.method->code.size()==180);
    if(instance) {
        const auto& wrapper=stack->back();
        const auto& heap=VMS_HEAP(g_heap);
        if(canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0||!wrapper.method||
           wrapper.method->code.size()!=52||wrapper.method->name!="repaint"||wrapper.method->desc!="(IIII)V"||
           VMS_CL(g_classes)[wrapper.method->class_id].name!="javax/microedition/lcdui/Canvas"||
           find_method(heap[canvas].cls,"repaint","(IIII)V",true)!=wrapper.method||
           wrapper.op_pc!=48||wrapper.pc!=51||wrapper.locals.size()<5||wrapper.locals[0].ref!=canvas||
           wrapper.sync_acquired||!wrapper.stack.empty()||fr.pc!=fr.op_pc+3)return;
        auto full_dimension=[&](size_t slot,int expected) {
            const auto& v=wrapper.locals[slot];
            return !v.is_long&&!v.ref&&v.i==expected;
        };
        if(!world&&(!full_dimension(1,0)||!full_dimension(2,0)||
           !full_dimension(3,VMS_RS(g_screen_w))||!full_dimension(4,VMS_RS(g_screen_h))))return;
    }
    if(!instance&&!((fr.op_pc==68&&fr.method->code.size()==103)||(fr.op_pc==83&&fr.method->code.size()==118)))return;
    const auto paced_task=t.serial_canvas_poll.paced_task;
    t.serial_canvas_poll={};
    const auto* task=serial_canvas_context(t,fr,canvas,instance?2:1);
    if(!task||VMS_RS(g_repaint)||fr.pc!=fr.op_pc+3||!VMS_EXEC(g_serial_calls).empty()||!g_cont.pending_seq.empty())return;
    const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto& heap=VMS_HEAP(g_heap);
    const int midlet=VMS_EXEC(g_midlet);
    if(!request||request==UINT64_MAX||canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls!=fr.method->class_id)return;
    SerialCanvasPoll proof;
    if(world?!serial_canvas_bind_world_yield(proof,*fr.method,canvas,midlet):
       instance?!serial_canvas_bind_instance_yield(proof,*fr.method):
                !serial_canvas_bind(proof,*fr.method,midlet))return;
    if(instance) {
        if(midlet<=0||size_t(midlet)>=heap.size()||heap[midlet].cls<0)return;
        proof.midlet_owner=heap[midlet].cls;
        proof.paced_task=paced_task==task->taskId?paced_task:0;
        proof.clock_scale=VMS_EXEC(g_game_clock).scale;
        proof.draw_id=VMS_DIAG(g_p1).draw_id;
        proof.paint_request=VMS_DIAG(g_p1).request_id+1;
    }
    proof.canvas=canvas;proof.midlet=midlet;proof.request=request;proof.task=task->taskId;
    proof.epoch=resver::g_epoch;proof.suite_epoch=task->suiteEpoch;proof.draws=t.owned_draws;
    proof.canvas_generation=heap[canvas].generation;proof.midlet_generation=heap[midlet].generation;
    proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;
    if(world) {
        const auto* stamp=serial_canvas_world_stamp(proof);
        if(!stamp)return;
        proof.anchor=stamp->l;
    } else if(!instance) {
        proof.anchor=VMS_CL(g_classes)[fr.method->class_id].statics[proof.anchor_slot].l;
    }
    proof.began_us=paint_clock_us();
    if(!serial_canvas_live(proof))return;
    if(wait_trace_on&&instance)log_line("SERIAL_CANVAS_YIELD_ARM request="+std::to_string(proof.paint_request));
    proof.phase=SerialCanvasPoll::Requested;t.serial_canvas_poll=proof;
}

static void speed_serial_canvas_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.serial_canvas_poll;
    if(s.phase!=SerialCanvasPoll::Requested)return;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!deadline||t.state!=ThreadState::Sleeping||!stack||stack->size()!=1||!serial_canvas_live(s)){s={};return;}
    const auto& fr=stack->back();
    const auto* task=serial_canvas_context(t,fr,s.canvas);
    if(!task||task->taskId!=s.task||fr.method!=s.method||fr.op_pc!=s.compare_pc+52||fr.pc!=fr.op_pc+3||
       !VMS_RS(g_repaint)||VMS_EXEC(g_repaint_yield_canvas)!=s.canvas){s={};return;}
    s.phase=SerialCanvasPoll::Awake;
}

static void speed_serial_canvas_enqueued(int display,int runnable) {
    auto& t=current_context();auto& s=t.serial_canvas_poll;
    if(s.phase!=(s.instance_yield()?SerialCanvasPoll::Requested:SerialCanvasPoll::Awake))return;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->size()!=1||!serial_canvas_live(s)||runnable!=s.canvas||display<=0||display!=VMS_RS(g_display)||
       g_cont.pending_seq.size()!=1){s={};return;}
    const auto& fr=stack->back();
    const auto* task=serial_canvas_context(t,fr,runnable);
    const auto seq=g_cont.pending_seq.front().first;
    if(!task||task->taskId!=s.task||fr.method!=s.method||fr.op_pc!=(s.world_yield()?191:(s.instance_yield()?176:s.compare_pc+66))||fr.pc!=fr.op_pc+3||
       seq<=task->enqueueSeq||!serial_prepaint_queued(seq,runnable)||!VMS_RS(g_repaint)){s={};return;}
    s.successor=seq;s.phase=SerialCanvasPoll::Enqueued;
    if(wait_trace_on&&s.instance_yield())log_line("SERIAL_CANVAS_YIELD_ENQUEUE successor="+std::to_string(seq));
}

static void speed_serial_canvas_done(uint64_t epoch,uint64_t task,bool completed) {
    auto& s=VMS_EXEC(g_main_thread).serial_canvas_poll;
    if(s.task!=task||s.suite_epoch!=epoch)return;
    if(!completed||s.phase!=SerialCanvasPoll::Enqueued){s={};return;}
    s.phase=SerialCanvasPoll::Returned;
}

static uint64_t speed_serial_canvas_paint_token(const JavaThreadContext* owner,int canvas,const Method* paint) {
    const auto& t=VMS_EXEC(g_main_thread);const auto& s=t.serial_canvas_poll;
    return owner==&t&&s.phase==SerialCanvasPoll::Returned&&s.canvas==canvas&&s.paint==paint&&
        g_cont.running.empty()&&VMS_EXEC(g_repaint_yield_canvas)==canvas&&VMS_EXEC(g_repaint_owner_ref)==t.ref&&
        t.owned_draws==s.draws&&serial_prepaint_queued(s.successor,canvas)&&serial_canvas_live(s)?s.request:0;
}

static void speed_serial_canvas_painted(uint64_t request,bool success) {
    auto& t=VMS_EXEC(g_main_thread);auto& s=t.serial_canvas_poll;
    if(s.request!=request||s.phase!=SerialCanvasPoll::Returned)return;
    const auto now=paint_clock_us();
    if(!success||!serial_canvas_live(s)||VMS_RS(g_repaint)||t.owned_draws!=s.draws+1||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.frame_due_us<=now||!serial_prepaint_queued(s.successor,s.canvas)||
       now<s.began_us||now-s.began_us>120000){s={};return;}
    s.painted_us=now;s.due_us=t.frame_due_us;s.phase=SerialCanvasPoll::Painted;
    if(wait_trace_on&&s.instance_yield())log_line("SERIAL_CANVAS_YIELD_DRAW request="+std::to_string(s.paint_request));
}

static bool speed_serial_canvas_defer() {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return false;
#endif
    const auto& t=VMS_EXEC(g_main_thread);
    const auto& s=t.serial_canvas_poll;
    const auto& p1=VMS_DIAG(g_p1);
    const auto now=paint_clock_us();
    if(s.phase!=SerialCanvasPoll::Painted||!s.instance_yield()||!VMS_RS(g_fb_dirty)||VMS_RS(g_repaint)||
       !g_cont.running.empty()||!serial_prepaint_queued(s.successor,s.canvas)||!serial_canvas_live(s)||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=s.draws+1||t.frame_due_us!=s.due_us||
       now<s.painted_us||(s.world_yield()?
           (!VMS_EXEC(g_speed_frame_open)||now-s.painted_us>=speed_period_us()):
           (now>s.due_us+speed_period_us()||now-s.clock_epoch<250000))||
       p1.draw_id!=s.draw_id+1||p1.present_draw_id!=s.draw_id||p1.request_id!=s.paint_request||
       p1.completed_id!=s.paint_request||p1.completed_first_id!=s.paint_request||
       !(p1.draw_canvas==resource_key_of(s.canvas)))return false;
    if(s.world_yield())return true;
    if(t.unhandled||VMS_EXEC(g_thrown)||owned_clock_timer_conflict(t)||p7_pending_ends())return false;
    for(const auto& peer:VMS_EXEC(g_threads))if(peer.state!=ThreadState::Terminated)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner||!lock.second.waiters.empty())return false;
    return true;
}

static bool speed_serial_canvas_edge(const Frame& fr) {
    const auto& s=VMS_EXEC(g_main_thread).serial_canvas_poll;
    // Dispatch can batch from the published clock store through LCMP.
    return s.phase==SerialCanvasPoll::Painted&&s.method==fr.method&&fr.pc<=s.compare_pc;
}

static bool speed_serial_canvas_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=VMS_EXEC(g_main_thread);auto& s=t.serial_canvas_poll;
    if(s.phase!=SerialCanvasPoll::Painted||s.method!=fr.method||fr.op_pc!=s.compare_pc)return false;
    if(s.instance_yield()) {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
        if(switch_present_is_async())return false;
#endif
        const auto* current=serial_canvas_context(t,fr,s.canvas);
        if(!current||current->enqueueSeq!=s.successor||current->taskId==s.task||fr.pc!=fr.op_pc+1)return false;
        const auto host=paint_clock_us();
        const bool prior_sample=s.sampled;
        s.sampled=true;
        const bool world=s.world_yield();
        if(!prior_sample||(world?host<s.due_us:
           (host-s.clock_epoch<250000||host<speed_paint_wait_deadline(speed_period_us(),s.due_us,VMS_EXEC(g_speed_last_paint_us)))))return false;
        const auto saved=s;s={};
        const auto* task=serial_canvas_context(t,fr,saved.canvas);
        const auto& p1=VMS_DIAG(g_p1);
        if(!task||task->enqueueSeq!=saved.successor||task->taskId==saved.task||
           !serial_canvas_live(saved)||VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||
           !VMS_EXEC(g_serial_calls).empty()||!g_cont.pending_seq.empty()||
           &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=saved.draws+1||t.frame_due_us!=saved.due_us||
           host<saved.painted_us||host-saved.painted_us>2*speed_period_us()||
           p1.draw_id!=saved.draw_id+1||p1.present_draw_id!=p1.draw_id||
           p1.request_id!=saved.paint_request||p1.completed_id!=saved.paint_request||
           p1.present_id!=saved.paint_request||p1.presented_first_id!=saved.paint_request||
           !(p1.draw_canvas==resource_key_of(saved.canvas))||!left.is_long||!right.is_long||
           right.l<(world?90:17)||right.l>(world?210:120)||left.l<0||left.l>=right.l||
           fr.locals.size()<4||!fr.locals[1].is_long||fr.locals[1].l<0)return false;
        if(world) {
            if(left.ref||right.ref||fr.locals[1].ref||fr.locals[1].l!=saved.anchor)return false;
            for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner==&t&&lock.second.depth>0)return false;
        } else {
            if(owned_clock_timer_conflict(t)||p7_pending_ends()||t.unhandled||VMS_EXEC(g_thrown))return false;
            for(const auto& peer:VMS_EXEC(g_threads))if(peer.state!=ThreadState::Terminated)return false;
            for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner||!lock.second.waiters.empty())return false;
        }
        const auto& sample=VMS_HEAP(g_heap)[saved.canvas].fields[saved.now_slot];
        if(!sample.is_long||(world&&sample.ref)||sample.l<fr.locals[1].l||sample.l-fr.locals[1].l!=left.l||
           sample.l>VMS_EXEC(g_game_clock).value_us(host)/1000)return false;
        if(!world)s.paced_task=task->taskId;
        if(wait_trace_on)log_line("SERIAL_CANVAS_YIELD compare_bci="+std::to_string(saved.compare_pc)+
            " request="+std::to_string(saved.paint_request)+
            " successor="+std::to_string(saved.successor)+" elapsed="+std::to_string(left.l));
        return true;
    }
    const auto saved=s;s={};
    const auto* task=serial_canvas_context(t,fr,saved.canvas);
    const auto host=paint_clock_us();
    if(!task||task->enqueueSeq!=saved.successor||task->taskId==saved.task||fr.pc!=fr.op_pc+1||
       !VMS_EXEC(g_serial_calls).empty()||!g_cont.pending_seq.empty()||!serial_canvas_live(saved)||VMS_RS(g_repaint)||
       &t!=VMS_EXEC(g_speed_budget_owner)||t.owned_draws!=saved.draws+1||t.frame_due_us!=saved.due_us||
       host<saved.painted_us||host-saved.painted_us>2*speed_period_us()||!left.is_long||!right.is_long||
       left.l<saved.anchor||right.l!=saved.anchor+80||left.l>=right.l)return false;
    const auto& sample=VMS_CL(g_classes)[fr.method->class_id].statics[saved.now_slot];
    if(!sample.is_long||sample.l!=left.l||left.l>VMS_EXEC(g_game_clock).value_us(host)/1000)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner==&t&&lock.second.depth>0)return false;
    // The original branch, anchor publication, repaint, 20 ms sleep, enqueue
    // and return execute normally. The existing draw credit still paces sleep.
    if(wait_trace_on)log_line("SERIAL_CANVAS_POLL compare_bci="+std::to_string(saved.compare_pc)+
        " request="+std::to_string(saved.request)+" successor="+std::to_string(saved.successor)+
        " elapsed="+std::to_string(left.l-saved.anchor));
    return true;
}
