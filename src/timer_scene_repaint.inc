// A paint-driven timer dispatches on Display.getCurrent(). Its results branch
// requests one paint, whereas the uncovered branch requests one per tick.
static bool timer_bind_uncovered_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                        int canvas,const Method& native,TimerFrameTask& out) {
    if(VMS_EXEC(g_speed_cap)!=60||&stack!=&t.frames||stack.size()<2||t.ref<=0||startup_live())return false;
    const auto& caller=stack.back();
    const auto& queue=stack[stack.size()-2];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto* method=caller.method;
    if(caller.op_pc!=80||caller.pc!=83||caller.locals.empty()||caller.locals[0].ref!=canvas||
       !caller.stack.empty()||!method||method->name!="run"||method->desc!="()V"||
       method->flags!=0x0011||!method->handlers.empty()||!queue.method||queue.op_pc!=289||queue.pc!=292||
       queue.locals.size()<2||!queue.stack.empty()||queue.method->name!="run"||queue.method->desc!="()V"||
       classes[queue.method->class_id].name!="java/util/TimerQueue")return false;
    constexpr int operand=-1;
    constexpr int16_t dispatch[]={0x2a,0xb2,operand,operand,0xb6,operand,operand,0xc0,operand,operand,
        0xb5,operand,operand};
    constexpr int16_t scene[]={0x2a,0xb4,operand,operand,0xb2,operand,operand,0xa6,0x00,0x2d,
        0xb2,operand,operand,0x59,0x4b,0xb4,operand,operand,0x9a,0x00,0x0a,
        0x2a,0xb4,operand,operand,0x99,0x00,0x16,0x2a,0xb4,operand,operand,0x9a,0x00,0x13,
        0x2a,0xb6,operand,operand,0x2a,0x04,0xb5,operand,operand,0xa7,0x00,0x2d,
        0x2a,0xb6,operand,operand,0xb1};
    const auto& code=method->code;
    const auto matches=[](int16_t expected,uint8_t actual){return expected==operand||expected==actual;};
    if(code.size()<84||!std::equal(std::begin(dispatch),std::end(dispatch),code.begin(),matches)||
       !std::equal(std::begin(scene),std::end(scene),code.begin()+32,matches))return false;

    const int q=queue.locals[0].ref,task=queue.locals[1].ref;
    const auto object=[&](int ref){return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls>=0&&!heap[ref].is_array;};
    if(!object(q)||!object(task)||!object(canvas)||!object(t.ref)||heap[q].cls!=queue.method->class_id||
       classes[heap[t.ref].cls].name!="java/lang/Thread"||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=q)return false;
    const int tc=heap[task].cls,cc=heap[canvas].cls;
    const auto& pool=classes[tc];
    if(method->class_id!=tc||pool.super_id<0||classes[pool.super_id].name!="java/util/TimerTask"||
       find_method(tc,"run","()V",true)!=method||
       !native.native||native.name!="repaint"||classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(cc,"repaint","()V",true)!=&native)return false;
    const auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto member=[&](int pc,int tag,std::string& owner,std::string& name,std::string& desc) {
        const int slot=cp(pc);
        return slot>0&&size_t(slot)<pool.cp.size()&&pool.cp[slot].tag==tag&&
            pacing_resolve_member(pool,slot,owner,name,desc);
    };
    std::string owner,name,desc;
    if(!member(4,10,owner,name,desc)||owner!="javax/microedition/lcdui/Display"||
       name!="getCurrent"||desc!="()Ljavax/microedition/lcdui/Displayable;"||
       !member(80,10,owner,name,desc)||owner!="javax/microedition/lcdui/Canvas"||
       name!="repaint"||desc!="()V"||cp(36)!=cp(42)||cp(10)!=cp(33)||cp(68)!=cp(80)||cp(61)!=cp(73))return false;
    const auto boolean_field=[&](const Class& source,int index) {
        std::string cls,field,desc;
        if(index<=0||size_t(index)>=source.cp.size()||source.cp[index].tag!=9||
           !pacing_resolve_member(source,index,cls,field,desc)||cls!=classes[cc].name||desc!="Z")return -1;
        const auto* f=find_field(cc,field,desc);
        return f&&f->owner==cc&&!f->is_static&&!(f->flags&0x0040)?f->slot:-1;
    };
    const auto* paint=find_method(cc,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=cc||paint->code.size()<139)return false;
    const auto& paint_code=paint->code;
    constexpr int16_t pause_test[]={0x2a,0xb4,operand,operand,0x9a,0x0a,0x44,
        0x2a,0xb4,operand,operand,0x9a,0x0a,0x3d};
    constexpr int16_t overlay_test[]={0x2a,0xb4,operand,operand,0x9a,0x00,0x0a,
        0x2a,0xb4,operand,operand,0x99,0x00,0x24};
    if(!std::equal(std::begin(pause_test),std::end(pause_test),paint_code.begin()+45,matches)||
       !std::equal(std::begin(overlay_test),std::end(overlay_test),paint_code.begin()+91,matches)||
       paint_code[137]!=0xb1)return false;
    const auto paint_slot=[&](int pc) {
        return boolean_field(classes[cc],(int(paint_code[pc+1])<<8)|paint_code[pc+2]);
    };
    const std::array<int,4> guards{{paint_slot(46),paint_slot(53),paint_slot(92),paint_slot(99)}};
    if(std::any_of(guards.begin(),guards.end(),[](int slot){return slot<0;})||
       guards[2]!=boolean_field(pool,cp(47))||guards[3]!=boolean_field(pool,cp(54))||
       guards[2]==guards[3])return false;
    int64_t period=0,scheduled=0;
    if(!timer_field_long(task,"period",period,true)||period>=-16||period< -120||
       !timer_field_long(task,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    out={q,task,heap[q].generation,heap[task].generation,-period,scheduled};
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.canvas_scene_clear_slots=guards;
    return async_timer_isolated(out,t);
}
