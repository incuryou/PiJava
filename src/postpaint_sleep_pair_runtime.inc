// The two waits follow the same synchronous paint. The second expression
// subtracts the sampled paint cost from a fixed period. Once the first
// sleep has used that paint's deadline, there is no second frame to wait for.
static int postpaint_sleep_pair_period(const Method& method,int canvas_class) {
    constexpr auto canvas="javax/microedition/lcdui/Canvas";
    constexpr int cp=-1;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[method.class_id];
    if(method.native||method.name!="run"||method.desc!="()V"||method.flags!=0x0011||
       method.code.size()!=109||method.handlers.size()!=2||canvas_class!=method.class_id||
       cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_bytes(method,33,{0xb8,cp,cp,0x37,5,0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,
           0xb8,cp,cp,0x16,5,0x65,0x37,5,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57,
           0x14,cp,cp,0x16,5,0x94,0x9e,0,16,0x14,cp,cp,0x16,5,0x65,0xb8,cp,cp,
           0xa7,0,4,0x57,0xb2,cp,cp,0x0a,0x61,0xb3,cp,cp,0xa7,0xff,0xa2}))return 0;
    constexpr int catches[][3]={{54,60,63},{73,82,85}};
    for(size_t i=0;i<method.handlers.size();++i) {
        const auto& h=method.handlers[i];
        if(h.start!=catches[i][0]||h.end!=catches[i][1]||h.pc!=catches[i][2]||
           !frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException"))return 0;
    }
    const int clock=frame_wait_operand(method,33,0xb8),sleep=frame_wait_operand(method,57,0xb8);
    if(clock!=frame_wait_operand(method,46,0xb8)||sleep!=frame_wait_operand(method,79,0xb8)||
       !frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,sleep,"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(method,39,0xb6),canvas,"repaint","()V")||
       !frame_wait_member(cls,frame_wait_operand(method,43,0xb6),canvas,"serviceRepaints","()V")||
       !frame_wait_canvas_native(canvas_class,"repaint","()V",canvas)||
       !frame_wait_canvas_native(canvas_class,"serviceRepaints","()V",canvas))return 0;
    const int counter=frame_wait_operand(method,86,0xb2),fixed=frame_wait_operand(method,54,0x14);
    const int period=frame_wait_operand(method,64,0x14);
    if(counter!=frame_wait_operand(method,91,0xb3)||!wrapped_wait_field(cls,method.class_id,counter,"J",true,true)||
       fixed<=0||size_t(fixed)>=cls.cp.size()||cls.cp[fixed].tag!=5||cls.cp[fixed].l<8||cls.cp[fixed].l>16||
       period!=frame_wait_operand(method,73,0x14)||period<=0||size_t(period)>=cls.cp.size()||
       cls.cp[period].tag!=5||cls.cp[period].l<=17||cls.cp[period].l>120)return 0;
    return int(cls.cp[period].l);
}

static bool postpaint_sleep_pair_environment(const JavaThreadContext& t,int canvas) {
    return speed_period_us()==16667&&t.ref>0&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        &t==VMS_EXEC(g_speed_budget_owner)&&VMS_EXEC(g_active_stack)==&t.frames&&VMS_EXEC(g_can_suspend)&&
        t.state==ThreadState::Runnable&&t.frames.size()==2&&frame_wait_real_clock()&&!VMS_RS(g_repaint)&&!VMS_RS(g_paint_depth)&&
        !g_timer_clock_owner&&!t.timer.queue_wait&&!t.auto_fps.verified_gate_seen&&!t.frame_sleep_bridge&&
        !startup_live()&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_lifecycle_busy)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&
        !t.interrupt_exception&&!thread_interrupted(t.ref);
}

static bool postpaint_pair_ack_values(const Method& method,int canvas,int ack_value) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto& object=VMS_HEAP(g_heap)[canvas];
    if(object.cls!=method.class_id||cls.init_state!=2)return false;
    auto value=[&](int pc,const char* desc,bool is_static,int expected) {
        const auto* f=wrapped_wait_field(cls,method.class_id,
            frame_wait_operand(method,pc,method.code[pc]),desc,is_static,true);
        const auto& vals=is_static?cls.statics:object.fields;
        if(!f||(f->flags&0x0040)||f->slot<0||size_t(f->slot)>=vals.size())return false;
        const auto& v=vals[f->slot];
        return !v.is_long&&!v.ref&&v.i==expected;
    };
    return value(0,"S",true,3)&&value(74,"Z",true,0)&&value(1296,"Z",true,0)&&
        value(160,"Z",false,0)&&value(1261,"Z",false,ack_value);
}

static bool postpaint_pair_ack_shape(const Method& method) {
    constexpr int cp=-1;
    if(method.native||method.name!="run"||method.desc!="()V"||method.flags!=0x0011||method.code.size()!=1567||
       !frame_wait_bytes(method,0,{0xb2,cp,cp,0xaa})||
       !frame_wait_bytes(method,74,{0xb2,cp,cp,0x9a,0x04,0xbd})||
       !frame_wait_bytes(method,159,{0x2b,0xb4,cp,cp,0x99,0x00,0xd3})||
       !frame_wait_bytes(method,1259,{0x2b,0x03,0xb5,cp,cp,0x2b,0xb6,cp,cp,0xa7,0,9,
           0x14,cp,cp,0xb8,cp,cp,0x2b,0xb4,cp,cp,0x99,0xff,0xf6,0x14,cp,cp,0xb8,cp,cp,
           0x14,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0x99,0xfb,0x37,0xa7,0x01,0x08}))return false;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto operand=[&](int pc){return frame_wait_operand(method,pc,method.code[pc]);};
    const auto period=[&](int pc,int value){
        const int at=operand(pc);
        return at>0&&size_t(at)<cls.cp.size()&&cls.cp[at].tag==5&&cls.cp[at].l==value;
    };
    const auto* paint=find_method(method.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    const auto& handlers=method.handlers;
    if(std::none_of(handlers.begin(),handlers.end(),[&](const auto& h){
            return h.start==1223&&h.end==1302&&h.pc==1305&&frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception");
        })||std::any_of(handlers.begin(),handlers.end(),[](const auto& h){return h.pc>=1259&&h.pc<1305;}))return false;
    return operand(1261)==operand(1278)&&operand(1274)==operand(1287)&&operand(1287)==operand(1293)&&
        period(1271,5)&&period(1284,40)&&period(1290,20)&&
        frame_wait_member(cls,operand(1274),"java/lang/Thread","sleep","(J)V")&&
        frame_wait_member(cls,operand(1265),"javax/microedition/lcdui/Canvas","repaint","()V")&&
        frame_wait_canvas_native(method.class_id,"repaint","()V","javax/microedition/lcdui/Canvas")&&
        paint&&paint->class_id==method.class_id&&!paint->native&&paint->code.size()==3602&&
        frame_wait_bytes(*paint,3590,{0x2a,0x04,0xb5,cp,cp,0xb1})&&
        frame_wait_operand(*paint,3592,0xb5)==operand(1261);
}

static void speed_postpaint_sleep_pair_repaint(int canvas) {
    if(speed_period_us()!=16667||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_repaint)||VMS_RS(g_paint_depth)||startup_live()||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_lifecycle_busy)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       !frame_wait_real_clock()||g_timer_clock_owner)return;
    auto& t=current_context();
    if(t.ref<=0||t.frames.size()!=2||VMS_EXEC(g_active_stack)!=&t.frames||t.interrupt_exception||
       thread_interrupted(t.ref)||t.auto_fps.verified_gate_seen)return;
    const auto& fr=t.frames.back();
    const auto& root=t.frames.front();
    const auto& heap=VMS_HEAP(g_heap);
    if(!fr.method||fr.op_pc!=1265||fr.pc!=1268||fr.locals.size()<2||fr.sync_acquired||!fr.stack.empty()||
       fr.locals[0].ref!=canvas||fr.locals[1].ref!=canvas||size_t(canvas)>=heap.size()||
       !root.method||VMS_CL(g_classes)[root.method->class_id].name!="java/lang/Thread"||root.method->name!="run"||
       root.method->desc!="()V"||root.locals.empty()||root.locals[0].ref!=t.ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas||
       !postpaint_pair_ack_shape(*fr.method)||!postpaint_pair_ack_values(*fr.method,canvas,0))return;
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    const auto budget=VMS_EXEC(g_speed_budget_frames);
    const auto& p1=VMS_DIAG(g_p1);
    if(!request||request==UINT64_MAX||budget==UINT64_MAX||t.owned_draws==UINT64_MAX||
       p1.pending_first_id||p1.request_id==UINT64_MAX||p1.draw_id==UINT64_MAX)return;
    t.postpaint_sleep_pair={fr.method,canvas,20,heap[canvas].generation,resver::g_epoch,request,t.owned_draws+1,
        budget+1,VMS_EXEC(g_game_clock).real_us,paint_clock_us(),p1.request_id+1,p1.draw_id+1};
}

static void speed_postpaint_sleep_pair_drawn(JavaThreadContext& t,int canvas) {
    t.postpaint_sleep_pair={};
    if(!t.frame_due_us||!postpaint_sleep_pair_environment(t,canvas))return;
    const auto& fr=t.frames.back();
    const auto& root=t.frames.front();
    const auto& heap=VMS_HEAP(g_heap);
    if(!fr.method||fr.op_pc!=43||fr.pc!=46||fr.locals.size()<7||fr.locals[0].ref!=canvas||
       !fr.stack.empty()||fr.sync_acquired||!fr.locals[5].is_long||size_t(canvas)>=heap.size()||
       !root.method||VMS_CL(g_classes)[root.method->class_id].name!="java/lang/Thread"||root.method->name!="run"||
       root.method->desc!="()V"||root.locals.empty()||root.locals[0].ref!=t.ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return;
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!request||request==UINT64_MAX)return;
    const int period=postpaint_sleep_pair_period(*fr.method,heap[canvas].cls);
    if(!period)return;
    t.postpaint_sleep_pair={fr.method,canvas,period,heap[canvas].generation,resver::g_epoch,
        request,t.owned_draws,VMS_EXEC(g_speed_budget_frames),VMS_EXEC(g_game_clock).real_us,paint_clock_us()};
}

static bool speed_postpaint_sleep_pair_paid(JavaThreadContext& t,int64_t requested) {
    auto& live=t.postpaint_sleep_pair;
    const bool acknowledged=live.present_request!=0;
    if(!live.method||t.frames.empty()||t.frames.back().op_pc!=(acknowledged?1293:79))return false;
    const auto s=live;
    live={};
    if(requested<=0||!postpaint_sleep_pair_environment(t,s.canvas)||!t.sleep_paced||t.frame_due_us||
       s.resource_epoch!=resver::g_epoch||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||s.draws!=t.owned_draws||
       s.budget!=VMS_EXEC(g_speed_budget_frames))return false;
    const auto& prep=t.frame_prep;
    const int64_t now=paint_clock_us();
    const auto& heap=VMS_HEAP(g_heap);
    const int first_sleep=acknowledged?1287:57;
    if(prep.canvas!=s.canvas||prep.sleep_method!=s.method||prep.sleep_pc!=first_sleep||prep.period!=16667||
       prep.sleep_draws!=s.draws||prep.awaiting_wake||!prep.awaiting_draw||prep.woke_us<s.completed_us||
       now<prep.woke_us||now-prep.woke_us>16667||size_t(s.canvas)>=heap.size()||
       heap[s.canvas].generation!=s.canvas_generation||!(VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)))return false;
    const auto& fr=t.frames.back();
    if(acknowledged) {
        const auto& p1=VMS_DIAG(g_p1);
        if(requested!=s.period_ms||fr.method!=s.method||fr.pc!=1296||fr.sync_acquired||!fr.stack.empty()||
           fr.locals.size()<2||fr.locals[0].ref!=s.canvas||fr.locals[1].ref!=s.canvas||VMS_RS(g_fb_dirty)||
           p1.request_id!=s.present_request||p1.completed_first_id!=s.present_request||
           p1.completed_id!=s.present_request||p1.present_id!=s.present_request||
           p1.draw_id!=s.present_draw||p1.present_draw_id!=s.present_draw||
           !postpaint_pair_ack_values(*s.method,s.canvas,1))return false;
        if(wait_trace_on)log_line("POSTPAINT_SLEEP_PAIR request="+std::to_string(s.request)+
            " after_bci=1287 remaining_bci=1293 requested_ms="+std::to_string(requested));
        return true;
    }
    if(fr.method!=s.method||fr.pc!=82||fr.sync_acquired||!fr.stack.empty()||fr.locals.size()<7||
       fr.locals[0].ref!=s.canvas||!fr.locals[5].is_long||fr.locals[5].l<0||fr.locals[5].l>=s.period_ms||
       requested!=s.period_ms-fr.locals[5].l)return false;
    if(wait_trace_on)log_line("POSTPAINT_SLEEP_PAIR request="+std::to_string(s.request)+
        " after_bci=57 remaining_bci=79 requested_ms="+std::to_string(requested));
    return true;
}
