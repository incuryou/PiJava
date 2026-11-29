// A GameCanvas loop sleeps, checks its elapsed time, then runs one update and
// flushes. Only the next comparison in that same loop can spend the flush.
static const Field* buffer_poll_field(const Class& source,int cp,int ref) {
    const auto& heap=VMS_HEAP(g_heap);
    if(cp<=0||size_t(cp)>=source.cp.size()||source.cp[cp].tag!=9||ref<=0||size_t(ref)>=heap.size())return nullptr;
    std::string owner,name,desc;
    if(!pacing_resolve_member(source,cp,owner,name,desc))return nullptr;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    if(loaded==VMS_CL(g_class_index).end()||heap[ref].cls<0||!class_assignable(heap[ref].cls,loaded->second))return nullptr;
    const auto* f=find_field(loaded->second,name,desc);
    return f&&!f->is_static&&!(f->flags&0x0040)&&f->slot>=0&&size_t(f->slot)<heap[ref].fields.size()?f:nullptr;
}

static bool buffer_poll_worker(const JavaThreadContext& t,int canvas) {
    const auto& heap=VMS_HEAP(g_heap);
    if(t.ref<=0||size_t(t.ref)>=heap.size()||t.frames.empty())return false;
    const auto& worker=t.frames.front();
    if(!worker.method||worker.method->name!="run"||worker.method->desc!="()V"||
       VMS_CL(g_classes)[worker.method->class_id].name!="java/lang/Thread"||
       worker.locals.empty()||worker.locals[0].ref!=t.ref||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return false;
    for(const auto& lock:VMS_EXEC(g_monitors))
        if(lock.second.owner==&t&&lock.second.depth>0)return false;
    return true;
}


static bool buffer_poll_shape(const Frame& fr,int canvas,int gate,int flush,int sleep,int write,
                              int& holder,int& holder_slot,int& anchor_slot,int& period_slot) {
    constexpr int cp=-1;
    const auto& m=*fr.method;const auto& code=m.code;
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    const bool helper=gate==52;
    const int get=gate-15,read_clock=gate-19;
    const int load=frame_wait_operand(m,get,0xb4);
    if(m.native||m.name!="run"||m.desc!="()V"||(m.flags&0x28)||fr.locals.empty()||fr.locals[0].ref!=canvas||
       VMS_HEAP(g_heap)[canvas].cls!=m.class_id||!frame_wait_bytes(m,get-1,{0x2a,0xb4,cp,cp,0xb4,cp,cp,0x65,0x2a,
           0xb4,cp,cp,0xb4,cp,cp,0x85,0x94,0x9e,cp,cp})||
       frame_wait_operand(m,get+8,0xb4)!=load||gate+1+int16_t(ru16(code.data()+gate+2))!=flush+3||
       !frame_wait_bytes(m,sleep-3,{0x14,cp,cp,0xb8,cp,cp,0xa7,cp,cp})||
       !frame_wait_member(cl,frame_wait_operand(m,sleep,0xb8),"java/lang/Thread","sleep","(J)V")||
       !frame_wait_canvas_native(m.class_id,"flushGraphics","(IIII)V","javax/microedition/lcdui/game/GameCanvas"))return false;
    int delay_cp=frame_wait_operand(m,sleep-3,0x14);
    if(delay_cp<=0||size_t(delay_cp)>=cl.cp.size()||cl.cp[delay_cp].tag!=5||cl.cp[delay_cp].l!=10)return false;
    const int op=helper?0xb6:0xb8;
    if((helper&&code[read_clock-1]!=0x2a)||code[read_clock]!=op||
       !frame_wait_bytes(m,write-(helper?8:7),helper?std::initializer_list<int>{0x2a,0xb4,cp,cp,0x2a,0xb6,cp,cp,0xb5,cp,cp}:
           std::initializer_list<int>{0x2a,0xb4,cp,cp,0xb8,cp,cp,0xb5,cp,cp})||
       frame_wait_operand(m,write-(helper?7:6),0xb4)!=load||
       frame_wait_operand(m,write-3,op)!=frame_wait_operand(m,read_clock,op)||
       frame_wait_operand(m,write,0xb5)!=frame_wait_operand(m,get+3,0xb4))return false;
    std::string owner,name,desc;
    if(!pacing_resolve_member(cl,frame_wait_operand(m,read_clock,op),owner,name,desc)||owner!=cl.name||desc!="()J")return false;
    const auto* clock=find_method(m.class_id,name,desc,true);
    if(!clock||clock->native||clock->class_id!=m.class_id||!clock->handlers.empty()||
       bool(clock->flags&8)==helper||(clock->flags&0x20)||clock->code.size()!=4||
       !frame_wait_bytes(*clock,0,{0xb8,cp,cp,0xad})||
       !frame_wait_member(cl,frame_wait_operand(*clock,0,0xb8),"java/lang/System","currentTimeMillis","()J"))return false;
    const auto* root=buffer_poll_field(cl,load,canvas);
    if(!root||root->desc.empty()||root->desc[0]!='L')return false;
    holder_slot=root->slot;holder=VMS_HEAP(g_heap)[canvas].fields[holder_slot].ref;
    const auto* anchor=buffer_poll_field(cl,frame_wait_operand(m,get+3,0xb4),holder);
    const auto* rate=buffer_poll_field(cl,frame_wait_operand(m,get+11,0xb4),holder);
    if(!anchor||anchor->desc!="J"||!rate||rate->desc!="I")return false;
    anchor_slot=anchor->slot;period_slot=rate->slot;
    return true;
}

static void buffer_poll_submission(JavaThreadContext& t,int canvas) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(speed_period_us()!=16667||!frame_wait_real_clock()||stack!=&t.frames||stack->empty()||!t.frame_due_us||
       !t.ref||t.auto_fps.verified_gate_seen||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return;
    const auto& caller=stack->back();
    const bool helper=caller.op_pc==35&&caller.method&&caller.method->code.size()==39;
    if(!helper&&(caller.op_pc!=6942||!caller.method||caller.method->code.size()!=7026))return;
    if(helper&&stack->size()<2)return;
    const size_t depth=stack->size()-(helper?1:0);
    const auto& loop=(*stack)[depth-1];
    const int flush=helper?315:6942,gate=helper?52:43,sleep=helper?10:6,write=helper?64:264;
    if(depth!=2||!buffer_poll_worker(t,canvas)||!loop.method||loop.op_pc!=flush||loop.pc!=flush+3||caller.pc!=caller.op_pc+3||
       !caller.method||caller.method->class_id!=loop.method->class_id||caller.locals.empty()||caller.locals[0].ref!=canvas||
       (helper&&(loop.method->code.size()!=374||!buffer_lead_java_call(*loop.method,flush,*caller.method))))return;
    const auto& cl=VMS_CL(g_classes)[loop.method->class_id];
    std::string owner,name,desc;
    if(!pacing_resolve_member(cl,frame_wait_operand(*caller.method,caller.op_pc,0xb6),owner,name,desc)||
       (owner!=cl.name&&owner!="javax/microedition/lcdui/game/GameCanvas")||name!="flushGraphics"||desc!="(IIII)V")return;
    int holder=0,root=-1,anchor=-1,rate=-1;
    if(!buffer_poll_shape(loop,canvas,gate,flush,sleep,write,holder,root,anchor,rate))return;
    const auto& object=VMS_HEAP(g_heap)[holder];
    const auto& stamp=object.fields[anchor];const auto& period=object.fields[rate];
    if(!stamp.is_long||period.is_long||period.ref||period.i<=17||period.i>120)return;
    auto& r=t.buffer_frame;
    r={loop.method,depth,canvas,VMS_HEAP(g_heap)[canvas].generation,t.owned_draws,
       resver::g_epoch,VMS_EXEC(g_game_clock).real_us,paint_clock_us()};
    r.anchor_ms=stamp.l;r.poll_gate=gate;r.poll_holder=holder;r.poll_generation=object.generation;
    r.poll_root_slot=root;r.poll_anchor_slot=anchor;r.poll_period_slot=rate;r.poll_period=period.i;
}

static bool buffer_poll_due(Frame& fr,int64_t elapsed,int64_t period) {
    auto& t=current_context();auto& r=t.buffer_frame;
    const auto& p=t.frame_prep;
    const int64_t now=paint_clock_us();
    if(r.poll_gate!=fr.op_pc||r.method!=fr.method||speed_period_us()!=16667||elapsed<0||elapsed>period||
       period!=r.poll_period||VMS_EXEC(g_active_stack)!=&t.frames||!speed_live_buffer_frame(t,fr,r.canvas,t.frames.size(),now)||
       t.auto_fps.verified_gate_seen||t.timer.queue_wait||g_timer_clock_owner||t.interrupt_exception||
       thread_interrupted(t.ref)||VMS_EXEC(g_thrown)||!fr.stack.empty()||fr.locals.empty()||fr.locals[0].ref!=r.canvas||
       !t.sleep_paced||t.frame_due_us||p.awaiting_wake||!p.awaiting_draw||p.sleep_method!=fr.method||
       p.sleep_pc!=(fr.op_pc==52?10:6)||p.canvas!=r.canvas||p.period!=16667||p.sleep_draws!=t.owned_draws||
       p.woke_us<r.draw_us||now<p.woke_us||now-p.woke_us>8000||!buffer_poll_worker(t,r.canvas))return false;
    const auto& heap=VMS_HEAP(g_heap);
    if(r.poll_root_slot<0||size_t(r.poll_root_slot)>=heap[r.canvas].fields.size()||
       heap[r.canvas].fields[r.poll_root_slot].ref!=r.poll_holder||r.poll_holder<=0||size_t(r.poll_holder)>=heap.size())return false;
    const auto& holder=heap[r.poll_holder];
    if(holder.generation!=r.poll_generation||r.poll_anchor_slot<0||size_t(r.poll_anchor_slot)>=holder.fields.size()||
       r.poll_period_slot<0||size_t(r.poll_period_slot)>=holder.fields.size()||holder.fields[r.poll_anchor_slot].l!=r.anchor_ms||
       holder.fields[r.poll_period_slot].i!=period)return false;
    const int64_t clock_ms=VMS_EXEC(g_game_clock).value_us(now)/1000;
    if(r.anchor_ms<0||clock_ms<r.anchor_ms||clock_ms-r.anchor_ms<elapsed||clock_ms-r.anchor_ms-elapsed>6)return false;
    if(wait_trace_on)log_line("BUFFER_UPDATE_GATE elapsed="+std::to_string(elapsed)+" period="+std::to_string(period));
    r={};return true;
}
