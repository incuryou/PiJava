using PaintSchedule=JavaThreadContext::PaintSchedule;

static const Method* paint_schedule_method(const Class& owner,int index) {
    std::string cls,name,desc;
    if(index<=0||size_t(index)>=owner.cp.size()||owner.cp[index].tag!=10||
       !pacing_resolve_member(owner,index,cls,name,desc))return nullptr;
    const auto found=VMS_CL(g_class_index).find(cls);
    if(found==VMS_CL(g_class_index).end())return nullptr;
    const auto* m=find_method(found->second,name,desc,false);
    return m&&m->class_id==found->second&&!m->native&&!(m->flags&0x0420)?m:nullptr;
}

static const Field* paint_schedule_field(const Method& m,int at,const char* desc,bool stat=false) {
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    return wrapped_wait_field(cls,m.class_id,frame_wait_operand(m,at,m.code[at]),desc,stat,false);
}

static bool paint_schedule_bind(PaintSchedule& s,const Method& loop) {
    constexpr int cp=-1;
    if(loop.code.size()!=175||loop.flags!=0x0011||loop.native||loop.name!="run"||loop.desc!="()V"||
       loop.handlers.size()!=3||!frame_wait_bytes(loop,0,{
           0x2a,0xb4,cp,cp,0xb4,cp,cp,0x9a,0x00,0xa7,0x01,0x3a,0x05,0x09,0x37,0x06,0x01,0x3a,0x08,
           0x19,0x08,0x57,0xb8,cp,cp,0x37,0x06,0x16,0x06,0x40,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x1f,
           0x65,0x5c,0x42,0x0a,0x94,0x9c,0x00,0x5c,0x2a,0xb4,cp,cp,0xb4,cp,cp,0x9a,0x00,0x52,0x2a,
           0xb4,cp,cp,0xb4,cp,cp,0xc6,0x00,0x48,0x2a,0xb4,cp,cp,0xb8,cp,cp,0x59,0x4e,0xc2,
           0x2a,0xb4,cp,cp,0x01,0x3a,0x05,0x09,0x37,0x06,0x01,0x3a,0x08,0x19,0x08,0x57,0xb8,cp,cp,
           0x37,0x06,0x16,0x06,0xb8,cp,cp,0x58,0x2a,0xb4,cp,cp,0x1f,0x14,cp,cp,0x61,0xb5,cp,
           cp,0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb6,cp,cp,0x2d,0xc3,0xa7,0x00,0x2c,0x4c,0x2d,0xc3,
           0x2b,0xbf,0x21,0x14,cp,cp,0x94,0x9e,0x00,0x07,0x14,cp,cp,0x42,0x21,0x14,cp,cp,0x94,
           0x9c,0x00,0x07,0x14,cp,cp,0x42,0xb8,cp,cp,0x57,0x21,0xb8,cp,cp,0xa7,0xff,0x59,0x57,
           0xa7,0xff,0x55,0xb1}))return false;
    const auto& classes=VMS_CL(g_classes);
    const auto& heap=VMS_HEAP(g_heap);
    const auto& rc=classes[loop.class_id];
    const auto& app=classes[heap[s.midlet].cls];
    const auto& cv=classes[heap[s.canvas].cls];
    const std::string app_desc="L"+app.name+";",canvas_desc="L"+cv.name+";";
    const auto& waits=loop.handlers;
    if(waits[0].start!=76||waits[0].end!=127||waits[0].pc!=130||waits[0].catch_cp||
       waits[1].start!=130||waits[1].end!=133||waits[1].pc!=130||waits[1].catch_cp||
       waits[2].start!=159||waits[2].end!=167||waits[2].pc!=170||
       !frame_wait_catch_is(rc,waits[2].catch_cp,"java/lang/Exception"))return false;
    auto lambda=[&](const Method& m,int bci) {
        return paint_schedule_method(classes[m.class_id],frame_wait_operand(m,bci,m.code[bci]));
    };
    auto literal=[&](const Method& m,int bci,int64_t n){
        const auto index=frame_wait_operand(m,bci,0x14);
        const auto& c=classes[m.class_id];
        return index>0&&size_t(index)<c.cp.size()&&c.cp[index].tag==5&&c.cp[index].l==n;
    };
    const auto* parent=paint_schedule_field(loop,1,app_desc.c_str());
    const auto* deadline=paint_schedule_field(loop,34,"J");
    const auto* exit=paint_schedule_field(loop,4,"Z");
    const auto* hidden=paint_schedule_field(loop,50,"Z");
    const auto* canvas=paint_schedule_field(loop,60,canvas_desc.c_str());
    if(!parent||parent->owner!=loop.class_id||!deadline||deadline->owner!=heap[s.midlet].cls||!exit||!hidden||exit==hidden||
       exit->owner!=deadline->owner||hidden->owner!=deadline->owner||!canvas||canvas->owner!=deadline->owner||
       paint_schedule_field(loop,112,"J")!=deadline||paint_schedule_field(loop,119,canvas_desc.c_str())!=canvas||
       !literal(loop,108,INT64_MAX)||!literal(loop,136,15)||!literal(loop,143,15)||!literal(loop,148,15)||!literal(loop,155,15)||
       !frame_wait_member(rc,frame_wait_operand(loop,164,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_member(rc,frame_wait_operand(loop,122,0xb6),cv.name.c_str(),"repaint","()V")||
       !frame_wait_canvas_native(heap[s.canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    for(int bci:{31,47,57,67,77,104,116})if(paint_schedule_field(loop,bci,app_desc.c_str())!=parent)return false;
    const auto* clock=lambda(loop,22);
    const auto* sampled=lambda(loop,99);
    const auto* monitor=lambda(loop,70);
    if(!clock||clock!=lambda(loop,92)||clock->code.size()!=13||clock->desc!="()J"||!(clock->flags&8)||
       !frame_wait_bytes(*clock,0,{0xb2,cp,cp,0x04,0xa1,0,7,0xb8,cp,cp,0xad,0x09,0xad})||
       !frame_wait_member(classes[clock->class_id],frame_wait_operand(*clock,7,0xb8),"java/lang/System","currentTimeMillis","()J")||
       !sampled||sampled->class_id!=deadline->owner||sampled->desc!="("+app_desc+"J)J"||!(sampled->flags&8)||
       sampled->code.size()!=7||!frame_wait_bytes(*sampled,0,{0x2a,0x1f,0x5d,0xb5,cp,cp,0xad})||
       !monitor||monitor->class_id!=deadline->owner||monitor->desc!="("+app_desc+")"+app_desc||!(monitor->flags&8)||
       monitor->code.size()!=5||!frame_wait_bytes(*monitor,0,{0x2a,0xb4,cp,cp,0xb0}))return false;
    const auto* mode=paint_schedule_field(*clock,0,"I",true);
    const auto* sample=paint_schedule_field(*sampled,3,"J");
    if(!mode||mode->owner!=clock->class_id||!sample||sample==deadline||sample->owner!=deadline->owner)return false;
    const auto* paint=find_method(heap[s.canvas].cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    if(!paint||paint->native||paint->flags!=0x0014||paint->class_id!=heap[s.canvas].cls||paint->code.size()!=187||
       !frame_wait_bytes(*paint,0,{
           0x2a,0xb4,cp,cp,0xb8,cp,cp,0xb6,cp,cp,0x99,0x00,0x04,0xb1,0x2a,0xb4,cp,cp,0xb8,
           cp,cp,0x59,0x4d,0xc2,0x2a,0xb4,cp,cp,0x2b,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x03,0xb6,
           cp,cp,0x57,0x2a,0xb4,cp,cp,0xb4,cp,cp,0xc6,0x00,0x3b,0x2a,0xb4,cp,cp,0xb8,cp,
           cp,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0xb4,cp,cp,0xb8,
           cp,cp,0x2a,0xb4,cp,cp,0xb8,cp,cp,0xb4,cp,cp,0x99,0x00,0x13,0x2a,0xb4,cp,cp,
           0xb8,cp,cp,0x59,0xb4,cp,cp,0x04,0x64,0xb5,cp,cp,0x2a,0xb4,cp,cp,0xb4,cp,cp,
           0xc6,0x00,0x39,0x2a,0xb4,cp,cp,0x03,0xb6,cp,cp,0x99,0x00,0x2e,0x2a,0xb4,cp,cp,0x2a,
           0xb4,cp,cp,0xb4,cp,cp,0xb8,cp,cp,0x2a,0xb4,cp,cp,0xb8,cp,cp,0xb4,cp,cp,
           0x99,0x00,0x13,0x2a,0xb4,cp,cp,0xb8,cp,cp,0x59,0xb4,cp,cp,0x04,0x64,0xb5,cp,cp,
           0x2a,0xb4,cp,cp,0x01,0xb5,cp,cp,0x2c,0xc3,0xb1,0x4c,0x2c,0xc3,0x2b,0xbf})||lambda(*paint,18)!=monitor)return false;
    const auto* dispatcher=lambda(*paint,75);
    if(!dispatcher||dispatcher->class_id!=deadline->owner||!(dispatcher->flags&8)||dispatcher->code.size()!=11||
       !frame_wait_bytes(*dispatcher,0,{0x2b,0x59,0x4b,0xc6,0,7,0x2a,0xb6,cp,cp,0xb1}))return false;
    const int layer_cp=frame_wait_operand(*paint,45,0xb4);
    std::string layer_owner,layer_name,layer_desc;
    if(!pacing_resolve_member(classes[paint->class_id],layer_cp,layer_owner,layer_name,layer_desc))return false;
    const auto* layer_field=paint_schedule_field(*paint,45,layer_desc.c_str());
    if(!layer_field||layer_field->owner!=deadline->owner||dispatcher->desc!="("+app_desc+layer_desc+")V")return false;
    const int layer=heap[s.midlet].fields[layer_field->slot].ref;
    if(layer<=0||size_t(layer)>=heap.size()||heap[layer].cls<0)return false;
    const auto& dcls=classes[dispatcher->class_id];
    const int draw_cp=frame_wait_operand(*dispatcher,7,0xb6);
    std::string draw_owner,draw_name,draw_desc;
    if(draw_cp<=0||size_t(draw_cp)>=dcls.cp.size()||dcls.cp[draw_cp].tag!=10||
       !pacing_resolve_member(dcls,draw_cp,draw_owner,draw_name,draw_desc)||draw_desc!="()V"||
       layer_desc!="L"+draw_owner+";")return false;
    const auto* render=find_method(heap[layer].cls,draw_name,draw_desc,true);
    if(!render||render->native||render->class_id!=heap[layer].cls||render->code.size()!=768||
       !frame_wait_bytes(*render,0,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x59,0x4c,0xb4,cp,cp,0x4d})||
       !frame_wait_bytes(*render,168,{0x2b,0xb4,cp,cp,0x9a,0x02,0x2b})||
       !frame_wait_bytes(*render,756,{0x2a,0xb4,cp,cp,0x14,cp,cp,0x04,0xb6,cp,cp,0xb1})||
       !literal(*render,760,100))return false;
    const auto& render_class=classes[render->class_id];
    const auto receiver_cp=frame_wait_operand(*render,1,0xb4);
    std::string receiver_owner,receiver_name,receiver_desc;
    if(receiver_cp<=0||size_t(receiver_cp)>=render_class.cp.size()||render_class.cp[receiver_cp].tag!=9||
       frame_wait_operand(*render,757,0xb4)!=receiver_cp||
       !pacing_resolve_member(render_class,receiver_cp,receiver_owner,receiver_name,receiver_desc)||
       receiver_owner!=render_class.name||receiver_desc!=app_desc)return false;
    const auto* render_midlet=find_field(render->class_id,receiver_name,receiver_desc);
    if(!render_midlet||render_midlet->is_static||(render_midlet->flags&0x0040)||render_midlet->slot<0||
       size_t(render_midlet->slot)>=heap[layer].fields.size()||heap[layer].fields[render_midlet->slot].ref!=s.midlet)return false;
    const auto* writer=lambda(*render,764);
    if(!writer||writer->class_id!=deadline->owner||writer->flags!=0x0011||writer->desc!="(JZ)V"||
       writer->code.size()!=67||!frame_wait_bytes(*writer,0,{
           0x1f,0x14,cp,cp,0x94,0x9c,0x00,0x07,0x14,cp,cp,0x40,0x2a,0xb4,cp,cp,0x99,0x00,0x07,
           0x14,cp,cp,0x40,0xb8,cp,cp,0x37,0x04,0x1f,0x16,0x04,0x2a,0xb4,cp,cp,0x65,0x65,0x37,
           0x06,0x2a,0xb7,cp,cp,0x16,0x06,0x14,cp,cp,0x94,0x9c,0x00,0x08,0x14,cp,cp,0x37,0x06,
           0x2a,0x16,0x04,0x16,0x06,0x61,0xb5,cp,cp,0xb1})||!literal(*writer,1,16)||
       !literal(*writer,8,16)||!literal(*writer,19,10)||!literal(*writer,45,5)||!literal(*writer,52,5)||
       paint_schedule_field(*writer,32,"J")!=sample||paint_schedule_field(*writer,63,"J")!=deadline||
       !frame_wait_member(app,frame_wait_operand(*writer,23,0xb8),"java/lang/System","currentTimeMillis","()J"))return false;
    const auto* reset=lambda(*writer,40);
    if(!reset||reset->class_id!=deadline->owner||reset->desc!="()V"||reset->code.size()!=19||
       !frame_wait_bytes(*reset,0,{0x2a,0xb8,cp,cp,0x14,cp,cp,0x61,0xb5,cp,cp,0x2a,0xb8,cp,cp,0xb5,cp,cp,0xb1})||
       !literal(*reset,4,INT64_MAX)||paint_schedule_field(*reset,8,"J")!=deadline||paint_schedule_field(*reset,15,"J")!=sample)return false;
    const auto index=frame_wait_operand(*render,4,0xb4);
    std::string game_owner,game_name,game_desc;
    if(!pacing_resolve_member(classes[render->class_id],index,game_owner,game_name,game_desc))return false;
    const auto* game=paint_schedule_field(*render,4,game_desc.c_str());
    const auto* state=paint_schedule_field(*render,169,"I");
    if(!game||game->owner!=deadline->owner||!state)return false;
    s.game=heap[s.midlet].fields[game->slot].ref;
    if(s.game<=0||size_t(s.game)>=heap.size()||heap[s.game].cls!=state->owner)return false;
    s.loop=&loop;s.paint=paint;s.dispatch=dispatcher;s.render=render;s.writer=writer;s.layer=layer;
    s.midlet_slot=parent->slot;s.canvas_slot=canvas->slot;s.layer_slot=layer_field->slot;
    s.game_slot=game->slot;s.state_slot=state->slot;s.deadline_slot=deadline->slot;
    s.exit_slot=exit->slot;s.hidden_slot=hidden->slot;s.clock_owner=mode->owner;s.clock_slot=mode->slot;
    return true;
}

static bool paint_schedule_environment(int canvas) {
    return VMS_EXEC(g_speed_cap)==60&&!r4::state.active&&frame_wait_real_clock()&&!startup_live()&&!g_timer_clock_owner&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown);
}

static bool paint_schedule_live(const JavaThreadContext& t) {
    const auto& s=t.paint_schedule;const auto& heap=VMS_HEAP(g_heap);
    if(!s.loop||!paint_schedule_environment(s.canvas)||s.midlet!=VMS_EXEC(g_midlet)||s.epoch!=resver::g_epoch||
       s.request!=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial||s.clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       t.interrupt_exception||thread_interrupted(t.ref)||size_t(s.canvas)>=heap.size()||size_t(s.midlet)>=heap.size()||
       size_t(s.runner)>=heap.size()||size_t(s.layer)>=heap.size()||size_t(s.game)>=heap.size()||
       heap[s.canvas].generation!=s.canvas_generation||heap[s.midlet].generation!=s.midlet_generation||
       heap[s.runner].generation!=s.runner_generation||heap[s.layer].generation!=s.layer_generation||
       heap[s.game].generation!=s.game_generation||heap[s.runner].cls!=s.loop->class_id||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.runner||heap[s.runner].fields[s.midlet_slot].ref!=s.midlet)return false;
    const auto& f=heap[s.midlet].fields;
    const auto& clock=VMS_CL(g_classes)[s.clock_owner];
    return !f[s.exit_slot].i&&!f[s.hidden_slot].i&&f[s.canvas_slot].ref==s.canvas&&f[s.layer_slot].ref==s.layer&&
        f[s.game_slot].ref==s.game&&heap[s.game].fields[s.state_slot].i==0&&clock.init_state==2&&clock.statics[s.clock_slot].i>=1;
}

static void speed_paint_schedule_request(int canvas) {
    auto& t=current_context();
    if(VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()!=2||t.frames.back().op_pc!=122||t.frames.back().method->code.size()!=175)return;
    auto& s=t.paint_schedule;s={};
    const auto& caller=t.frames.front();const auto& fr=t.frames.back();const auto& heap=VMS_HEAP(g_heap);
    const int midlet=VMS_EXEC(g_midlet);
    if(!paint_schedule_environment(canvas)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||!VMS_EXEC(g_can_suspend)||
       !t.ref||!caller.method||caller.method->name!="run"||VMS_CL(g_classes)[caller.method->class_id].name!="java/lang/Thread"||
       fr.pc!=125||!fr.stack.empty()||fr.locals.size()<4||!fr.locals[1].is_long||fr.locals[1].l<0||
       midlet<=0||size_t(midlet)>=heap.size()||size_t(canvas)>=heap.size()||fr.locals[0].ref<=0||
       size_t(fr.locals[0].ref)>=heap.size()||heap[midlet].cls<0||heap[canvas].cls<0)return;
    PaintSchedule proof;
    proof.canvas=canvas;proof.midlet=midlet;proof.runner=fr.locals[0].ref;
    if(!paint_schedule_bind(proof,*fr.method))return;
    const auto& deadline=heap[midlet].fields[proof.deadline_slot];
    if(!deadline.is_long||uint64_t(deadline.l)!=uint64_t(fr.locals[1].l)+uint64_t(INT64_MAX))return;
    proof.request=VMS_EXEC(g_exec_ctx).long_frame_repaint_serial;
    if(!proof.request||proof.request==UINT64_MAX)return;
    proof.original_ms=deadline.l;proof.epoch=resver::g_epoch;proof.draws=t.owned_draws;
    proof.canvas_generation=heap[canvas].generation;proof.midlet_generation=heap[midlet].generation;
    proof.runner_generation=heap[proof.runner].generation;proof.layer_generation=heap[proof.layer].generation;
    proof.game_generation=heap[proof.game].generation;
    proof.clock_epoch=VMS_EXEC(g_game_clock).real_us;s=proof;
    if(!paint_schedule_live(t))s={};
}

static bool speed_paint_schedule_token(const JavaThreadContext* owner,int canvas,const Method* paint) {
    if(!owner)return false;
    const auto& s=owner->paint_schedule;
    return s.loop&&s.canvas==canvas&&s.paint==paint&&!s.due_us&&!s.deadline_ms&&s.draws==owner->owned_draws&&
        VMS_EXEC(g_repaint_owner_ref)==owner->ref&&VMS_EXEC(g_repaint_yield_canvas)==canvas&&paint_schedule_live(*owner)&&
        VMS_HEAP(g_heap)[s.midlet].fields[s.deadline_slot].l==s.original_ms;
}

static bool speed_paint_schedule_edge(const Frame& fr) {
    const auto* owner=VMS_EXEC(g_exec_ctx).paint_schedule_owner;
    if(owner&&owner->paint_schedule.writer==fr.method)return true;
    const auto& s=current_context().paint_schedule;
    return s.loop==fr.method&&s.woke_us&&fr.pc<=42;
}

static void speed_paint_schedule_store(const std::vector<Frame>& stack,const Frame& fr,int ref,int slot,const Value& value) {
    auto& t=*VMS_EXEC(g_exec_ctx).paint_schedule_owner;auto& s=t.paint_schedule;
    if(s.writer!=fr.method||s.midlet!=ref||s.deadline_slot!=slot||VMS_RS(g_paint_depth)!=1||!paint_schedule_live(t)||
       stack.size()!=4||stack[0].method!=s.paint||stack[0].op_pc!=75||stack[1].method!=s.dispatch||stack[1].op_pc!=7||
       stack[2].method!=s.render||stack[2].op_pc!=764||stack[2].locals.empty()||stack[2].locals[0].ref!=s.layer||
       fr.locals.size()<8||!fr.locals[1].is_long||fr.locals[1].l!=100||!fr.locals[4].is_long||
       fr.locals[4].l<0||!value.is_long||value.l<fr.locals[4].l||value.l-fr.locals[4].l>100)return;
    s.deadline_ms=value.l;
}

static void speed_paint_schedule_painted(JavaThreadContext& t) {
    auto& s=t.paint_schedule;
    if(!s.deadline_ms||s.due_us||VMS_RS(g_repaint)||!paint_schedule_live(t)||
       t.owned_draws!=s.draws+1||!t.frame_due_us||&t!=VMS_EXEC(g_speed_budget_owner)||
       VMS_HEAP(g_heap)[s.midlet].fields[s.deadline_slot].l!=s.deadline_ms)return;
    s.due_us=t.frame_due_us;
}

static void speed_paint_schedule_woke(JavaThreadContext& t,bool deadline) {
    auto& s=t.paint_schedule;
    if(!deadline){s={};return;}
    if(!s.due_us||s.woke_us||t.state!=ThreadState::Sleeping||t.frames.size()!=2)return;
    const auto& fr=t.frames.back();
    if(fr.method==s.loop&&fr.op_pc==164&&fr.pc==167&&fr.stack.empty())s.woke_us=paint_clock_us();
}

static bool speed_paint_schedule_compare(const Frame& fr,const Value& a,const Value& b) {
    auto& t=current_context();auto& s=t.paint_schedule;
    if(s.loop!=fr.method||!s.woke_us||fr.pc!=43||!fr.stack.empty()||VMS_EXEC(g_active_stack)!=&t.frames||
       t.frames.size()!=2||!VMS_EXEC(g_can_suspend)||VMS_RS(g_repaint)||VMS_RS(g_paint_depth)||!paint_schedule_live(t)||
       t.owned_draws!=s.draws+1||&t!=VMS_EXEC(g_speed_budget_owner)||(t.frame_due_us&&t.frame_due_us!=s.due_us)||
       !a.is_long||!b.is_long||b.l!=1||a.l<1||a.l>100||fr.locals.size()<4||!fr.locals[1].is_long||
       fr.locals[1].l<0||s.deadline_ms<fr.locals[1].l||a.l!=s.deadline_ms-fr.locals[1].l||
       VMS_HEAP(g_heap)[s.midlet].fields[s.deadline_slot].l!=s.deadline_ms)return false;
    const int64_t now=paint_clock_us();
    if(now<s.woke_us||now-s.woke_us>4000||now<s.due_us-speed_period_us()||now-s.due_us>35000)return false;
    for(const auto& monitor:VMS_EXEC(g_monitors))if(monitor.second.owner==&t&&monitor.second.depth>0)return false;
    // Leave the actual appointment and clock untouched. This single branch
    // can use the completed paint's slot; its regular lock and paint still run.
    t.frame_due_us=0;t.frame_prep.reset();t.auto_fps.reset();t.sleep_paced=false;
    if(wait_trace_on)log_line("PAINT_SCHEDULE_POLL request="+std::to_string(s.request)+" remaining_ms="+std::to_string(a.l));
    s={};return true;
}
