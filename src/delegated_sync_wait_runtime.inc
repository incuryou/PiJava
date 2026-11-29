// Bind a synchronous Canvas helper to its runner's original monitor timeout.
static const Field* delegated_sync_wait_field(const Class& cls,int cid,int cp,const char* desc) {
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
    const auto* field=find_field(cid,name,type);
    return field&&field->owner==cid&&!field->is_static&&field->slot>=0&&!(field->flags&0x0040)?field:nullptr;
}

static bool delegated_sync_wait_calls(const Method& draw,int cid,int repaint_pc,int service_pc,bool clipped) {
    const auto& cls=VMS_CL(g_classes)[draw.class_id];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(clipped) {
        const auto* clip=wrapped_wait_method(cls,frame_wait_operand(draw,repaint_pc,0xb6),"repaint","(IIII)V",true);
        if(!clip||clip->native||(clip->flags&0x0028)||VMS_CL(g_classes)[clip->class_id].name!=canvas||
           find_method(cid,"repaint","(IIII)V",true)!=clip)return false;
    } else if(!wrapped_wait_canvas_call(cls,frame_wait_operand(draw,repaint_pc,0xb6),"repaint","()V"))return false;
    return frame_wait_canvas_native(cid,"repaint","()V",canvas)&&
        wrapped_wait_canvas_call(cls,frame_wait_operand(draw,service_pc,0xb6),"serviceRepaints","()V")&&
        frame_wait_canvas_native(cid,"serviceRepaints","()V",canvas);
}

static int64_t delegated_sync_wait_timeout(const Class& cls,int period) {
    if(period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5)return 0;
    const auto ms=cls.cp[period].l;
    return ms>=17&&ms<=120?ms:0;
}

static FrameWaitPattern delegated_sync_wait_bind_public(const Method& loop,const Method& draw,int cid) {
    const auto& cls=VMS_CL(g_classes)[cid];
    if(loop.flags!=0x0001||
       loop.code.size()!=103||loop.handlers.size()!=3||draw.desc!="()V"||draw.flags!=0x0001||
       draw.code.size()!=60||!draw.handlers.empty()||
       !frame_wait_bytes(loop,0,{
           0x2a,0xb4,-1,-1,0xc6,0,90,0xb8,-1,-1,0x40,0xb2,-1,-1,0x9e,0,11,
           0xb2,-1,-1,0x04,0x64,0xb3,-1,-1,0x2a,0xb4,-1,-1,0xc6,0,10,
           0x2a,0xb4,-1,-1,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb8,-1,-1,0x1f,0x65,0x42,
           0x21,0x14,-1,-1,0x94,0x9c,0,34,0x2a,0x59,0x3a,5,0xc2,0x2a,0x14,-1,-1,
           0x21,0x65,0xb6,-1,-1,0x19,5,0xc3,0xa7,0,11,0x3a,6,0x19,5,0xc3,0x19,6,0xbf,
           0xa7,0,6,0xb8,-1,-1,0xa7,0xff,0xa5,0xa7,0,8,0x4c,0x2b,0xb8,-1,-1,0xb1})||
       !frame_wait_bytes(draw,0,{
           0x2a,0xb4,-1,-1,0xc7,0,4,0xb1,0x2a,0x03,0x03,0x11,0,240,0x11,1,64,
           0xb6,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb4,-1,-1,0x99,0,31,0xb2,-1,-1,
           0x99,0,14,0x03,0xb3,-1,-1,0x2a,0xb4,-1,-1,0xb6,-1,-1,0x2a,0xb6,-1,-1,
           0x2a,0xb4,-1,-1,0xb6,-1,-1,0xb1}))return {};
    const auto& cleanup=loop.handlers[0];
    const auto& rethrow=loop.handlers[1];
    const auto& caught=loop.handlers[2];
    if(cleanup.start!=62||cleanup.end!=74||cleanup.pc!=77||cleanup.catch_cp||
       rethrow.start!=77||rethrow.end!=82||rethrow.pc!=77||rethrow.catch_cp||
       caught.start!=0||caught.end!=94||caught.pc!=97||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/InterruptedException"))return {};
    const int clock=frame_wait_operand(loop,7,0xb8);
    const int period=frame_wait_operand(loop,50,0x14);
    const int thread_cp=frame_wait_operand(loop,1,0xb4);
    const auto* thread=delegated_sync_wait_field(cls,cid,thread_cp,"Ljava/lang/Thread;");
    const auto* helper=wrapped_wait_method(cls,frame_wait_operand(loop,40,0xb6),nullptr,"()V",true);
    const auto timeout=delegated_sync_wait_timeout(cls,period);
    if(!thread||
       helper!=&draw||find_method(cid,draw.name,draw.desc,true)!=helper||
       clock!=frame_wait_operand(loop,43,0xb8)||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(loop,88,0xb8),"java/lang/Thread","yield","()V")||
       !frame_wait_member(cls,frame_wait_operand(loop,68,0xb6),"java/lang/Object","wait","(J)V")||
       period!=frame_wait_operand(loop,63,0x14)||!timeout||!delegated_sync_wait_calls(draw,cid,17,21,true))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=68;
    pattern.period_ms=timeout;
    pattern.start.local=1;
    pattern.elapsed.local=3;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=5;
    return pattern;
}

static FrameWaitPattern delegated_sync_wait_bind_private(const Method& loop,const Method& draw,int cid) {
    if(loop.flags!=0x0011||loop.code.size()!=69||loop.handlers.size()!=3||
       draw.flags!=0x0002||draw.code.size()!=45||!draw.handlers.empty()||
       !frame_wait_bytes(loop,0,{
           0xb8,-1,-1,0x4c,0xa7,0,54,0xb8,-1,-1,0x41,0x2a,0xb7,-1,-1,
           0xb8,-1,-1,0x20,0x65,0x5c,0x37,4,0x14,-1,-1,0x94,0x9c,0,28,
           0x2a,0x59,0x3a,6,0xc2,0x2a,0x14,-1,-1,0x16,4,0x65,0xb6,-1,-1,
           0x19,6,0xc3,0xa7,0,10,0x19,6,0xc3,0xbf,0xb8,-1,-1,
           0x2b,0x2a,0xb4,-1,-1,0xa5,0xff,0xc8,0xb1,0x57,0xb1})||
       !frame_wait_bytes(draw,0,{
           0x2a,0xb4,-1,-1,0xc7,0,4,0xb1,0x2a,0x03,0x03,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,
           0xb6,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb4,-1,-1,0x99,0,14,0x2a,0xb7,-1,-1,
           0x2a,0xb4,-1,-1,0xb6,-1,-1,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& cleanup=loop.handlers[0];
    const auto& rethrow=loop.handlers[1];
    const auto& caught=loop.handlers[2];
    if(cleanup.start!=35||cleanup.end!=48||cleanup.pc!=51||cleanup.catch_cp||
       rethrow.start!=51||rethrow.end!=54||rethrow.pc!=51||rethrow.catch_cp||
       caught.start!=4||caught.end!=66||caught.pc!=67||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/InterruptedException"))return {};
    const int clock=frame_wait_operand(loop,7,0xb8);
    const int period=frame_wait_operand(loop,23,0x14);
    const auto timeout=delegated_sync_wait_timeout(cls,period);
    const auto* thread=delegated_sync_wait_field(cls,cid,frame_wait_operand(loop,60,0xb4),"Ljava/lang/Thread;");
    if(!thread||frame_wait_private_method(cid,frame_wait_operand(loop,12,0xb7),"()V",false)!=&draw||
       !frame_wait_member(cls,frame_wait_operand(loop,0,0xb8),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       clock!=frame_wait_operand(loop,15,0xb8)||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(loop,55,0xb8),"java/lang/Thread","yield","()V")||
       !frame_wait_member(cls,frame_wait_operand(loop,42,0xb6),"java/lang/Object","wait","(J)V")||
       period!=frame_wait_operand(loop,36,0x14)||!timeout||!delegated_sync_wait_calls(draw,cid,19,23,true))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=42;
    pattern.period_ms=timeout;
    pattern.start.local=2;
    pattern.elapsed.local=4;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=6;
    return pattern;
}

static const Field* delegated_sync_wait_started_thread(const Class& cls,int cid) {
    const Field* result=nullptr;
    for(const auto& method:cls.methods) {
        if(method.flags!=0x0011||method.desc!="()V"||
           !frame_wait_bytes(method,0,{0x2a,0xbb,-1,-1,0x59,0x2a,0xb7,-1,-1,0xb5,-1,-1,0x2a,0xb4,-1,-1,0xb6,-1,-1})||
           !frame_wait_member(cls,frame_wait_operand(method,6,0xb7),"java/lang/Thread","<init>","(Ljava/lang/Runnable;)V")||
           !frame_wait_member(cls,frame_wait_operand(method,16,0xb6),"java/lang/Thread","start","()V"))continue;
        const int thread=frame_wait_operand(method,9,0xb5);
        const auto* field=delegated_sync_wait_field(cls,cid,thread,"Ljava/lang/Thread;");
        if(!field||frame_wait_operand(method,13,0xb4)!=thread||(result&&result!=field))return nullptr;
        result=field;
    }
    return result;
}

static FrameWaitPattern delegated_sync_wait_bind_static_clock(const Method& loop,const Method& draw,int cid) {
    if(loop.flags!=0x0011||loop.code.size()!=164||loop.handlers.size()!=3||
       draw.flags!=0x0011||draw.code.size()!=9||!draw.handlers.empty()||
       !frame_wait_bytes(loop,0,{
           0x2a,0xb4,-1,-1,0x9a,0,155,0xb2,-1,-1,0xb2,-1,-1,0x65,0xb3,-1,-1,0xb8,-1,-1,
           0xb3,-1,-1,0xb2,-1,-1,0xb2,-1,-1,0x65,0xb3,-1,-1,0xb2,-1,-1,0x09,0x94,0x9c,0,35,
           0xb2,-1,-1,0x14,-1,-1,0x61,0xb3,-1,-1,0xb2,-1,-1,0x09,0x94,0x9c,0,9,0x14,
           -1,-1,0xb3,-1,-1,0x2a,0x03,0xb5,-1,-1,0xa7,0,13,0x2a,0x59,0xb4,-1,-1,0x04,0x60,
           0xb5,-1,-1,0x2a,0xb7,-1,-1,0x2a,0xb6,-1,-1,0xb8,-1,-1,0xb3,-1,-1,0x2a,0x59,0x4c,
           0xc2,0xb2,-1,-1,0xb2,-1,-1,0x65,0x2a,0xb4,-1,-1,0x94,0x9c,0,19,0x2a,0x2a,0xb4,-1,
           -1,0xb2,-1,-1,0xb2,-1,-1,0x65,0x65,0xb6,-1,-1,0x2b,0xc3,0xa7,0,8,0x4d,0x2b,0xc3,
           0x2c,0xbf,0xb8,-1,-1,0xb3,-1,-1,0xa7,0xff,0x6c,0x59,0x4c,0xb6,-1,-1,0xa7,0xff,0x64,0x2a,
           0xb6,-1,-1,0xb1})||
       !frame_wait_bytes(draw,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& cleanup=loop.handlers[0];
    const auto& rethrow=loop.handlers[1];
    const auto& caught=loop.handlers[2];
    if(cleanup.start!=101||cleanup.end!=134||cleanup.pc!=137||cleanup.catch_cp||
       rethrow.start!=137||rethrow.end!=140||rethrow.pc!=137||rethrow.catch_cp||
       caught.start!=7||caught.end!=148||caught.pc!=151||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception"))return {};
    const auto* thread=delegated_sync_wait_started_thread(cls,cid);
    const auto* stop=delegated_sync_wait_field(cls,cid,frame_wait_operand(loop,1,0xb4),"Z");
    const int clock=frame_wait_operand(loop,17,0xb8);
    const int start=frame_wait_operand(loop,20,0xb3),after=frame_wait_operand(loop,94,0xb3);
    const int period=frame_wait_operand(loop,109,0xb4);
    const auto* start_field=pacing_loaded_static_long(cls,start);
    const auto* after_field=pacing_loaded_static_long(cls,after);
    const auto* period_field=delegated_sync_wait_field(cls,cid,period,"J");
    const auto* helper=wrapped_wait_method(cls,frame_wait_operand(loop,88,0xb6),nullptr,"()V",true);
    if(!thread||!stop||!start_field||!after_field||start_field==after_field||start_field->owner!=cid||after_field->owner!=cid||
       ((start_field->flags|after_field->flags)&0x0040)||!period_field||period!=frame_wait_operand(loop,118,0xb4)||
       start!=frame_wait_operand(loop,104,0xb2)||start!=frame_wait_operand(loop,124,0xb2)||
       after!=frame_wait_operand(loop,101,0xb2)||after!=frame_wait_operand(loop,121,0xb2)||
       after!=frame_wait_operand(loop,145,0xb3)||helper!=&draw||find_method(cid,draw.name,draw.desc,true)!=helper||
       clock!=frame_wait_operand(loop,91,0xb8)||clock!=frame_wait_operand(loop,142,0xb8)||
       !frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(loop,129,0xb6),"java/lang/Object","wait","(J)V")||
       !delegated_sync_wait_calls(draw,cid,1,5,false))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=129;
    pattern.start.static_field=start;
    pattern.delegated_after.static_field=after;
    pattern.period.field=period;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=1;
    pattern.delegated_stop_slot=stop->slot;
    return pattern;
}

static FrameWaitPattern delegated_sync_wait_bind_frame(const Method& runner,const Method& frame,const Method& draw,int receiver_class) {
    const int cid=runner.class_id;
    if(runner.flags!=0x0011||runner.code.size()!=20||!runner.handlers.empty()||
       frame.flags!=0x0002||frame.desc!="(J)V"||frame.code.size()!=58||frame.handlers.size()!=3||
       draw.flags!=0x0002||draw.code.size()!=9||!draw.handlers.empty()||
       !frame_wait_bytes(runner,0,{
           0x2a,0xb4,-1,-1,0xc6,0,15,0x2a,0x2a,0xb4,-1,-1,0x85,0xb7,-1,-1,0xa7,0xff,0xf0,0xb1})||
       !frame_wait_bytes(frame,0,{
           0xb8,-1,-1,0x42,0x2a,0xb7,-1,-1,0xb8,-1,-1,0x21,0x65,0x37,5,0x16,5,0x1f,0x94,0x9c,
           0,33,0x2a,0x59,0x3a,7,0xc2,0x2a,0x1f,0x16,5,0x65,0xb6,-1,-1,0x19,7,0xc3,0xa7,0,
           11,0x3a,8,0x19,7,0xc3,0x19,8,0xbf,0xa7,0,6,0xb8,-1,-1,0xb1,0x57,0xb1})||
       !frame_wait_bytes(draw,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& cleanup=frame.handlers[0];
    const auto& rethrow=frame.handlers[1];
    const auto& caught=frame.handlers[2];
    if(cleanup.start!=27||cleanup.end!=38||cleanup.pc!=41||cleanup.catch_cp||
       rethrow.start!=41||rethrow.end!=46||rethrow.pc!=41||rethrow.catch_cp||
       caught.start!=15||caught.end!=55||caught.pc!=56||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception"))return {};
    const auto* thread=delegated_sync_wait_field(cls,cid,frame_wait_operand(runner,1,0xb4),"Ljava/lang/Thread;");
    const auto* period=delegated_sync_wait_field(cls,cid,frame_wait_operand(runner,9,0xb4),"I");
    const auto* frame_method=wrapped_wait_method(cls,frame_wait_operand(runner,13,0xb7),nullptr,"(J)V",false);
    const int clock=frame_wait_operand(frame,0,0xb8);
    if(!thread||!period||frame_method!=&frame||
       frame_wait_private_method(cid,frame_wait_operand(frame,5,0xb7),"()V",false)!=&draw||
       clock!=frame_wait_operand(frame,8,0xb8)||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(frame,32,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(frame,52,0xb8),"java/lang/Thread","yield","()V")||
       !delegated_sync_wait_calls(draw,receiver_class,1,5,false))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=32;
    pattern.start.local=3;
    pattern.elapsed.local=5;
    pattern.period.local=1;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=7;
    pattern.delegated_runner=&runner;
    pattern.delegated_runner_pc=13;
    return pattern;
}

static FrameWaitPattern delegated_sync_wait_bind_reused_clock(const Method& loop,const Method& draw,int cid) {
    if(loop.flags!=0x0011||loop.code.size()!=309||loop.handlers.size()!=3||
       draw.flags!=0x0002||draw.code.size()!=53||!draw.handlers.empty()||
       !frame_wait_bytes(loop,0,{
           0xb8,-1,-1,0x4c,0xa7,0x01,0x28,0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x04,0xa0,
           0x00,0xdf,0x2a,0xb4,-1,-1,0x9a,0x00,0x1b,0x2a,0x04,0xb5,-1,-1,0x2a,0x03,0xb5,-1,-1,0x2a,
           0xb4,-1,-1,0x99,0x00,0x06,0xb8,-1,-1,0x2a,0xa7,0x00,0xb7,0x11,0x40,0x20,0xb8,-1,-1,0x9a,
           0x00,0x9e,0x04,0xb8,-1,-1,0x9a,0x00,0x97,0x05,0xb8,-1,-1,0x9a,0x00,0x90,0x07,0xb8,-1,-1,
           0x9a,0x00,0x89,0x10,0x08,0xb8,-1,-1,0x9a,0x00,0x81,0x10,0x10,0xb8,-1,-1,0x9a,0x00,0x79,0x10,
           0x20,0xb8,-1,-1,0x9a,0x00,0x71,0x10,0x40,0xb8,-1,-1,0x9a,0x00,0x69,0x11,0x00,0x80,0xb8,-1,
           -1,0x9a,0x00,0x60,0x11,0x01,0x00,0xb8,-1,-1,0x9a,0x00,0x57,0x11,0x02,0x00,0xb8,-1,-1,0x9a,
           0x00,0x4e,0x04,0xb8,-1,-1,0x9a,0x00,0x47,0x12,-1,0xb8,-1,-1,0x9a,0x00,0x3f,0x12,-1,0xb8,
           -1,-1,0x9a,0x00,0x37,0x12,-1,0xb8,-1,-1,0x9a,0x00,0x2f,0x11,0x04,0x00,0xb8,-1,-1,0x9a,
           0x00,0x26,0x11,0x08,0x00,0xb8,-1,-1,0x9a,0x00,0x1d,0x11,0x10,0x00,0xb8,-1,-1,0x9a,0x00,0x14,
           0x11,0x20,0x00,0xb8,-1,-1,0x9a,0x00,0x0b,0x12,-1,0xb8,-1,-1,0x99,0x00,0x1c,0x2a,0x03,0xb5,
           -1,-1,0x2a,0xb4,-1,-1,0x99,0x00,0x06,0xb8,-1,-1,0x2a,0x03,0xb5,-1,-1,0x2a,0x04,0xb5,
           -1,-1,0x2a,0xb7,-1,-1,0x2a,0xb8,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0xb4,
           -1,-1,0x14,-1,-1,0x94,0x9c,0x00,0x1b,0x2a,0x59,0x4d,0xc2,0x2a,0x14,-1,-1,0x2a,0xb4,-1,
           -1,0x65,0xb6,-1,-1,0x2c,0xc3,0xa7,0x00,0x0d,0x2c,0xc3,0xbf,0xb8,-1,-1,0xa7,0x00,0x04,0x57,
           0x2b,0x2a,0xb4,-1,-1,0xa5,0xfe,0xd6,0xb1})||
       !frame_wait_bytes(draw,0,{
           0x2a,0xb4,-1,-1,0x9a,0x00,0x09,0xb2,-1,-1,0xb6,-1,-1,0x2a,0xb4,-1,-1,0x99,0x00,0x1b,
           0x2a,0x59,0xb4,-1,-1,0x04,0x60,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x10,0x28,0xa1,0x00,0x08,0x2a,
           0x03,0xb5,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& cleanup=loop.handlers[0];
    const auto& rethrow=loop.handlers[1];
    const auto& caught=loop.handlers[2];
    if(cleanup.start!=273||cleanup.end!=287||cleanup.pc!=290||cleanup.catch_cp||
       rethrow.start!=290||rethrow.end!=292||rethrow.pc!=290||rethrow.catch_cp||
       caught.start!=7||caught.end!=299||caught.pc!=299||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception"))return {};
    const auto* thread=delegated_sync_wait_field(cls,cid,frame_wait_operand(loop,302,0xb4),"Ljava/lang/Thread;");
    const int anchor=frame_wait_operand(loop,11,0xb5);
    const auto* sample=delegated_sync_wait_field(cls,cid,anchor,"J");
    const int clock=frame_wait_operand(loop,8,0xb8);
    const int period=frame_wait_operand(loop,262,0x14);
    const auto timeout=delegated_sync_wait_timeout(cls,period);
    if(!thread||!sample||!timeout||period!=frame_wait_operand(loop,274,0x14)||
       anchor!=frame_wait_operand(loop,251,0xb4)||anchor!=frame_wait_operand(loop,255,0xb5)||
       anchor!=frame_wait_operand(loop,259,0xb4)||anchor!=frame_wait_operand(loop,278,0xb4)||
       frame_wait_private_method(cid,frame_wait_operand(loop,243,0xb7),"()V",false)!=&draw||
       !frame_wait_member(cls,frame_wait_operand(loop,0,0xb8),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       clock!=frame_wait_operand(loop,247,0xb8)||!frame_wait_member(cls,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,frame_wait_operand(loop,282,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,frame_wait_operand(loop,293,0xb8),"java/lang/Thread","yield","()V")||
       !delegated_sync_wait_calls(draw,cid,45,49,false))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=282;
    pattern.start.field=anchor;
    pattern.elapsed.field=anchor;
    pattern.period_ms=timeout;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=2;
    return pattern;
}

static const Field* delegated_sync_wait_static_field(const Class& cls,int cid,int cp,const char* desc) {
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
    const auto* field=find_field(cid,name,type);
    return field&&field->owner==cid&&field->is_static&&field->slot>=0&&!(field->flags&0x0040)?field:nullptr;
}

static FrameWaitPattern delegated_sync_wait_bind_controller(const Method& runner,const Method& frame,
    const Method& draw,int receiver_class) {
    const int cid=runner.class_id,controller=frame.class_id;
    if(runner.flags!=0x0011||runner.code.size()!=465||draw.class_id!=cid||
       frame.flags!=0x0011||frame.desc!="()Z"||frame.code.size()!=1556||frame.handlers.size()!=3||
       draw.flags!=0x0011||draw.code.size()!=13||!draw.handlers.empty()||
       !frame_wait_bytes(runner,419,{0xb2,-1,-1,0xb6,-1,-1,0x99,0,24,0xb2,-1,-1,0xb6,-1,-1,0x01,0xb3,-1,-1,0x2a,
           0xb6,-1,-1,0x2a,0xb6,-1,-1,0xa7,0,6,0xa7,0xff,0x7b})||
       !frame_wait_bytes(frame,38,{0xb8,-1,-1,0x40,0xb2,-1,-1,0x04,0x60,0xb3,-1,-1,0x2a,0xb4,-1,-1,0x9a,0x05,0xa7})||
       !frame_wait_bytes(frame,1494,{
           0x2a,0xb4,-1,-1,0xb6,-1,-1,0x1f,0x14,-1,-1,0x61,0xb8,-1,-1,0x65,0x5c,0x42,0x09,0x94,
           0x9e,0,34,0x2a,0x59,0x3a,5,0xc2,0x2a,0x21,0xb6,-1,-1,0xa7,0,4,0x57,0x19,5,0xc3,
           0xa7,0,11,0x3a,7,0x19,5,0xc3,0x19,7,0xbf,0xa7,0,6,0xb8,-1,-1,0x2a,0xb4,-1,-1,0xac})||
       !frame_wait_bytes(draw,0,{0x03,0xb3,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1}))return {};
    // The gameplay body may branch internally, but it cannot overwrite the
    // sampled timestamp or enter the cleanup or remainder after this draw.
    for(int pc=42;pc<1494;) {
        const int length=jvm_op_length(frame.code,size_t(pc)),op=frame.code[pc];
        if(length<=0||pc+length>1494||op==0xc4||op==0xa8||op==0xa9||op==0xc8||op==0xc9||
           (op>=0x3c&&op<=0x4d&&(op-0x3b)%4>=1&&(op-0x3b)%4<=2)||
           (((op>=0x36&&op<=0x3a)||op==0x84)&&(frame.code[pc+1]==1||frame.code[pc+1]==2)))return {};
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            const int branch=pc+int16_t((int(frame.code[pc+1])<<8)|frame.code[pc+2]);
            if(branch<42||(branch>1494&&!(pc==54&&branch==1501)))return {};
        } else if(op==0xaa||op==0xab) {
            const int aligned=(pc+4)&~3;
            auto valid_target=[&](int at) {
                const auto& code=frame.code;
                const uint32_t offset=(uint32_t(code[at])<<24)|(uint32_t(code[at+1])<<16)|
                    (uint32_t(code[at+2])<<8)|code[at+3];
                const int64_t branch=int64_t(pc)+int32_t(offset);
                return branch>=42&&branch<=1494;
            };
            if(!valid_target(aligned))return {};
            for(int at=aligned+12;at+3<pc+length;at+=op==0xaa?4:8)
                if(!valid_target(at))return {};
        }
        pc+=length;
    }
    const auto& classes=VMS_CL(g_classes);
    const auto& state=classes[cid];
    const auto& work=classes[controller];
    const auto& intr=frame.handlers[0];const auto& cleanup=frame.handlers[1];const auto& rethrow=frame.handlers[2];
    if(intr.start!=1522||intr.end!=1527||intr.pc!=1530||!frame_wait_catch_is(work,intr.catch_cp,"java/lang/InterruptedException")||
       cleanup.start!=1522||cleanup.end!=1534||cleanup.pc!=1537||cleanup.catch_cp||
       rethrow.start!=1537||rethrow.end!=1542||rethrow.pc!=1537||rethrow.catch_cp)return {};
    const auto* current=delegated_sync_wait_static_field(state,cid,frame_wait_operand(runner,419,0xb2),
        ("L"+work.name+";").c_str());
    const auto* canvas=delegated_sync_wait_field(work,controller,frame_wait_operand(frame,1495,0xb4),
        ("L"+classes[receiver_class].name+";").c_str());
    const Field* thread=nullptr;
    for(const auto& method:state.methods) {
        if(!frame_wait_bytes(method,128,{0xbb,-1,-1,0x59,0x2a,0xb7,-1,-1,0xb3,-1,-1,0xb2,-1,-1,0xb6,-1,-1})||
           !frame_wait_member(state,frame_wait_operand(method,133,0xb7),"java/lang/Thread","<init>","(Ljava/lang/Runnable;)V")||
           !frame_wait_member(state,frame_wait_operand(method,142,0xb6),"java/lang/Thread","start","()V"))continue;
        const int thread_cp=frame_wait_operand(method,136,0xb3);
        const auto* candidate=delegated_sync_wait_static_field(state,cid,thread_cp,"Ljava/lang/Thread;");
        if(!candidate||thread_cp!=frame_wait_operand(method,139,0xb2)||(thread&&thread!=candidate))return {};
        thread=candidate;
    }
    const auto* delegate=wrapped_wait_method(state,frame_wait_operand(runner,422,0xb6),nullptr,"()Z",false);
    const auto* helper=wrapped_wait_method(work,frame_wait_operand(frame,1498,0xb6),nullptr,"()V",true);
    const int clock=frame_wait_operand(frame,38,0xb8);
    const auto timeout=delegated_sync_wait_timeout(work,frame_wait_operand(frame,1502,0x14));
    if(!current||!canvas||!thread||!timeout||delegate!=&frame||helper!=&draw||
       find_method(receiver_class,draw.name,draw.desc,true)!=helper||
       clock!=frame_wait_operand(frame,1506,0xb8)||!frame_wait_member(work,clock,"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(work,frame_wait_operand(frame,1524,0xb6),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(work,frame_wait_operand(frame,1548,0xb8),"java/lang/Thread","yield","()V")||
       !delegated_sync_wait_calls(draw,receiver_class,5,9,false))return {};
    FrameWaitPattern pattern;
    pattern.wait_pc=1524;
    pattern.start.local=1;
    pattern.elapsed.local=3;
    pattern.period_ms=timeout;
    pattern.delegated_thread_slot=thread->slot;
    pattern.delegated_lock_local=5;
    pattern.delegated_runner=&runner;
    pattern.delegated_runner_pc=422;
    pattern.delegated_controller_slot=current->slot;
    pattern.delegated_canvas_slot=canvas->slot;
    pattern.delegated_static_thread=pattern.delegated_remaining=true;
    return pattern;
}

static bool delegated_sync_wait_environment(const JavaThreadContext& t,int canvas) {
    return VMS_EXEC(g_speed_cap)==60&&!r4::state.active&&!VMS_RS(g_paint_depth)&&!VMS_RS(g_repaint)&&
        frame_wait_real_clock()&&!g_timer_clock_owner&&!t.timer.queue_wait&&!t.auto_fps.verified_gate_seen&&
        !startup_live()&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_lifecycle_busy)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&!VMS_EXEC(g_midlet_resume)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        t.ref>0&&!t.interrupt_exception&&!t.unhandled&&!thread_interrupted(t.ref)&&&t==VMS_EXEC(g_speed_budget_owner);
}

static bool delegated_sync_wait_thread(const JavaThreadContext& t,int canvas,const FrameWaitPattern& pattern) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto& fields=heap[canvas].fields;
    const auto* runner=static_cast<const Method*>(pattern.delegated_runner);
    const auto& thread_fields=pattern.delegated_static_thread?VMS_CL(g_classes)[runner->class_id].statics:fields;
    const int slot=pattern.delegated_thread_slot;
    const auto& root=t.frames.front();
    const int stop=pattern.delegated_stop_slot;
    if(stop>=0&&(size_t(stop)>=fields.size()||fields[stop].is_long||fields[stop].ref||fields[stop].i))return false;
    return root.method&&root.method->name=="run"&&root.method->desc=="()V"&&
        VMS_CL(g_classes)[root.method->class_id].name=="java/lang/Thread"&&
        !root.locals.empty()&&root.locals[0].ref==t.ref&&thread_field(t.ref,"target","Ljava/lang/Runnable;").ref==canvas&&
        slot>=0&&size_t(slot)<thread_fields.size()&&!thread_fields[slot].is_long&&thread_fields[slot].ref==t.ref;
}

static bool delegated_sync_wait_frame(const Frame& f,int canvas) {
    return f.method&&f.pc==f.op_pc+3&&f.stack.empty()&&!f.sync_monitor&&f.init_class<0&&
        !f.locals.empty()&&f.locals[0].ref==canvas;
}

static bool delegated_sync_wait_controller(const FrameWaitPattern& proof,int monitor,int canvas,const Method& frame) {
    if(proof.delegated_controller_slot<0)return monitor==canvas;
    const auto& heap=VMS_HEAP(g_heap);
    const auto* runner=static_cast<const Method*>(proof.delegated_runner);
    const auto& cls=VMS_CL(g_classes)[runner->class_id];
    if(cls.init_state!=2||monitor<=0||size_t(monitor)>=heap.size()||heap[monitor].cls!=frame.class_id)return false;
    const auto& controller=heap[monitor];
    return size_t(proof.delegated_controller_slot)<cls.statics.size()&&
        cls.statics[proof.delegated_controller_slot].ref==monitor&&
        size_t(proof.delegated_canvas_slot)<controller.fields.size()&&controller.fields[proof.delegated_canvas_slot].ref==canvas;
}

static void speed_delegated_sync_wait_painted(JavaThreadContext& t,int canvas) {
    const auto* stack=VMS_EXEC(g_active_stack);
    auto& s=t.wait_frame;
    if(stack!=&t.frames||(stack->size()!=3&&stack->size()!=4)||s.active||s.paced||
       !VMS_EXEC(g_can_suspend)||!t.frame_due_us)return;
    const auto& runner=(*stack)[1];
    const auto& frame=(*stack)[stack->size()-2];
    const auto& draw=stack->back();
    const bool nested=stack->size()==4;
    const bool public_helper=!nested&&runner.op_pc==40&&draw.op_pc==21;
    const bool private_helper=!nested&&runner.op_pc==12&&draw.op_pc==23;
    const bool static_clock=!nested&&runner.op_pc==88&&draw.op_pc==5;
    const bool frame_helper=nested&&runner.op_pc==13&&frame.op_pc==5&&draw.op_pc==5;
    const bool reused_clock=!nested&&runner.op_pc==243&&draw.op_pc==49;
    const bool controller_helper=nested&&runner.op_pc==422&&frame.op_pc==1498&&draw.op_pc==9;
    const int monitor=controller_helper&&!frame.locals.empty()?frame.locals[0].ref:canvas;
    if((!public_helper&&!private_helper&&!static_clock&&!frame_helper&&!reused_clock&&!controller_helper)||
       !delegated_sync_wait_frame(runner,canvas)||!delegated_sync_wait_frame(frame,monitor)||
       !delegated_sync_wait_frame(draw,canvas)||!delegated_sync_wait_environment(t,canvas))return;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& p1=VMS_DIAG(g_p1);
    if(size_t(canvas)>=heap.size()||size_t(t.ref)>=heap.size()||!p1.completed_id||p1.draw_id==UINT64_MAX||
       p1.completed_id!=p1.completed_first_id||p1.completed_id!=p1.request_id)return;
    const int cid=heap[canvas].cls;
    const int runner_class=runner.method->class_id;
    if(cid<0||(!controller_helper&&frame.method->class_id!=runner_class)||draw.method->class_id!=runner_class||
       runner.method->name!="run"||runner.method->desc!="()V"||draw.method->desc!="()V"||
       (nested?(!class_assignable(cid,runner_class)||find_method(cid,"run","()V",true)!=runner.method):cid!=runner_class))return;
    auto pattern=public_helper?delegated_sync_wait_bind_public(*runner.method,*draw.method,cid):
        private_helper?delegated_sync_wait_bind_private(*runner.method,*draw.method,cid):
        static_clock?delegated_sync_wait_bind_static_clock(*runner.method,*draw.method,cid):
        frame_helper?delegated_sync_wait_bind_frame(*runner.method,*frame.method,*draw.method,cid):
        reused_clock?delegated_sync_wait_bind_reused_clock(*runner.method,*draw.method,cid):
        delegated_sync_wait_bind_controller(*runner.method,*frame.method,*draw.method,cid);
    int64_t start_ms=0;
    if(!pattern.valid()||!delegated_sync_wait_thread(t,canvas,pattern)||
       !delegated_sync_wait_controller(pattern,monitor,canvas,*frame.method)||
       !frame_wait_value(frame,pattern.start,start_ms)||start_ms<=0)return;
    if((pattern.period.field||pattern.period.local>=0)&&(!frame_wait_value(frame,pattern.period,pattern.period_ms)||
       pattern.period_ms<17||pattern.period_ms>120))return;
    s.reset();
    s.method=frame.method;
    s.pattern=pattern;
    s.depth=stack->size()-1;
    s.canvas=canvas;
    s.delegated_monitor=monitor;
    s.delegated_monitor_generation=heap[monitor].generation;
    s.worker_ref=t.ref;
    s.worker_generation=heap[t.ref].generation;
    s.wrapped_canvas_generation=heap[canvas].generation;
    s.cap_period=speed_period_us();
    s.draws=t.owned_draws;
    s.delegated_paint_id=p1.completed_id;
    s.delegated_draw_id=p1.draw_id+1;
    s.worker_draw_due_us=t.frame_due_us;
    s.started_ms=start_ms;
    s.started_us=paint_clock_us();
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.active=true;
}

static bool delegated_sync_wait_elapsed(const Frame& fr,const FrameWaitState& s,int64_t& elapsed) {
    if(!s.pattern.delegated_after.static_field) {
        if(!frame_wait_value(fr,s.pattern.elapsed,elapsed))return false;
        if(s.pattern.delegated_remaining) {
            if(elapsed<=0||elapsed>s.pattern.period_ms)return false;
            elapsed=s.pattern.period_ms-elapsed;
        }
        return true;
    }
    int64_t after=0;
    if(!frame_wait_value(fr,s.pattern.delegated_after,after)||after<s.started_ms)return false;
    elapsed=after-s.started_ms;
    return true;
}

static bool delegated_sync_wait_live(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.wait_frame;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& p1=VMS_DIAG(g_p1);
    const int lock=s.pattern.delegated_lock_local;
    if(s.pattern.delegated_runner) {
        if(t.frames.size()!=3)return false;
        const auto& runner=t.frames[1];
        if(runner.method!=s.pattern.delegated_runner||runner.op_pc!=s.pattern.delegated_runner_pc||
           !delegated_sync_wait_frame(runner,s.canvas))return false;
    }
    int64_t start_ms=0,elapsed_ms=0,period_ms=0;
    return delegated_sync_wait_environment(t,s.canvas)&&s.cap_period==speed_period_us()&&
        s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us&&t.owned_draws==s.draws&&
        p1.draw_id==s.delegated_draw_id&&p1.request_id==s.delegated_paint_id&&p1.completed_id==s.delegated_paint_id&&
        t.frames.size()==s.depth&&fr.method==s.method&&fr.op_pc==s.pattern.wait_pc&&fr.pc==fr.op_pc+3&&
        !fr.locals.empty()&&fr.locals[0].ref==s.delegated_monitor&&size_t(lock)<fr.locals.size()&&
        !fr.locals[lock].is_long&&fr.locals[lock].ref==s.delegated_monitor&&t.ref==s.worker_ref&&
        s.delegated_monitor>0&&size_t(s.delegated_monitor)<heap.size()&&
        heap[s.delegated_monitor].generation==s.delegated_monitor_generation&&
        delegated_sync_wait_controller(s.pattern,s.delegated_monitor,s.canvas,*fr.method)&&
        size_t(t.ref)<heap.size()&&heap[t.ref].generation==s.worker_generation&&
        size_t(s.canvas)<heap.size()&&heap[s.canvas].generation==s.wrapped_canvas_generation&&
        p1.draw_canvas==resource_key_of(s.canvas)&&delegated_sync_wait_thread(t,s.canvas,s.pattern)&&
        (s.pattern.start.same(s.pattern.elapsed)||(frame_wait_value(fr,s.pattern.start,start_ms)&&start_ms==s.started_ms))&&
        (!(s.pattern.period.field||s.pattern.period.local>=0)||
         (frame_wait_value(fr,s.pattern.period,period_ms)&&period_ms==s.pattern.period_ms))&&
        delegated_sync_wait_elapsed(fr,s,elapsed_ms)&&(!s.paced||elapsed_ms==s.elapsed_ms);
}

static int64_t delegated_sync_wait_wake(JavaThreadContext& t,const Frame& fr,int ref,int64_t requested) {
    auto& s=t.wait_frame;
    s.active=false;
    int64_t elapsed=0;
    TimerFrameTask timer;
    if(ref!=s.delegated_monitor||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||
       !delegated_sync_wait_live(t,fr)||!frame_wait_unshared_monitor(ref,t)||!frame_wait_floor_uncontended(ref,t)||
       timer_drawing_task(t,timer)||!delegated_sync_wait_elapsed(fr,s,elapsed)||elapsed<0||
       requested!=s.pattern.period_ms-elapsed||!t.frame_due_us||t.frame_due_us!=s.worker_draw_due_us)return 0;
    const int64_t now=paint_clock_us();
    const int64_t game_ms=VMS_EXEC(g_game_clock).value_us(now)/1000;
    if(now<s.started_us||now-s.started_us>120000||game_ms<s.started_ms||
       game_ms-s.started_ms<elapsed||game_ms-s.started_ms-elapsed>8)return 0;
    auto prep=t.frame_prep;
    prep.arm(s.canvas,s.cap_period,fr.method,fr.op_pc);
    const auto wake=prep.wake_deadline(t.frame_due_us,now,s.cap_period);
    if(!wrapped_wait_earlier(wake,now,thread_deadline(requested)))return 0;
    t.frame_prep=prep;
    t.frame_due_us=0;
    t.sleep_paced=false;
    s.elapsed_ms=elapsed;
    s.paced=true;
    if(wait_trace_on)log_line("DELEGATED_SYNC_FRAME_WAIT wait_bci="+std::to_string(fr.op_pc)+
        " requested_ms="+std::to_string(requested)+" paint="+std::to_string(s.delegated_paint_id)+
        " draw="+std::to_string(s.delegated_draw_id));
    return speed_owned_frame_deadline(wake,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
