static void speed_fixed_step_drawn(JavaThreadContext& owner,int canvas,bool clean){
    if(!speed_period_us()||owner.frames.empty())return;
    const auto& caller=owner.frames.back();
    if(caller.method&&!caller.locals.empty()&&(caller.locals[0].ref==canvas||
       (caller.op_pc==239&&caller.method->code.size()==328&&caller.locals[0].ref==VMS_EXEC(g_midlet))))
        owner.fixed_step_paint={caller.method,owner.owned_draws,caller.op_pc,clean};
}

// Bind the loop's elapsed clock and its remainders to actual VM fields once.
static const FixedStepBinding& speed_fixed_step_binding(Method& method,int sleep,int64_t requested){
    auto& binding=method.fixed_step;
    if(binding.scanned_sleep==sleep)return binding;
    binding={};binding.scanned_sleep=sleep;
    if(method.native||(method.flags&0x0028)||method.desc!="()V")return binding;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto valid=[&](int cp,int tag){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==tag;};
    auto call=[&](int cp,const char* owner,const char* name,const char* desc){
        std::string c,n,d;
        return valid(cp,10)&&pacing_resolve_member(cls,cp,c,n,d)&&c==owner&&n==name&&d==desc;
    };
    auto constant=[&](int cp){return valid(cp,5)?cls.cp[cp].l:int64_t(0);};
    auto caught=[&](int cp,bool paint){
        if(!valid(cp,7))return false;
        const auto n=cp_class(cls,cp);
        if(paint&&n=="java/lang/RuntimeException")return true;
        return n=="java/lang/Exception"||n=="java/lang/InterruptedException"||n=="java/lang/Throwable";
    };
    const auto loop=recognize_fixed_step_loop(method.code,sleep,requested,call,constant,method.handlers,caught);
    if(!loop.step_ms)return binding;
    for(const char* name:{"repaint","serviceRepaints"}){
        const auto* resolved=find_method(method.class_id,name,"()V",true);
        if(!resolved||!resolved->native||VMS_CL(g_classes)[resolved->class_id].name!="javax/microedition/lcdui/Canvas")return binding;
    }
    auto cp_at=[](const std::vector<uint8_t>& bytes,int pc){return (int(bytes[pc+1])<<8)|bytes[pc+2];};
    auto slot=[&](int cp,const char* desc){
        std::string c,n,d;
        if(!valid(cp,9)||!pacing_resolve_member(cls,cp,c,n,d)||c!=cls.name||d!=desc)return -1;
        const auto* f=find_field(method.class_id,n,d);
        return f&&f->owner==method.class_id&&f->is_static&&!(f->flags&0x0040)?f->slot:-1;
    };
    const int helper_cp=cp_at(method.code,loop.helper_pc);
    std::string c,n,d;
    if(!valid(helper_cp,10)||!pacing_resolve_member(cls,helper_cp,c,n,d)||c!=cls.name)return binding;
    const bool static_call=method.code[loop.helper_pc]==0xb8;
    const bool receiver=method.code[loop.helper_pc-1]==0x2a;
    const std::string expected=static_call&&receiver?"(L"+cls.name+";)J":"()J";
    const auto* helper=d==expected?find_method(method.class_id,n,d,false):nullptr;
    if(!helper||helper->native||(helper->flags&0x0020)||bool(helper->flags&0x0008)!=static_call||!helper->handlers.empty())return binding;

    const auto& code=helper->code;
    if(code.size()<15||code[0]!=0xb8||!call(cp_at(code,0),"java/lang/System","currentTimeMillis","()J")||
       code[3]!=0x5c||code[5]!=0xb2||code[8]!=0x65)return binding;
    const bool first_local=static_call&&!receiver;
    const int t_store=first_local?0x3f:0x40, t_load=first_local?0x1e:0x1f;
    const int d_store=first_local?0x41:0x42, d_load=first_local?0x20:0x21;
    if(code[4]!=t_store)return binding;
    int stamp=10;
    if(code[9]==0x5c){
        // A guarded auxiliary rate calculation may run before saving now.
        if(code.size()<29||code[10]!=d_store||code[11]!=0x09||code[12]!=0x94||code[13]!=0x99||
           cp_at(code,13)!=11||code[16]!=0x14||code[19]!=d_load||code[20]!=0x6d||code[21]!=0xb3)return binding;
        stamp=24;
    }else if(code[9]!=d_store)return binding;
    const int anchor_cp=cp_at(code,5),anchor=slot(anchor_cp,"J");
    if(anchor<0||code[stamp]!=t_load||code[stamp+1]!=0xb3||cp_at(code,stamp+1)!=anchor_cp||
       (loop.clock_store_pc>=0&&slot(cp_at(method.code,loop.clock_store_pc),"J")!=anchor))return binding;
    const int clamp=int(code.size())-14, body=stamp+4;
    if(clamp<body||code[clamp]!=d_load||code[clamp+1]!=0x14||code[clamp+4]!=0x94||
       code[clamp+5]!=0x9c||cp_at(code,clamp+5)!=5||code[clamp+8]!=d_load||code[clamp+9]!=0xad||
       code[clamp+10]!=0x14||cp_at(code,clamp+10)!=cp_at(code,clamp+1)||code[clamp+13]!=0xad||
       constant(cp_at(code,clamp+1))<loop.step_ms)return binding;
    const int delta_local=first_local?2:3;
    std::vector<int> starts,targets;
    for(int pc=body;pc<clamp;){
        const int size=jvm_op_length(code,pc);
        if(size<=0||pc+size>clamp)return binding;
        starts.push_back(pc);
        const int op=code[pc];
        if(op==0xb3&&slot(cp_at(code,pc),"J")==anchor)return binding;
        // The elapsed value is still the original long at either clamp exit.
        if((op>=0x36&&op<=0x4e)||op==0x84){
            const int local=op>=0x3b&&op<=0x4e?(op-0x3b)%4:code[pc+1];
            const bool wide=op==0x37||op==0x39||(op>=0x3f&&op<=0x42)||(op>=0x47&&op<=0x4a);
            if(local<=delta_local+1&&local+int(wide)>=delta_local)return binding;
        }
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)targets.push_back(pc+int16_t(cp_at(code,pc)));
        else if((op>=0xa8&&op<=0xb1)||op==0xbf||op==0xc4||op==0xc8||op==0xc9)return binding;
        pc+=size;
    }
    starts.push_back(clamp);
    for(int target:targets)if(!std::binary_search(starts.begin(),starts.end(),target))return binding;
    const int acc=slot(loop.accumulator_cp,"I"),active=slot(loop.active_cp,"Z");
    if(acc>=0&&active>=0){
        binding.loop=loop;binding.anchor_slot=anchor;binding.accumulator_slot=acc;binding.active_slot=active;
    }
    return binding;
}

static int64_t speed_fixed_step_sleep_wake_us(int64_t requested){
    auto& t=current_context();
    const auto& stamp=t.fixed_step_paint;
    if(!stamp.method||stamp.draw!=t.owned_draws||!t.frame_due_us||requested>33||t.frames.empty()||
       VMS_EXEC(g_active_stack)!=&t.frames||&t!=VMS_EXEC(g_speed_budget_owner))return 0;
    const auto& fr=t.frames.back();
    const int canvas=VMS_RS(g_current);
    if(fr.method!=stamp.method||fr.stack.size()!=0||fr.locals.empty()||fr.locals[0].ref!=canvas||
       canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size()||VMS_RS(g_shown)!=canvas||VMS_RS(g_repaint)||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas)))return 0;
    if(fr.method->class_id!=VMS_HEAP(g_heap)[canvas].cls)return 0;
    const auto& binding=speed_fixed_step_binding(*fr.method,fr.op_pc,requested);
    const auto& loop=binding.loop;
    const int period=speed_period_us();
    if(!loop.step_ms||loop.sleep_ms!=requested||loop.service_pc!=stamp.service_pc||
       fr.pc!=loop.sleep_pc+3||loop.step_ms*1000<=period)return 0;
    const int owner=fr.method->class_id;
    const auto& c=VMS_CL(g_classes)[owner];
    if(!owned_clock_wait_field(owner,binding.active_slot,false,1)||binding.anchor_slot>=int(c.statics.size())||
       binding.accumulator_slot>=int(c.statics.size()))return 0;
    const auto last=c.statics[binding.anchor_slot],rest=c.statics[binding.accumulator_slot];
    if(!last.is_long||last.l<=0||last.l>INT64_MAX/1000-loop.step_ms||rest.is_long||rest.ref||rest.i<0||rest.i>=loop.step_ms)return 0;
    const auto target=(last.l+loop.step_ms-rest.i)*1000;
    auto proof=speed_owned_clock_prepare(target);
    const uint64_t request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!proof.active||!request||request==UINT64_MAX||last.l*1000>VMS_EXEC(g_game_clock).value_us(proof.started_us))return 0;

    t.frame_prep.arm(canvas,period,fr.method,fr.op_pc);
    const auto due=t.frame_prep.wake_deadline(proof.credit_due_us,proof.started_us,period);
    const auto wake=speed_owned_frame_deadline(due,proof.started_us,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    proof.origin=fr.method;proof.wake_due_us=wake;
    proof.anchor_owner=proof.period_owner=owner;
    proof.anchor_slot=binding.anchor_slot;proof.anchor=last.l;
    proof.period_slot=binding.accumulator_slot;proof.period=rest.i;
    proof.step_active_slot=binding.active_slot;
    proof.deadline_request=request;
    t.frame_due_us=0;t.sleep_paced=true;t.owned_clock_wait=proof;
    return wake;
}


// A directional update services its own repaint, then sleeps for the
// remainder of the requested step. The same helper also serves scripted
// pauses. Bind only the movement calls and the controller's follow-up draw.
static bool sync_movement_frame_site(const JavaThreadContext& t,bool require_direction_held) {
    const auto& frames=t.frames;
    if(frames.size()!=4&&frames.size()!=5)return false;
    const auto& thread=frames[0];
    const auto& runner=frames[1];
    const auto& controller=frames[2];
    const auto& fr=frames.back();
    const int canvas=fr.locals[0].ref,cid=fr.method->class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    constexpr int any=-1;
    if(!thread.method||thread.method->name!="run"||thread.method->desc!="()V"||
       VMS_CL(g_classes)[thread.method->class_id].name!="java/lang/Thread"||
       thread.locals.empty()||thread.locals[0].ref!=t.ref||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas||
       !runner.method||runner.method->class_id!=cid||runner.method->name!="run"||runner.method->desc!="()V"||
       runner.method->flags!=0x0011||runner.method->code.size()!=370||runner.op_pc!=300||
       runner.locals.empty()||runner.locals[0].ref!=canvas||
       !controller.method||controller.method->class_id!=cid||controller.method->desc!="(I)Z"||
       controller.method->flags!=0x0002||controller.method->code.size()!=682||controller.locals.size()!=4||
       controller.locals[0].ref!=canvas||controller.locals[2].ref||controller.locals[2].is_long||
       fr.method->flags!=0x0002||fr.method->desc!="(I)V"||fr.method->handlers.size()!=1||
       !frame_wait_bytes(*fr.method,0,{0xb8,any,any,0x41,0x2a,0xb6,any,any,0x2a,0xb6,any,any,
           0xb8,any,any,0x20,0x65,0x5c,0x41,0x1b,0x85,0x94,0x9c,0,12,
           0x1b,0x85,0x20,0x65,0xb8,any,any,0xb1,0x57,0xb1})||
       !frame_wait_bytes(*runner.method,296,{0x2a,0xb2,any,any,0xb7,any,any,0x9a,0,50})||
       !frame_wait_bytes(*controller.method,60,{0xb2,any,any,0x04,0xa0,0,30,0xb2,any,any,0x9a,0,24})||
       !frame_wait_bytes(*controller.method,645,{0x2a,0x11,0,200,0xb7,any,any,0xb2,any,any,0x99,0,9}))return false;

    const auto cp=[](const Method& method,int pc,int opcode){return frame_wait_operand(method,pc,opcode);};
    auto calls=[&](const Frame& caller,int pc,const Method& target){
        return wrapped_wait_method(cls,cp(*caller.method,pc,0xb7),nullptr,target.desc.c_str(),false)==&target;
    };
    const auto& handler=fr.method->handlers.front();
    const auto& helper=*fr.method;
    const char* canvas_api="javax/microedition/lcdui/Canvas";
    if(handler.start!=25||handler.end!=32||handler.pc!=33||
       !frame_wait_catch_is(cls,handler.catch_cp,"java/lang/InterruptedException")||
       !frame_wait_member(cls,cp(helper,0,0xb8),"java/lang/System","currentTimeMillis","()J")||
       cp(helper,0,0xb8)!=cp(helper,12,0xb8)||
       !frame_wait_member(cls,cp(helper,5,0xb6),canvas_api,"repaint","()V")||
       !frame_wait_member(cls,cp(helper,9,0xb6),canvas_api,"serviceRepaints","()V")||
       !frame_wait_member(cls,cp(helper,29,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_visible_receiver(runner,canvas)||!calls(runner,300,*controller.method))return false;

    const int action=controller.locals[2].i;
    const int step=action==2?233:action==5?331:action==1?429:action==6?528:0;
    int64_t scene=0,mode=0,released=0;
    if(!step||!frame_wait_static_int(controller,cp(*controller.method,60,0xb2),scene,"B")||scene!=1||
       !frame_wait_static_int(controller,cp(*controller.method,67,0xb2),mode,"B")||mode!=0)return false;
    // A release changes the next Java step after this already completed draw.
    if(require_direction_held&&
       (!frame_wait_static_int(controller,cp(*controller.method,652,0xb2),released,"Z")||released))return false;
    if(frames.size()==4)return controller.op_pc==649&&calls(controller,649,helper);
    const auto& movement=frames[3];
    return movement.method&&movement.method->class_id==cid&&movement.method->desc=="(I)V"&&
        movement.method->flags==0x0002&&movement.locals.size()==5&&movement.locals[0].ref==canvas&&
        movement.locals[1].i==action&&movement.locals[2].i==1&&movement.op_pc==step&&
        controller.op_pc==569&&frame_wait_bytes(*controller.method,567,{0x2a,0x1c,0xb7,any,any,0xa7,0,73})&&
        frame_wait_bytes(*movement.method,step-4,{0x2a,0x11,0,200,0xb7,any,any})&&
        calls(controller,569,*movement.method)&&calls(movement,step,helper);
}

static int64_t speed_sync_movement_frame_wake(JavaThreadContext& t,int64_t requested) {
    const auto& stamp=t.fixed_step_paint;
    if(VMS_EXEC(g_speed_cap)!=60||requested<=120||requested>200||!stamp.clean||
       stamp.service_pc!=9||stamp.draw!=t.owned_draws||!t.frame_due_us||t.frames.empty()||
       VMS_EXEC(g_active_stack)!=&t.frames||&t!=VMS_EXEC(g_speed_budget_owner))return 0;
    const auto& fr=t.frames.back();
    if(!fr.method||fr.method!=stamp.method||fr.method->code.size()!=35||fr.op_pc!=29||fr.pc!=32||
       !fr.stack.empty()||fr.locals.size()!=5||fr.locals[1].ref||fr.locals[1].is_long||fr.locals[1].i!=200||
       !fr.locals[2].is_long||fr.locals[2].l!=200-requested)return 0;
    const int canvas=fr.locals[0].ref;
    const int64_t now=paint_clock_us(),age=now-VMS_EXEC(g_speed_last_paint_us);
    if(canvas<=0||size_t(canvas)>=VMS_HEAP(g_heap).size()||VMS_HEAP(g_heap)[canvas].cls!=fr.method->class_id||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||VMS_RS(g_repaint)||age<0||age>60000||
       !(VMS_DIAG(g_p1).draw_canvas==resource_key_of(canvas))||!long_frame_environment(t)||
       !frame_wait_real_clock()||startup_live()||g_timer_clock_owner||!sync_movement_frame_site(t,true))return 0;
    const int64_t due=std::max(now+1000,t.frame_due_us);
    if(due-now>=requested*1000)return 0;
    const auto& p1=VMS_DIAG(g_p1);
    if(!p1.request_id||p1.pending_first_id||p1.completed_id!=p1.request_id||
       p1.completed_first_id!=p1.completed_id)return 0;
    t.movement_sleep={fr.method,canvas,VMS_HEAP(g_heap)[canvas].generation,
        resver::g_epoch,t.owned_draws,p1.request_id,VMS_EXEC(g_game_clock).real_us,due};
    t.frame_due_us=0;
    return due;
}

static void refresh_movement_sleep(JavaThreadContext& t) {
    if(!movement_sleep_owns_wake(t)){t.movement_sleep={};return;}
    const auto& s=t.movement_sleep;
    const auto& heap=VMS_HEAP(g_heap);
    const auto age=paint_clock_us()-VMS_EXEC(g_speed_last_paint_us);
    if(age>=0&&age<=60000&&VMS_EXEC(g_speed_cap)==60&&long_frame_environment(t,true)&&frame_wait_real_clock()&&
       s.clock_epoch==VMS_EXEC(g_game_clock).real_us&&s.epoch==resver::g_epoch&&!startup_live()&&
       !g_timer_clock_owner&&!VMS_RS(g_repaint)&&!t.interrupt_exception&&
       !thread_interrupted(t.ref)&&&t==VMS_EXEC(g_speed_budget_owner)&&t.owned_draws==s.draw&&
       s.request==VMS_DIAG(g_p1).request_id&&s.canvas==VMS_RS(g_current)&&s.canvas==VMS_RS(g_shown)&&
       s.canvas>0&&size_t(s.canvas)<heap.size()&&heap[s.canvas].generation==s.generation&&
       !t.frames.empty()&&t.frames.back().method==s.method&&t.frames.back().op_pc==29&&
       sync_movement_frame_site(t,false))return;
    t.wake_us=0;
    t.movement_sleep={};
    t.sleep_paced=false;
    const auto now=paint_clock_us();
    g_device_diag.sleeps.retime(t.ref,diag_thread_generation(t),now,t.wake,0,runtime_cause::Route::Unpaced);
    if(wait_trace_on&&t.wait_trace.id)wait_trace_emit(t,"retime","movement_sleep_restore",now,0);
}
