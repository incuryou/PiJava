static bool board_elapsed_presentation_supported() {
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    return !switch_present_is_async();
#else
    return true;
#endif
}

// The worker publishes a frame anchor, requests a Canvas paint and then
// updates the same elapsed field on both entries to an otherwise pure yield
// loop. Bind its cap decision to the original positive-elapsed branch.
static bool board_published_elapsed_bind(BoardFrameGate& s,const Method& m,int repaint) {
    constexpr int cp=-1;
    const int start=repaint==36?11:8;
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    const auto op=[&](int at){return frame_wait_operand(m,at,m.code[at]);};
    const auto member=[&](int at,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cl,op(at),owner,name,desc);
    };
    if(!frame_wait_bytes(m,start-8,{0xb2,cp,cp,0x10,11,0x9f,0,cp,0xb8,cp,cp,0xb3,cp,cp})||
       !frame_wait_bytes(m,repaint-1,{0x2a,0xb6,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0x65,0xb3,cp,cp,
         0xb2,cp,cp,0x09,0x94,0x9e,0,29,0xb2,cp,cp,0x14,cp,cp,0x94,0x9c,0,19,
         0xb8,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0x65,0xb3,cp,cp,0xa7,0xff,0xe1}))return false;
    const int exit=start-3+m.code[start-1];
    if(exit<repaint+47||size_t(exit)>=m.code.size())return false;
    for(const auto& h:m.handlers)
        if((h.pc>=start-8&&h.pc<repaint+47)||(h.start<repaint+47&&h.end>start-8))return false;
    const auto field=[&](int at,const char* desc) {
        return wrapped_wait_field(cl,m.class_id,op(at),desc,true,true);
    };
    const auto* state=field(start-8,"I");
    const auto* anchor=field(start+3,"J");
    const auto* elapsed=field(repaint+10,"J");
    const auto period=op(repaint+24);
    if(!state||!anchor||!elapsed||anchor==elapsed||period<=0||size_t(period)>=cl.cp.size()||
       cl.cp[period].tag!=5||cl.cp[period].l<18||cl.cp[period].l>120||
       field(repaint+6,"J")!=anchor||field(repaint+37,"J")!=anchor||
       field(repaint+13,"J")!=elapsed||field(repaint+21,"J")!=elapsed||field(repaint+41,"J")!=elapsed||
       op(start)!=op(repaint+3)||op(start)!=op(repaint+34)||
       !member(start,"java/lang/System","currentTimeMillis","()J")||
       !member(repaint,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !member(repaint+31,"java/lang/Thread","yield","()V")||
       !pure_wait_native_static("java/lang/System","currentTimeMillis","()J",nullptr)||
       !pure_wait_native_static("java/lang/Thread","yield","()V",nullptr))return false;
    const auto& state_value=cl.statics[state->slot];
    const auto& anchor_value=cl.statics[anchor->slot];
    if(state_value.is_long||state_value.ref||state_value.i==11||!anchor_value.is_long||
       anchor_value.ref||anchor_value.l<0)return false;
    if(repaint==15) {
        // The active scene uses the original positive elapsed value to
        // debit its countdown. Keep that field and subtraction in Java.
        const auto* countdown=field(115,"J");
        if(state_value.i!=8||!frame_wait_bytes(m,62,{0xb2,cp,cp,0x10,8,0xa0,0,74})||
           !frame_wait_bytes(m,115,{0xb2,cp,cp,0x09,0x94,0x9e,0,21,0xb2,cp,cp,0x09,0x94,
             0x9e,0,13,0xb2,cp,cp,0xb2,cp,cp,0x65,0xb3,cp,cp})||
           field(62,"I")!=state||field(123,"J")!=elapsed||field(134,"J")!=elapsed||
           op(115)!=op(131)||op(115)!=op(138)||!countdown||(countdown->flags&0x0010)||
           countdown==anchor||countdown==elapsed)return false;
    }
    s.clock_cycle=3;s.scene_slot=state->slot;s.scene_value=state_value.i;
    s.last_slot=anchor->slot;s.last_ms=anchor_value.l;s.now_slot=elapsed->slot;
    s.period_ms=cl.cp[period].l;s.compare_pc=repaint+28;
    return true;
}

// Both Java loops request a frame before checking an elapsed deadline.
// Their next iteration is eligible only after that specific paint is shown.
static bool board_elapsed_gate_bind(BoardFrameGate& s,const Method& m,int repaint,int canvas) {
    constexpr int cp=-1;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    if(m.native||m.flags!=0x0011||m.name!="run"||m.desc!="()V"||cl.init_state!=2||
       !frame_wait_canvas_native(m.class_id,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    const auto op=[&](int at){return frame_wait_operand(m,at,m.code[at]);};
    const auto call=[&](int at,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cl,op(at),owner,name,desc);
    };
    const auto field=[&](int at,const char* desc,bool is_static) {
        return wrapped_wait_field(cl,m.class_id,op(at),desc,is_static,true);
    };
    const auto constant=[&](int at,int ms) {
        const auto k=op(at);
        return k>0&&size_t(k)<cl.cp.size()&&cl.cp[k].tag==5&&cl.cp[k].l==ms;
    };
    constexpr auto system="java/lang/System";
    constexpr auto thread="java/lang/Thread";
    constexpr auto canvas_api="javax/microedition/lcdui/Canvas";
    if(repaint==15||repaint==36||repaint==50) {
        if(!board_published_elapsed_bind(s,m,repaint))return false;
    } else if(repaint==58&&m.code.size()==114&&m.handlers.empty()&&
       frame_wait_bytes(m,19,{0x2a,0xb4,cp,cp,0x10,99,0x9f,0,81})&&
       frame_wait_bytes(m,48,{0x2a,0xb8,cp,cp,0xb5,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0xb2,cp,cp,0xb6,cp,cp,
            0x2a,0x59,0xb4,cp,cp,0x04,0x60,0xb5,cp,cp,0xb8,cp,cp,0xb8,cp,cp,0x2a,0xb4,cp,cp,
            0x65,0x5c,0x41,0x14,cp,cp,0x94,0x9c,255,181,0x20,0x09,0x94,0x9d,255,233,0xa7,255,172})) {
        const auto* scene=field(20,"I",false);
        const auto* anchor=field(52,"J",false);
        const auto* visible=field(55,("L"+cl.name+";").c_str(),true);
        if(!scene||!anchor||!visible||op(52)!=op(84)||op(55)!=op(61)||op(49)!=op(80)||
           !call(49,system,"currentTimeMillis","()J")||!call(77,thread,"yield","()V")||
           !call(58,canvas_api,"repaint","()V")||!call(64,canvas_api,"serviceRepaints","()V")||
           !constant(90,200)||size_t(scene->slot)>=heap[canvas].fields.size()||
           size_t(anchor->slot)>=heap[canvas].fields.size()||size_t(visible->slot)>=cl.statics.size()||
           cl.statics[visible->slot].ref!=canvas)return false;
        const auto& state=heap[canvas].fields[scene->slot];
        if(state.is_long||state.ref||state.i==99)return false;
        s.clock_cycle=1;s.compare_pc=94;s.period_ms=200;s.scene_slot=scene->slot;s.scene_value=state.i;
        s.last_slot=anchor->slot;s.visible_slot=visible->slot;
        s.last_ms=as_long(heap[canvas].fields[s.last_slot]);
    } else if(repaint==57&&m.code.size()==165&&m.handlers.size()==1&&
       frame_wait_bytes(m,5,{0xb2,cp,cp,0x10,11,0x9f,0,147,0xb8,cp,cp,0xb3,cp,cp,0xb2,cp,cp,0x9a,0,57})&&
       frame_wait_bytes(m,52,{0x03,0xb3,cp,cp,0x2a,0xb6,cp,cp,0xb2,cp,cp,0x9a,0,16,
            0x14,cp,cp,0xb8,cp,cp,0xa7,255,244,0x57,0xa7,255,240,0xb8,cp,cp,0xb2,cp,cp,0x65,
            0xb3,cp,cp,0xb2,cp,cp,0x09,0x94,0x9e,0,19,0xb2,cp,cp,0x14,cp,cp,0x94,0x9c,0,9,
            0xb8,cp,cp,0xa7,255,225})) {
        const auto* scene=field(5,"I",true);
        const auto* anchor=field(16,"J",true);
        const auto* elapsed=field(86,"J",true);
        const auto* stopped=field(19,"Z",true);
        const auto* drawn=field(53,"Z",true);
        const auto& h=m.handlers.front();
        if(!scene||!anchor||!elapsed||!stopped||!drawn||anchor==elapsed||stopped==drawn||
           op(13)!=op(79)||op(16)!=op(82)||op(53)!=op(60)||op(86)!=op(89)||op(86)!=op(97)||
           h.start!=66||h.end!=72||h.pc!=75||!frame_wait_catch_is(cl,h.catch_cp,"java/lang/Exception")||
           !call(13,system,"currentTimeMillis","()J")||!call(57,canvas_api,"repaint","()V")||
           !call(69,thread,"sleep","(J)V")||!call(107,thread,"yield","()V")||!constant(66,10)||!constant(100,66))return false;
        if(cl.statics[scene->slot].i==11||cl.statics[stopped->slot].i)return false;
        s.clock_cycle=2;s.compare_pc=104;s.period_ms=66;s.scene_slot=scene->slot;s.scene_value=cl.statics[scene->slot].i;
        s.last_slot=anchor->slot;s.now_slot=elapsed->slot;s.exit_slot=stopped->slot;
        s.last_ms=as_long(cl.statics[s.last_slot]);
    } else return false;
    s.method=&m;s.repaint_pc=repaint;
    return s.last_ms>=0;
}

static bool owned_static_deadline_edge(const Frame& fr) {
    return fr.pc==11&&fr.method&&fr.method->code.size()==21&&fr.method->desc=="(J)V"&&
        current_context().frame_due_us>0;
}

static bool owned_static_deadline_elapsed(const Frame& fr) {
    auto& t=current_context();
    const auto now=paint_clock_us();
    const auto* method=fr.method;
    if(!board_elapsed_presentation_supported()||VMS_EXEC(g_speed_cap)!=60||!t.frame_due_us||now<t.frame_due_us||
       t.frame_due_us!=VMS_EXEC(g_speed_next_us)||!t.owned_draws||!method||method->flags!=9||
       method->desc!="(J)V"||method->code.size()!=21||!fr.stack.empty()||fr.locals.empty()||
       !fr.locals[0].is_long||fr.pc!=14||!method->handlers.empty()||t.frames.size()<4||
       VMS_EXEC(g_active_stack)!=&t.frames||t.state!=ThreadState::Runnable||!VMS_EXEC(g_can_suspend)||
       VMS_EXEC(g_speed_budget_owner)!=&t||t.ref<=0||r4::state.active||startup_live()||g_timer_clock_owner||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_RS(g_repaint)||VMS_RS(g_paint_depth)||
       t.interrupt_exception||thread_interrupted(t.ref))return false;
    const int canvas=VMS_RS(g_current);
    const auto& p1=VMS_DIAG(g_p1);
    const auto& clock=VMS_EXEC(g_game_clock);
    const auto paint=VMS_EXEC(g_speed_last_paint_us);
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||!p1.draw_id||
       p1.draw_id!=p1.present_draw_id||!(p1.draw_canvas==resource_key_of(canvas))||
       !clock.initialized||clock.paused||paint<clock.real_us||now<paint||now-paint>120000)return false;
    for(const auto& item:VMS_EXEC(g_monitors))
        if(item.second.owner==&t&&item.second.depth)return false;

    constexpr int cp=-1;
    const auto& g=VMS_CL(g_classes)[method->class_id];
    const auto call=[&](const Method& m,int at,const char* owner,const char* name,const char* type) {
        return frame_wait_member(g,frame_wait_operand(m,at,m.code[at]),owner,name,type);
    };
    if(g.init_state!=2||!frame_wait_bytes(*method,0,{0x1e,0xb8,cp,cp,0x61,0x3f,0x1e,0xb8,cp,cp,0x94,
         0x9e,0,9,0xb8,cp,cp,0xa7,255,245,0xb1})||
       !call(*method,1,"java/lang/System","currentTimeMillis","()J")||
       !call(*method,7,"java/lang/System","currentTimeMillis","()J")||
       !call(*method,14,"java/lang/Thread","yield","()V"))return false;
    const auto& rest=t.frames[t.frames.size()-2];
    const auto& wrapper=t.frames[t.frames.size()-3];
    const auto* h=rest.method;const auto* send=wrapper.method;
    if(!h||h->class_id!=method->class_id||h->flags!=9||h->code.size()!=27||h->desc!="()V"||
       rest.op_pc!=23||rest.pc!=26||rest.locals.empty()||!rest.locals[0].is_long||!rest.stack.empty()||
       !send||send->class_id!=method->class_id||send->flags!=9||send->code.size()!=8||send->desc!="()V"||
       wrapper.op_pc!=4||wrapper.pc!=7||!wrapper.stack.empty()||
       !frame_wait_bytes(*h,0,{0xb8,cp,cp,0xb2,cp,cp,0x65,0x3f,0x1e,0xb2,cp,cp,0x85,0x94,
         0x9c,0,12,0xb2,cp,cp,0x85,0x1e,0x65,0xb8,cp,cp,0xb1})||
       !frame_wait_bytes(*send,1,{0xb8,cp,cp,0xb8,cp,cp,0xb1})||
       !call(*h,0,"java/lang/System","currentTimeMillis","()J")||
       wrapped_wait_method(g,frame_wait_operand(*h,23,0xb8),nullptr,"(J)V",false)!=method||
       wrapped_wait_method(g,frame_wait_operand(*send,4,0xb8),nullptr,"()V",false)!=h)return false;
    const auto* draw=wrapped_wait_method(g,frame_wait_operand(*send,1,0xb8),nullptr,"(Z)V",false);
    const auto* anchor=wrapped_wait_field(g,method->class_id,frame_wait_operand(*h,3,0xb2),"J",true,true);
    const auto* period=wrapped_wait_field(g,method->class_id,frame_wait_operand(*h,9,0xb2),"I",true,true);
    if(!draw||draw->class_id!=method->class_id||draw->code.size()!=46||!anchor||!period||
       frame_wait_operand(*h,9,0xb2)!=frame_wait_operand(*h,17,0xb2)||
       size_t(anchor->slot)>=g.statics.size()||size_t(period->slot)>=g.statics.size())return false;
    const auto* actor=wrapped_wait_field(g,method->class_id,frame_wait_operand(*draw,4,0xb2),
                                       ("L"+g.name+";").c_str(),true,true);
    if(!actor||size_t(actor->slot)>=g.statics.size())return false;
    const int owner=g.statics[actor->slot].ref;
    if(owner<=0||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=owner)return false;
    const auto& ts=g.statics[anchor->slot];
    const auto& frame_period=g.statics[period->slot];
    const int64_t period_ms=frame_period.i;
    const auto elapsed=rest.locals[0].l,deadline=fr.locals[0].l;
    // The Java setter can replace the initial period. The still-live
    // authored deadline must agree with that period and the owned anchor.
    if(!ts.is_long||ts.ref||ts.l<0||frame_period.is_long||frame_period.ref||
       period_ms<=17||period_ms>120||elapsed<0||elapsed>=period_ms||
       deadline<ts.l||deadline-ts.l<period_ms||deadline-ts.l>period_ms+4||
       clock.value_us(paint)/1000<ts.l)return false;
    t.frame_due_us=0;
    return true;
}
