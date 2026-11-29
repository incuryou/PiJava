static bool split_sleep_cycle_environment() {
    return speed_period_us()==16667&&frame_wait_real_clock()&&!startup_live()&&!g_timer_clock_owner&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_RS(g_paint_depth)&&!VMS_RS(g_repaint);
}

static const Method* split_sleep_cycle_frame(const JavaThreadContext& t,int pc,int canvas) {
    if(t.frames.empty()||VMS_EXEC(g_active_stack)!=&t.frames)return nullptr;
    const auto& fr=t.frames.back();
    const auto& heap=VMS_HEAP(g_heap);
    const int midlet=VMS_EXEC(g_midlet);
    if(!fr.method||fr.op_pc!=pc||fr.pc!=pc+3||fr.locals.size()<19||!fr.stack.empty()||
       canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||
       midlet<=0||size_t(midlet)>=heap.size()||fr.locals[0].ref!=midlet||fr.locals[4].ref!=canvas||
       heap[midlet].cls<0||find_method(heap[midlet].cls,"run","()V",true)!=fr.method||&t!=VMS_EXEC(g_speed_budget_owner)||
       t.interrupt_exception||thread_interrupted(t.ref)||t.auto_fps.verified_gate_seen)return nullptr;
    return fr.method;
}

static bool split_sleep_cycle_bind(const Method& m,int canvas) {
    if(m.name!="run"||m.desc!="()V"||m.flags!=1||m.native||m.handlers.size()!=12||
       !split_sleep_cycle_shape(m.code))return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[m.class_id];
    if(cls.super_id<0||classes[cls.super_id].name!="javax/microedition/midlet/MIDlet")return false;
    auto member=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,frame_wait_operand(m,pc,m.code[pc]),owner,name,desc);
    };
    const char* cv="javax/microedition/lcdui/Canvas";
    const int display=VMS_HEAP(g_heap)[canvas].cls;
    if(!member(1004,"java/lang/Thread","sleep","(J)V")||!member(1234,"java/lang/Thread","sleep","(J)V")||
       !member(1180,cv,"repaint","()V")||!member(1186,cv,"serviceRepaints","()V")||
       !frame_wait_canvas_native(display,"repaint","()V",cv)||!frame_wait_canvas_native(display,"serviceRepaints","()V",cv))return false;
    auto helper=[&](int pc,const char* desc) {
        return wrapped_wait_method(cls,frame_wait_operand(m,pc,0xb8),nullptr,desc,false);
    };
    const auto* clock=helper(963,"()J");
    const auto* rate=helper(975,"()I");
    if(!clock||clock!=helper(1025,"()J")||clock!=helper(1205,"()J")||clock->flags!=9||!clock->handlers.empty()||
       clock->native||clock->code.size()!=13||!frame_wait_bytes(*clock,0,{0xb2,-1,-1,4,0xa1,0,7,0xb8,-1,-1,0xad,9,0xad})||
       !frame_wait_member(classes[clock->class_id],frame_wait_operand(*clock,7,0xb8),"java/lang/System","currentTimeMillis","()J")||
       !rate||rate->flags!=9||rate->native||!rate->handlers.empty()||rate->code.size()!=4||
       !frame_wait_bytes(*rate,0,{0xb2,-1,-1,0xac}))return false;
    if(!wrapped_wait_field(classes[rate->class_id],rate->class_id,frame_wait_operand(*rate,0,0xb2),"I",true,true)||
       !wrapped_wait_field(classes[clock->class_id],clock->class_id,frame_wait_operand(*clock,0,0xb2),"I",true,true))
        return false;
    const auto* anchor=wrapped_wait_field(cls,-1,frame_wait_operand(m,986,0xb4),"J",false,false);
    if(!anchor||anchor!=wrapped_wait_field(cls,-1,frame_wait_operand(m,1032,0xb5),"J",false,false)||
       !wrapped_wait_field(cls,-1,frame_wait_operand(m,1217,0xb2),"J",true,false))return false;
    const int request=frame_wait_operand(m,1177,0xb2),service=frame_wait_operand(m,1183,0xb2);
    std::string owner,name,type,owner2,name2,type2;
    if(!pacing_resolve_member(cls,request,owner,name,type)||!pacing_resolve_member(cls,service,owner2,name2,type2)||
       owner!=owner2||name!=name2||type!=type2||type.size()<3||type.front()!='L'||type.back()!=';'||
       !wrapped_wait_field(cls,-1,request,type.c_str(),true,false)||
       !type_compatible(canvas,type.substr(1,type.size()-2)))return false;
    for(const auto& h:m.handlers)if(h.pc>951&&h.pc!=1010&&h.pc!=1117&&h.pc!=1192&&h.pc!=1240)return false;
    const auto& h=m.handlers[6];
    const auto& post=m.handlers[7];
    return h.start==999&&h.end==1007&&h.pc==1010&&frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException")&&
        post.start==1225&&post.end==1237&&post.pc==1240&&frame_wait_catch_is(cls,post.catch_cp,"java/lang/InterruptedException");
}

static void split_sleep_cycle_drawn(JavaThreadContext& t,int canvas) {
    auto& receipt=t.split_sleep_cycle;
    receipt={};
    if(!split_sleep_cycle_environment()||!t.frame_due_us)return;
    const auto* method=split_sleep_cycle_frame(t,1186,canvas);
    if(!method||!split_sleep_cycle_bind(*method,canvas))return;
    const auto request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!request||request==UINT64_MAX)return;
    receipt={method,canvas,VMS_HEAP(g_heap)[canvas].generation,
        request,t.owned_draws,resver::g_epoch,
        VMS_EXEC(g_game_clock).real_us,t.frame_due_us,VMS_EXEC(g_speed_last_paint_us),false};
}

static int64_t split_sleep_cycle_site(JavaThreadContext& t,int64_t request,bool join) {
    auto& receipt=t.split_sleep_cycle;
    if(!receipt.method)return 0;
    const auto saved=receipt;
    receipt={};
    if(join||!split_sleep_cycle_environment()||saved.epoch!=resver::g_epoch||
       saved.clock_epoch!=VMS_EXEC(g_game_clock).real_us||saved.draws!=t.owned_draws||
       saved.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||
       saved.canvas!=VMS_RS(g_current)||saved.canvas!=VMS_RS(g_shown)||
       size_t(saved.canvas)>=VMS_HEAP(g_heap).size()||
       VMS_HEAP(g_heap)[saved.canvas].generation!=saved.canvas_generation)return 0;
    if(!saved.post_sleep) {
        if(split_sleep_cycle_frame(t,1234,saved.canvas)==saved.method&&request>=1&&request<=120) {
            receipt=saved;
            receipt.post_sleep=true;
        }
        return 0;
    }
    if(split_sleep_cycle_frame(t,1004,saved.canvas)!=saved.method)return 0;
    const auto& l=t.frames.back().locals;
    if(!l[13].is_long||l[13].l<=0||!l[9].is_long||!l[11].is_long||l[9].l!=41||l[11].l<0||l[11].l>=l[9].l||
       request!=l[9].l-l[11].l)return 0;
    const int64_t now=paint_clock_us();
    if(now<saved.draw_us||now-saved.draw_us>50000)return 0;
    // Both waits share the exact deadline granted by the previous completed paint.
    // Once the later sleep has used it, the limiter can only wait the residue.
    const int64_t wake=split_sleep_cycle_wake(60,saved.due_us,now,request);
    if(wake) {
        t.frame_due_us=0;
        t.sleep_paced=true;
        VMS_EXEC(g_speed_cut_us)+=request*1000-(wake-now);
        if(wait_trace_on)log_line("SPLIT_SLEEP_CYCLE request="+std::to_string(request)+
            " wait_us="+std::to_string(wake-now));
    }
    return wake;
}
