// A long sleep is eligible only after the matched Java loop's own repaint.
// These layouts carry different period calculations, but all use the same
// completion, cancellation and original-deadline machinery.
static bool regular_sleep_instance_field(const Method& m,int cp,const char* type) {
    const auto* field=long_frame_field(m,cp);
    return field&&field->owner==m.class_id&&field->desc==type&&field->slot>=0;
}

static const Field* regular_inherited_sleep_period(const Method& m,int cp) {
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const auto* period=pacing_loaded_static_long(cls,cp);
    return period&&period->owner==cls.super_id&&!(period->flags&0x0040)?period:nullptr;
}

static const Method* regular_sleep_target(const Method& parent,int pc,const char* signature) {
    std::string owner,name,desc;
    const auto& cls=VMS_CL(g_classes)[parent.class_id];
    if(!pacing_resolve_member(cls,frame_wait_operand(parent,pc,0xb6),owner,name,desc)||
       owner!=cls.name||desc!=signature)return nullptr;
    const auto* target=find_method(parent.class_id,name,desc,false);
    return target&&target->class_id==parent.class_id&&!target->native?target:nullptr;
}

static const Obj* regular_sleep_array(int ref,const char* desc,size_t size) {
    const auto& heap=VMS_HEAP(g_heap);
    if(ref<=0||size_t(ref)>=heap.size())return nullptr;
    const auto& value=heap[ref];
    return value.is_array&&value.array_desc==desc&&value.elems.size()>=size?&value:nullptr;
}

static const Obj* regular_sleep_array_field(const Frame& fr,int cp,const char* desc,size_t size) {
    if(fr.locals.empty())return nullptr;
    const auto& heap=VMS_HEAP(g_heap);
    const int ref=fr.locals[0].ref;
    const auto* field=long_frame_field(*fr.method,cp);
    if(ref<=0||size_t(ref)>=heap.size()||!field||field->slot<0||
       field->owner!=heap[ref].cls||size_t(field->slot)>=heap[ref].fields.size())return nullptr;
    return regular_sleep_array(heap[ref].fields[field->slot].ref,desc,size);
}

static LongFrameSleepPattern regular_repaint_sleep_pattern(const Method& m,int site) {
    constexpr int any=-1;
    if(m.native||m.name!="run"||m.desc!="()V"||(m.flags&0x28))return {};
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    auto match=[&](int pc,std::initializer_list<int> bytes){return frame_wait_bytes(m,pc,bytes);};
    auto cp=[&](int pc){return int(ru16(m.code.data()+pc+1));};
    auto call=[&](int pc,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    auto instance=[&](int pc,const char* type){return regular_sleep_instance_field(m,cp(pc),type);};
    auto literal=[&](int pc,int64_t value){
        const int k=cp(pc);
        return k>0&&size_t(k)<cls.cp.size()&&cls.cp[k].tag==5&&cls.cp[k].l==value;
    };
    auto handler=[&](size_t i,int start,int end,int dest,const char* name){
        if(i>=m.handlers.size())return false;
        const auto& h=m.handlers[i];
        return h.start==start&&h.end==end&&h.pc==dest&&frame_wait_catch_is(cls,h.catch_cp,name);
    };
    const char* system="java/lang/System",*thread="java/lang/Thread";
    LongFrameSleepPattern p;
    switch(m.code.size()) {
    case 62: {
        if(site!=25||m.flags!=1||m.handlers.size()!=1||
           !match(17,{0x2a,0xb8,any,any,0xb5,any,any,0x2a,0xb6,any,any,
               0x11,0,180,0x2a,0xb4,any,any,0x04,0x33,0x10,40,0x68,0x64,
               0xb8,any,any,0x2a,0xb4,any,any,0x65,0x88,0x64,0x85,0xb8,any,any,
               0xa7,255,201,0x4c,0xa7,255,197})||
           !call(18,system,"currentTimeMillis","()J")||cp(18)!=cp(41)||
           !instance(21,"J")||cp(21)!=cp(45)||!instance(32,"[B")||
           !handler(0,17,55,58,"java/lang/Exception"))return {};
        const auto* paint=find_method(m.class_id,"paint","(Ljavax/microedition/lcdui/Graphics;)V",false);
        if(!paint||paint->class_id!=m.class_id||paint->native||paint->code.size()!=604||
           !frame_wait_bytes(*paint,122,{0x2a,0xb4,any,any,0xaa,0,0,0,1,0xd5,255,255,255,238,0,0,0,21})||
           !frame_wait_bytes(*paint,232,{0,0,0,206})||
           !frame_wait_bytes(*paint,332,{0x2a,0xb6,any,any,0xa7,1,3}))return {};
        const auto* room=regular_sleep_target(*paint,333,"()V");
        if(!room||
           !frame_wait_bytes(*room,15,{0x2a,0xb4,any,any,0xaa})||
           !frame_wait_bytes(*room,32,{0,0,2,0xd8})||
           !frame_wait_bytes(*room,760,{0x2a,0xb6,any,any,0x2a,0xb6,any,any,0x03,0x3d})||
           !frame_wait_bytes(*room,841,{0x2a,0xb4,any,any,0x9a,2,0x90,
               0x2a,0xb4,any,any,0x04,0xa0,0,10}))return {};
        const auto* tables=regular_sleep_target(*room,765,"()V");
        if(!tables||
           !frame_wait_bytes(*tables,739,{0x2a,0xb4,any,any,0x1b,0x06,0x68,0x1c,0x60,0x32,0x03,0x2e,
               0x04,0xa0,0,190,0x2a,0xb4,any,any,0x1b,0x06,0x68,0x1c,0x60,0x32,0x03,0x2e,0x04})||
           !frame_wait_bytes(*tables,833,{0x2a,0xb4,any,any,0x1b,0x06,0x68,0x1c,0x60,0x32,0x04,0x5c,
               0x2e,0x04,0x60,0x4f})||
           !frame_wait_bytes(*tables,1302,{0x2a,0xb4,any,any,0x1b,0x06,0x68,0x1c,0x60,0x2e,
               0x9a,0,182}))return {};
        p.guard_field=frame_wait_operand(*paint,123,0xb4);
        p.scene_field=frame_wait_operand(*room,16,0xb4);
        p.exit_field=frame_wait_operand(*room,842,0xb4);
        p.holder_field=frame_wait_operand(*room,849,0xb4);
        p.sample_field=frame_wait_operand(*tables,740,0xb4);
        p.seat_array_field=frame_wait_operand(*tables,756,0xb4);
        p.served_array_field=frame_wait_operand(*tables,1303,0xb4);
        if(!regular_sleep_instance_field(m,p.guard_field,"I")||!regular_sleep_instance_field(m,p.scene_field,"I")||
           !regular_sleep_instance_field(m,p.exit_field,"I")||!regular_sleep_instance_field(m,p.holder_field,"I")||
           !regular_sleep_instance_field(m,p.sample_field,"[[I")||!regular_sleep_instance_field(m,p.seat_array_field,"[[I")||
           !regular_sleep_instance_field(m,p.served_array_field,"[I"))return {};
        p.anchor_field=cp(21);p.period_field=cp(32);p.sleep_pc=52;
        break;
    }
    case 261:
        if(site!=13||m.flags!=0x11||m.handlers.size()!=2||
           !match(5,{0x2a,0xb4,any,any,0x9a,0,75,0x2a,0xb6,any,any,
               0x11,0,200,0x2a,0xb4,any,any,0x10,60,0x68,0x64,0x85,0x40,
               0x2a,0xb4,any,any,0x10,98,0xa0,0,12,0x14,any,any,0xb8,any,any,
               0xa7,0,7,0x1f,0xb8,any,any,0x2a,0xb4,any,any,0x9a,255,206})||
           !instance(6,"Z")||!instance(20,"B")||!instance(30,"B")||!instance(52,"Z")||
           !literal(38,100)||cp(41)!=cp(48)||!handler(1,29,77,80,"java/lang/Exception"))return {};
        p.exit_field=cp(6);p.period_field=cp(20);p.sample_field=cp(30);
        p.guard_field=cp(52);p.sleep_pc=48;
        break;
    case 72:
        if(site!=39||m.flags!=0x11||m.handlers.size()!=1||
           !match(0,{0xb2,any,any,0x99,0,68,0xb8,any,any,0x40})||
           !match(38,{0x2a,0xb6,any,any,0xb8,any,any,0x1f,0x65,0x5c,0x42,0x14,any,any,
               0x94,0x9c,0,15,0x14,any,any,0x21,0x65,0xb8,any,any,0xa7,0,4,0x57,0xa7,255,188,0xb1})||
           !call(6,system,"currentTimeMillis","()J")||cp(6)!=cp(42)||
           !literal(49,130)||cp(49)!=cp(56)||!handler(0,56,64,67,"java/lang/Exception")||
           !wrapped_wait_field(cls,m.class_id,cp(0),"Z",true,false))return {};
        p.guard_field=cp(0);p.period_ms=130;p.sleep_pc=61;
        break;
    case 4188:
        if(site!=4125||m.flags!=0x11||m.handlers.size()!=2||
           !match(4,{0xb8,any,any,0x40,0xb8,any,any,0x4e,0x2d,0xb2,any,any,0xa6,16,75})||
           !match(4124,{0x2a,0xb6,any,any,0xb2,any,any,0x04,0x60,0xb3,any,any,
               0x1f,0xb2,any,any,0x61,0x5c,0x40,0xb8,any,any,0x65,0x5c,0xb3,any,any,
               0xb8,any,any,0xb2,any,any,0x94,0x9e,0,7,0xb8,any,any,0x40,
               0x0a,0xb2,any,any,0xb8,any,any,0xb8,any,any,0xa7,239,189,
               0x59,0x3a,4,0xb6,any,any,0xa7,239,180,0xb1})||
           !call(4,system,"currentTimeMillis","()J")||cp(4)!=cp(4143)||cp(4)!=cp(4161)||
           !call(8,thread,"currentThread","()Ljava/lang/Thread;")||
           !call(4151,"java/lang/Math","abs","(J)J")||!call(4169,"java/lang/Math","max","(JJ)J")||
           cp(4137)!=cp(4154)||cp(4148)!=cp(4166)||cp(4137)==cp(4148)||
           !regular_inherited_sleep_period(m,cp(4137))||!static_repaint_deadline_field(m,cp(4148))||
           !handler(0,19,61,4178,"java/lang/Exception")||!handler(1,64,4175,4178,"java/lang/Exception"))return {};
        p.period_field=cp(4137);p.sample_field=cp(4148);p.sleep_pc=4172;
        break;
    default:return {};
    }
    if(!call(p.sleep_pc,thread,"sleep","(J)V")||
       (site!=4125&&!wrapped_wait_canvas_call(cls,cp(site),"repaint","()V")))return {};
    p.kind=7;p.repaint_pc=site;
    return p;
}

static bool regular_sleep_guard(const Frame& fr,const LongFrameSleepPattern& p) {
    int64_t flag=0,scene=0;
    switch(fr.method->code.size()) {
    case 62: {
        if(!long_frame_value(fr,p.guard_field,scene)||scene!=5||
           !long_frame_value(fr,p.scene_field,flag)||flag||
           !long_frame_value(fr,p.exit_field,flag)||flag||
           !long_frame_value(fr,p.holder_field,flag)||flag)return false;
        const auto* feedback=regular_sleep_array_field(fr,p.sample_field,"[[I",6);
        const auto* seats=regular_sleep_array_field(fr,p.seat_array_field,"[[I",6);
        const auto* served=regular_sleep_array_field(fr,p.served_array_field,"[I",6);
        if(!feedback||!seats||!served)return false;
        // A real delivery sets the icon to beverage index + 4. Guidance
        // uses the same feedback array but lower icon indices. Keep pacing
        // while the served guest remains seated, including after the flash.
        for(size_t i=0;i<6;++i) {
            const auto* reaction=regular_sleep_array(feedback->elems.get(i).ref,"[I",3);
            const auto* seat=regular_sleep_array(seats->elems.get(i).ref,"[I",1);
            if(!reaction||!seat||seat->elems.get(0).i!=1||served->elems.get(i).i!=1)continue;
            const int icon=reaction->elems.get(2).i;
            const int age=reaction->elems.get(1).i;
            if(icon>=4&&icon<=6&&age>=0&&age<=10&&
               (reaction->elems.get(0).i==1||age==10))return true;
        }
        return false;
    }
    case 261:
        return long_frame_value(fr,p.exit_field,flag)&&!flag&&
            long_frame_value(fr,p.guard_field,flag)&&flag==1&&
            long_frame_value(fr,p.sample_field,scene)&&scene!=98;
    case 72: {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto* running=wrapped_wait_field(cls,fr.method->class_id,p.guard_field,"Z",true,false);
        return running&&VMS_CL(g_classes)[running->owner].init_state==2&&
            size_t(running->slot)<VMS_CL(g_classes)[running->owner].statics.size()&&
            VMS_CL(g_classes)[running->owner].statics[running->slot].i==1;
    }
    default:return true;
    }
}

static bool regular_sleep_period(const Frame& fr,const LongFrameSleepPattern& p,int64_t& period) {
    switch(fr.method->code.size()) {
    case 62: {
        const auto* values=regular_sleep_array_field(fr,p.period_field,"[B",2);
        if(!values)return false;
        period=180-40*int8_t(values->elems.get(1).i);
        return true;
    }
    case 261: {
        int64_t mode=0;
        if(!long_frame_value(fr,p.period_field,mode)||mode<-128||mode>127)return false;
        period=200-60*mode;
        return true;
    }
    case 4188: {
        const auto* field=regular_inherited_sleep_period(*fr.method,p.period_field);
        if(!field)return false;
        const auto& cls=VMS_CL(g_classes)[field->owner];
        const auto& sample=cls.statics[field->slot];
        if(cls.init_state!=2||!sample.is_long)return false;
        period=sample.l;
        return true;
    }
    default:period=p.period_ms;return true;
    }
}

static bool regular_sleep_expression(const Frame& fr,const LongFrameSleepState& s) {
    const auto& p=s.pattern;
    int64_t value=0,period=0;
    if(fr.op_pc!=p.sleep_pc||fr.pc!=p.sleep_pc+3||!fr.stack.empty()||
       !regular_sleep_period(fr,p,period)||period!=s.period_ms)return false;
    switch(fr.method->code.size()) {
    case 62:
        if(!long_frame_value(fr,p.anchor_field,value)||value!=s.start_ms||s.requested_ms>s.period_ms)return false;
        if(s.awaiting||s.split_wake_us)return true;
        value=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
        return value>=s.start_ms&&value-s.start_ms>=s.period_ms-s.requested_ms&&
            value-s.start_ms-(s.period_ms-s.requested_ms)<=8;
    case 261:
        return fr.locals.size()>=2&&fr.locals[1].is_long&&fr.locals[1].l==s.requested_ms&&s.requested_ms==s.period_ms;
    case 72:
        return fr.locals.size()>=4&&fr.locals[1].is_long&&fr.locals[1].l==s.start_ms&&fr.locals[3].is_long&&
            fr.locals[3].l>=0&&fr.locals[3].l<s.period_ms&&s.requested_ms==s.period_ms-fr.locals[3].l;
    case 4188: {
        if(!static_repaint_deadline_value(fr,p.sample_field,value)||value!=s.requested_ms||
           fr.locals.size()<4||!fr.locals[1].is_long)return false;
        // The author may carry one scheduled period across an early wake.
        // Java itself rebases when the original remainder exceeds that period.
        const auto anchor=s.start_ms+s.period_ms;
        if(value<=s.period_ms)return fr.locals[1].l==anchor;
        const auto sample=anchor-value;
        return sample>=0&&fr.locals[1].l>=sample&&fr.locals[1].l-sample<=8;
    }
    default:return false;
    }
}

static bool arm_regular_repaint_sleep(JavaThreadContext& t,int canvas,
                                     const std::vector<Frame>& frames,uint64_t request) {
    if(VMS_EXEC(g_speed_cap)!=60||(frames.size()!=2&&frames.size()!=3))return false;
    const auto& runner=frames[1];
    if(!runner.method)return false;
    switch(runner.op_pc) {
    case 13:if(runner.method->code.size()!=261)return false;break;
    case 25:if(runner.method->code.size()!=62)return false;break;
    case 39:if(runner.method->code.size()!=72)return false;break;
    case 4125:if(runner.method->code.size()!=4188)return false;break;
    default:return false;
    }
    if(!long_frame_environment(t)||!frame_wait_real_clock()||startup_live()||g_timer_clock_owner||
       VMS_RS(g_repaint)||canvas<=0||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       t.interrupt_exception||thread_interrupted(t.ref))return false;
    const auto& leaf=frames.back();
    const auto& thread=frames.front();
    const auto& heap=VMS_HEAP(g_heap);
    if(!leaf.method||!thread.method||thread.method->name!="run"||thread.method->desc!="()V"||
       VMS_CL(g_classes)[thread.method->class_id].name!="java/lang/Thread"||thread.locals.empty()||
       thread.locals[0].ref!=t.ref||runner.pc!=runner.op_pc+3||!runner.stack.empty()||
       runner.locals.empty()||runner.locals[0].ref!=canvas||leaf.locals.empty()||leaf.locals[0].ref!=canvas||
       leaf.pc!=leaf.op_pc+3||!leaf.stack.empty()||size_t(canvas)>=heap.size()||heap[canvas].cls!=runner.method->class_id||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return false;
    const bool forwarded=frames.size()==3;
    if(forwarded) {
        if(runner.op_pc!=4125||runner.method->code.size()!=4188||leaf.op_pc!=1||
           leaf.method->code.size()!=5||!leaf.method->handlers.empty()||leaf.method->flags!=0x11||
           !frame_wait_bytes(*leaf.method,0,{0x2a,0xb6,-1,-1,0xb1})||
           !wrapped_wait_canvas_call(VMS_CL(g_classes)[leaf.method->class_id],frame_wait_operand(*leaf.method,1,0xb6),"repaint","()V"))return false;
        const auto& cls=VMS_CL(g_classes)[runner.method->class_id];
        std::string owner,name,desc;
        if(!pacing_resolve_member(cls,frame_wait_operand(*runner.method,runner.op_pc,0xb6),owner,name,desc)||
           owner!=cls.name||desc!="()V"||find_method(heap[canvas].cls,name,desc,true)!=leaf.method)return false;
    } else if(runner.method->code.size()==4188)return false;
    auto& s=t.long_frame_sleep;
    const auto p=s.epoch==resver::g_epoch&&s.method==runner.method&&s.pattern.regular_repaint_sleep()?
        s.pattern:regular_repaint_sleep_pattern(*runner.method,runner.op_pc);
    if(!p.valid()||!regular_sleep_guard(runner,p))return false;
    int64_t period=0,start=0;
    if(!regular_sleep_period(runner,p,period)||period<=120||period>250)return false;
    if(runner.method->code.size()==62) {
        if(!long_frame_value(runner,p.anchor_field,start)||start<0||start>INT64_MAX-500)return false;
    } else if(runner.method->code.size()==72||forwarded) {
        if(runner.locals.size()<2||!runner.locals[1].is_long||runner.locals[1].l<0||
           runner.locals[1].l>INT64_MAX-500)return false;
        start=runner.locals[1].l;
    }
    for(const auto& lock:VMS_EXEC(g_monitors))if(lock.second.owner==&t&&lock.second.depth)return false;
    long_frame_begin(t,runner,p,2);
    s.period_ms=period;s.start_ms=start;s.request=request;
    return true;
}
