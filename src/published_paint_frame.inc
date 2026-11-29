struct PublishedPaintFrameScope {
    JavaThreadContext* owner=nullptr;
    const Method* method=nullptr;
    uint64_t request=0,draws=0,budget=0,disruptions=0;
    int64_t started_us=0,anchor=0,deadline=0;
    int canvas=0,cap=0,compare_pc=-1,anchor_slot=-1,sample_slot=-1;
    bool armed=false;
    bool local_tail=false,local_sampled=false,local_rejected=false;
    uint64_t local_disruptions=0;
    int64_t local_anchor=0,local_elapsed=0;

};

static bool local_repaint_yield_owner(const JavaThreadContext&,const Frame&,int);

static PublishedPaintFrameScope published_paint_frame_begin(JavaThreadContext* owner,
        const Method* method,int canvas,int64_t started_us) {
    const int cap=VMS_EXEC(g_speed_cap);
    if(!owner||owner!=&current_context()||(cap!=30&&cap!=60))return {};
#if defined(__SWITCH__) && defined(J2ME_ENABLE_DEKO3D)
    if(switch_present_is_async())return {};
#endif
    const auto& p1=VMS_DIAG(g_p1);
    return {owner,method,p1.start_id,owner->owned_draws,VMS_EXEC(g_speed_budget_frames),
        VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions,started_us,0,0,canvas,cap};
}

static bool published_paint_run_service(const Frame& parent,int canvas) {
    const auto& m=*parent.method;
    const auto& code=m.code;
    const int service=parent.op_pc,begin=service-12,end=service+3;
    const int type=VMS_HEAP(g_heap)[canvas].cls;
    if(begin<0||size_t(end)>code.size()||parent.pc!=end||m.class_id!=type||
       m.name!="run"||m.desc!="()V"||(m.flags&0x0028)||parent.sync_acquired||
       !parent.stack.empty()||parent.locals.empty()||parent.locals[0].is_long||
       parent.locals[0].ref!=canvas||code[begin]!=0x2a||code[begin+1]!=0xb6||
       code[begin+4]!=0x2a||code[begin+5]!=0xb4||code[begin+8]!=0x9a||
       code[begin+11]!=0x2a||code[service]!=0xb6)return false;
    for(int pc=0;pc<int(code.size());) {
        const uint8_t op=code[pc];
        const int len=jvm_op_length(code,pc);
        if(len<=0||len>int(code.size())-pc||op==0xaa||op==0xab||op==0xa8||
           op==0xa9||op==0xc8||op==0xc9||(op==0xc4&&code[pc+1]==0xa9))return false;
        if(pure_wait_detail::is_cond(op)||op==0xa7) {
            const int target=pc+pure_wait_detail::s2(code,pc);
            if((pc<begin||pc>=end||pc==begin+8)&&target>begin&&target<end)return false;
        }
        pc+=len;
    }
    for(const auto& h:m.handlers)
        if((h.pc>begin&&h.pc<end)||(h.start<end&&h.end>begin&&(h.start>begin||h.end<end)))return false;
    const auto& cls=VMS_CL(g_classes)[type];
    const auto cp=[&](int pc) {return pure_wait_detail::u2(code,pc);};
    const int operand=cp(begin+5);
    std::string declaring,name,desc;
    if(operand<=0||size_t(operand)>=cls.cp.size()||cls.cp[operand].tag!=9||
       !pacing_resolve_member(cls,operand,declaring,name,desc)||declaring!=cls.name||desc!="Z")return false;
    const auto* field=find_field(type,name,desc);
    if(!field||field->owner!=type||field->is_static||(field->flags&0x0040))return false;
    for(const int pc:{begin+1,service}) {
        const char* expected=pc==service?"serviceRepaints":"repaint";
        if(!frame_wait_member(cls,cp(pc),cls.name.c_str(),expected,"()V")&&
           !frame_wait_member(cls,cp(pc),"javax/microedition/lcdui/Canvas",expected,"()V"))return false;
        if(size_t(pc)>=m.quick.size())return false;
        const auto& site=m.quick[pc];
        if(site.kind!=4||site.vclass!=type)return false;
        const auto* native=method_at((uint32_t(site.va)<<16)|uint32_t(site.vb));
        if(!native||!native->native||(native->flags&0x0028)||native->name!=expected||
           native->desc!="()V"||VMS_CL(g_classes)[native->class_id].name!="javax/microedition/lcdui/Canvas")
            return false;
    }
    return true;
}

static bool published_paint_frame_live(const PublishedPaintFrameScope& s,const JavaThreadContext& ctx,
                                       uint64_t disruptions) {
    const auto& exec=VMS_EXEC(g_exec_ctx);
    const auto& clock=VMS_EXEC(g_game_clock);
    return s.owner==&ctx&&s.canvas==exec.active_paint_canvas&&s.canvas==VMS_RS(g_current)&&
        s.canvas==VMS_RS(g_shown)&&s.cap==VMS_EXEC(g_speed_cap)&&s.cap==VMS_EXEC(g_game_clock_mode)&&
        s.request&&s.request==VMS_DIAG(g_p1).start_id&&
        disruptions!=UINT64_MAX&&disruptions==exec.sync_wait_paint_disruptions&&
        clock.initialized&&!clock.paused&&clock.scale==1.0&&!g_timer_clock_owner&&
        !r4::state.active&&!VMS_EXEC(g_yield)&&!VMS_EXEC(g_thrown)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_lifecycle_busy)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!VMS_EXEC(g_midlet_resume)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        !exec.event_callback_owner&&!ctx.unhandled&&!ctx.interrupt_exception&&
        !thread_interrupted(ctx.ref)&&!ctx.timer.queue_wait&&!ctx.owned_clock_wait.active&&
        !ctx.auto_fps.grouped_update()&&VMS_EXEC(g_serial_calls).empty();
}

static bool published_paint_frame_arm(const Frame& fr,const PublishedClock60Proof& proof,
        JavaThreadContext& ctx,int monitor) {
    auto* s=VMS_EXEC(g_exec_ctx).published_paint_frame;
    if(!s||s->method!=fr.method||proof.kind!=PublishedClock60Proof::PaintFields)return false;
    if(s->compare_pc>=0)return s->armed;
    if(!published_paint_frame_live(*s,ctx,s->disruptions)||p7_pending_ends())return false;
    const auto& parent=ctx.frames.back();
    if(!local_repaint_yield_owner(ctx,parent,s->canvas)||!published_paint_run_service(parent,s->canvas))return false;
    const auto& main=VMS_EXEC(g_main_thread);
    if(main.executing||!main.frames.empty()||main.state==ThreadState::Blocked)return false;
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&ctx&&peer.state!=ThreadState::Terminated)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))
        if(lock.second.owner==&ctx&&lock.second.depth>0&&lock.first!=monitor)return false;
    const auto& object=VMS_HEAP(g_heap)[s->canvas];
    const auto& cls=VMS_CL(g_classes)[object.cls];
    for(const auto slot:{proof.written,proof.anchor}) {
        if(slot.owner!=object.cls||std::none_of(cls.fields.begin(),cls.fields.end(),[&](const Field& f){
            return f.slot==slot.index&&!f.is_static&&!(f.flags&0x0010);
        }))return false;
    }
    const auto& clock=VMS_EXEC(g_game_clock);
    int64_t deadline=0;
    if(!published_paint_deadline(fr,proof,object,clock.value_us(paint_clock_us())/1000,deadline))return false;
    const auto prior_anchor=object.fields[proof.anchor.index].l;
    if(deadline-prior_anchor!=70)return false;
    s->anchor=prior_anchor;s->deadline=deadline;
    s->compare_pc=fr.op_pc+19;s->anchor_slot=proof.anchor.index;s->sample_slot=proof.written.index;
    const auto& credit=ctx.published_paint_credit;
    const auto& p1=VMS_DIAG(g_p1);
    const int64_t next=VMS_EXEC(g_speed_next_us),last=VMS_EXEC(g_speed_last_paint_us);
    s->armed=credit.method==fr.method&&credit.cap==s->cap&&credit.draw&&credit.request<s->request&&
        credit.canvas==resource_key_of(s->canvas)&&p1.draw_canvas==credit.canvas&&
        credit.draw==p1.draw_id&&credit.draw==p1.present_draw_id&&credit.request==p1.completed_id&&
        credit.request==p1.present_id&&credit.anchor==s->anchor&&credit.draws==ctx.owned_draws&&
        VMS_EXEC(g_speed_budget_owner)==&ctx&&last>0&&next>last&&ctx.frame_due_us==next&&
        s->started_us>=speed_paint_wait_deadline(speed_period_us(),next,last);
    return s->armed;
}

// Certify a linear setup, a real Graphics callback, a local elapsed-time
// yield loop, and one exit into the original paint bookkeeping.
static bool local_paint_tail_shape(const Method& m) {
    const auto& code=m.code;
    if(code.size()!=53||m.max_locals<4||(m.flags&0x0028)||!m.handlers.empty())return false;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const auto cp=[&](int pc){return pure_wait_detail::u2(code,pc);};
    const auto target=[&](int pc){return pc+pure_wait_detail::s2(code,pc);};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    std::string drawing_owner,drawing_name,drawing_desc;
    return code[0]==0x2b&&code[1]==0xb2&&code[4]==0xb6&&
        call(4,"javax/microedition/lcdui/Graphics","setFont","(Ljavax/microedition/lcdui/Font;)V")&&
        code[7]==0xb8&&code[10]==0xb8&&call(10,"java/lang/System","currentTimeMillis","()J")&&
        code[13]==0x41&&code[14]==0x2a&&code[15]==0x2b&&code[16]==0xb7&&
        pacing_resolve_member(cls,cp(16),drawing_owner,drawing_name,drawing_desc)&&
        drawing_owner==cls.name&&drawing_desc=="(Ljavax/microedition/lcdui/Graphics;)V"&&
        code[19]==0xa7&&target(19)==25&&code[22]==0xb8&&call(22,"java/lang/Thread","yield","()V")&&
        code[25]==0xb8&&cp(25)==cp(10)&&code[28]==0x20&&code[29]==0x65&&code[30]==0x14&&
        size_t(cp(30))<cls.cp.size()&&cls.cp[cp(30)].tag==5&&cls.cp[cp(30)].l==50&&
        code[33]==0x94&&code[34]==0x9b&&target(34)==22&&
        code[37]==0xb2&&code[40]==0xb3&&code[43]==0xb2&&code[46]==0x99&&target(46)==52&&
        code[49]==0xb8&&code[52]==0xb1;
}

static bool local_paint_tail_driver(const Frame& parent,int canvas) {
    const auto& m=*parent.method;
    const auto& code=m.code;
    const int service=parent.op_pc,begin=service-4,after=service+3;
    const int type=VMS_HEAP(g_heap)[canvas].cls;
    if(begin<1||after+6>int(code.size())||parent.pc!=after||m.class_id!=type||
       m.name!="run"||m.desc!="()V"||(m.flags&0x0028)||parent.sync_acquired||
       !m.handlers.empty()||!parent.stack.empty()||parent.locals.empty()||
       parent.locals[0].is_long||parent.locals[0].ref!=canvas||code[begin-1]!=0x2a||
       code[begin]!=0xb6||code[service-1]!=0x2a||code[service]!=0xb6||
       code[after]!=0xb2||code[after+3]!=0x99||
       after+3+pure_wait_detail::s2(code,after+3)!=begin-1||
       size_t(begin)>=m.quick.size())return false;
    const auto& site=m.quick[begin];
    if(site.kind!=4||site.vclass!=type)return false;
    const auto* repaint=method_at((uint32_t(site.va)<<16)|uint32_t(site.vb));
    return repaint&&repaint->native&&!(repaint->flags&0x0028)&&repaint->name=="repaint"&&
        repaint->desc=="()V"&&VMS_CL(g_classes)[repaint->class_id].name=="javax/microedition/lcdui/Canvas";
}

static bool local_paint_original_native(const Method& m,int pc,const char* cls,const char* name,
                                       const char* desc) {
    if(size_t(pc)>=m.quick.size()||m.quick[pc].kind!=3)return false;
    const auto& site=m.quick[pc];
    const auto* native=method_at((uint32_t(site.a)<<16)|uint32_t(site.b));
    return native&&native->native&&(native->flags&0x0028)==0x0008&&native->name==name&&
        native->desc==desc&&VMS_CL(g_classes)[native->class_id].name==cls;
}

static bool local_paint_tail_live(const PublishedPaintFrameScope& s,const JavaThreadContext& ctx) {
    if(s.cap!=60||!published_paint_frame_live(s,ctx,s.local_disruptions)||startup_live()||
       VMS_EXEC(g_running_thread)!=&ctx||!ctx.executing||ctx.state!=ThreadState::Runnable||
       VMS_EXEC(g_pump_depth)!=1||VMS_EXEC(g_speed_budget_owner)!=&ctx||
       VMS_DIAG(g_p1_profile).active||!VMS_EXEC(g_exec_ctx).startup.inputs.empty()||
       ctx.frames.empty()||!local_repaint_yield_owner(ctx,ctx.frames.back(),s.canvas)||
       p7_pending_ends())return false;
    const auto& main=VMS_EXEC(g_main_thread);
    if(main.executing||!main.frames.empty()||main.state==ThreadState::Blocked)return false;
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&ctx&&peer.state!=ThreadState::Terminated)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))
        if(lock.second.owner||lock.second.depth||!lock.second.waiters.empty())return false;
    return true;
}

static int64_t local_paint_tail_compare(PublishedPaintFrameScope& s,const Frame& fr,
                                       const Value& elapsed,const Value& limit) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(s.local_rejected||!stack||stack->size()!=1||&stack->back()!=&fr||
       VMS_RS(g_paint_depth)!=1||VMS_EXEC(g_run_depth)!=2||!fr.entry_checked||fr.sync_acquired)return as_long(elapsed);
    if(!s.local_tail) {
        s.local_tail=local_paint_tail_shape(*fr.method);
        s.local_rejected=!s.local_tail;
    }
    if(!s.local_tail)return as_long(elapsed);
    auto& ctx=current_context();
    const auto& p1=VMS_DIAG(g_p1);
    const uint64_t disruptions=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions;
    const auto& anchor=fr.locals[2];
    const bool first=!s.local_sampled;
    // The exact backedge reaches this comparison through one native yield.
    // Its native entry and suspend boundary each advance the disruption counter.
    if(disruptions==UINT64_MAX||!elapsed.is_long||elapsed.ref||elapsed.l<0||
       !limit.is_long||limit.ref||limit.l!=50||!anchor.is_long||anchor.ref||anchor.l<0||
       (first?disruptions!=s.disruptions:
        (disruptions<s.local_disruptions||disruptions-s.local_disruptions!=2||
         anchor.l!=s.local_anchor||elapsed.l<s.local_elapsed))) {
        s.local_rejected=true;
        return as_long(elapsed);
    }
    s.local_sampled=true;s.local_disruptions=disruptions;
    s.local_anchor=anchor.l;s.local_elapsed=elapsed.l;
    // Revalidate the working state after the real native yield.
    if((first||elapsed.l<50)&&(!local_paint_tail_live(s,ctx)||!published_service_paint(fr,ctx)||
       !local_paint_tail_driver(ctx.frames.back(),s.canvas)||
       !local_paint_original_native(*fr.method,10,"java/lang/System","currentTimeMillis","()J")||
       !local_paint_original_native(*fr.method,25,"java/lang/System","currentTimeMillis","()J")||
       (!first&&!local_paint_original_native(*fr.method,22,"java/lang/Thread","yield","()V")))) {
        s.local_rejected=true;
        return as_long(elapsed);
    }
    if(first||elapsed.l>=50)return as_long(elapsed);

    const auto& credit=ctx.local_paint_tail_credit;
    const int64_t last=VMS_EXEC(g_speed_last_paint_us),next=VMS_EXEC(g_speed_next_us);
    if(credit.method!=fr.method||credit.cap!=s.cap||credit.draws!=s.draws||
       !credit.draw||credit.draw!=p1.draw_id||credit.draw!=p1.present_draw_id||
       credit.request!=p1.completed_id||credit.request!=p1.completed_first_id||
       credit.request!=p1.present_id||credit.request!=p1.presented_first_id||
       s.request<=credit.request||p1.started_first_id!=s.request||p1.request_id!=s.request||
       !(credit.canvas==resource_key_of(s.canvas))||!(p1.draw_canvas==credit.canvas)||
       last<=0||next<=last||ctx.frame_due_us!=next||credit.anchor!=last||
       s.started_us<speed_paint_wait_deadline(speed_period_us(),next,last)||
       s.started_us-last>100000)return as_long(elapsed);
    ctx.local_paint_tail_credit={};
    if(wait_trace_on&&ctx.owned_draws%60==0)
        log_line("LOCAL_PAINT_TAIL_PACE cap=60 cmp_bci=33 shortened_ms="+std::to_string(50-elapsed.l));
    return limit.l;
}

static void local_paint_tail_end(const PublishedPaintFrameScope& s,bool faulted) {
    auto& owner=*s.owner;
    owner.local_paint_tail_credit={};
    const auto& p1=VMS_DIAG(g_p1);
    if(faulted||!s.local_sampled||s.local_rejected||s.cap!=60||s.cap!=VMS_EXEC(g_speed_cap)||
       s.cap!=VMS_EXEC(g_game_clock_mode)||!p1.draw_id||s.local_disruptions==UINT64_MAX||
       s.local_disruptions!=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.request!=p1.completed_id||
       s.request!=p1.completed_first_id||s.request!=p1.request_id||
       owner.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_frames)!=s.budget+1||
       VMS_EXEC(g_speed_budget_owner)!=&owner||VMS_EXEC(g_speed_last_paint_us)!=s.started_us||
       !(p1.draw_canvas==resource_key_of(s.canvas)))return;
    owner.local_paint_tail_credit={s.method,p1.draw_canvas,p1.draw_id,s.request,owner.owned_draws,s.started_us,s.cap};
}

static int64_t published_paint_compare(const Frame& fr,int pc,const Value& a,const Value& b) {
    auto* s=VMS_EXEC(g_exec_ctx).published_paint_frame;
    if(!s||s->method!=fr.method)return as_long(a);
    if(pc==33&&s->cap==60&&s->compare_pc<0)return local_paint_tail_compare(*s,fr,a,b);
    if(!s->armed||s->compare_pc!=pc)return as_long(a);
    s->armed=false;
    auto& ctx=current_context();
    if(!published_paint_frame_live(*s,ctx,s->disruptions)||!a.is_long||a.ref||!b.is_long||b.ref||
       a.l<s->anchor||a.l>=s->deadline||b.l!=s->deadline)return as_long(a);
    const auto& fields=VMS_HEAP(g_heap)[s->canvas].fields;
    const auto& anchor=fields[s->anchor_slot];
    const auto& sample=fields[s->sample_slot];
    if(!anchor.is_long||anchor.ref||anchor.l!=s->anchor||!sample.is_long||sample.ref||sample.l!=a.l)
        return as_long(a);
    ctx.published_paint_credit={};
    if(wait_trace_on&&ctx.owned_draws%60==0)
        log_line("PAINT_FIELD_FRAME_PACE cap="+std::to_string(s->cap)+" cmp_bci="+std::to_string(pc)+
            " shortened_ms="+std::to_string(b.l-a.l));
    return b.l;
}

static void published_paint_frame_end(const PublishedPaintFrameScope& s,bool faulted) {
    if(!s.owner)return;
    if(s.cap==60)local_paint_tail_end(s,faulted);
    auto& owner=*s.owner;
    owner.published_paint_credit={};
    const auto& p1=VMS_DIAG(g_p1);
    if(faulted||s.compare_pc<0||s.armed||s.cap!=VMS_EXEC(g_speed_cap)||!p1.draw_id||
       s.disruptions!=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions||
       s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.request!=p1.completed_id||
       owner.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_frames)!=s.budget+1||
       VMS_EXEC(g_speed_budget_owner)!=&owner||VMS_EXEC(g_speed_last_paint_us)!=s.started_us||
       !(p1.draw_canvas==resource_key_of(s.canvas)))return;
    const auto& stamp=VMS_HEAP(g_heap)[s.canvas].fields[s.anchor_slot];
    // The original second clock may publish the same millisecond.
    if(stamp.is_long&&!stamp.ref&&stamp.l>=s.anchor)
        owner.published_paint_credit={s.method,p1.draw_canvas,p1.draw_id,s.request,owner.owned_draws,stamp.l,s.cap};
}
