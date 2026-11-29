// The private static sleep ledger carries the requested delay into the next
// iteration. Repay a proven sleep cut in that ledger, keeping the measured
// elapsed time used by the actual game update.
static bool accumulated_sleep_owner(const JavaThreadContext& t,const Frame& frame,int canvas) {
    const auto& heap=VMS_HEAP(g_heap);
    return speed_period_us()==16667&&!r4::state.active&&frame_wait_real_clock()&&
        VMS_EXEC(g_active_stack)==&t.frames&&!t.frames.empty()&&t.frames.size()<=2&&
        &frame==&t.frames.back()&&VMS_EXEC(g_can_suspend)&&
        t.ref&&!t.interrupt_exception&& &t==VMS_EXEC(g_speed_budget_owner)&&!VMS_RS(g_paint_depth)&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&
        !VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&!startup_live()&&
        canvas>0&&size_t(canvas)<heap.size()&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        heap[canvas].cls==frame.method->class_id&&!frame.locals.empty()&&frame.locals[0].ref==canvas;
}

static int accumulated_sleep_slot(const Method& method,int cp,const char* descriptor) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,owner,name,type)||
       owner!=cls.name||type!=descriptor)return -1;
    const auto* field=find_field(method.class_id,name,type);
    return field&&field->owner==method.class_id&&field->is_static&&(field->flags&0x47)==2&&field->slot>=0&&
        size_t(field->slot)<cls.statics.size()?field->slot:-1;
}

static bool accumulated_sleep_private(const Method& run,int difference,int debt) {
    const auto& cls=VMS_CL(g_classes)[run.class_id];
    for(const auto& method:cls.methods) {
        if(&method==&run||method.native)continue;
        for(size_t pc=0;pc<method.code.size();) {
            const int length=jvm_op_length(method.code,pc);
            if(length<=0||size_t(length)>method.code.size()-pc)return false;
            if(length==3&&(method.code[pc]==0xb2||method.code[pc]==0xb3)) {
                const int slot=accumulated_sleep_slot(method,ru16(method.code.data()+pc+1),"J");
                if(slot==difference||slot==debt)return false;
            }
            pc+=length;
        }
    }
    return true;
}

static bool accumulated_sleep_bind(const Method& method,JavaThreadContext::AccumulatedSleep& state) {
    const auto& code=method.code;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    if(code.size()!=215||method.flags!=0x11||method.name!="run"||method.desc!="()V"||
       method.handlers.size()!=1)return false;
    constexpr int16_t prefix[]={
        0xb2,-1,-1,0xb8,-1,-1,0xa6,0,0xd0,0xb2,-1,-1,0xb8,-1,-1,0xb6,-1,-1,0x2a,0xa6,0xff,0xed,
        0xb8,-1,-1,0xb2,-1,-1,0x65,0xb3,-1,-1,0xb8,-1,-1,0xb3,-1,-1,0xb2,-1,-1,0x85,0xb2,-1,-1,
        0x65,0xb3,-1,-1,0xb2,-1,-1,0xb2,-1,-1,0x61,0x5c,0xb3,-1,-1,0x09,0x94,0x9c,0,7,0x09,
        0xb3,-1,-1,0xb2,-1,-1,0x14,-1,-1,0x94,0x9d,0,9,0x14,-1,-1,0xb3,-1,-1,0xb2,-1,-1,
        0xb8,-1,-1,0xa7,0,4,0x57,
    };
    for(size_t i=0;i<sizeof(prefix)/sizeof(prefix[0]);++i)if(prefix[i]>=0&&prefix[i]!=code[i])return false;
    auto cp=[&](int pc){return ru16(code.data()+pc+1);};
    const auto& catch_sleep=method.handlers.front();
    if(catch_sleep.start!=85||catch_sleep.end!=91||catch_sleep.pc!=94||catch_sleep.catch_cp<=0||
       size_t(catch_sleep.catch_cp)>=cls.cp.size()||cls.cp[catch_sleep.catch_cp].tag!=7||
       cp_class(cls,catch_sleep.catch_cp)!="java/lang/Throwable"||
       !frame_wait_member(cls,cp(3),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !frame_wait_member(cls,cp(12),"javax/microedition/lcdui/Display","getDisplay",
                          "(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;")||
       !frame_wait_member(cls,cp(15),"javax/microedition/lcdui/Display","getCurrent",
                          "()Ljavax/microedition/lcdui/Displayable;")||
       !frame_wait_member(cls,cp(22),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,cp(88),"java/lang/Thread","sleep","(J)V")||
       cp(25)!=cp(35)||cp(29)!=cp(42)||cp(22)!=cp(32)||cp(46)!=cp(52)||cp(72)!=cp(79)||
       !cp(72)||size_t(cp(72))>=cls.cp.size()||cls.cp[cp(72)].tag!=5||cls.cp[cp(72)].l!=10||
       code[211]!=0xa7||code[212]!=0xff||code[213]!=0x2d||code[214]!=0xb1)return false;
    for(const int pc:{57,66,69,82,85})if(cp(pc)!=cp(49))return false;
    const int thread=accumulated_sleep_slot(method,cp(0),"Ljava/lang/Thread;");
    const int period=accumulated_sleep_slot(method,cp(38),"I");
    const int anchor=accumulated_sleep_slot(method,cp(25),"J");
    const int elapsed=accumulated_sleep_slot(method,cp(29),"J");
    const int difference=accumulated_sleep_slot(method,cp(46),"J");
    const int debt=accumulated_sleep_slot(method,cp(49),"J");
    const int slots[]={thread,period,anchor,elapsed,difference,debt};
    for(int i=0;i<6;++i) {
        if(slots[i]<0)return false;
        for(int j=0;j<i;++j)if(slots[i]==slots[j])return false;
    }
    // The tail must advance the measured-time consumer and return to the
    // loop entry without reading or writing either of the private ledgers.
    const int callback=cp(193);
    std::string callback_owner,callback_method,callback_descriptor;
    if(code[189]!=0xb2||cp(189)!=cp(29)||code[192]!=0x88||code[193]!=0xb9||!callback||
       size_t(callback)>=cls.cp.size()||cls.cp[callback].tag!=11||
       !pacing_resolve_member(cls,callback,callback_owner,callback_method,callback_descriptor,true)||callback_descriptor!="(I)V"||
       !frame_wait_member(cls,cp(208),"java/lang/Thread","yield","()V")||
       !accumulated_sleep_private(method,difference,debt))return false;
    for(size_t pc=95;pc<code.size();) {
        const int length=jvm_op_length(code,pc);
        if(length<=0||size_t(length)>code.size()-pc)return false;
        const uint8_t op=code[pc];
        if(length==3&&(op==0xb2||op==0xb3)) {
            const int slot=accumulated_sleep_slot(method,cp(int(pc)),"J");
            if(slot==difference||slot==debt)return false;
        }
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            const int target=int(pc)+int16_t(cp(int(pc)));
            if(target<95&&!(pc==211&&target==0))return false;
        } else if((op>=0xa8&&op<=0xab)||op==0xc4||op==0xc8||op==0xc9)return false;
        pc+=length;
    }
    state.method=&method;state.thread=thread;state.period=period;state.elapsed=elapsed;state.debt=debt;
    return true;
}

static void accumulated_sleep_begin(JavaThreadContext& t,const Frame* frame,int64_t requested) {
    auto& state=t.accumulated_sleep;
    state.requested=state.cut=0;
    if(!frame||frame->op_pc!=88||frame->pc!=91||!frame->stack.empty()||requested<10||requested>120||
       !t.frame_due_us||!t.owned_draws||frame->method->code.size()!=215||
       !accumulated_sleep_owner(t,*frame,VMS_RS(g_current)))return;
    if(state.method!=frame->method&&
       (!type_compatible(VMS_RS(g_current),"javax/microedition/lcdui/game/GameCanvas")||
        !accumulated_sleep_bind(*frame->method,state)))return;
    const auto& cls=VMS_CL(g_classes)[frame->method->class_id];
    const auto& period=cls.statics[state.period];
    const auto& debt=cls.statics[state.debt];
    if(cls.init_state!=2||cls.statics[state.thread].ref!=t.ref||period.is_long||period.ref||
       period.i<17||period.i>120||!debt.is_long||debt.l!=requested)return;
    state.canvas=VMS_RS(g_current);
    state.depth=t.frames.size();state.nominal_ms=period.i;
    state.generation=VMS_HEAP(g_heap)[state.canvas].generation;
    state.epoch=resver::g_epoch;state.clock_epoch=VMS_EXEC(g_game_clock).real_us;
    state.disruptions=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions;
    state.started_us=paint_clock_us();state.draw=t.owned_draws;state.requested=requested;
}

static void accumulated_sleep_retimed(JavaThreadContext& t,int64_t requested,int64_t effective) {
    auto& state=t.accumulated_sleep;
    if(state.requested==requested&&effective>0&&effective<requested&&t.sleep_paced&&t.wake_us&&
       t.frame_prep.sleep_method==state.method&&t.frame_prep.sleep_pc==88&&t.frame_prep.sleep_draws==state.draw)
        state.cut=requested-effective;
}

static int64_t accumulated_sleep_subtract(JavaThreadContext& t,const Frame& frame,int64_t a,int64_t b,int64_t result) {
    auto& state=t.accumulated_sleep;
    if(!state.cut||frame.method!=state.method||frame.op_pc!=45)return result;
    const int64_t cut=std::exchange(state.cut,0);
    const auto& cls=VMS_CL(g_classes)[frame.method->class_id];
    const auto& statics=cls.statics;
    if(!accumulated_sleep_owner(t,frame,state.canvas)||t.frames.size()!=state.depth||!frame.stack.empty()||cls.init_state!=2||
       !t.frame_due_us||t.owned_draws!=state.draw+1||state.epoch!=resver::g_epoch||
       state.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       state.disruptions==UINT64_MAX||state.disruptions!=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions||
       paint_clock_us()-state.started_us>120000||VMS_HEAP(g_heap)[state.canvas].generation!=state.generation||
       statics[state.thread].ref!=t.ref||statics[state.period].is_long||a!=statics[state.period].i||a!=state.nominal_ms||
       !statics[state.elapsed].is_long||b!=statics[state.elapsed].l||b<0||b>120||
       !statics[state.debt].is_long||statics[state.debt].l!=state.requested)return result;
    if(wait_trace_on)log_line("ACCUMULATED_SLEEP_DEBT cut_ms="+std::to_string(cut));
    return result-cut;
}
