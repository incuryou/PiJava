// These loops synchronously complete a visible repaint before computing the
// original Java remainder. The fallback, menu and wrapper sleeps still execute.
static LongFrameSleepPattern sync_remainder_pattern(const Method& method) {
    constexpr int cp=-1;
    const bool wrapped=method.code.size()==499;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto operand=[&](int at,int op){return frame_wait_operand(method,at,op);};
    const auto member=[&](int at,int op,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,operand(at,op),owner,name,desc);
    };
    const auto normal=[&](int pc){return member(pc,0xb8,"java/lang/System","currentTimeMillis","()J");};
    LongFrameSleepPattern p;
    if(!wrapped) {
        if(method.flags!=0x0011||method.code.size()!=108||method.handlers.size()!=1||
           !frame_wait_bytes(method,10,{0xb2,cp,cp,0x99,0,81,0x2a,0x59,0x4c,0xb6,cp,cp,0x2b,0xb6,cp,cp,
               0x2a,0x14,cp,cp,0xb8,cp,cp,0x2a,0xb4,cp,cp,0x65,0x65,0xb5,cp,cp,0x2a,0xb4,cp,cp,
               0x09,0x94,0x9d,0,10,0x2a,0x14,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0xb8,cp,cp,
               0x2a,0xb8,cp,cp,0xb5,cp,cp,0xa7,0,8,0x59,0x4c,0xb6,cp,cp,0xb2,cp,cp,0x04,0xa0,0xff,0xb6}))return {};
        const auto& h=method.handlers.front();
        const int fixed=operand(27,0x14),floor=operand(52,0x14);
        if(h.start!=16||h.end!=72||h.pc!=75||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
           fixed<=0||size_t(fixed)>=cls.cp.size()||cls.cp[fixed].tag!=5||cls.cp[fixed].l!=139||
           floor<=0||size_t(floor)>=cls.cp.size()||cls.cp[floor].tag!=5||cls.cp[floor].l!=20||
           !normal(30)||!normal(66)||!member(62,0xb8,"java/lang/Thread","sleep","(J)V")||
           operand(34,0xb4)!=operand(69,0xb5)||operand(39,0xb5)!=operand(43,0xb4)||
           operand(39,0xb5)!=operand(55,0xb5)||operand(39,0xb5)!=operand(59,0xb4))return {};
        p.kind=12;p.repaint_pc=19;p.service_pc=23;p.sleep_pc=62;p.period_ms=139;
        p.anchor_field=operand(34,0xb4);p.sample_field=operand(59,0xb4);
        p.guard_field=operand(10,0xb2);
        const auto* key=find_method(method.class_id,"keyReleased","(I)V",false);
        if(!key||key->class_id!=method.class_id||key->native||
           !frame_wait_bytes(*key,64,{0x2a,0xb4,cp,cp,0x05,0xa0,0,66,
               0x2a,0xb4,cp,cp,0x99,0,12,0x2a,0xb4,cp,cp,0x10,100,0xa0,0,50,
               0x2a,0xb4,cp,cp,0x9a,0,43})||
           frame_wait_operand(*key,73,0xb4)!=frame_wait_operand(*key,80,0xb4))return {};
        const auto* scene=wrapped_wait_field(cls,method.class_id,frame_wait_operand(*key,65,0xb4),"I",false,true);
        const auto* subscene=wrapped_wait_field(cls,method.class_id,frame_wait_operand(*key,73,0xb4),"I",false,true);
        const auto* overlay=wrapped_wait_field(cls,method.class_id,frame_wait_operand(*key,89,0xb4),"Z",false,true);
        if(!scene||!subscene||scene==subscene||!overlay)return {};
        p.scene_slot=scene->slot;p.option_slot=subscene->slot;p.pause_slot=overlay->slot;
    } else {
        if(method.flags!=1||method.handlers.size()!=4||
           !frame_wait_bytes(method,80,{0x2a,0xb8,cp,cp,0xb5,cp,cp})||
           !frame_wait_bytes(method,168,{0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb2,cp,cp,0xb6,cp,cp,
               0xb2,cp,cp,0x08,0xa0,0,0xef,0xb2,cp,cp,0x06,0x9f,0,0xe8})||
           !frame_wait_bytes(method,466,{0x2a,0xb4,cp,cp,0x09,0x94,0x9e,0,13,0x2a,0xb4,cp,cp,
               0xb8,cp,cp,0xa7,0,6,0xb8,cp,cp,0xa7,0xfe,0x4e}))return {};
        const auto& lock=method.handlers[1];const auto& cleanup=method.handlers[2];const auto& outer=method.handlers[3];
        if(lock.start!=102||lock.end!=156||lock.pc!=159||lock.catch_cp||
           cleanup.start!=159||cleanup.end!=162||cleanup.pc!=159||cleanup.catch_cp||
           outer.start!=98||outer.end!=488||outer.pc!=491||!frame_wait_catch_is(cls,outer.catch_cp,"java/lang/Exception")||
           !normal(81)||operand(177,0xb2)!=operand(183,0xb2)||operand(467,0xb4)!=operand(476,0xb4)||
           !member(485,0xb8,"java/lang/Thread","yield","()V"))return {};
        const int anchor=operand(84,0xb5),remainder=operand(467,0xb4),difficulty=operand(275,0xb2);
        for(const int begin:{271,372,399,442}) {
            if(!frame_wait_bytes(method,begin,{0x2a,0x11,0,cp,0xb2,cp,cp,0x10,20,0x68,0x64,0x85,
                0xb8,cp,cp,0x2a,0xb4,cp,cp,0x65,0x65,0xb5,cp,cp})||
               operand(begin+4,0xb2)!=difficulty||!normal(begin+12)||
               operand(begin+16,0xb4)!=anchor||operand(begin+21,0xb5)!=remainder)return {};
        }
        const auto* wrapper=wrapped_wait_method(cls,operand(479,0xb8),nullptr,"(J)V",false);
        if(!wrapper||wrapper->native||wrapper->class_id!=method.class_id||wrapper->flags!=9||
           wrapper->code.size()!=9||wrapper->handlers.size()!=1||
           !frame_wait_bytes(*wrapper,0,{0x1e,0xb8,cp,cp,0xa7,0,4,0x4d,0xb1})||
           !frame_wait_member(cls,frame_wait_operand(*wrapper,1,0xb8),"java/lang/Thread","sleep","(J)V"))return {};
        const auto& h=wrapper->handlers.front();
        if(h.start!=0||h.end!=4||h.pc!=7||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException"))return {};
        p.kind=11;p.repaint_pc=169;p.service_pc=173;p.sleep_pc=479;p.period_ms=200;
        p.anchor_field=anchor;p.sample_field=remainder;p.period_field=difficulty;
        p.guard_field=operand(183,0xb2);p.exit_field=operand(190,0xb2);p.sleep_wrapper=wrapper;
    }
    if(p.anchor_field==p.sample_field||!wrapped_wait_field(cls,method.class_id,p.anchor_field,"J",false,true)||
       !wrapped_wait_field(cls,method.class_id,p.sample_field,"J",false,true)||
       !wrapped_wait_canvas_call(cls,operand(p.repaint_pc,0xb6),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,operand(p.service_pc,0xb6),"serviceRepaints","()V"))return {};
    return p;
}

static bool sync_remainder_scene(const Frame& fr,const LongFrameSleepPattern& p) {
    int64_t active=0,subscene=0;
    const auto* runnable=fr.method;
    const auto& heap=VMS_HEAP(g_heap);
    const int canvas=fr.locals[0].ref;
    if(!runnable||canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls!=runnable->class_id)return false;
    if(p.sleep_wrapper)
        return frame_wait_static_int(fr,p.guard_field,active)&&active==5&&
            frame_wait_static_int(fr,p.exit_field,subscene)&&subscene!=3;
    const auto& fields=heap[canvas].fields;
    if(p.scene_slot<0||p.option_slot<0||p.pause_slot<0||
       size_t(std::max({p.scene_slot,p.option_slot,p.pause_slot}))>=fields.size())return false;
    const auto& screen=fields[p.scene_slot];
    const auto& local=fields[p.option_slot];
    const auto& overlay=fields[p.pause_slot];
    return frame_wait_static_int(fr,p.guard_field,active,"Z")&&active==1&&
        !screen.is_long&&!screen.ref&&screen.i==2&&
        !local.is_long&&!local.ref&&(local.i==0||local.i==100)&&
        !overlay.is_long&&!overlay.ref&&overlay.i==0;
}

static bool sync_remainder_operands(const Frame& fr,const LongFrameSleepState& s,int64_t requested) {
    const auto& p=s.pattern;
    int64_t anchor=0,value=0,difficulty=0;
    if(requested<=20||requested>p.period_ms||!long_frame_value(fr,p.anchor_field,anchor)||anchor!=s.start_ms||
       !long_frame_value(fr,p.sample_field,value)||value!=requested)return false;
    if(p.sleep_wrapper&&(!frame_wait_static_int(fr,p.period_field,difficulty,"B")||difficulty<0||difficulty>8))return false;
    // The complete expression is evaluated by Java. Verify its field result
    // against the live anchor, allowing for time since the final clock call.
    const int64_t elapsed=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000-anchor;
    if(elapsed<0||elapsed>p.period_ms)return false;
    const int64_t nominal=requested+elapsed+difficulty*20;
    const auto fits=[&](int ms){return nominal>=ms&&nominal<=ms+20;};
    return p.sleep_wrapper?(fits(180)||fits(190)||fits(200)):fits(p.period_ms);
}

static const Field* static_sync_reference(const Method& method,int cp) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    std::string owner,name,desc;
    if(!pacing_resolve_member(cls,cp,owner,name,desc)||desc.size()<3||desc.front()!='L'||desc.back()!=';')return nullptr;
    return wrapped_wait_field(cls,method.class_id,cp,desc.c_str(),true,false);
}

static int static_sync_reference_value(const Frame& fr,int cp) {
    const auto* field=static_sync_reference(*fr.method,cp);
    if(!field)return 0;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    if(cls.init_state!=2||size_t(field->slot)>=cls.statics.size())return 0;
    const auto& value=cls.statics[field->slot];
    return value.is_long?0:value.ref;
}

static const Field* sync_pause_field(const Method& method,int cp) {
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    std::string owner,name,desc;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,desc)||desc!="Z")return nullptr;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    if(loaded==VMS_CL(g_class_index).end())return nullptr;
    const auto* field=find_field(loaded->second,name,desc);
    return field&&field->owner==loaded->second&&field->is_static&&field->slot>=0?field:nullptr;
}

// The cooperative VM is the only reader/writer of these Java statics. This
// guard checks the live pause flag without replacing any volatile Java access.
static bool sync_pause_clear(const Frame& fr,int cp) {
    const auto* field=sync_pause_field(*fr.method,cp);
    if(!field)return false;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    if(cls.init_state!=2||size_t(field->slot)>=cls.statics.size())return false;
    const auto& value=cls.statics[field->slot];
    return !value.is_long&&!value.ref&&value.i==0;
}

static LongFrameSleepPattern wrapped_sync_deadline_pattern(const Method& method) {
    constexpr int cp=-1;
    if(method.flags!=0x0011||method.handlers.size()!=3||
       !frame_wait_bytes(method,4,{0xb2,cp,cp,0x9a,0x12,0x37,0xb2,cp,cp,0x9a,255,247,
           0xb8,cp,cp,0x40,0x14,cp,cp,0x1f,0xb2,cp,cp,0x65,0x94,0x9e,0,18,
           0x14,cp,cp,0x1f,0xb2,cp,cp,0x65,0x65,0xb8,cp,cp,0xa7,255,216,0x1f,0xb3,cp,cp})||
       !frame_wait_bytes(method,54,{0xb2,cp,cp,0x9a,0x02,0xca,0xb2,cp,cp,0x99,0,19,
           0xb2,cp,cp,0x9a,0,13})||
       !frame_wait_bytes(method,4659,{0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0xa7,0xed,0xc9}))return {};
    for(const auto& h:method.handlers)if(h.start<=51||h.end>=4659||h.pc<=51||h.pc>=4659)return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto operand=[&](int at){return int(ru16(method.code.data()+at+1));};
    const auto constant=operand(20);
    const auto* helper=wrapped_wait_method(cls,operand(41),nullptr,"(J)V",false);
    if(operand(20)!=operand(32)||operand(24)!=operand(36)||operand(24)!=operand(48)||
       constant<=0||size_t(constant)>=cls.cp.size()||cls.cp[constant].tag!=5||cls.cp[constant].l!=50||
       !static_repaint_deadline_field(method,operand(24))||
       !wrapped_wait_field(cls,method.class_id,operand(4),"Z",true,true)||
       !sync_pause_field(method,operand(10))||
       !wrapped_wait_field(cls,method.class_id,operand(54),"B",true,true)||
       !frame_wait_member(cls,operand(16),"java/lang/System","currentTimeMillis","()J")||
       !wrapped_wait_canvas_call(cls,operand(4660),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,operand(4664),"serviceRepaints","()V")||
       !helper||helper->native||helper->class_id!=method.class_id||helper->flags!=10||
       helper->code.size()!=7||helper->handlers.size()!=1||
       !frame_wait_bytes(*helper,0,{0x1e,0xb8,cp,cp,0xb1,0x57,0xb1})||
       !frame_wait_member(cls,frame_wait_operand(*helper,1,0xb8),"java/lang/Thread","sleep","(J)V"))return {};
    const auto& h=helper->handlers.front();
    if(h.start!=0||h.end!=4||h.pc!=5||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception"))return {};
    LongFrameSleepPattern p;
    p.kind=15;p.repaint_pc=4660;p.service_pc=4664;p.sleep_pc=41;p.sleep_wrapper=helper;p.period_ms=50;
    p.anchor_field=operand(24);p.guard_field=operand(4);p.exit_field=operand(10);p.scene_field=operand(54);
    return p;
}

static LongFrameSleepPattern nested_sync_deadline_pattern(const Method& method) {
    constexpr int cp=-1;
    if(method.flags!=0x0011||method.handlers.size()!=1||
       !frame_wait_bytes(method,5,{0xb8,cp,cp,0x40,0x2a,0xb4,cp,cp,0x99,0,67,0xb8,cp,cp,0x5c,0x42,
           0x1f,0x65,0x5c,0x37,5,0x14,cp,cp,0x94,0x9c,0,22,0x14,cp,cp,0x16,5,0x65,0xb8,cp,cp,
           0xa7,255,223,0x57,0xb8,cp,cp,0xa7,255,216,0x21,0x40,0xb8,cp,cp,0x2a,0xb4,cp,cp,
           0xa6,0,13,0x2a,0xb4,cp,cp,0x16,5,0x88,0xb6,cp,cp,0xb8,cp,cp,0xa7,255,188,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto operand=[&](int at){return int(ru16(method.code.data()+at+1));};
    const auto constant=operand(26);
    const auto& h=method.handlers.front();
    const auto* running=long_frame_field(method,operand(10));
    const auto* controller=long_frame_field(method,operand(65));
    const auto* thread=long_frame_field(method,operand(58));
    const auto* helper=wrapped_wait_method(cls,operand(71),nullptr,"(I)V",true);
    if(operand(5)!=operand(16)||operand(26)!=operand(33)||operand(46)!=operand(74)||
       constant<=0||size_t(constant)>=cls.cp.size()||cls.cp[constant].tag!=5||cls.cp[constant].l!=125||
       !running||running->owner!=method.class_id||running->desc!="Z"||!controller||controller->owner!=method.class_id||
       !thread||thread->owner!=method.class_id||thread->desc!="Ljava/lang/Thread;"||
       h.start!=33||h.end!=42||h.pc!=45||!frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
       !frame_wait_member(cls,operand(5),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,operand(39),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(cls,operand(46),"java/lang/Thread","yield","()V")||
       !frame_wait_member(cls,operand(54),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !helper||helper->native||helper->flags!=0x0011||!helper->handlers.empty()||helper->code.size()!=134||
       controller->desc!="L"+VMS_CL(g_classes)[helper->class_id].name+";"||
       !frame_wait_bytes(*helper,0,{0x2a,0xb4,cp,cp,0x9a,0,4,0xb1})||
       !frame_wait_bytes(*helper,106,{0x2a,0xb4,cp,cp,0xc6,0,23,0x2a,0xb4,cp,cp,0x59,0x4c,0xb4,cp,cp,
           0x9a,0,11,0x2b,0xb6,cp,cp,0x2b,0xb6,cp,cp,0xb1}))return {};
    const auto& holder=VMS_CL(g_classes)[helper->class_id];
    const auto helper_operand=[&](int at){return int(ru16(helper->code.data()+at+1));};
    const auto* gate=long_frame_field(*helper,helper_operand(1));
    const auto* canvas=long_frame_field(*helper,helper_operand(107));
    const auto* hidden=long_frame_field(*helper,helper_operand(119));
    if(!gate||gate->owner!=helper->class_id||gate->desc!="Z"||!canvas||canvas->owner!=helper->class_id||
       !hidden||hidden->desc!="Z"||canvas->desc!="L"+VMS_CL(g_classes)[hidden->owner].name+";"||
       helper_operand(107)!=helper_operand(114)||!wrapped_wait_canvas_call(holder,helper_operand(126),"repaint","()V")||
       !wrapped_wait_canvas_call(holder,helper_operand(130),"serviceRepaints","()V"))return {};
    LongFrameSleepPattern p;
    p.kind=16;p.repaint_pc=71;p.service_pc=130;p.sleep_pc=39;p.period_ms=125;p.start_pc=126;
    p.repaint_helper=helper;p.guard_field=operand(10);p.holder_field=operand(65);p.option_slot=operand(58);
    p.scene_field=helper_operand(107);p.exit_field=helper_operand(1);p.pause_slot=helper_operand(119);
    return p;
}

static LongFrameSleepPattern static_sync_deadline_pattern(const Method& method) {
    if(method.code.size()==4678)return wrapped_sync_deadline_pattern(method);
    if(method.code.size()==81)return nested_sync_deadline_pattern(method);
    constexpr int cp=-1;
    if(method.flags!=1||method.handlers.size()!=7||
       !frame_wait_bytes(method,68,{0xb2,cp,cp,0x9a,0,194})||
       !frame_wait_bytes(method,117,{0xb2,cp,cp,0x9a,0,52,0xb2,cp,cp,0xc6,0,26})||
       !frame_wait_bytes(method,160,{0xb2,cp,cp,0xb6,cp,cp,0xb2,cp,cp,0xb6,cp,cp,
           0xb8,cp,cp,0x5c,0xb3,cp,cp,0xb2,cp,cp,0x65,0xb2,cp,cp,0x85,0x6d,0x88,0x59,
           0xb3,cp,cp,0x9d,0,44,0x04,0xb3,cp,cp,
           0xb8,cp,cp,0xb2,cp,cp,0x65,0x5c,0xb3,cp,cp,0xb2,cp,cp,0x85,0x94,0x9c,0,21,
           0xb2,cp,cp,0x85,0xb2,cp,cp,0x65,0xb8,cp,cp,0xa7,255,226,0x57,0xa7,255,222,
           0xb2,cp,cp,0xb2,cp,cp,0xb2,cp,cp,0x68,0x85,0x61,0xb3,cp,cp,
           0xb2,cp,cp,0xc7,255,69,0x04,0xb3,cp,cp,0xa7,255,62}))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto operand=[&](int at){return int(ru16(method.code.data()+at+1));};
    const auto field=[&](int at,const char* desc){
        return wrapped_wait_field(cls,method.class_id,operand(at),desc,true,true);
    };
    const auto& sleep=method.handlers[5];
    const auto& outer=method.handlers[6];
    if(sleep.start!=219||sleep.end!=230||sleep.pc!=233||outer.start!=68||outer.end!=265||outer.pc!=268||
       !frame_wait_catch_is(cls,sleep.catch_cp,"java/lang/Exception")||
       !frame_wait_catch_is(cls,outer.catch_cp,"java/lang/Exception"))return {};
    for(size_t i=0;i<5;++i)if(method.handlers[i].end>160||method.handlers[i].pc>=160)return {};
    if(operand(160)!=operand(166)||operand(172)!=operand(200)||operand(179)!=operand(203)||
       operand(179)!=operand(237)||operand(179)!=operand(249)||operand(183)!=operand(211)||
       operand(183)!=operand(219)||operand(183)!=operand(243)||operand(208)!=operand(223)||
       operand(190)!=operand(197)||operand(190)!=operand(240)||operand(68)!=operand(259)||
       !field(68,"Z")||!field(117,"Z")||!field(183,"I")||!field(190,"I")||
       !field(176,"J")||!field(179,"J")||!field(208,"J")||
       operand(176)==operand(179)||operand(176)==operand(208)||operand(179)==operand(208)||operand(183)==operand(190)||
       !static_sync_reference(method,operand(160))||!static_sync_reference(method,operand(123))||
       !static_sync_reference(method,operand(252))||
       !wrapped_wait_canvas_call(cls,operand(163),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,operand(169),"serviceRepaints","()V")||
       !frame_wait_member(cls,operand(172),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,operand(227),"java/lang/Thread","sleep","(J)V"))return {};
    LongFrameSleepPattern p;
    p.kind=14;p.repaint_pc=163;p.service_pc=169;p.sleep_pc=227;
    p.anchor_field=operand(179);p.sample_field=operand(208);p.period_field=operand(183);
    p.guard_field=operand(117);p.exit_field=operand(68);p.holder_field=operand(160);
    p.scene_field=operand(123);p.option_slot=operand(252);p.start_pc=operand(176);
    return p;
}

static bool static_sync_deadline_entry(const Frame& fr,const LongFrameSleepPattern& p,int canvas) {
    if(p.repaint_helper)return canvas>0&&size_t(canvas)<VMS_HEAP(g_heap).size()&&!fr.locals.empty();
    if(!p.holder_field)return !fr.locals.empty()&&fr.locals[0].ref==canvas;
    if(canvas<=0||fr.locals.empty()||fr.sync_acquired||fr.init_class>=0||
       !fr.locals[0].ref||fr.locals[0].ref!=VMS_EXEC(g_midlet)||
       size_t(fr.locals[0].ref)>=VMS_HEAP(g_heap).size()||size_t(canvas)>=VMS_HEAP(g_heap).size()||
       static_sync_reference_value(fr,p.holder_field)!=canvas)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const int cid=heap[canvas].cls;
    return heap[fr.locals[0].ref].cls==fr.method->class_id&&cid>=0&&
        frame_wait_canvas_native(cid,"repaint","()V","javax/microedition/lcdui/Canvas")&&
        frame_wait_canvas_native(cid,"serviceRepaints","()V","javax/microedition/lcdui/Canvas");
}

static Value nested_sync_value(const Method& method,int cp,int receiver) {
    const auto* field=long_frame_field(method,cp);
    const auto& heap=VMS_HEAP(g_heap);
    if(!field||receiver<=0||size_t(receiver)>=heap.size()||heap[receiver].cls<0||
       !class_assignable(heap[receiver].cls,field->owner)||
       field->slot<0||size_t(field->slot)>=heap[receiver].fields.size())return {};
    return heap[receiver].fields[field->slot];
}

static int sync_deadline_scene_ref(const Frame& fr,const LongFrameSleepPattern& p) {
    if(p.repaint_helper)return nested_sync_value(*fr.method,p.holder_field,fr.locals[0].ref).ref;
    return p.holder_field?static_sync_reference_value(fr,p.scene_field):0;
}

static bool static_sync_worker(JavaThreadContext& t,const Frame& fr,const LongFrameSleepPattern& p,int canvas) {
    if(!static_sync_deadline_entry(fr,p,canvas)||t.ref<=0||size_t(t.ref)>=VMS_HEAP(g_heap).size()||
       (t.frames.size()!=2&&(!p.repaint_helper||t.frames.size()!=3))||&t.frames[1]!=&fr||
       t.interrupt_exception||thread_interrupted(t.ref))return false;
    if(p.repaint_helper) {
        const auto& helper=*static_cast<const Method*>(p.repaint_helper);
        const int runner=fr.locals[0].ref;
        const int receiver=nested_sync_value(*fr.method,p.holder_field,runner).ref;
        if(VMS_HEAP(g_heap)[canvas].cls<0||nested_sync_value(*fr.method,p.option_slot,runner).ref!=t.ref||
           nested_sync_value(*fr.method,p.guard_field,runner).i!=1||
           nested_sync_value(helper,p.scene_field,receiver).ref!=canvas||
           nested_sync_value(helper,p.exit_field,receiver).i!=1||
           nested_sync_value(helper,p.pause_slot,canvas).i!=0||
           !frame_wait_canvas_native(VMS_HEAP(g_heap)[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas")||
           !frame_wait_canvas_native(VMS_HEAP(g_heap)[canvas].cls,"serviceRepaints","()V","javax/microedition/lcdui/Canvas"))return false;
        if(t.frames.size()==3) {
            const auto& leaf=t.frames.back();
            if(leaf.method!=&helper||leaf.locals.size()<2||leaf.locals[0].ref!=receiver||leaf.locals[1].ref!=canvas||
               (leaf.op_pc!=p.start_pc&&leaf.op_pc!=p.service_pc)||leaf.pc!=leaf.op_pc+3||!leaf.stack.empty()||
               fr.pc!=p.repaint_pc+3||fr.op_pc!=p.repaint_pc||!fr.stack.empty())return false;
        }
    }
    const auto& parent=t.frames[0];
    return parent.method&&parent.method->name=="run"&&parent.method->desc=="()V"&&
        VMS_CL(g_classes)[parent.method->class_id].name=="java/lang/Thread"&&
        !parent.locals.empty()&&parent.locals[0].ref==t.ref&&
        thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==fr.locals[0].ref;
}

static bool static_sync_deadline_scene(const Frame& fr,const LongFrameSleepPattern& p) {
    if(p.repaint_helper)return true; // Bound to the live controller and canvas by static_sync_worker.
    int64_t stopped=0,paused=0;
    if(!p.holder_field) {
        int64_t scene=0;
        return frame_wait_static_int(fr,p.scene_field,scene,"B")&&scene==0&&
            frame_wait_static_int(fr,p.guard_field,stopped,"Z")&&stopped==0&&
            sync_pause_clear(fr,p.exit_field);
    }
    const int scene=static_sync_reference_value(fr,p.scene_field);
    return scene>0&&scene==static_sync_reference_value(fr,p.option_slot)&&
        frame_wait_static_int(fr,p.guard_field,paused,"Z")&&paused==0&&
        frame_wait_static_int(fr,p.exit_field,stopped,"Z")&&stopped==0;
}

static bool static_sync_deadline_sample(const Frame& fr,const LongFrameSleepState& s,int64_t requested) {
    const auto& p=s.pattern;
    int64_t anchor=0,period=0,elapsed=0,published=0;
    if(p.repaint_helper) {
        if(fr.locals.size()<7||!fr.locals[1].is_long||fr.locals[1].l!=s.start_ms||
           !fr.locals[3].is_long||!fr.locals[5].is_long||fr.locals[5].l<0||fr.locals[5].l>=s.period_ms||
           s.start_ms>INT64_MAX/1000-s.period_ms||fr.locals[3].l!=s.start_ms+fr.locals[5].l||
           requested!=s.period_ms-fr.locals[5].l)return false;
        const int64_t now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
        return now>=fr.locals[3].l&&now-fr.locals[3].l<=125;
    }
    if(!p.holder_field) {
        if(requested<=0||requested>s.period_ms||s.start_ms>INT64_MAX/1000-s.period_ms||
           !static_repaint_deadline_value(fr,p.anchor_field,anchor)||anchor!=s.start_ms||fr.locals.size()<3||
           !fr.locals[1].is_long||fr.locals[1].l<anchor||fr.locals[1].l-anchor!=s.period_ms-requested)return false;
        const int64_t now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
        return now>=fr.locals[1].l&&now-fr.locals[1].l<=120;
    }
    if(requested<=0||!static_repaint_deadline_value(fr,p.anchor_field,anchor)||anchor!=s.start_ms||
       !frame_wait_static_int(fr,p.period_field,period)||period!=s.period_ms||anchor>INT64_MAX/1000-period||
       !static_repaint_deadline_value(fr,p.sample_field,elapsed)||elapsed<0||elapsed>=period||requested!=period-elapsed||
       !static_repaint_deadline_value(fr,p.start_pc,published)||published<anchor||published-anchor>elapsed)return false;
    const int64_t now=VMS_EXEC(g_game_clock).value_us(paint_clock_us())/1000;
    return now>=anchor+elapsed&&now-anchor-elapsed<=120;
}
