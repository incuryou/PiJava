// Retain the visible request when a fixed-delay callback also refreshes its
// retained menu Canvas. The regular repaint queue still coalesces both calls.
struct CoalescedTimerRoute {
    int visible_receiver, visible_call, selector, menu_receiver, menu_call;
};
static CoalescedTimerRoute timer_coalesced_route(const Method& run) {
    constexpr int cp=-1;
    if(run.code.size()==116&&timer_dispatch_match(run,28,
       {0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb4,cp,cp,0x05,0xa0,0,43,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb6,cp,cp})&&
       timer_dispatch_match(run,54,{0x2b,0xb4,cp,cp,0x11,3,232,0xa2,0,16,0x2b,0x59,0xb4,cp,cp,
           0x04,0x60,0xb5,cp,cp,0xa7,0,8,0x2b,0x04,0xb5,cp,cp})&&
       timer_dispatch_match(run,82,{0xb2,cp,cp,0x10,11,0xa0,0,16})&&
       timer_dispatch_match(run,103,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb6,cp,cp,0xb1}))
        return {42,51,82,103,112};
    if(run.code.size()==95&&timer_dispatch_match(run,31,
       {0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb4,cp,cp,0x05,0xa0,0,18,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb6,cp,cp,0xb8,cp,cp})&&
       timer_dispatch_match(run,60,{0xb2,cp,cp,0x10,12,0xa0,0,14})&&
       timer_dispatch_match(run,79,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb6,cp,cp,0xb8,cp,cp,0xb1}))
        return {45,54,60,79,88};
    if(run.code.size()==110&&timer_dispatch_match(run,26,
       {0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb4,cp,cp,0x05,0xa0,0,15,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb6,cp,cp})&&
       timer_dispatch_match(run,52,{0xb2,cp,cp,0x10,11,0xa0,0,42})&&
       timer_dispatch_match(run,99,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb6,cp,cp,0xb1}))
        return {40,49,52,99,106};
    return {};
}

static bool timer_bind_coalesced_repaint(const JavaThreadContext& owner,const std::vector<Frame>& stack,
                                        int canvas,const Method& native,const TimerFrameTask& pending,TimerFrameTask& out) {
    if(VMS_EXEC(g_speed_cap)!=60||startup_live()||r4::state.active||VMS_RS(g_paint_depth)||
       &stack!=&owner.frames||stack.size()<2||!native.native||native.name!="repaint"||native.desc!="()V")return false;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto live=[&](int ref){return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls>=0&&!heap[ref].is_array;};
    if(!live(canvas)||!live(owner.ref)||classes[native.class_id].name!="javax/microedition/lcdui/Canvas"||
       find_method(heap[canvas].cls,"repaint","()V",true)!=&native)return false;
    const bool trailing=VMS_RS(g_repaint);
    const bool clipped=trailing&&stack.back().method&&stack.back().method->desc=="(IIII)V";
    if(stack.size()<(clipped?4u:2u))return false;
    const auto& tick=stack[stack.size()-(clipped?3:1)];
    const auto& queue=stack[stack.size()-(clipped?4:2)];
    const auto* run=tick.method;
    if(!run||run->name!="run"||run->desc!="()V"||run->flags!=0x0011||!run->handlers.empty()||
       tick.pc!=tick.op_pc+3||!tick.stack.empty()||tick.locals.size()<2||!queue.method||
       queue.op_pc!=289||queue.pc!=292||queue.locals.size()<2||!queue.stack.empty()||
       classes[queue.method->class_id].name!="java/util/TimerQueue"||queue.method->name!="run"||
       queue.method->desc!="()V")return false;
    const auto route=timer_coalesced_route(*run);
    if(!route.visible_call||tick.op_pc!=(trailing?route.menu_call:route.visible_call))return false;
    const int midlet=VMS_EXEC(g_midlet),q=queue.locals[0].ref,task=queue.locals[1].ref;
    if(!live(midlet)||!live(q)||!live(task)||heap[q].cls!=queue.method->class_id||
       classes[heap[owner.ref].cls].name!="java/lang/Thread"||
       thread_field(owner.ref,"target","Ljava/lang/Runnable;").ref!=q)return false;
    const int tc=heap[task].cls,mc=heap[midlet].cls;
    if(run->class_id!=tc||classes[tc].super_id<0||classes[classes[tc].super_id].name!="java/util/TimerTask"||
       find_method(tc,"run","()V",true)!=run)return false;
    const auto type=[&](int cls){return "L"+classes[cls].name+";";};
    const auto member=[&](const Method& m,int pc,int tag,std::string& cls,std::string& name,std::string& desc) {
        const int index=timer_dispatch_operand(m,pc);
        const auto& source=classes[m.class_id];
        return index>0&&size_t(index)<source.cp.size()&&source.cp[index].tag==tag&&
            pacing_resolve_member(source,index,cls,name,desc);
    };
    const auto get=[&](int ref,const Field* field) {
        return field&&size_t(field->slot)<heap[ref].fields.size()?heap[ref].fields[field->slot]:Value{};
    };
    int64_t period=0,scheduled=0;
    if(!timer_field_long(task,"period",period,true)||period!=-100||
       !timer_field_long(task,"scheduledTime",scheduled,true)||scheduled<=0)return false;
    std::string cls,name,desc;
    if(route.visible_call==54) {
        const auto gc=[&](int pc) {
            return member(*run,pc,10,cls,name,desc)&&cls=="java/lang/System"&&name=="gc"&&desc=="()V";
        };
        if(!gc(57)||!gc(91))return false;
    }
    if(!member(*run,tick.op_pc,10,cls,name,desc)||desc!="()V")return false;
    if(trailing) {
        if(pending.coalesced_canvas!=canvas||pending.requested_us||pending.task!=task||pending.queue!=q||
           pending.scheduled_ms!=scheduled||VMS_EXEC(g_repaint_owner_ref)!=owner.ref||
           VMS_EXEC(g_repaint_yield_canvas)!=pending.async_canvas||!async_timer_isolated(pending,owner))return false;
        if(clipped) {
            const auto& helper=stack[stack.size()-2];
            const auto& clip=stack.back();
            constexpr int cp=-1;
            if(cls!=classes[heap[canvas].cls].name||!helper.method||helper.method->class_id!=heap[canvas].cls||
               find_method(heap[canvas].cls,name,desc,true)!=helper.method||!helper.method->handlers.empty()||
               helper.method->code.size()!=13||helper.op_pc!=9||helper.pc!=12||helper.locals.empty()||
               helper.locals[0].ref!=canvas||!helper.stack.empty()||
               !timer_dispatch_match(*helper.method,0,{0x2a,0x03,0x03,0x11,1,64,0x11,1,64,0xb6,cp,cp,0xb1})||
               !member(*helper.method,9,10,cls,name,desc)||name!="repaint"||desc!="(IIII)V"||
               cls!=classes[heap[canvas].cls].name||find_method(heap[canvas].cls,name,desc,true)!=clip.method||
               classes[clip.method->class_id].name!="javax/microedition/lcdui/Canvas"||clip.op_pc!=48||clip.pc!=51||
               clip.locals.size()<5||clip.locals[0].ref!=canvas||!clip.stack.empty())return false;
            constexpr int area[]{0,0,320,320};
            for(size_t i=0;i<std::size(area);++i) {
                const auto value=clip.locals[i+1];
                if(value.ref||value.is_long||value.i!=area[i])return false;
            }
        } else if(name!="repaint"||(cls!=classes[heap[canvas].cls].name&&cls!="javax/microedition/lcdui/Canvas")||
                  tick.locals[1].ref!=canvas)return false;
        out=pending;
        out.requested_us=paint_clock_us();
        return true;
    }
    if(canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||tick.locals[1].ref!=canvas||
       name!="repaint"||(cls!=classes[heap[canvas].cls].name&&cls!="javax/microedition/lcdui/Canvas"))return false;
    const auto* app=timer_dispatch_field(*run,route.visible_receiver+1,tc,type(mc));
    const auto* visible=timer_dispatch_field(*run,route.visible_receiver+4,mc,type(heap[canvas].cls));
    if(!app||!visible||app!=timer_dispatch_field(*run,route.menu_receiver+1,tc,type(mc))||
       get(task,app).ref!=midlet||get(midlet,visible).ref!=canvas||
       !member(*run,route.menu_receiver+4,9,cls,name,desc))return false;
    const auto* menu_field=timer_dispatch_field(*run,route.menu_receiver+4,mc,desc);
    const int menu=get(midlet,menu_field).ref;
    if(!live(menu)||menu==canvas||desc!=type(heap[menu].cls)||
       menu_field!=timer_dispatch_field(*run,4,mc,desc)||
       menu_field!=timer_dispatch_field(*run,route.visible_receiver-10,mc,desc))return false;
    const auto* mode=timer_dispatch_field(*run,route.visible_receiver-7,heap[menu].cls,"I");
    if(!mode||mode!=timer_dispatch_field(*run,7,heap[menu].cls,"I")||
       app!=timer_dispatch_field(*run,1,tc,type(mc))||
       app!=timer_dispatch_field(*run,route.visible_receiver-13,tc,type(mc)))return false;
    if(!member(*run,route.selector,9,cls,name,desc)||cls!=classes[mc].name||desc!="I")return false;
    const auto* selector=find_field(mc,name,desc);
    if(!selector||selector->owner!=mc||!selector->is_static||selector->slot<0||(selector->flags&0x0040)||
       size_t(selector->slot)>=classes[mc].statics.size())return false;
    const auto state=classes[mc].statics[selector->slot];
    if(state.ref||state.is_long||state.i==run->code[route.selector+4])return false;
    const int cc=heap[canvas].cls;
    const auto* paint=find_method(cc,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    const auto* key=find_method(cc,"keyPressed","(I)V",true);
    if(!paint||!key||paint->class_id!=cc||key->class_id!=cc)return false;
    constexpr int cp=-1;
    int scene_pc=1,scene_value=1;
    const Field* interactive=nullptr;
    int interactive_value=0;
    if(route.visible_call==51) {
        if(!timer_dispatch_match(*paint,54,{0x2a,0xb4,cp,cp,0xab})||
           !timer_dispatch_match(*key,64,{0x2a,0xb4,cp,cp,0xab})||
           timer_dispatch_field(*paint,55,cc,"I")!=timer_dispatch_field(*key,65,cc,"I")||
           !timer_dispatch_match(*paint,3410,{0x2a,0xb4,cp,cp,0xab})||
           !timer_dispatch_match(*key,88,{0x2a,0xb4,cp,cp,0xab}))return false;
        interactive=timer_dispatch_field(*paint,3411,cc,"I");
        if(!interactive||interactive!=timer_dispatch_field(*key,89,cc,"I"))return false;
        interactive_value=1;
        scene_pc=55;scene_value=0;
    } else if(route.visible_call==54) {
        if(!timer_dispatch_match(*paint,0,{0x2a,0xb4,cp,cp,0xaa})||
           !timer_dispatch_match(*key,198,{0x2a,0xb4,cp,cp,0x04,0xa0,0,86})||
           timer_dispatch_field(*paint,1,cc,"I")!=timer_dispatch_field(*key,199,cc,"I")||
           !timer_dispatch_match(*paint,199,{0x2a,0xb4,cp,cp,0x9a,0x20,0x18})||
           !timer_dispatch_match(*key,230,{0x2a,0x2a,0xb4,cp,cp,0x99}))return false;
        interactive=timer_dispatch_field(*paint,200,cc,"Z");
        if(!interactive||interactive!=timer_dispatch_field(*key,232,cc,"Z"))return false;
    } else {
        if(!timer_dispatch_match(*paint,11,{0x2a,0xb4,cp,cp,0x9a,0x20,0x44,0x2a,0xb4,cp,cp,0x9a,0x20,0x3d})||
           !timer_dispatch_match(*paint,52,{0x2a,0xb4,cp,cp,0xab}))return false;
        scene_pc=53;scene_value=0;
    }
    const auto* scene=timer_dispatch_field(*paint,scene_pc,cc,"I");
    if(!scene)return false;
    out={q,task,heap[q].generation,heap[task].generation,100,scheduled};
    out.async_canvas=canvas;out.canvas_generation=heap[canvas].generation;
    out.async_midlet=midlet;out.midlet_generation=heap[midlet].generation;
    out.task_midlet_slot=app->slot;out.midlet_canvas_slot=visible->slot;
    out.dispatch_holder_slot=menu_field->slot;out.dispatch_holder_class=heap[menu].cls;
    out.dispatch_mode_slot=mode->slot;out.dispatch_mode=2;
    out.coalesced_canvas=menu;
    out.coalesced_generation=heap[menu].generation;
    out.scene_guards[0]={midlet,mc,menu_field->slot,menu,heap[midlet].generation,true};
    out.scene_guards[1]={0,mc,selector->slot,state.i};
    out.scene_guards[2]={canvas,cc,scene->slot,scene_value,heap[canvas].generation,false};
    if(interactive)out.scene_guards[3]={canvas,cc,interactive->slot,interactive_value,heap[canvas].generation,false};
    if(route.visible_call==49) {
        const auto* stopped=timer_dispatch_field(*paint,12,cc,"Z");
        const auto* paused=timer_dispatch_field(*paint,19,cc,"Z");
        if(!stopped||!paused)return false;
        out.scene_guards[3]={canvas,cc,stopped->slot,0,heap[canvas].generation,false};
        out.scene_guards[4]={canvas,cc,paused->slot,0,heap[canvas].generation,false};
    }
    return async_timer_isolated(out,owner);
}
