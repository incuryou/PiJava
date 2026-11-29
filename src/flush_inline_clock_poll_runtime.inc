static const Value* inline_poll_static_value(const Field* field) {
    if(!field||!field->is_static||(field->flags&0x0040)||field->slot<0)return nullptr;
    const auto& cls=VMS_CL(g_classes)[field->owner];
    return cls.init_state==2&&size_t(field->slot)<cls.statics.size()?&cls.statics[field->slot]:nullptr;
}

static bool inline_poll_static_method(const Method* m,size_t length) {
    return m&&!m->native&&(m->flags&0x0028)==0x0008&&m->code.size()==length&&m->handlers.empty()&&
        VMS_CL(g_classes)[m->class_id].init_state==2;
}

static const Method* inline_poll_wrapper(const Class& caller,int method_cp) {
    const auto* m=wrapped_wait_method(caller,method_cp,nullptr,"()V",false);
    return inline_poll_static_method(m,10)&&flush_clock_poll::flush_wrapper(m->code)?m:nullptr;
}

static const Field* inline_poll_stamp_field(const Class& cls,int reader_cp,int writer_cp) {
    using flush_clock_poll::operand;
    const auto& classes=VMS_CL(g_classes);
    const auto* reader=wrapped_wait_method(cls,reader_cp,nullptr,"()J",false);
    const auto* writer=wrapped_wait_method(cls,writer_cp,nullptr,"(J)V",false);
    if(!inline_poll_static_method(reader,4)||!inline_poll_static_method(writer,5)||
       !frame_wait_bytes(*reader,0,{0xb2,-1,-1,0xad})||!frame_wait_bytes(*writer,0,{0x1e,0xb3,-1,-1,0xb1}))return nullptr;
    const auto* field=pacing_loaded_static_long(classes[reader->class_id],operand(reader->code,0));
    return field&&(field->flags&0x0002)&&
        field==pacing_loaded_static_long(classes[writer->class_id],operand(writer->code,1))?field:nullptr;
}

static bool inline_poll_snapshot(const Frame& fr,const flush_clock_poll::InlineSite& site,int canvas,
                                 int& state,int64_t& anchor,int64_t& period,int64_t& sample) {
    using flush_clock_poll::operand;
    const auto& method=*fr.method;
    const auto& code=method.code;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[method.class_id];
    auto reference_field=[&](const Class& holder,int cp,const std::string& desc) -> const Value* {
        return desc.size()>2&&desc.front()=='L'&&desc.back()==';'
            ?inline_poll_static_value(wrapped_wait_field(holder,0,cp,desc.c_str(),true,false)):nullptr;
    };
    std::string owner,name,desc;
    const auto* wrapper=site.wrapped?inline_poll_wrapper(cls,operand(code,site.flush)):nullptr;
    if(site.wrapped&&!wrapper)return false;
    const Class& canvas_holder=wrapper?classes[wrapper->class_id]:cls;
    const int canvas_cp=wrapper?operand(wrapper->code,0):operand(code,site.flush-3);
    if(!pacing_resolve_member(canvas_holder,canvas_cp,owner,name,desc))return false;
    const auto* screen=reference_field(canvas_holder,canvas_cp,desc);
    if(!screen||screen->ref!=canvas)return false;

    const auto* clock=inline_poll_stamp_field(cls,operand(code,site.anchor()),operand(code,site.setter()));
    const auto* stamp=inline_poll_static_value(clock);
    if(!stamp||!stamp->is_long||stamp->l<=0)return false;
    anchor=stamp->l;
    if(site.wrapped) {
        const auto* sample_field=inline_poll_stamp_field(cls,operand(code,site.flush+25),operand(code,site.flush+16));
        const auto* value=inline_poll_static_value(sample_field);
        if(sample_field==clock||!value||!value->is_long)return false;
        sample=value->l;
    }

    const int state_cp=operand(code,site.state());
    if(!pacing_resolve_member(cls,state_cp,owner,name,desc)||desc.size()<5||desc.compare(0,3,"()L")!=0)return false;
    const auto* get_state=wrapped_wait_method(cls,state_cp,nullptr,desc.c_str(),false);
    if(!inline_poll_static_method(get_state,4)||!frame_wait_bytes(*get_state,0,{0xb2,-1,-1,0xb0}))return false;
    const auto* active=reference_field(classes[get_state->class_id],operand(get_state->code,0),desc.substr(2));
    const auto& heap=VMS_HEAP(g_heap);
    if(!active||active->ref<=0||size_t(active->ref)>=heap.size()||heap[active->ref].cls<0)return false;
    state=active->ref;
    period=site.period;
    if(!site.dynamic())return true;

    const int period_cp=operand(code,site.period_call());
    if(period_cp<=0||size_t(period_cp)>=cls.cp.size()||cls.cp[period_cp].tag!=(site.virtual_period?10:11)||
       !pacing_resolve_member(cls,period_cp,owner,name,desc,true)||desc!="()I")return false;
    const auto& class_index=VMS_CL(g_class_index);
    const auto declared=class_index.find(owner);
    if(declared==class_index.end()||!class_assignable(heap[state].cls,declared->second))return false;
    const auto* read_period=find_method(heap[state].cls,name,desc,true);
    if(!read_period||read_period->flags!=0x0011||read_period->native||!read_period->handlers.empty())return false;
    if(site.virtual_period&&read_period->code.size()==3&&frame_wait_bytes(*read_period,0,{0x10,-1,0xac})) {
        period=int8_t(read_period->code[1]);
        return period>=20&&period<=120;
    }
    if(read_period->code.size()!=8||!frame_wait_bytes(*read_period,0,{0x11,3,0xe8,0xb2,-1,-1,0x6c,0xac}))return false;
    const auto* rate=inline_poll_static_value(pacing_loaded_static_integral(classes[read_period->class_id],
                                                                        operand(read_period->code,3)));
    if(!rate||rate->is_long||rate->ref||rate->i<=0)return false;
    period=1000/rate->i;
    return period>=20&&period<=120;
}

static flush_clock_poll::InlineSite inline_poll_site(const Method& method,int flush) {
    return method.code[flush]==0xb8?flush_clock_poll::wrapped_after_flush(method.code,flush):
        flush_clock_poll::inline_after_flush(method.code,flush);
}

static void speed_record_wrapped_buffer_poll(JavaThreadContext& t,int canvas) {
    using namespace flush_clock_poll;
    const auto& copy=t.frames.back();
    if(t.frames.size()<2||copy.method->code.size()!=10||copy.op_pc!=6||copy.pc!=9||!copy.stack.empty())return;
    const auto& loop=t.frames[t.frames.size()-2];
    const auto* runner=loop.method;
    if(!runner||runner->flags!=0x0011||runner->name!="run"||runner->desc!="()V"||
       loop.pc!=loop.op_pc+3||!loop.stack.empty())return;
    const auto site=wrapped_after_flush(runner->code,loop.op_pc);
    const auto& cls=VMS_CL(g_classes)[runner->class_id];
    if(!site.valid()||inline_poll_wrapper(cls,operand(runner->code,site.flush))!=copy.method)return;
    const auto& object=VMS_HEAP(g_heap)[canvas];
    t.buffer_frame={runner,t.frames.size()-1,canvas,object.generation,t.owned_draws,
                    resver::g_epoch,VMS_EXEC(g_game_clock).real_us,paint_clock_us()};
    t.buffer_frame.inline_flush=site.flush;
}

static bool inline_poll_live(const JavaThreadContext& t,const Frame& fr,int64_t now) {
    const auto& receipt=t.buffer_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    return speed_period_us()==16667&&stack==&t.frames&&!stack->empty()&&&stack->back()==&fr&&t.ref&&
        !t.interrupt_exception&&!thread_interrupted(t.ref)&&worker_idle_lifecycle_active()&&
        !g_timer_clock_owner&&worker_idle_not_locked(t)&&
        speed_live_buffer_frame(t,fr,receipt.canvas,stack->size(),now);
}

static void speed_buffer_inline_clock_poll_prepared(JavaThreadContext& t,const Frame* fr,int64_t requested) {
    using namespace flush_clock_poll;
    auto& receipt=t.buffer_frame;
    if(receipt.inline_flush<0||!fr||fr->method!=receipt.method||fr->op_pc!=receipt.inline_flush+6||
       fr->pc!=fr->op_pc+3||requested!=delay_ms||!fr->stack.empty()||!inline_poll_live(t,*fr,paint_clock_us()))return;
    const auto& method=*fr->method;
    const auto site=inline_poll_site(method,receipt.inline_flush);
    if(!site.valid())return;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    if(!frame_wait_member(cls,operand(method.code,site.clock()),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,operand(method.code,site.sleep()),"java/lang/Thread","sleep","(J)V"))return;
    bool caught=false;
    for(const auto& h:method.handlers) {
        if(h.end<=site.flush+3||h.start>=site.compare+4)continue;
        if(caught||h.start!=site.flush+3||h.end!=site.sleep()+3||h.pc!=site.sleep()+6||
           !(frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
             frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException")))return;
        caught=true;
    }
    int64_t period=0,sample=0;
    if(!caught||!inline_poll_snapshot(*fr,site,receipt.canvas,receipt.inline_state,receipt.anchor_ms,period,sample))return;
    receipt.inline_generation=VMS_HEAP(g_heap)[receipt.inline_state].generation;
    receipt.inline_compare=site.compare;
}

static bool speed_buffer_inline_clock_poll_compare(const Frame& fr,const Value& left,const Value& right) {
    auto& t=current_context();
    const auto receipt=t.buffer_frame;
    if(receipt.inline_flush<0||receipt.method!=fr.method)return false;
    const auto& prep=t.frame_prep;
    const int64_t now=paint_clock_us();
    int state=0;
    int64_t anchor=0,period=0,sample=0;
    const auto site=inline_poll_site(*fr.method,receipt.inline_flush);
    const bool ready=site.valid()&&left.is_long&&right.is_long&&left.l>=0&&left.l<right.l&&
        prep.sleep_method==fr.method&&prep.sleep_pc==site.sleep()&&prep.sleep_draws==receipt.draw&&
        prep.period==16667&&prep.canvas==receipt.canvas&&!prep.awaiting_wake&&prep.awaiting_draw&&
        prep.woke_us>=receipt.draw_us&&now>=prep.woke_us&&now-prep.woke_us<=4000&&
        inline_poll_live(t,fr,now)&&inline_poll_snapshot(fr,site,receipt.canvas,state,anchor,period,sample)&&
        state==receipt.inline_state&&VMS_HEAP(g_heap)[state].generation==receipt.inline_generation&&
        anchor==receipt.anchor_ms&&period==right.l;
    t.buffer_frame={};
    if(!ready)return false;
    const auto& clock=VMS_EXEC(g_game_clock);
    const int64_t clock_ms=clock.value_us(now)/1000;
    if(clock_ms<anchor||clock_ms-anchor<left.l||clock_ms-anchor-left.l>2)return false;
    // A wrapper variant publishes its real sample after waking. The original
    // Java write must have executed before the pacing comparison.
    if(site.wrapped&&(sample<clock.value_us(prep.woke_us)/1000||sample<anchor||sample-anchor!=left.l))return false;
    if(wait_trace_on)log_line("BUFFER_INLINE_CLOCK_POLL flush_bci="+std::to_string(site.flush)+
                             " elapsed_ms="+std::to_string(left.l)+" period_ms="+std::to_string(period)+
                             " wrapped="+std::to_string(site.wrapped));
    return true;
}
