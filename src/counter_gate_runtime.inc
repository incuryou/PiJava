static void counter_gate_restore_wait(JavaThreadContext& t){
 auto& w=t.counter_gate_sleep;
 if(w.pending&&t.state==ThreadState::Sleeping&&t.wake_us==w.deadline_us){
  t.wake_us=w.original_us;t.wake=w.original_ms;++g_counter_gate_stats.restored_sleeps;
 }
 w.reset();
}
static void counter_gate_cancel(JavaThreadContext& t){
 counter_gate_restore_wait(t);
 const auto* method=t.counter_gate_proof.active?t.counter_gate_proof.method:t.counter_gate.method;
 if(method&&t.auto_fps.verified_gate_seen&&t.auto_fps.gate_method==method)speed_invalidate_group(t);
 t.counter_gate.reset();t.counter_gate_proof.reset();
 if(g_counter_gate_owner==&t)g_counter_gate_owner=nullptr;
}
static bool counter_gate_period(const CounterGateCycle& s,int& value){
 if(s.period_owner<0||size_t(s.period_owner)>=VMS_CL(g_classes).size()||s.period_slot<0)return false;
 const auto& cls=VMS_CL(g_classes)[s.period_owner];if(cls.init_state!=2||size_t(s.period_slot)>=cls.statics.size())return false;
 bool valid=false;for(const auto& f:cls.fields)if(f.is_static&&f.slot==s.period_slot){valid=!(f.flags&0x0040)&&(f.desc=="I"||f.desc=="B"||f.desc=="C"||f.desc=="S");break;}
 const auto& v=cls.statics[s.period_slot];if(!valid||v.is_long)return false;value=v.i;return value>=8&&value<=120;
}
static bool counter_gate_context(JavaThreadContext& t,const Frame& fr){
 const auto& s=t.counter_gate;
 if(!s.active||!s.entered||!speed_period_us()||r4::state.active||s.cap!=VMS_EXEC(g_speed_cap)||
    !VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||VMS_RS(g_paint_depth)||
    VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
    VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_midlet_resume)||startup_live()||
    VMS_EXEC(g_game_clock).paused||t.timer.queue_wait||g_timer_clock_owner||
    t.state!=ThreadState::Runnable||t.interrupt_exception||(t.ref&&thread_interrupted(t.ref))||s.epoch!=resver::g_epoch||
    s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.canvas<=0||size_t(s.canvas)>=VMS_HEAP(g_heap).size()||
    VMS_HEAP(g_heap)[s.canvas].generation!=s.canvas_generation||t.frames.size()!=s.depth||
    fr.method!=s.method||fr.native_deadline_activation!=s.activation||fr.sync_acquired)return false;
 int count=0;for(const auto& f:t.frames)if(f.method==s.method)++count;if(count!=1)return false;
 for(const auto& peer:VMS_EXEC(g_threads))if(&peer!=&t&&peer.state!=ThreadState::Terminated)return false;
 if(&t!=&VMS_EXEC(g_main_thread)&&!VMS_EXEC(g_main_thread).frames.empty()&&VMS_EXEC(g_main_thread).state!=ThreadState::Terminated)return false;
 for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&t&&m.second.depth>0)return false;
 const int64_t now=paint_clock_us();if(now<s.started_us||now-s.started_us>120000)return false;
 int value=0;return counter_gate_period(s,value)&&value==s.period_value;
}
static bool counter_gate_proof_valid(JavaThreadContext& t){
 const auto& s=t.counter_gate_proof;
 if(!s.active||s.cap!=VMS_EXEC(g_speed_cap)||!speed_period_us()||r4::state.active||
    VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
    VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_midlet_resume)||startup_live()||
    VMS_EXEC(g_game_clock).paused||t.timer.queue_wait||g_timer_clock_owner||
    (t.state!=ThreadState::Runnable&&t.state!=ThreadState::Sleeping)||t.interrupt_exception||(t.ref&&thread_interrupted(t.ref))||
    s.epoch!=resver::g_epoch||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||s.canvas<=0||
    size_t(s.canvas)>=VMS_HEAP(g_heap).size()||VMS_HEAP(g_heap)[s.canvas].generation!=s.canvas_generation||
    !s.depth||t.frames.size()<s.depth)return false;
 const auto& fr=t.frames[s.depth-1];
 if(fr.method!=s.method||fr.native_deadline_activation!=s.activation||fr.sync_acquired)return false;
 int count=0;for(const auto& f:t.frames)if(f.method==s.method)++count;if(count!=1)return false;
 for(const auto& peer:VMS_EXEC(g_threads))if(&peer!=&t&&peer.state!=ThreadState::Terminated)return false;
 if(&t!=&VMS_EXEC(g_main_thread)&&!VMS_EXEC(g_main_thread).frames.empty()&&VMS_EXEC(g_main_thread).state!=ThreadState::Terminated)return false;
 for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&t&&m.second.depth>0)return false;
 const int64_t now=paint_clock_us();if(now<s.started_us||now-s.started_us>120000)return false;
 int value=0;return counter_gate_period(s,value)&&value==s.period_value;
}
static void counter_gate_before_paint(JavaThreadContext* t,bool drawing){
 // Revoke while the previous owner still owns the clock/budget. A host
 // repaint of the same Canvas is not evidence earned by this Java loop.
 if(drawing&&g_counter_gate_owner&&g_counter_gate_owner!=t){
  JavaThreadContext* old=g_counter_gate_owner==&VMS_EXEC(g_main_thread)?&VMS_EXEC(g_main_thread):nullptr;
  if(!old)for(auto& other:VMS_EXEC(g_threads))if(&other==g_counter_gate_owner){old=&other;break;}
  if(old)counter_gate_cancel(*old);else g_counter_gate_owner=nullptr;
 }
 if(t&&t->counter_gate_proof.active&&!counter_gate_proof_valid(*t))counter_gate_cancel(*t);
}
static bool counter_gate_continuation(JavaThreadContext& t){
 const auto& s=t.counter_gate;const auto& p=t.counter_gate_proof;
 if(!s.active||!s.entered||!counter_gate_proof_valid(t)||s.method!=p.method||s.activation!=p.activation||s.depth!=p.depth||
    s.period_owner!=p.period_owner||s.period_slot!=p.period_slot||s.period_value!=p.period_value)return false;
 const auto* m=static_cast<const Method*>(s.method);
 return t.auto_fps.verified_gate_seen&&t.auto_fps.gate_method==s.method&&m->counter_gate&&
    t.auto_fps.gate_pc==m->counter_gate->branch;
}
static bool counter_gate_watched_static(int owner,int slot){
 if(!g_counter_gate_owner)return false;
 JavaThreadContext* live=g_counter_gate_owner==&VMS_EXEC(g_main_thread)?&VMS_EXEC(g_main_thread):nullptr;
 if(!live)for(auto& t:VMS_EXEC(g_threads))if(&t==g_counter_gate_owner){live=&t;break;}
 if(!live||(!live->counter_gate_proof.active&&!live->counter_gate.active)){g_counter_gate_owner=nullptr;return false;}
 const auto& s=live->counter_gate_proof;const auto& c=live->counter_gate;
 return (s.active&&s.period_owner==owner&&s.period_slot==slot)||(c.active&&c.period_owner==owner&&c.period_slot==slot);
}
static bool counter_gate_bridge(JavaThreadContext& t,int64_t ms){
 const auto& s=t.counter_gate;const auto* stack=VMS_EXEC(g_active_stack);
 if(!s.active||!s.entered||!counter_gate_continuation(t)||!stack||stack->empty())return false;
 const auto& fr=stack->back();
 return fr.method==s.method&&fr.method->counter_gate&&fr.op_pc==fr.method->counter_gate->sleep&&
    ms==fr.method->counter_gate->request_ms&&counter_gate_context(t,fr);
}
static void counter_gate_clock(Frame& fr,int64_t now){
 auto& t=current_context();auto& s=t.counter_gate;auto& m=*fr.method;
 if(!m.counter_gate_scanned){
  if(!speed_period_us()||r4::state.active)return;
  m.counter_gate_scanned=true;if(m.native||(m.flags&0x0028))return;
  const auto& cls=VMS_CL(g_classes)[m.class_id];bool retry=false;
  auto call=[&](int cp,int kind){std::string c,n,d;if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||!pacing_resolve_member(cls,cp,c,n,d))return false;
   return kind==0?c=="java/lang/System"&&n=="currentTimeMillis"&&d=="()J":kind==1?c=="java/lang/Thread"&&n=="sleep"&&d=="(J)V":kind==2?c=="java/lang/Thread"&&n=="yield"&&d=="()V":c=="java/lang/Throwable"&&n=="printStackTrace"&&d=="()V";};
  auto field=[&](int cp){std::string c,n,d;if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,c,n,d)||(d!="I"&&d!="B"&&d!="C"&&d!="S"))return false;
   auto it=VMS_CL(g_class_index).find(c);if(it==VMS_CL(g_class_index).end()){retry=true;return false;}const auto* f=find_field(it->second,n,d);if(f&&VMS_CL(g_classes)[f->owner].init_state!=2)retry=true;return f&&f->is_static&&!(f->flags&0x0040)&&VMS_CL(g_classes)[f->owner].init_state==2;};
  auto handlers=[&](int sleep,int begin,int end){if(m.handlers.empty())return begin<0;if(begin<0||m.handlers.size()!=1)return false;const auto& h=m.handlers.front();
   return h.start==sleep-3&&h.end==sleep+3&&h.pc==begin&&end>begin&&h.catch_cp>0&&size_t(h.catch_cp)<cls.cp.size()&&cls.cp[h.catch_cp].tag==7&&cp_class(cls,h.catch_cp)=="java/lang/InterruptedException";};
  auto p=recognize_counter_gate(m.code,jvm_op_length,call,[&](int cp)->int64_t{return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;},field,handlers);
  if(p.valid()&&p.anchor+1<m.max_locals&&p.now+1<m.max_locals&&p.counter<m.max_locals){m.counter_gate=std::make_shared<CounterGatePattern>(p);++g_counter_gate_stats.recognized;}
  else if(retry)m.counter_gate_scanned=false;
 }
 if(!m.counter_gate)return;const auto& p=*m.counter_gate;
 if(fr.op_pc==p.anchor_clock){
  if(s.active&&!s.ready)counter_gate_cancel(t);
  s.reset();
  if(!speed_period_us()||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_active_stack)!=&t.frames||VMS_RS(g_paint_depth)||
     VMS_EXEC(g_midlet_state)!=MidletState::Active||fr.locals.empty()||fr.locals[0].ref!=VMS_RS(g_current)||VMS_RS(g_current)!=VMS_RS(g_shown)){counter_gate_cancel(t);return;}
  if(!fr.native_deadline_activation){if(t.native_deadline_generation==UINT64_MAX)return;fr.native_deadline_activation=++t.native_deadline_generation;}
  const auto& cls=VMS_CL(g_classes)[m.class_id];std::string c,n,d;if(!pacing_resolve_member(cls,p.period_cp,c,n,d))return;
  auto it=VMS_CL(g_class_index).find(c);if(it==VMS_CL(g_class_index).end())return;const auto* f=find_field(it->second,n,d);if(!f)return;
  s.method=&m;s.activation=fr.native_deadline_activation;s.depth=t.frames.size();s.epoch=resver::g_epoch;s.draws=t.owned_draws;
  s.canvas=VMS_RS(g_current);s.canvas_generation=VMS_HEAP(g_heap)[s.canvas].generation;s.period_owner=f->owner;s.period_slot=f->slot;
  s.cap=VMS_EXEC(g_speed_cap);s.anchor_ms=now;s.started_us=paint_clock_us();s.active=true;++g_counter_gate_stats.anchors;
  if(g_counter_gate_owner&&g_counter_gate_owner!=&t){
   if(g_counter_gate_owner==&VMS_EXEC(g_main_thread))counter_gate_cancel(VMS_EXEC(g_main_thread));
   else for(auto& other:VMS_EXEC(g_threads))if(&other==g_counter_gate_owner){counter_gate_cancel(other);break;}
  }
  g_counter_gate_owner=&t;
  counter_gate_before_paint(&t);
 }
 if(s.active&&s.method==&m&&(fr.op_pc==p.initial_clock||fr.op_pc==p.loop_clock)){
  if(fr.op_pc==p.initial_clock){
   int value=0;if(!counter_gate_period(s,value)){counter_gate_cancel(t);return;}
   if(t.auto_fps.verified_gate_seen&&t.auto_fps.gate_method==&m&&((t.auto_fps.candidate>0&&t.auto_fps.candidate!=value*1000.0)||(t.auto_fps.verified_period_us>0&&t.auto_fps.verified_period_us!=value*1000)))speed_invalidate_group(t);
   s.period_value=value;s.entered=true;
  }
  s.last_now=now;
 }
}
static void counter_gate_branch(Frame& fr,int pc,int comparison){
 auto& t=current_context();auto& s=t.counter_gate;if(!fr.method->counter_gate||s.method!=fr.method||pc!=fr.method->counter_gate->branch)return;
 const auto& p=*fr.method->counter_gate;
 if(!counter_gate_context(t,fr)||size_t(p.anchor+1)>=fr.locals.size()||size_t(p.now+1)>=fr.locals.size()||
    !fr.locals[p.anchor].is_long||!fr.locals[p.now].is_long||as_long(fr.locals[p.anchor])!=s.anchor_ms||
    as_long(fr.locals[p.now])!=s.last_now||s.last_now<s.anchor_ms){++g_counter_gate_stats.rejected;counter_gate_cancel(t);return;}
 const int64_t elapsed=s.last_now-s.anchor_ms;const int expected=elapsed<s.period_value?-1:elapsed>s.period_value?1:0;
 if(expected!=comparison){counter_gate_cancel(t);return;}
 if(t.owned_draws==s.draws)return; // asynchronous first paint is still pending
 if(t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t){counter_gate_cancel(t);return;}
 if(comparison<0){if(s.waits<1000000)++s.waits;return;}
 // As with PollGateState, repeated waiting establishes the first proof.
 // A later original ready branch may have few polls because host pacing
 // already consumed the interval; retain only the same still-valid proof.
 if(s.ready||(s.waits<4&&!counter_gate_continuation(t))){counter_gate_cancel(t);return;}
 s.ready=true;
 if(t.auto_fps.verified_gate_seen&&(t.auto_fps.gate_method!=fr.method||t.auto_fps.gate_pc!=pc))speed_invalidate_group(t);
 if(!t.auto_fps.started){t.auto_fps.started=true;t.auto_fps.cycle_game_us=VMS_EXEC(g_game_clock).value_us(paint_clock_us());}
 if(t.auto_fps.gate_period(int64_t(s.period_value)*1000,s.anchor_ms,fr.method,pc)){
  t.counter_gate_proof=s;t.counter_gate_proof.started_us=paint_clock_us();g_counter_gate_owner=&t;++g_counter_gate_stats.ready;
 }
}

static int64_t counter_gate_sleep_wake_us(int64_t requested){
 auto& t=current_context();auto& s=t.counter_gate;auto& w=t.counter_gate_sleep;
 const double scale=VMS_EXEC(g_game_clock).scale;
 if(w.pending||t.frame_due_us||t.auto_fps.stable<5||!std::isfinite(scale)||scale<=1.01||scale>8.0||
    !counter_gate_bridge(t,requested)||t.owned_draws!=s.draws+1||s.waits<1||s.last_now-s.anchor_ms>=s.period_value)return 0;
 const int64_t now=paint_clock_us();
 w.method=s.method;w.activation=s.activation;w.anchor_ms=s.anchor_ms;w.scale=scale;
 w.original_us=now+requested*1000;w.original_ms=(w.original_us+999)/1000;
 w.deadline_us=now+int64_t(std::ceil(double(requested*1000)/scale));w.pending=true;
 ++g_counter_gate_stats.scaled_sleeps;return w.deadline_us;
}
static void counter_gate_refresh(JavaThreadContext& t){
 auto& w=t.counter_gate_sleep;if(!w.pending)return;
 if(t.state!=ThreadState::Sleeping){w.reset();return;}
 const auto& s=t.counter_gate;
 const bool valid=counter_gate_continuation(t)&&s.method==w.method&&s.activation==w.activation&&s.anchor_ms==w.anchor_ms&&
    &t==VMS_EXEC(g_speed_budget_owner)&&t.frames.size()==s.depth&&t.owned_draws==s.draws+1&&VMS_EXEC(g_game_clock).scale==w.scale&&t.wake_us==w.deadline_us;
 if(!valid){counter_gate_cancel(t);return;}
 if(paint_clock_us()>=w.deadline_us)w.reset();
}
