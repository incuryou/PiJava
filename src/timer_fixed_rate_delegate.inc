// The TimerTask calls an interface on its controller. The controller performs
// input and update, then requests a repaint on its own current Canvas.
static bool timer_bind_fixed_rate_delegate(const JavaThreadContext& thread,const std::vector<Frame>& frames,
                                           int canvas,const Method& native,TimerFrameTask& task) {
    if(speed_period_us()!=16667||startup_live()||&frames!=&thread.frames||frames.size()!=4||
       !native.native||native.name!="repaint"||native.desc!="()V")return false;
    const auto& queue=frames[1];
    const auto& delegate=frames[2];
    const auto& update=frames.back();
    if(!queue.method||queue.op_pc!=289||queue.pc!=292||queue.locals.size()<2||
       !delegate.method||delegate.locals.empty()||delegate.op_pc!=4||delegate.pc!=9||
       !update.method||update.locals.empty()||update.op_pc!=74||update.pc!=77||
       delegate.method->flags!=0x0011||update.method->flags!=0x0011||
       !delegate.method->handlers.empty()||!update.method->handlers.empty())return false;
    constexpr int cp=-1;
    if(delegate.method->code.size()!=10||
       !frame_wait_bytes(*delegate.method,0,{0x2a,0xb4,cp,cp,0xb9,cp,cp,1,0,0xb1})||
       !frame_wait_bytes(*update.method,0,{0x2a,0xb4,cp,cp,0x99,0,73,0x2a,0x4b,0xb2,cp,cp,0x3c,
         0xb2,cp,cp,0xb6,cp,cp,0xb3,cp,cp,0x1b,0xb2,cp,cp,0x82,0x1b,0x02,0x82,0x7e,0xb3,cp,cp,
         0x1b,0xb2,cp,cp,0x82,0x1b,0x7e,0xb3,cp,cp,0x1b,0xb2,cp,cp,0x7e,0xb3,cp,cp,
         0xb8,cp,cp,0x5c,0x41,0xb3,cp,cp,0x2a,0xb4,cp,cp,0x99,0,7,0x2a,0xb6,cp,cp,
         0xb2,cp,cp,0xb6,cp,cp,0xb1})||
       frame_wait_operand(*update.method,13,0xb2)!=frame_wait_operand(*update.method,71,0xb2))return false;
    if(!timer_drawing_task(thread,task,true)||task.period_ms!=40||task.task!=delegate.locals[0].ref||
       task.task!=queue.locals[1].ref||task.queue!=queue.locals[0].ref)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const int controller=update.locals[0].ref;
    if(controller<=0||size_t(controller)>=heap.size())return false;
    const int cc=heap[canvas].cls,rc=heap[controller].cls,tc=heap[task.task].cls;
    const int base=update.method->class_id;
    if(cc<0||rc<0||tc<0||tc!=delegate.method->class_id||
       find_method(cc,"repaint","()V",true)!=&native||
       classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_member(classes[base],frame_wait_operand(*update.method,52,0xb8),
                          "java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(classes[base],frame_wait_operand(*update.method,74,0xb6),
                          "javax/microedition/lcdui/Canvas","repaint","()V"))return false;
    const auto& code=delegate.method->code;
    const int invoke=(int(code[5])<<8)|code[6];
    std::string iface,name,desc;
    if(!pacing_resolve_member(classes[tc],invoke,iface,name,desc,true)||
       desc!="()V"||!type_compatible(controller,iface)||find_method(rc,name,desc,true)!=update.method)return false;
    std::string update_owner,update_name,update_desc;
    if(!pacing_resolve_member(classes[base],frame_wait_operand(*update.method,68,0xb6),
                              update_owner,update_name,update_desc)||
       update_owner!=classes[base].name||update_desc!="()V")return false;
    const auto* stage_dispatch=find_method(rc,update_name,update_desc,true);
    if(!stage_dispatch||stage_dispatch->class_id!=rc||stage_dispatch->code.size()!=544||
       !frame_wait_bytes(*stage_dispatch,0,{0x2a,0xb4,cp,cp,0xab})||
       ru32(stage_dispatch->code.data()+8)!=535||ru32(stage_dispatch->code.data()+12)!=2||
       ru32(stage_dispatch->code.data()+16)!=16||ru32(stage_dispatch->code.data()+24)!=17||
       !frame_wait_bytes(*stage_dispatch,539,{0x2a,0xb7,cp,cp,0xb1}))return false;
    const int stage_base=classes[rc].super_id;
    if(stage_base<0||!frame_wait_member(classes[rc],frame_wait_operand(*stage_dispatch,540,0xb7),
                                       classes[stage_base].name.c_str(),update_name.c_str(),update_desc.c_str()))
        return false;
    const auto* tick=find_method(stage_base,update_name,update_desc,false);
    if(!tick||tick->code.size()!=831||
       !frame_wait_bytes(*tick,0,{0xb2,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0xaa})||
       ru32(tick->code.data()+16)!=0||ru32(tick->code.data()+20)!=14||
       ru32(tick->code.data()+24+7*4)!=603||
       !frame_wait_bytes(*tick,613,{0x2a,0x4b,0xb2,cp,cp,0x99,0,10,0x2a,0xb4,cp,cp,0xb6,cp,cp}))
        return false;
    const auto* receiver=timer_counter_field(*delegate.method,1,0xb4,tc,"L"+iface+";");
    const auto* active=timer_counter_field(*update.method,1,0xb4,base,"Z");
    const auto* enabled=timer_counter_field(*update.method,61,0xb4,base,"Z");
    const auto* display=timer_counter_field(*update.method,71,0xb2,base,"L"+classes[cc].name+";");
    const auto* mode=timer_counter_field(*tick,7,0xb4,tick->class_id,"B");
    if(!receiver||!active||!enabled||!display||!mode||
       !frame_wait_member(classes[rc],frame_wait_operand(*stage_dispatch,540,0xb7),
                          classes[tick->class_id].name.c_str(),tick->name.c_str(),tick->desc.c_str())||
       timer_counter_field(*stage_dispatch,1,0xb4,tick->class_id,"B")!=mode)return false;
    task.async_canvas=canvas;
    task.canvas_generation=heap[canvas].generation;
    task.fixed_rate_delegate=true;
    task.scene_guards[0]={task.task,tc,receiver->slot,controller,task.task_generation,true};
    task.scene_guards[1]={controller,rc,active->slot,1,heap[controller].generation,false};
    task.scene_guards[2]={controller,rc,enabled->slot,1,heap[controller].generation,false};
    task.scene_guards[3]={0,base,display->slot,canvas,0,true};
    task.scene_guards[4]={controller,rc,mode->slot,7,heap[controller].generation,false};
    return async_timer_isolated(task,thread);
}
