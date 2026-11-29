// A fixed sleep immediately following serviceRepaints already spends the
// host frame budget. The combat wrapper has a second 60 ms remainder sleep.
static const Field* controller_combat_field(const Method& m,int pc,int op,
                                            const char* desc,uint16_t flags) {
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const bool stat=flags&0x0008;
    const auto* field=wrapped_wait_field(cls,m.class_id,frame_wait_operand(m,pc,op),desc,stat,true);
    return field&&field->flags==flags&&
        (!stat||(cls.init_state==2&&size_t(field->slot)<cls.statics.size()))?field:nullptr;
}

static bool controller_combat_turn(const std::vector<Frame>& frames) {
    // The same drawing wrapper also runs during dialogue and other scene work.
    // Require a live battle driver through one of its two opposing actor calls.
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    for(size_t i=0;i+4<frames.size();++i) {
        const auto& battle=frames[i];
        const auto& turn=frames[i+1];
        const auto& action=frames[i+2];
        if(!battle.method||!turn.method||!action.method||
           battle.locals.empty()||turn.locals.empty()||action.locals.size()<2)continue;
        const auto& driver=*battle.method;
        const auto& loop=*turn.method;
        const auto& actor=*action.method;
        const bool original=driver.code.size()==492&&driver.desc=="(SII)I";
        if(!original&&(driver.code.size()!=381||driver.desc!="(III)I"))continue;
        const int entry=original?429:360,clear=original?485:374;
        const int first=original?88:92,second=original?136:144;
        const bool reverse=turn.op_pc==second;
        const int receiver=battle.locals[0].ref;
        const auto& cls=classes[driver.class_id];
        if(driver.native||driver.flags!=0x0001||!driver.handlers.empty()||
           battle.op_pc!=entry||battle.pc!=entry+3||receiver<=0||size_t(receiver)>=heap.size()||
           turn.locals[0].ref!=receiver||heap[receiver].cls!=driver.class_id||
           loop.native||loop.flags!=0x0002||loop.desc!="()V"||loop.class_id!=driver.class_id||
           loop.code.size()!=(original?266u:205u)||!loop.handlers.empty()||
           (!reverse&&turn.op_pc!=first)||turn.pc!=turn.op_pc+3||
           actor.native||actor.flags!=0x0001||actor.code.size()!=(original?298u:143u)||!actor.handlers.empty()||
           !frame_wait_bytes(driver,0,{0x04,0xb3,-1,-1})||driver.code[clear-1]!=0x03||
           driver.code[entry-1]!=0x2a||
           wrapped_wait_method(cls,frame_wait_operand(driver,entry,0xb7),nullptr,"()V",false)!=&loop||
           !frame_wait_bytes(loop,first-9,{0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x1b,0xb6,-1,-1})||
           !frame_wait_bytes(loop,second-9,{0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x04,0xb6,-1,-1})||
           !frame_wait_bytes(loop,second+3,{0xb2,-1,-1,0x9a,0,0x16}))continue;
        const auto* live=controller_combat_field(driver,1,0xb3,"Z",0x0009);
        const auto* end=controller_combat_field(loop,second+3,0xb2,"I",0x0009);
        if(!live||!end||controller_combat_field(driver,clear,0xb3,"Z",0x0009)!=live)continue;
        const auto& active=cls.statics[live->slot];
        const auto& finished=cls.statics[end->slot];
        if(active.is_long||active.ref||active.i!=1||finished.is_long||finished.ref||finished.i)continue;

        const auto type="L"+classes[actor.class_id].name+";";
        const auto signature="("+type+"Z)V";
        if(actor.desc!=signature||
           wrapped_wait_method(cls,frame_wait_operand(loop,first,0xb6),nullptr,signature.c_str(),false)!=&actor||
           wrapped_wait_method(cls,frame_wait_operand(loop,second,0xb6),nullptr,signature.c_str(),false)!=&actor)continue;
        const auto* left=controller_combat_field(loop,first-8,0xb4,type.c_str(),0x0001);
        const auto* right=controller_combat_field(loop,first-4,0xb4,type.c_str(),0x0001);
        const auto& fields=heap[receiver].fields;
        if(!left||!right||left==right||size_t(left->slot)>=fields.size()||size_t(right->slot)>=fields.size()||
           controller_combat_field(loop,second-8,0xb4,type.c_str(),0x0001)!=right||
           controller_combat_field(loop,second-4,0xb4,type.c_str(),0x0001)!=left)continue;
        const int primary=fields[(reverse?right:left)->slot].ref;
        const int opponent=fields[(reverse?left:right)->slot].ref;
        if(primary<=0||opponent<=0||primary==opponent||
           size_t(primary)>=heap.size()||size_t(opponent)>=heap.size()||
           action.locals[0].ref!=primary||action.locals[1].ref!=opponent)continue;
        const int receiver_class=heap[primary].cls,opponent_class=heap[opponent].cls;
        // The frame records the inherited method's declaring class.
        if(receiver_class>=0&&opponent_class>=0&&
           find_method(receiver_class,actor.name,actor.desc,true)==&actor&&
           class_assignable(opponent_class,actor.class_id))return true;
    }
    return false;
}

static bool speed_controller_combat_sleep_paid(const JavaThreadContext& t,int64_t requested) {
    const auto& prep=t.frame_prep;
    if(requested<1||requested>80||prep.sleep_pc!=11||!prep.sleep_method||!prep.sleep_draws)return false;
    const int period=speed_period_us(),canvas=VMS_RS(g_current);
    const auto& heap=VMS_HEAP(g_heap);
    if(!period||r4::state.active||g_timer_clock_owner||!t.ref||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_EXEC(g_active_stack)!=&t.frames||!VMS_EXEC(g_can_suspend)||t.frames.size()<5||
       t.state!=ThreadState::Runnable||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       !frame_wait_real_clock()||VMS_EXEC(g_lifecycle_busy)||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||startup_live()||t.timer.queue_wait||t.auto_fps.verified_gate_seen||
       canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_shown)||
       !t.sleep_paced||t.frame_due_us||!t.owned_draws||prep.sleep_draws!=t.owned_draws||
       prep.canvas!=canvas||prep.period!=period||prep.awaiting_wake||
       !prep.awaiting_draw||prep.woke_us<=0||t.fixed_step_paint.method!=prep.sleep_method||
       t.fixed_step_paint.service_pc!=5||t.fixed_step_paint.draw!=t.owned_draws||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)))return false;
    const auto now=paint_clock_us();
    if(now<prep.woke_us||now-prep.woke_us>120000)return false;
    const auto& frame=t.frames.back();
    const auto& wrapper=t.frames[t.frames.size()-2];
    if(!frame.method||frame.op_pc!=21||frame.pc!=24||frame.locals.empty()||
       frame.locals[0].is_long||frame.locals[0].ref||frame.locals[0].i!=requested||
       !wrapper.method||wrapper.op_pc!=6||wrapper.pc!=9)return false;
    const auto& wait=*frame.method;
    const auto& dispatch=*wrapper.method;
    const auto& paint=*static_cast<const Method*>(prep.sleep_method);
    const auto& classes=VMS_CL(g_classes);
    const auto& cw=classes[wait.class_id];
    const auto& cd=classes[dispatch.class_id];
    const auto& cp=classes[paint.class_id];
    const int receiver=heap[canvas].cls;
    if(receiver<0||wait.native||wait.flags!=0x0009||wait.desc!="()V"||
       wait.code.size()!=39||wait.handlers.size()!=1||dispatch.native||dispatch.flags!=0x0009||
       dispatch.desc!="()V"||dispatch.code.size()!=10||!dispatch.handlers.empty()||
       paint.native||paint.flags!=0x0001||paint.desc!="()V"||paint.code.size()!=19||
       paint.handlers.size()!=1||!frame_wait_bytes(dispatch,0,{0xb2,-1,-1,0xb6,-1,-1,0xb8,-1,-1,0xb1})||
       !frame_wait_bytes(paint,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0x14,-1,-1,0xb8,-1,-1,0xa7,0,4,0x4c,0xb1})||
       !frame_wait_bytes(wait,0,{0x14,-1,-1,0xb8,-1,-1,0xb2,-1,-1,0x65,0x65,0x88,0x10,0x50,0x03,
          0xb8,-1,-1,0x3b,0x1a,0x85,0xb8,-1,-1,0xb8,-1,-1,0xb3,-1,-1,0xa7,0,8,0x4b,0x2a,0xb6,-1,-1,0xb1}))return false;

    const auto canvas_desc="L"+cp.name+";";
    const auto* draw_canvas=controller_combat_field(dispatch,0,0xb2,canvas_desc.c_str(),0x0009);
    if(!draw_canvas||cd.statics[draw_canvas->slot].ref!=canvas||
       wrapped_wait_method(cd,frame_wait_operand(dispatch,3,0xb6),nullptr,"()V",false)!=&paint||
       wrapped_wait_method(cd,frame_wait_operand(dispatch,6,0xb8),nullptr,"()V",false)!=&wait||
       find_method(receiver,paint.name,paint.desc,true)!=&paint)return false;
    constexpr auto canvas_type="javax/microedition/lcdui/Canvas";
    if(!frame_wait_member(cp,frame_wait_operand(paint,1,0xb6),canvas_type,"repaint","()V")||
       !frame_wait_member(cp,frame_wait_operand(paint,5,0xb6),canvas_type,"serviceRepaints","()V")||
       !frame_wait_canvas_native(receiver,"repaint","()V",canvas_type)||
       !frame_wait_canvas_native(receiver,"serviceRepaints","()V",canvas_type)||
       !frame_wait_member(cp,frame_wait_operand(paint,11,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cw,frame_wait_operand(wait,3,0xb8),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cw,frame_wait_operand(wait,21,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cw,frame_wait_operand(wait,24,0xb8),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cw,frame_wait_operand(wait,35,0xb6),"java/lang/Throwable","printStackTrace","()V"))return false;
    auto constant=[](const Class& owner,int index,int expected) {
        return index>0&&size_t(index)<owner.cp.size()&&owner.cp[index].tag==5&&owner.cp[index].l==expected;
    };
    const auto& draw_catch=paint.handlers[0];
    const auto& wait_catch=wait.handlers[0];
    if(!constant(cp,frame_wait_operand(paint,8,0x14),20)||!constant(cw,frame_wait_operand(wait,0,0x14),60)||
       draw_catch.start!=8||draw_catch.end!=14||draw_catch.pc!=17||
       !frame_wait_catch_is(cp,draw_catch.catch_cp,"java/lang/InterruptedException")||
       wait_catch.start!=0||wait_catch.end!=30||wait_catch.pc!=33||
       !frame_wait_catch_is(cw,wait_catch.catch_cp,"java/lang/Exception"))return false;
    const auto* anchor=controller_combat_field(wait,6,0xb2,"J",0x000a);
    const auto* clamp=wrapped_wait_method(cw,frame_wait_operand(wait,15,0xb8),nullptr,"(III)I",false);
    return anchor&&cw.statics[anchor->slot].is_long&&
       controller_combat_field(wait,27,0xb3,"J",0x000a)==anchor&&
       clamp&&!clamp->native&&clamp->flags==0x0009&&clamp->handlers.empty()&&clamp->code.size()==27&&
       frame_wait_bytes(*clamp,0,{0x1b,0x1c,0xa4,0,9,0x1c,0x3e,0x1b,0x3d,0x1d,0x3c,0x1a,0x1c,0xa4,0,5,
         0x1c,0xac,0x1a,0x1b,0xa2,0,5,0x1b,0xac,0x1a,0xac})&&controller_combat_turn(t.frames);
}
