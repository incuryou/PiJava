// Live VM adapter for the reviewed read-only CFG observer. No Java mutation,
// initialization or native invocation is performed while proving a window.
#define PIJAVA_PURE_CFG_RUNTIME 1
static PureCfgStats pure_cfg_stats;
namespace pure_cfg_runtime {
constexpr size_t max_methods=32,max_sites=8,max_fields=64,max_invokes=16,max_bytes=2*1024*1024;
constexpr int64_t proof_budget_us=100;
struct FieldBinding { int cp=0; const Field* field=nullptr; char type=0; };
struct InvokeBinding { int cp=0,owner=-1; const Method* method=nullptr; PureWaitInvoke::Kind kind=PureWaitInvoke::Other; int wrapper_owner=-1; const Method* wrapper=nullptr; };
struct Site { int pc=-1; CooperativePollPattern fuse; };
struct Plan {
    const Method* method;uint64_t serial=0,used=0;
    PureCfgPlan cfg;
    std::vector<PureWaitHandler> handlers;
    std::array<FieldBinding,max_fields> fields{};size_t field_count=0;
    std::array<InvokeBinding,max_invokes> invokes{};size_t invoke_count=0;
    std::array<Site,max_sites> sites{};size_t site_count=0;
    explicit Plan(const Method* m):method(m),cfg(m->code){
        handlers.reserve(m->handlers.size());for(const auto& h:m->handlers)handlers.push_back({h.start,h.end,h.pc});
    }
    size_t bytes()const{return sizeof(*this)+cfg.boundaries.capacity()+handlers.capacity()*sizeof(PureWaitHandler);}
    bool protected_fuse()const{for(size_t i=0;i<site_count;++i){const auto& f=sites[i].fuse;
        if(f.sleep_disabled||f.backoff_until_us||f.overrun_streak||f.backoff_level||f.overrun_ewma_us)return true;}return false;}
    Site* site(int pc){for(size_t i=0;i<site_count;++i)if(sites[i].pc==pc)return &sites[i];
        if(site_count==max_sites)return nullptr;auto& s=sites[site_count++];s.pc=pc;s.fuse.kind=24;s.fuse.clock=pc;return &s;}
};
static std::vector<std::shared_ptr<Plan>> cache;
static uint64_t epoch=0,serial=0,tick=0;
static size_t charged=0;
static void clear(){cache.clear();charged=0;epoch=resver::g_epoch;}
static std::shared_ptr<Plan> plan(const Frame& fr){
    if(epoch!=resver::g_epoch)clear();
    if(!fr.method||fr.method->native||fr.method->code.empty()||fr.method->code.size()>pure_cfg_detail::method_limit||
       fr.method->handlers.size()>256||fr.method->max_locals>pure_cfg_detail::local_limit)return {};
    for(auto& p:cache)if(p->method==fr.method&&p->cfg.matches(fr.method->code)){
        p->used=++tick;++pure_cfg_stats.cache_hits;return p;}
    // Charge before constructing; a pinned/in-flight entry cannot be evicted.
    const size_t need=sizeof(Plan)+fr.method->code.size()+fr.method->handlers.size()*sizeof(PureWaitHandler);
    while(cache.size()>=max_methods||charged+need>max_bytes){
        auto victim=cache.end();for(auto i=cache.begin();i!=cache.end();++i)
            if(i->use_count()==1&&!(*i)->protected_fuse()&&(victim==cache.end()||(*i)->used<(*victim)->used))victim=i;
        if(victim==cache.end()){++pure_cfg_stats.cache_refused;return {};}
        charged-=(*victim)->bytes();cache.erase(victim);
    }
    const int64_t start=paint_clock_us();auto p=std::make_shared<Plan>(fr.method);
    const int64_t end=paint_clock_us();if(end>=start){const uint64_t elapsed=uint64_t(end-start);pure_cfg_stats.plan_us+=elapsed;pure_cfg_stats.max_plan_us=std::max(pure_cfg_stats.max_plan_us,elapsed);}
    if(p->bytes()>max_bytes-charged){++pure_cfg_stats.cache_refused;return {};}
    p->serial=++serial;p->used=++tick;charged+=p->bytes();cache.push_back(p);++pure_cfg_stats.cache_builds;return p;
}
struct Reader {
    const Frame& fr;Plan& p;const Class& owner;int pending_class=-1,pending_state=0;
    Reader(const Frame& f,Plan& x):fr(f),p(x),owner(VMS_CL(g_classes)[f.method->class_id]){}
    bool ready(int id){if(id<0||size_t(id)>=VMS_CL(g_classes).size())return false;
        const int state=VMS_CL(g_classes)[id].init_state;if(state==2)return true;pending_class=id;pending_state=state;return false;}
    static bool value(const Value& x,char type,PureWaitVal& out){
        if(type=='J'){if(!x.is_long||x.ref)return false;out={x.l,true};return true;}
        if(x.is_long||(type=='I'&&x.ref)||(type=='L'&&x.i))return false;
        if(type!='I'&&type!='L')return false;out={type=='L'?int64_t(x.ref):int64_t(x.i),false};return true;
    }
    bool local(int idx,char type,PureWaitVal& out){
        if(idx<0||size_t(idx)>=fr.locals.size()||idx>=fr.method->max_locals||
           (type=='J'&&(size_t(idx)+1>=fr.locals.size()||idx+1>=fr.method->max_locals)))return false;
        return value(fr.locals[size_t(idx)],type,out);
    }
    FieldBinding* binding(int cp){
        for(size_t i=0;i<p.field_count;++i)if(p.fields[i].cp==cp)return &p.fields[i];
        if(p.field_count==max_fields||cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9)return nullptr;
        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc)||desc.empty())return nullptr;
        const auto loaded=VMS_CL(g_class_index).find(cls);if(loaded==VMS_CL(g_class_index).end())return nullptr;
        const Field* f=find_field(loaded->second,name,desc);if(!f||f->owner<0||f->slot<0)return nullptr;
        const char t=desc[0];const char type=t=='J'?'J':(t=='L'||t=='[')?'L':(t=='I'||t=='B'||t=='S'||t=='C'||t=='Z')?'I':0;
        auto& b=p.fields[p.field_count++];b={cp,f,type};return &b;
    }
    PureWaitField field(int cp,bool stat){
        PureWaitField r;const auto* b=binding(cp);if(!b||!b->type)return r;
        const auto* f=b->field;if(!f||f->is_static!=stat||(f->flags&0x0040)||!ready(f->owner))return r;
        r.kind=PureWaitField::Ok;r.is_static=stat;r.type=b->type;return r;
    }
    bool gets(int cp,PureWaitVal& out){
        const auto r=field(cp,true);if(r.kind!=PureWaitField::Ok)return false;const auto* f=binding(cp)->field;
        const auto& cls=VMS_CL(g_classes)[f->owner];return size_t(f->slot)<cls.statics.size()&&value(cls.statics[size_t(f->slot)],r.type,out);
    }
    bool getf(int32_t ref,int cp,PureWaitVal& out){
        const auto r=field(cp,false);if(r.kind!=PureWaitField::Ok||ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;
        const auto* f=binding(cp)->field;const auto& object=VMS_HEAP(g_heap)[size_t(ref)];
        return object.cls>=0&&class_assignable(object.cls,f->owner)&&size_t(f->slot)<object.fields.size()&&value(object.fields[size_t(f->slot)],r.type,out);
    }
    PureWaitInvoke invoke(int cp){
        PureWaitInvoke r;InvokeBinding* b=nullptr;
        for(size_t i=0;i<p.invoke_count;++i)if(p.invokes[i].cp==cp){b=&p.invokes[i];break;}
        if(!b){
            if(p.invoke_count==max_invokes||cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return r;
            std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc))return r;
            PureWaitInvoke::Kind kind=PureWaitInvoke::Other;
            if(cls=="java/lang/System"&&name=="currentTimeMillis"&&desc=="()J")kind=PureWaitInvoke::Clock;
            if(cls=="java/lang/Thread"&&name=="yield"&&desc=="()V")kind=PureWaitInvoke::Yield;
            int wrapper_owner=-1;const Method* wrapper=nullptr;
            if(kind==PureWaitInvoke::Other){
                // Retain the existing exact single yield trampoline. Resolve
                // once, then check both declaring-class readiness and native
                // target metadata on every proof; no Java call is executed.
                if(desc!="()V")return r;
                const auto alias=VMS_CL(g_class_index).find(cls);if(alias==VMS_CL(g_class_index).end())return r;
                wrapper=find_method(alias->second,name,desc,true);if(!wrapper||!ready(wrapper->class_id))return r;
                bool wrapped=false;
                if(!pure_wait_yield_identity(owner,cp,nullptr,&wrapped)||!wrapped)return r;
                wrapper_owner=wrapper->class_id;cls="java/lang/Thread";name="yield";desc="()V";kind=PureWaitInvoke::Yield;
            }
            const auto loaded=VMS_CL(g_class_index).find(cls);if(loaded==VMS_CL(g_class_index).end())return r;
            const auto* m=find_method(loaded->second,name,desc,false);if(!m||m->class_id!=loaded->second)return r;
            b=&p.invokes[p.invoke_count++];*b={cp,loaded->second,m,kind,wrapper_owner,wrapper};
        }
        if(b->wrapper&&(!ready(b->wrapper_owner)||b->wrapper->native||(b->wrapper->flags&0x0528)!=0x0008||
           !b->wrapper->handlers.empty()||b->wrapper->code.size()!=4||b->wrapper->code[0]!=184||b->wrapper->code[3]!=177))return r;
        if(!ready(b->owner)||!b->method->native||(b->method->flags&0x0028)!=0x0008)return r;
        r.kind=b->kind;return r;
    }
};
static PureCfgResult prove(const Frame& fr,const std::shared_ptr<Plan>& p,int64_t now,int64_t window,int* pending=nullptr,int* pending_state=nullptr){
    PureCfgResult r;++pure_cfg_stats.probes;
    if(!p||fr.method->class_id<0||size_t(fr.method->class_id)>=VMS_CL(g_classes).size())r.reject="plan_or_owner";
    else if(fr.stack.size()>pure_cfg_detail::stack_limit)r.reject="entry_stack_limit";
    else {
        std::vector<PureWaitVal> stack;stack.reserve(fr.stack.size());bool valid=true;
        for(const auto& x:fr.stack){PureWaitVal v;if(!Reader::value(x,'J',v)){valid=false;break;}stack.push_back(v);}
        if(!valid)r.reject="untyped_category1_entry";
        else {Reader reader(fr,*p);
            r=prove_pure_cfg_window(fr.method->code,fr.op_pc,stack,now,window,p->handlers,
                [&](int i,char t,PureWaitVal& v){return reader.local(i,t,v);},[&](int cp,bool stat){return reader.field(cp,stat);},
                [&](int cp,PureWaitVal& v){return reader.gets(cp,v);},[&](int32_t ref,int cp,PureWaitVal& v){return reader.getf(ref,cp,v);},
                [&](int cp){return reader.invoke(cp);},[&](int cp,bool wide,int64_t& v){return pure_wait_ldc(reader.owner,cp,wide,v);},true,&p->cfg);
            if(pending)*pending=reader.pending_class;if(pending_state)*pending_state=reader.pending_state;
        }
    }
    if(r.safe)++pure_cfg_stats.accepted;else ++pure_cfg_stats.rejected;return r;
}
}
// Test/review seam: actual pre-return clock Frame; reads only and never sleeps.
static PureCfgResult pure_cfg_probe(const Frame& fr,int64_t now_ms,int64_t window_ms){
    return pure_cfg_runtime::prove(fr,pure_cfg_runtime::plan(fr),now_ms,window_ms);
}
static void pure_cfg_reset(){pure_cfg_runtime::clear();pure_cfg_stats={};}

// A cheap immutable prefilter: is there any supported path returning to this
// clock? This grants nothing; every nap still needs the live interval proof.
static bool pure_cfg_possible(const Frame& fr,const PureCfgPlan& plan){
    if(*plan.reject||fr.op_pc<0||size_t(fr.op_pc)>=plan.size||!plan.boundaries[size_t(fr.op_pc)])return false;
    struct Work {int pc,depth;};std::array<Work,256> work{};std::array<int,256> seen{};
    size_t head=0,tail=1,seen_count=0;work[0]={fr.op_pc,0};const auto& code=fr.method->code;
    while(head<tail){const auto w=work[head++];const int pc=w.pc;
        if(w.depth&&pc==fr.op_pc)return true;
        if(w.depth>=int(pure_cfg_detail::path_limit)||pc<0||size_t(pc)>=code.size()||!plan.boundaries[size_t(pc)])continue;
        bool duplicate=false;for(size_t i=0;i<seen_count;++i)if(seen[i]==pc){duplicate=true;break;}if(duplicate)continue;
        if(seen_count==seen.size())return false;seen[seen_count++]=pc;
        bool handler=false;for(const auto& h:fr.method->handlers)if(h.pc==pc){handler=true;break;}if(handler)continue;
        const int op=code[size_t(pc)];
        const bool allowed=op<=10||op==16||op==17||op==18||op==19||op==20||op==21||op==22||op==25||
            (op>=26&&op<=33)||(op>=42&&op<=45)||op==54||op==55||(op>=59&&op<=66)||op==87||op==88||op==89||op==92||
            (op>=96&&op<=115&&(op%4==0||op%4==1))||op==116||op==117||(op>=120&&op<=133)||op==136||
            (op>=145&&op<=167)||op==178||op==180||op==184||op==198||op==199;
        if(!allowed)continue;
        auto push=[&](int target){if(tail<work.size())work[tail++]={target,w.depth+1};};
        if(op==167)push(pc+pure_wait_detail::s2(code,pc));
        else {push(pc+pure_wait_detail::op_len(code,pc));if(pure_wait_detail::is_cond(op))push(pc+pure_wait_detail::s2(code,pc));}
    }
    return false;
}
static bool pure_cfg_legacy_guard(const Frame& fr,const CooperativePollPattern& v,QuickSite& site){
    if(site.pure_cfg_risk)return site.pure_cfg_risk==2;
    bool store=false;int clocks=0;const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    for(int pc=v.begin;pc<v.end;){const int len=pure_wait_detail::op_len(fr.method->code,pc);if(!len){store=true;break;}
        const int op=fr.method->code[size_t(pc)];
        if(op==54||op==55||(op>=59&&op<=66)||op==196)store=true;
        if(op==184&&pure_wait_invoke(owner,pure_wait_detail::u2(fr.method->code,pc),nullptr).kind==PureWaitInvoke::Clock)++clocks;
        pc+=len;
    }
    site.pure_cfg_risk=store||clocks!=1?2:1;return site.pure_cfg_risk==2;
}
static void pure_cfg_clock(Frame& fr,int64_t& now,QuickSite& quick,bool worker,int64_t slice_deadline_ms,CooperativePollPattern* legacy){
    using namespace pure_cfg_runtime;
    if(quick.pure_cfg_shape==2)return;
    auto& ctx=current_context();const auto& clock=VMS_EXEC(g_game_clock);
    // This optional path never enters a native/JIT/paint continuation or an
    // already earned frame wait. The inline clock hook runs before return push.
    if(VMS_EXEC(g_run_depth)!=1||VMS_EXEC(g_exec_ctx).native_call_depth||jit236::active_code_calls()||
       VMS_RS(g_paint_depth)||VMS_DIAG(g_p1_profile).active||fr.cooperative_poll.frame_paced||
       ctx.owned_clock_wait.origin||!std::isfinite(clock.scale)||clock.scale<=0)return;
    if(!fr.pure_cfg)fr.pure_cfg=std::make_shared<PureCfgFrameState>();
    else if(!fr.pure_cfg.unique())fr.pure_cfg=std::make_shared<PureCfgFrameState>(*fr.pure_cfg);
    auto& state=*fr.pure_cfg;PureCfgObservation* selected=nullptr;
    for(auto& x:state.sites)if(x.clock==fr.op_pc){selected=&x;break;}
    if(!selected){selected=&state.sites[state.replacement++%state.sites.size()];*selected={};selected->clock=fr.op_pc;}
    auto& obs=*selected;auto& wait=obs.wait;
    const bool same=obs.owner==&ctx&&obs.epoch==resver::g_epoch&&obs.class_count==VMS_CL(g_classes).size()&&
        wait.canvas==VMS_RS(g_current)&&wait.cap==VMS_EXEC(g_speed_cap)&&wait.draws==ctx.owned_draws&&
        wait.epoch==clock.real_us&&wait.scale==clock.scale&&now>=wait.last_ms;
    const bool ready_changed=obs.pending_class>=0&&size_t(obs.pending_class)<VMS_CL(g_classes).size()&&
        VMS_CL(g_classes)[obs.pending_class].init_state!=obs.pending_state;
    if(!same||ready_changed){obs={};obs.clock=fr.op_pc;obs.owner=&ctx;obs.epoch=resver::g_epoch;obs.class_count=VMS_CL(g_classes).size();
        wait.canvas=VMS_RS(g_current);wait.cap=VMS_EXEC(g_speed_cap);wait.draws=ctx.owned_draws;wait.epoch=clock.real_us;wait.scale=clock.scale;}
    wait.last_ms=now;
    if(obs.skip){--obs.skip;++pure_cfg_stats.backoff_skips;return;}
    auto fail=[&](){obs.failures=std::min(10u,obs.failures+1);obs.skip=(1u<<obs.failures)-1;};
    auto budget_room=[&](){if(!worker)return true;const int64_t us=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
        return slice_deadline_ms>us/1000+2&&(host<=0||host-us>2000);};
    int64_t bound=0;
    if(!pure_wait_quiet(ctx,worker,bound)||!budget_room()){wait.reads=0;fail();return;}
    const auto p=plan(fr);if(!p){fail();return;}
    if(!quick.pure_cfg_shape)quick.pure_cfg_shape=pure_cfg_possible(fr,p->cfg)?1:2;
    if(quick.pure_cfg_shape==2)return;
    Site* resolved=p->site(fr.op_pc);if(!resolved){fail();return;}
    if(obs.plan!=p->serial){obs.plan=p->serial;wait.reads=0;}
    auto& fuse=legacy?*legacy:resolved->fuse;
    if(wait.reads<4)++wait.reads;if(wait.reads<4)return;
    if(cooperative_poll_nap_backoff(fuse,paint_clock_us())){wait.reads=0;return;}
    auto nap_len=[&](int64_t b){const int64_t n=b==INT64_MAX?500:std::min<int64_t>(500,b-1000);return n>=50?n:int64_t(0);};
    if(!nap_len(bound))return;
    // Pump first. The final proof starts from a fresh Java clock; its entire
    // measured cost is ADDITIONAL protected horizon, preserving the 5ms tail.
    audio_pump();
    const int64_t started=paint_clock_us();now=game_current_ms();
    const auto still_same=[&](){return obs.epoch==resver::g_epoch&&obs.owner==&current_context()&&
        clock.real_us==wait.epoch&&clock.scale==wait.scale&&ctx.owned_draws==wait.draws&&
        VMS_RS(g_current)==wait.canvas&&VMS_EXEC(g_speed_cap)==wait.cap&&now>=wait.last_ms;};
    if(!still_same()||!pure_wait_quiet(ctx,worker,bound)||!budget_room()){wait.reads=0;return;}
    const int64_t nap=nap_len(bound);if(!nap)return;
    const double horizon=std::ceil((double(nap)+5000.0+double(fuse.overrun_ewma_us)+double(proof_budget_us))*clock.scale/1000.0)+1;
    if(!std::isfinite(horizon)||horizon<0||horizon>double(pure_cfg_detail::window_limit)){fail();return;}
    const auto result=prove(fr,p,now,int64_t(horizon),&obs.pending_class,&obs.pending_state);
    const int64_t measured=paint_clock_us();
    if(measured>=started){const uint64_t elapsed=uint64_t(measured-started);pure_cfg_stats.proof_us+=elapsed;pure_cfg_stats.max_proof_us=std::max(pure_cfg_stats.max_proof_us,elapsed);}
    if(!result.safe){fail();return;}
    // Re-evaluate timed peers and every context dependency, then include this
    // validation itself in the same budget before entering the existing sleep.
    if(!still_same()||!pure_wait_quiet(ctx,worker,bound)||!budget_room()||nap_len(bound)<nap){wait.reads=0;return;}
    const int64_t before=paint_clock_us();
    if(before<started||before-started>proof_budget_us){++pure_cfg_stats.budget_rejects;fail();return;}
    obs.failures=obs.skip=0;pure_wait_sleep(ctx,worker,nap);const int64_t after=paint_clock_us();
    if(after>=before){VMS_EXEC(g_poll_wait_us)+=after-before;pure_cfg_stats.nap_us+=uint64_t(after-before);}
    ++pure_cfg_stats.naps;++VMS_EXEC(g_poll_waits);++p125pw::naps;++p125pw::by_kind[24];
    if(cooperative_poll_nap_feedback(fuse,before,after,nap,paint_clock_us()))wait.reads=0;
    now=game_current_ms();wait.last_ms=now;
}
static void pure_cfg_report(){
    const auto& s=pure_cfg_stats;
    log_line("PURECFG probes="+std::to_string(s.probes)+" accepted="+std::to_string(s.accepted)+" rejected="+std::to_string(s.rejected)+
        " naps="+std::to_string(s.naps)+" nap_us="+std::to_string(s.nap_us)+" cache_builds="+std::to_string(s.cache_builds)+
        " cache_hits="+std::to_string(s.cache_hits)+" cache_refused="+std::to_string(s.cache_refused)+" cache_bytes="+std::to_string(pure_cfg_runtime::charged)+
        " proof_us="+std::to_string(s.proof_us)+" max_proof_us="+std::to_string(s.max_proof_us)+" plan_us="+std::to_string(s.plan_us)+
        " max_plan_us="+std::to_string(s.max_plan_us)+" budget_rejects="+std::to_string(s.budget_rejects)+" backoff_skips="+std::to_string(s.backoff_skips));
}
static void pure_cfg_stats_reset(){pure_cfg_stats={};}
