// Some fixed-delay tasks repaint after checking the current game mode. The
// native call proves the request; recheck the same fields until its next tick.
static bool timer_bind_guarded_repaint(const JavaThreadContext& t,const std::vector<Frame>& stack,
                                      int canvas,const Method& native,TimerFrameTask& out) {
    if(VMS_EXEC(g_speed_cap)!=60||&stack!=&t.frames||stack.size()<2||t.ref<=0||startup_live())return false;
    const auto& caller=stack.back();
    const auto& queue=stack[stack.size()-2];
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto* method=caller.method;
    const int pc=caller.op_pc;
    if(caller.pc!=pc+3||caller.locals.empty()||
       !caller.stack.empty()||!method||method->name!="run"||method->desc!="()V"||
       method->flags!=0x0011||!method->handlers.empty()||!queue.method||queue.op_pc!=289||queue.pc!=292||
       queue.locals.size()<2||!queue.stack.empty()||queue.method->name!="run"||queue.method->desc!="()V"||
       classes[queue.method->class_id].name!="java/util/TimerQueue")return false;
    const int q=queue.locals[0].ref,task=queue.locals[1].ref,midlet=VMS_EXEC(g_midlet);
    const auto object=[&](int ref){return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls>=0&&!heap[ref].is_array;};
    if(!object(q)||!object(task)||!object(canvas)||!object(t.ref)||!object(midlet)||
       heap[q].cls!=queue.method->class_id||classes[heap[t.ref].cls].name!="java/lang/Thread"||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=q)return false;
    const int tc=heap[task].cls,cc=heap[canvas].cls,mc=heap[midlet].cls;
    const auto& pool=classes[tc];
    const bool static_canvas=pc==9&&method->code.size()==13;
    if(caller.locals[0].ref!=(static_canvas?task:canvas))return false;
    if(method->class_id!=tc||pool.super_id<0||classes[pool.super_id].name!="java/util/TimerTask"||
       find_method(tc,"run","()V",true)!=method||
       !native.native||native.name!="repaint"||classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(cc,"repaint","()V",true)!=&native)return false;

    const auto* paint=find_method(cc,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->class_id!=cc)return false;
    constexpr int operand=-1;
    const auto match=[](const Method& m,size_t start,const auto& expected) {
        return start<=m.code.size()&&std::size(expected)<=m.code.size()-start&&
            std::equal(std::begin(expected),std::end(expected),m.code.begin()+start,
                [](int16_t byte,uint8_t actual){return byte==operand||byte==actual;});
    };
    const auto member=[&](const Method& m,int at,int tag,std::string& cls,std::string& name,std::string& desc) {
        if(at<0||size_t(at)+2>=m.code.size())return false;
        const int index=(int(m.code[at+1])<<8)|m.code[at+2];
        const auto& src=classes[m.class_id];
        return index>0&&size_t(index)<src.cp.size()&&src.cp[index].tag==tag&&
            pacing_resolve_member(src,index,cls,name,desc);
    };
    std::string cls,name,desc;
    if(pc<0||size_t(pc)>=method->code.size()||method->code[pc]!=0xb6||
       !member(*method,pc,10,cls,name,desc)||cls!="javax/microedition/lcdui/Canvas"||
       name!="repaint"||desc!="()V")return false;
    const auto field=[&](const Method& m,int at,int owner,const std::string& type,bool is_static) {
        std::string declaring,name,desc;
        if(!member(m,at,9,declaring,name,desc)||declaring!=classes[owner].name||desc!=type)
            return static_cast<const Field*>(nullptr);
        const auto* f=find_field(owner,name,desc);
        return f&&f->owner==owner&&f->is_static==is_static&&f->slot>=0&&!(f->flags&0x0040)?f:nullptr;
    };
    const auto object_type=[&](int owner){return "L"+classes[owner].name+";";};
    auto guard=[&](int index,int ref,const Field* f,int value,bool reference=false) {
        if(!f)return false;
        out.scene_guards[index]={ref,ref?heap[ref].cls:f->owner,f->slot,value,ref?heap[ref].generation:0,reference};
        return true;
    };
    int64_t period=0,scheduled=0;
    if(!timer_field_long(task,"period",period,true)||period>=-16||period< -120||
       !timer_field_long(task,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    out={q,task,heap[q].generation,heap[task].generation,-period,scheduled};
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    if(static_canvas) {
        constexpr int16_t repaint[]={0xb2,operand,operand,0xc6,0,9,0xb2,operand,operand,0xb6,
            operand,operand,0xb1};
        constexpr int16_t modes[]={0xb2,operand,operand,0xaa,0,0,3,0x3b,0,0,0,0,0,0,0,50,
            0,0,0,217,0,0,1,114,0,0,2,212};
        constexpr int16_t race_dispatch[]={0x2b,0xb8,operand,operand,0xa7,0,99};
        const auto* visible=field(*method,0,tc,"Ljavax/microedition/lcdui/Canvas;",true);
        if(out.period_ms!=60||!match(*method,0,repaint)||!visible||
           visible!=field(*method,6,tc,"Ljavax/microedition/lcdui/Canvas;",true)||
           !match(*paint,0,modes)||!match(*paint,727,race_dispatch)||
           !member(*paint,728,10,cls,name,desc)||cls!=classes[cc].name||desc!=paint->desc||
           !guard(0,0,visible,canvas,true)||!guard(1,0,field(*paint,0,cc,"I",true),2))return false;
        const auto* mode_paint=find_method(cc,name,desc,false);
        constexpr int16_t mode_entry[]={0xb2,operand,operand,0x4c,0xb2,operand,operand};
        constexpr int16_t mode_tail[]={0x2a,0xb8,operand,operand,0xb1};
        if(!mode_paint||mode_paint->class_id!=cc||!match(*mode_paint,0,mode_entry)||
           !match(*mode_paint,89,mode_tail)||!member(*mode_paint,90,10,cls,name,desc)||
           desc!=paint->desc)return false;
        const auto race_class=VMS_CL(g_class_index).find(cls);
        if(race_class==VMS_CL(g_class_index).end())return false;
        const int rc=race_class->second;
        const auto* race_paint=find_method(rc,name,desc,false);
        if(!race_paint||race_paint->class_id!=rc||
           !member(*mode_paint,0,9,cls,name,desc)||cls!=classes[rc].name)return false;
        const auto* driver_field=field(*mode_paint,0,rc,desc,true);
        if(!driver_field||classes[rc].init_state!=2||size_t(driver_field->slot)>=classes[rc].statics.size())
            return false;
        const int driver=classes[rc].statics[driver_field->slot].ref;
        if(!object(driver)||desc!=object_type(heap[driver].cls)||
           driver_field!=field(*race_paint,584,rc,desc,true)||
           driver_field!=field(*race_paint,774,rc,desc,true)||
           !guard(2,0,driver_field,driver,true))return false;
        constexpr int16_t race_start[]={0xb2,operand,operand,0x05,0xb6,operand,operand};
        constexpr int16_t state_getter[]={0x2a,0xb4,operand,operand,0xac};
        const int dc=heap[driver].cls;
        if(!match(*race_paint,774,race_start)||!member(*race_paint,587,10,cls,name,desc)||
           cls!=classes[dc].name||desc!="()I")return false;
        const auto* getter=find_method(dc,name,desc,true);
        if(!getter||getter->class_id!=dc||getter->code.size()!=5||!match(*getter,0,state_getter)||
           !member(*getter,1,9,cls,name,desc)||desc!="I")return false;
        const auto state_class=VMS_CL(g_class_index).find(cls);
        if(state_class==VMS_CL(g_class_index).end()||!class_assignable(dc,state_class->second)||
           !guard(3,driver,field(*getter,1,state_class->second,"I",false),2))return false;
    } else if(pc==104) {
        constexpr int16_t mode_switch[]={0xb2,operand,operand,0xaa,0,0,0,104,
            0,0,0,1,0,0,0,2,0,0,0,21,0,0,0,96};
        constexpr int16_t case_repaint[]={0xb2,operand,operand,0x59,0x4b,0xb6,operand,operand,0xb1};
        constexpr int16_t pause[]={0x2a,0xb4,operand,operand,0x9a,0x07,0xdf};
        if(!match(*method,0,mode_switch)||!match(*method,99,case_repaint)||!match(*paint,7,pause)||
           !guard(0,0,field(*method,0,mc,"I",true),2)||
           !guard(1,0,field(*method,99,mc,object_type(cc),true),canvas,true)||
           !guard(2,canvas,field(*paint,8,cc,"Z",false),0))return false;
    } else if(pc==9) {
        constexpr int16_t task_repaint[]={0x2a,0xb4,operand,operand,0xb4,operand,operand,0x59,0x4b,
            0xb6,operand,operand,0x2a,0xb4,operand,operand,0xb4,operand,operand,0x05,0xa0,0x01,0x25};
        constexpr int16_t paint_state[]={0x2a,0xb4,operand,operand,0xb4,operand,operand,0x05,0xa0,0x0c,0x59,
            0x2a,0xb4,operand,operand,0xb4,operand,operand,0x9a,0x0b,0xc5};
        const auto* state=field(*method,16,mc,"I",false);
        const auto* canvas_midlet=field(*method,13,cc,object_type(mc),false);
        if(!match(*method,0,task_repaint)||!match(*paint,1214,paint_state)||
           !state||state!=field(*paint,1218,mc,"I",false)||
           !canvas_midlet||canvas_midlet!=field(*paint,1215,cc,object_type(mc),false)||
           canvas_midlet!=field(*paint,1226,cc,object_type(mc),false)||
           !guard(0,task,field(*method,1,tc,object_type(mc),false),midlet,true)||
           !guard(1,midlet,field(*method,4,mc,object_type(cc),false),canvas,true)||
           !guard(2,canvas,canvas_midlet,midlet,true)||
           !guard(3,midlet,state,2)||!guard(4,midlet,field(*paint,1229,mc,"Z",false),0))return false;
    } else if(pc==47) {
        constexpr int16_t task_repaint[]={0x2a,0xb4,operand,operand,0xb4,operand,operand,0xb4,operand,operand,
            0x05,0xa0,0x00,0x12,0x2a,0xb4,operand,operand,0xb4,operand,operand,0x59,0x4b,
            0xb6,operand,operand,0xb8,operand,operand,0xb1};
        constexpr int16_t paint_state[]={0x2a,0xb4,operand,operand,0x9a,0x19,0xf8};
        if(!match(*method,24,task_repaint)||!match(*paint,0,paint_state)||
           !member(*method,50,10,cls,name,desc)||cls!="java/lang/System"||name!="gc"||desc!="()V"||
           !member(*method,28,9,cls,name,desc)||cls!=classes[mc].name||
           desc.size()<3||desc.front()!='L'||desc.back()!=';')return false;
        const auto* menu_field=field(*method,28,mc,desc,false);
        if(!menu_field||size_t(menu_field->slot)>=heap[midlet].fields.size())return false;
        const int menu=heap[midlet].fields[menu_field->slot].ref;
        if(!object(menu)||desc!=object_type(heap[menu].cls)||
           !guard(0,task,field(*method,25,tc,object_type(mc),false),midlet,true)||
           field(*method,25,tc,object_type(mc),false)!=field(*method,39,tc,object_type(mc),false)||
           !guard(1,midlet,menu_field,menu,true)||
           !guard(2,midlet,field(*method,42,mc,object_type(cc),false),canvas,true)||
           !guard(3,menu,field(*method,31,heap[menu].cls,"I",false),2)||
           !guard(4,canvas,field(*paint,1,cc,"I",false),0))return false;
    } else return false;
    return async_timer_isolated(out,t);
}
