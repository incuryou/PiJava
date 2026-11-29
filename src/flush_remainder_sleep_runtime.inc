#include "flush_remainder_sleep.h"
#include "flush_clock_poll.h"

static void speed_record_wrapped_buffer_poll(JavaThreadContext& t,int canvas);

// This loop submits at its backedge. Its next pass selects one of two
// pre-submission waits using the live Canvas state. A state transition
// discards the earlier buffer's credit before the helper can spend it.
static int buffer_clock_poll_before_flush(const Frame& fr,int canvas,int& state_slot,int& state) {
    constexpr int cp=-1;
    const auto& m=*fr.method;
    if(fr.op_pc!=5779||fr.pc!=5782||m.code.size()!=5785||!m.handlers.empty()||m.flags!=0x0011||
       m.name!="run"||m.desc!="()V"||fr.locals.empty()||fr.locals[0].ref!=canvas||!fr.stack.empty()||
       !frame_wait_bytes(m,0,{0x2a,0xb6,cp,cp,0x4c,0x2a,0x2b,0x2a,0xb6,cp,cp,0x36,4})||
       !frame_wait_bytes(m,4404,{0x2a,0xb4,cp,cp,0x9a,0,36,0x2a,0xb4,cp,cp,0x2b,0xb6,cp,cp,
          0x2a,0xb4,cp,cp,0x2b,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x2b,0xb6,cp,cp,
          0x14,cp,cp,0xb8,cp,cp,0xa7,5,57,0x14,cp,cp,0xb8,cp,cp})||
       !frame_wait_bytes(m,5778,{0x2a,0xb6,cp,cp,0xa7,0xe9,0x6f}))return -1;
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    const char* gc="javax/microedition/lcdui/game/GameCanvas";
    auto constant=[&](int pc,int64_t v) {
        const int k=frame_wait_operand(m,pc,0x14);
        return k>0&&size_t(k)<cl.cp.size()&&cl.cp[k].tag==5&&cl.cp[k].l==v;
    };
    if(!constant(4435,30)||!constant(4444,50)||frame_wait_operand(m,4438,0xb8)!=frame_wait_operand(m,4447,0xb8)||
       !frame_wait_member(cl,frame_wait_operand(m,1,0xb6),gc,"getGraphics","()Ljavax/microedition/lcdui/Graphics;")||
       !frame_wait_member(cl,frame_wait_operand(m,8,0xb6),gc,"getKeyStates","()I")||
       !frame_wait_member(cl,frame_wait_operand(m,5779,0xb6),gc,"flushGraphics","()V")||
       !frame_wait_canvas_native(m.class_id,"flushGraphics","()V",gc))return -1;
    const auto* f=wrapped_wait_field(cl,m.class_id,frame_wait_operand(m,4405,0xb4),"I",false,true);
    const auto& object=VMS_HEAP(g_heap)[canvas];
    if(object.cls!=m.class_id||!f||(f->flags&0x0040)||f->slot<0||size_t(f->slot)>=object.fields.size())return -1;
    const auto& mode=object.fields[f->slot];
    if(mode.is_long||mode.ref)return -1;
    state_slot=f->slot;state=mode.i;
    return state==0?4438:4447;
}


static int buffer_clock_poll_call(const Frame& fr,int canvas) {
    const auto& m=*fr.method;
    if(m.flags!=0x0011||m.name!="run"||m.desc!="()V"||fr.pc!=fr.op_pc+3||fr.locals.empty()||
       fr.locals[0].ref!=canvas||!fr.stack.empty())return -1;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    return flush_clock_poll::call_after_flush(m.code,fr.op_pc,[&](int cp) {
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);
    });
}

// A successful native submission is recorded before any optional housekeeping.
// The receipt cannot stand in for the subsequent completed Java sleep.
static void speed_record_buffer_frame(JavaThreadContext& t,int canvas) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(t.buffer_frame.poll_call>=0||t.buffer_frame.inline_flush>=0)t.buffer_frame={};
    if(speed_period_us()!=16667||stack!=&t.frames||stack->empty()||!t.frame_due_us)return;
    const auto& fr=stack->back();
    if(!fr.method)return;
    const auto* layout=flush_remainder_layout(fr.method->code.size());
    int poll_call=buffer_clock_poll_call(fr,canvas),state_slot=-1,state=0;
    if(poll_call<0&&fr.op_pc==5779)poll_call=buffer_clock_poll_before_flush(fr,canvas,state_slot,state);
    const auto inline_site=fr.method->flags==0x0011&&fr.method->name=="run"&&fr.method->desc=="()V"&&
        fr.pc==fr.op_pc+3&&fr.stack.empty()?flush_clock_poll::inline_after_flush(fr.method->code,fr.op_pc):
        flush_clock_poll::InlineSite{};
    if(!inline_site.valid()&&poll_call<0&&!(layout&&fr.op_pc==layout->flush_pc)&&
       !(fr.method->code.size()==221&&fr.op_pc==183)) {
        speed_record_wrapped_buffer_poll(t,canvas);
        return;
    }
    int64_t anchor_ms=0;
    if(layout&&layout->anchor_pc==16) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        const auto* anchor=pacing_loaded_static_long(cls,frame_wait_operand(*fr.method,layout->anchor_pc,0xb3));
        if(fr.pc!=fr.op_pc+3||!fr.stack.empty()||cls.init_state!=2||!anchor||anchor->owner!=fr.method->class_id||
           (anchor->flags&0x0040)||!cls.statics[anchor->slot].is_long)return;
        anchor_ms=cls.statics[anchor->slot].l;
    }
    const auto& object=VMS_HEAP(g_heap)[canvas];
    t.buffer_frame={fr.method,stack->size(),canvas,object.generation,t.owned_draws,
                    resver::g_epoch,VMS_EXEC(g_game_clock).real_us,paint_clock_us()};
    t.buffer_frame.anchor_ms=anchor_ms;
    t.buffer_frame.poll_call=poll_call;
    t.buffer_frame.preflush_state_slot=state_slot;t.buffer_frame.preflush_state=state;
    t.buffer_frame.inline_flush=inline_site.flush;
}

static void speed_flush_remainder_prepared(JavaThreadContext& t,const Frame* fr,int64_t requested) {
    if(!fr||!fr->method||t.buffer_frame.method!=fr->method||t.buffer_frame.draw!=t.owned_draws)return;
    const auto* layout=flush_remainder_layout(fr->method->code.size());
    if(layout&&fr->op_pc==layout->first_sleep_pc()&&requested==layout->first_ms)t.buffer_frame.prepared=true;
}

static bool speed_live_buffer_frame(const JavaThreadContext& t,const Frame& fr,int canvas,size_t depth,int64_t now) {
    const auto& receipt=t.buffer_frame;
    return receipt.method==fr.method&&receipt.depth==depth&&receipt.canvas==canvas&&
        canvas>0&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&!VMS_RS(g_repaint)&&
        size_t(canvas)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[canvas].generation==receipt.generation&&
        receipt.draw==t.owned_draws&&receipt.epoch==resver::g_epoch&&
        receipt.clock_epoch==VMS_EXEC(g_game_clock).real_us&&&t==VMS_EXEC(g_speed_budget_owner)&&
        now>=receipt.draw_us&&now-receipt.draw_us<=35000&&
        VMS_EXEC(g_can_suspend)&&!VMS_RS(g_paint_depth)&&frame_wait_real_clock()&&
        !VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&!VMS_EXEC(g_notify_paused)&&
        !VMS_EXEC(g_notify_destroyed)&&VMS_EXEC(g_midlet_state)==MidletState::Active&&!startup_live();
}

static bool buffer_clock_poll_live(const JavaThreadContext& t,const Frame& fr,int64_t now) {
    const auto& receipt=t.buffer_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(speed_period_us()!=16667||receipt.poll_call<0||stack!=&t.frames||stack->size()<2||
       &stack->back()!=&fr||!t.ref||t.interrupt_exception||thread_interrupted(t.ref)||
       !worker_idle_lifecycle_active()||g_timer_clock_owner||!worker_idle_not_locked(t))return false;
    const auto& loop=(*stack)[stack->size()-2];
    if(receipt.preflush_state_slot>=0) {
        const auto& heap=VMS_HEAP(g_heap);
        if(receipt.canvas<=0||size_t(receipt.canvas)>=heap.size())return false;
        const auto& object=heap[receipt.canvas];
        if(object.generation!=receipt.generation||size_t(receipt.preflush_state_slot)>=object.fields.size())return false;
        const auto& mode=object.fields[receipt.preflush_state_slot];
        if(mode.is_long||mode.ref||mode.i!=receipt.preflush_state)return false;
    }
    return loop.op_pc==receipt.poll_call&&loop.pc==loop.op_pc+3&&
        speed_live_buffer_frame(t,loop,receipt.canvas,stack->size()-1,now);
}

static void speed_buffer_clock_poll_prepared(JavaThreadContext& t,const Frame* fr,int64_t requested) {
    using namespace flush_clock_poll;
    auto& receipt=t.buffer_frame;
    if(receipt.poll_call<0||!fr||!fr->method||fr->op_pc!=sleep_pc||fr->pc!=sleep_pc+3||
       requested!=delay_ms||fr->locals.size()<4||!fr->locals[0].is_long||
       fr->locals[0].l!=(receipt.preflush_state_slot>=0&&receipt.preflush_state?50:long_period_ms)||!fr->locals[2].is_long||!fr->stack.empty()||
       !buffer_clock_poll_live(t,*fr,paint_clock_us()))return;
    const auto& method=*fr->method;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto& loop=t.frames[t.frames.size()-2];
    const auto& caller=VMS_CL(g_classes)[loop.method->class_id];
    if(method.native||method.desc!="(J)V"||cls.init_state!=2||
       !frame_wait_member(caller,operand(loop.method->code,loop.op_pc),cls.name.c_str(),method.name.c_str(),"(J)V")||
       find_method(method.class_id,method.name,"(J)V",false)!=&method)return;
    receipt.prepared=matches_helper(method.code,method.flags,method.handlers,
        [&](int cp){return frame_wait_member(cls,cp,"java/lang/System","currentTimeMillis","()J");},
        [&](int cp){int64_t delay=0;return cached_elapsed_static(*fr,cp,delay,true)&&delay==requested;},
        [&](int cp){return frame_wait_member(cls,cp,"java/lang/Thread","sleep","(J)V");},
        [&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");});
}

static bool speed_buffer_clock_poll_compare(const Frame& fr,const Value& left,const Value& right) {
    using namespace flush_clock_poll;
    auto& t=current_context();
    const auto& receipt=t.buffer_frame;
    const auto& prep=t.frame_prep;
    if(receipt.poll_call<0||!receipt.prepared||prep.sleep_method!=fr.method||
       prep.sleep_pc!=sleep_pc||prep.sleep_draws!=receipt.draw||fr.pc!=compare_pc+1||
       fr.locals.size()<4||!fr.locals[2].is_long)return false;
    const int64_t now=paint_clock_us();
    const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t anchor=fr.locals[2].l;
    const int64_t elapsed=left.l;
    const int64_t clock_ms=clock.value_us(now)/1000;
    const int call_pc=receipt.poll_call;
    const int period=receipt.preflush_state_slot>=0&&receipt.preflush_state?50:long_period_ms;
    const bool done=left.is_long&&right.is_long&&right.l==period&&elapsed>=0&&elapsed<period&&
        !prep.awaiting_wake&&prep.awaiting_draw&&prep.canvas==receipt.canvas&&prep.period==16667&&
        prep.woke_us>=receipt.draw_us&&now>=prep.woke_us&&now-prep.woke_us<=4000&&
        buffer_clock_poll_live(t,fr,now)&&anchor>=clock.value_us(receipt.draw_us)/1000&&
        clock_ms>=anchor&&clock_ms-anchor>=elapsed&&clock_ms-anchor-elapsed<=2;
    t.buffer_frame={};
    if(!done)return false;
    // The first Java sleep already used the completed drawing's frame slot.
    // Exit the certified wait loop without changing either clock read.
    if(wait_trace_on)log_line("BUFFER_CLOCK_POLL call_bci="+std::to_string(call_pc)+
                             " elapsed_ms="+std::to_string(elapsed));
    return true;
}

static int64_t speed_flush_remainder_wake(JavaThreadContext& t,int64_t requested) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(speed_period_us()!=16667||stack!=&t.frames||stack->empty()||requested<=1)return 0;
    const auto& fr=stack->back();
    const auto& prep=t.frame_prep;
    if(!fr.method)return 0;
    const auto* layout=flush_remainder_layout(fr.method->code.size());
    if(!layout||requested>layout->period_ms||fr.op_pc!=layout->remainder_pc()||
       fr.pc!=fr.op_pc+3||fr.locals.size()<3||!fr.stack.empty()||fr.method->native||
       fr.method->name!="run"||fr.method->desc!="()V"||!fr.locals[0].ref||!t.ref||
       !fr.locals[1].is_long||fr.locals[1].l!=requested||t.frame_due_us||!t.sleep_paced||
       prep.sleep_method!=fr.method||prep.sleep_pc!=layout->first_sleep_pc()||
       !t.buffer_frame.prepared||prep.awaiting_wake||!prep.awaiting_draw||
       prep.period!=16667||prep.woke_us<=0||t.interrupt_exception||thread_interrupted(t.ref))return 0;
    const int canvas=prep.canvas;
    const int64_t now=paint_clock_us();
    if(!speed_live_buffer_frame(t,fr,canvas,stack->size(),now)||
       prep.woke_us<t.buffer_frame.draw_us||now<prep.woke_us||now-prep.woke_us>4000)return 0;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    const auto& heap=VMS_HEAP(g_heap);
    const int receiver=fr.locals[0].ref;
    if(receiver!=VMS_EXEC(g_midlet)||receiver<=0||size_t(receiver)>=heap.size()||heap[receiver].cls<0||
       find_method(heap[receiver].cls,"run","()V",true)!=fr.method)return 0;
    auto member=[&](int cp,const char* owner,const char* name,const char* desc){
        return frame_wait_member(cls,cp,owner,name,desc);
    };
    auto flush=[&](int cp) {
        std::string owner,name,desc;
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==10&&
            pacing_resolve_member(cls,cp,owner,name,desc)&&name=="flushGraphics"&&desc=="()V"&&
            frame_wait_canvas_native(heap[canvas].cls,"flushGraphics","()V",
                "javax/microedition/lcdui/game/GameCanvas");
    };
    const auto proof=recognize_flush_remainder_sleep(fr.method->code,fr.method->flags,fr.method->handlers,
        [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},flush,
        [&](int cp){return member(cp,"java/lang/Thread","sleep","(J)V");},
        [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
        [&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception")||
                           frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");});
    if(!proof.anchor_cp)return 0;
    const auto* anchor=pacing_loaded_static_long(cls,proof.anchor_cp);
    if(!anchor||anchor->owner!=fr.method->class_id||(anchor->flags&0x0040)||cls.init_state!=2)return 0;
    if(layout->anchor_pc==16) {
        const auto& stamp=cls.statics[anchor->slot];
        const int64_t baseline=t.buffer_frame.anchor_ms;
        const int64_t clock_ms=VMS_EXEC(g_game_clock).value_us(now)/1000;
        const int64_t elapsed=layout->period_ms-requested;
        if(!stamp.is_long||baseline<=0||stamp.l!=baseline||clock_ms<baseline||
           clock_ms-baseline<elapsed||clock_ms-baseline-elapsed>8)return 0;
    }
    std::string owner,name,desc;
    if(proof.canvas_cp<=0||size_t(proof.canvas_cp)>=cls.cp.size()||cls.cp[proof.canvas_cp].tag!=9||
       !pacing_resolve_member(cls,proof.canvas_cp,owner,name,desc)||desc.size()<3||desc.front()!='L'||
       desc.back()!=';'||!type_compatible(canvas,desc.substr(1,desc.size()-2)))return 0;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    if(loaded==VMS_CL(g_class_index).end())return 0;
    const auto* field=find_field(loaded->second,name,desc);
    const auto& holder=VMS_CL(g_classes)[loaded->second];
    if(!field||!field->is_static||field->owner!=loaded->second||(field->flags&0x0040)||field->slot<0||
       holder.init_state!=2||size_t(field->slot)>=holder.statics.size()||
       holder.statics[size_t(field->slot)].ref!=canvas)return 0;
    t.buffer_frame={};
    if(wait_trace_on)log_line("BUFFER_REMAINDER_SLEEP wait_bci="+std::to_string(fr.op_pc));
    return speed_owned_frame_deadline(now,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
