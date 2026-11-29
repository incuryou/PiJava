// Check the owning Java thread and a read-only elapsed-time backedge.
// The original clock read, field reads, comparison, and loop still execute.
static bool tight_clock_shape(const Frame& fr,TightFieldClock& proof) {
    const auto& method=*fr.method;
    const auto& code=method.code;
    if(method.native || (method.flags&0x0028) || method.desc!="()V")return false;
    const auto& owner=VMS_CL(g_classes)[method.class_id];
    int p=0;
    auto op=[&](int pc,uint8_t value){return pc>=0&&size_t(pc)<code.size()&&code[pc]==value;};
    auto field=[&](const char* desc,TightFieldClock::FieldSource& source) {
        const bool stat=op(p,0xb2);
        if(!stat) {
            if(!op(p,0x2a))return false;
            ++p;
            if(!op(p,0xb4))return false;
        }
        if(size_t(p+2)>=code.size())return false;
        const int cp=pure_wait_detail::u2(code,p);
        p+=3;
        std::string cls,name,type;
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9||
           !pacing_resolve_member(owner,cp,cls,name,type))return false;
        if(desc ? type!=desc : (!stat || type.size()<3 || type.front()!='L' || type.back()!=';'))
            return false;
        const auto symbol=VMS_CL(g_class_index).find(cls);
        if(symbol==VMS_CL(g_class_index).end())return false;
        const auto* f=find_field(symbol->second,name,type);
        if(!f||f->is_static!=stat||(f->flags&0x0040)||f->owner<0||f->slot<0)return false;
        source={symbol->second,f->owner,f->slot,stat};
        return true;
    };
    auto native_call=[&](uint8_t opcode,const char* cls,const char* name,const char* desc) {
        if(!op(p,opcode)||size_t(p+2)>=code.size())return false;
        const int cp=pure_wait_detail::u2(code,p);
        p+=3;
        std::string actual_cls,actual_name,actual_desc;
        return cp>0&&size_t(cp)<owner.cp.size()&&owner.cp[cp].tag==10&&
            pacing_resolve_member(owner,cp,actual_cls,actual_name,actual_desc)&&
            actual_cls==cls&&actual_name==name&&actual_desc==desc;
    };
    auto current_thread=[&]() {
        return native_call(0xb8,"java/lang/Thread","currentThread","()Ljava/lang/Thread;")&&
            pure_wait_native_static("java/lang/Thread","currentThread","()Ljava/lang/Thread;",nullptr);
    };
    if(op(0,0xb8)) {
        if(!current_thread()||!field("Ljava/lang/Thread;",proof.thread))return false;
    } else if(!field("Ljava/lang/Thread;",proof.thread)||!current_thread())return false;
    if(!op(p,0xa6)||size_t(p+2)>=code.size())return false;
    const int stop=p+pure_wait_detail::s2(code,p);
    if(!op(stop,0xb1))return false;
    p+=3;
    if(p!=fr.op_pc) {
        // The original yield has already executed on this backedge. Never
        // recognize a Java wrapper or run any guest operation during the nap.
        if(p+3!=fr.op_pc||size_t(p+2)>=code.size()||!op(p,0xb8))return false;
        bool wrapped=false;
        if(!pure_wait_yield_identity(owner,pure_wait_detail::u2(code,p),nullptr,&wrapped)||wrapped)return false;
        proof.native_yield_before_clock=true;
    }
    p=fr.op_pc+3;
    if(op(p,0x40)) {
        // The optional display check is read-only only when the MIDP display
        // singleton already exists. Keep the original calls and branch.
        constexpr const char* display="javax/microedition/lcdui/Display";
        constexpr const char* get_display="(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;";
        constexpr const char* get_current="()Ljavax/microedition/lcdui/Displayable;";
        ++p;
        if(!field(nullptr,proof.midlet)||!native_call(0xb8,display,"getDisplay",get_display)||
           !native_call(0xb6,display,"getCurrent",get_current)||!op(p++,0x2a)||
           !op(p,0xa6)||size_t(p+2)>=code.size()||p+pure_wait_detail::s2(code,p)!=0||
           !op(p+3,0x1f))return false;
        const auto type=VMS_CL(g_class_index).find(display);
        if(type==VMS_CL(g_class_index).end()||
           !pure_wait_native_static(display,"getDisplay",get_display,nullptr))return false;
        const auto* current=find_method(type->second,"getCurrent",get_current,false);
        if(!current || current->class_id!=type->second || !current->native || (current->flags&0x0028))return false;
        proof.display_type=type->second;
        p+=4;
    }
    if(!field("J",proof.anchor)||!op(p++,0x65))return false;
    if(op(p,0x14)) {
        if(size_t(p+2)>=code.size())return false;
        const int cp=pure_wait_detail::u2(code,p);
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=5)return false;
        proof.constant_period=owner.cp[cp].l;
        p+=3;
    } else if(!field("I",proof.period)||!op(p++,0x85))return false;
    if(!op(p++,0x94)||!op(p,0x9b)||size_t(p+3)>=code.size()||
       p+pure_wait_detail::s2(code,p)!=0||stop<p+3)return false;
    const int end=p+3;
    for(const auto& h:method.handlers)
        if((h.pc>=0&&h.pc<end)||(h.start<end&&h.end>0))return false;
    return true;
}

static bool tight_clock_value(const Obj& object,const TightFieldClock::FieldSource& source,Value& out) {
    const auto& classes=VMS_CL(g_classes);
    if(source.owner<0 || size_t(source.owner)>=classes.size() || source.slot<0)return false;
    const auto& owner=classes[size_t(source.owner)];
    if(source.is_static) {
        if(owner.init_state!=2 || size_t(source.slot)>=owner.statics.size())return false;
        out=owner.statics[size_t(source.slot)];
    } else {
        if(object.cls<0 || size_t(object.cls)>=classes.size() || object.is_array ||
           !class_assignable(object.cls,source.symbol) || size_t(source.slot)>=object.fields.size())
            return false;
        out=object.fields[size_t(source.slot)];
    }
    return true;
}

static void tight_field_clock_before_read(const Frame& fr,bool worker,int64_t slice_ms) {
    if(!worker || !VMS_EXEC(g_can_suspend) || VMS_EXEC(g_run_depth)!=1 ||
       VMS_EXEC(g_exec_ctx).native_call_depth || VMS_RS(g_paint_depth) ||
       r4::state.active || startup_live() || VMS_EXEC(g_lifecycle_busy) ||
       VMS_EXEC(g_speed_frame_open) || VMS_DIAG(g_p1_profile).active || jit236::active_code_calls() ||
       fr.sync_acquired || fr.init_class>=0 || fr.cooperative_poll.frame_paced ||
       fr.pc!=fr.op_pc+3 || !fr.stack.empty() || fr.locals.empty())return;
    auto& ctx=current_context();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int canvas=VMS_RS(g_current);
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0 || canvas!=VMS_RS(g_shown) || size_t(canvas)>=heap.size() ||
       fr.locals[0].ref!=canvas || ctx.ref<=0 ||
       (!ctx.owned_draws && (fr.op_pc<12 || VMS_RS(g_present_frames)==0)) ||
       ctx.state!=ThreadState::Runnable || VMS_EXEC(g_running_thread)!=&ctx ||
       VMS_EXEC(g_active_stack)!=&ctx.frames || ctx.owned_clock_wait.active ||
       ctx.auto_fps.verified_gate_seen || (ctx.auto_fps.started&&ctx.auto_fps.polls<32) ||
       VMS_EXEC(g_game_clock_mode)!=60 || !clock.initialized || clock.paused ||
       !std::isfinite(clock.scale) || clock.scale<1.0 || clock.scale>8.0 ||
       !VMS_EXEC(g_exec_ctx).startup.inputs.empty())return;

    auto& proof=ctx.tight_field_clock;
    if(proof.method!=fr.method || proof.pc!=fr.op_pc || proof.suite_epoch!=resver::g_epoch) {
        proof={};
        proof.method=fr.method;proof.pc=fr.op_pc;proof.suite_epoch=resver::g_epoch;
        proof.proven=tight_clock_shape(fr,proof);
    }
    if(!proof.proven)return;
    if(proof.native_yield_before_clock &&
       (!fr.entry_checked || fr.locals[0].is_long || ctx.unhandled || ctx.service_repaints_deferred ||
        thread_field(ctx.ref,"target","Ljava/lang/Runnable;").ref!=canvas))return;
    const bool host_presented=proof.native_yield_before_clock&&!ctx.owned_draws;
    if(!ctx.owned_draws&&!host_presented)return;
    const int64_t start=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
    if(start<clock.real_us || start-clock.real_us<500000 || host<=start || host-start<=2000 ||
       slice_ms<=start/1000+2 || (p7audio::g_enabled&&!p7audio::fast_ends_ok()) ||
       cooperative_poll_nap_backoff(proof.fuse,start))return;
    int64_t peer=0;
    if(!pure_wait_quiet(ctx,true,peer,0,nullptr,host_presented))return;
    const auto& object=heap[size_t(canvas)];
    static const std::string canvas_type="javax/microedition/lcdui/Canvas";
    const auto base=VMS_CL(g_class_index).find(canvas_type);
    if(base==VMS_CL(g_class_index).end() || object.cls<0 || object.is_array ||
       size_t(object.cls)>=VMS_CL(g_classes).size() || !class_assignable(object.cls,base->second))return;
    Value thread,anchor;
    if(!tight_clock_value(object,proof.thread,thread) || thread.ref!=ctx.ref ||
       !tight_clock_value(object,proof.anchor,anchor) || !anchor.is_long || anchor.ref ||
       anchor.l<0)return;
    if(proof.display_type>=0) {
        const int display=VMS_RS(g_display),midlet=VMS_EXEC(g_midlet);
        Value arg;
        if(display<=0||size_t(display)>=heap.size()||heap[size_t(display)].is_array||
           heap[size_t(display)].cls!=proof.display_type||midlet<=0||size_t(midlet)>=heap.size()||
           !tight_clock_value(object,proof.midlet,arg)||arg.ref!=midlet)return;
    }
    int64_t period=proof.constant_period;
    if(proof.period.owner>=0) {
        Value actual;
        if(!tight_clock_value(object,proof.period,actual) || actual.is_long || actual.ref)return;
        period=actual.i;
    }
    const int64_t checked=paint_clock_us(),now=clock.value_us(checked)/1000;
    if(checked<start || now<anchor.l || period<=6 || period>120 || now-anchor.l>=period ||
       peer<=1000 || checked-start>=peer-1000 || host<=checked || host-checked<=2000 ||
       slice_ms<=checked/1000+2)return;
    const int64_t awake=int64_t(double(period-(now-anchor.l)-1)*1000/clock.scale)
        -5000-proof.fuse.overrun_ewma_us;
    const int64_t nap=std::min<int64_t>({500,awake,peer-1000-(checked-start),host-checked-2000,
                                        (slice_ms-checked/1000-2)*1000-checked%1000});
    if(nap<50 || checked>INT64_MAX-nap)return;
    const int64_t deadline=checked+nap,before=paint_clock_us();
    if(before<checked || before>=deadline-49 || pure_wait_sleep<true>(ctx,true,deadline,0,host_presented)<=0)return;
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=before)VMS_EXEC(g_poll_wait_us)+=after-before;
    cooperative_poll_nap_feedback(proof.fuse,before,after,deadline-before,after);
    if(after<before || after-before>5000)
        proof.fuse.backoff_until_us=std::max(proof.fuse.backoff_until_us,after+kCooperativePollBackoffBaseUs);
#ifdef J2ME_TIGHT_FIELD_CLOCK_OBSERVER
    J2ME_TIGHT_FIELD_CLOCK_OBSERVER(deadline-before,after-before);
#endif
}
