// Keep every original Java instruction and branch in certified wait loops.
// Idle naps keep time; guarded30/60 frame waits may advance a proven endpoint.
static OwnedClockWait speed_owned_clock_prepare_serial(int64_t target_game_us,const Frame& fr);
static const Continuation* owned_clock_serial_context(const JavaThreadContext& t,const void* origin,size_t depth=1);
// 0.2.125 C2/C3: generic pure-wait proof (src/pure_wait_prover.h). Used only
// when none of the exact kinds 1..11 matched. Kinds 12..18 are idle-nap only.
static PureWaitField pure_wait_field(const Class& owner,int cp,bool* retry) {
    PureWaitField r;
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9)return r;
    std::string cls,name,desc;
    if(!pacing_resolve_member(owner,cp,cls,name,desc)||desc.empty())return r;
    const auto loaded=VMS_CL(g_class_index).find(cls);
    if(loaded==VMS_CL(g_class_index).end()){if(retry)*retry=true;r.kind=PureWaitField::Retry;return r;}
    const auto* f=find_field(loaded->second,name,desc);
    if(!f||f->owner<0||f->slot<0)return r;
    const char t=desc[0];
    if(t=='J')r.type='J';else if(t=='I'||t=='B'||t=='S'||t=='C'||t=='Z')r.type='I';else if(t=='L'||t=='[')r.type='L';else return r;
    r.is_static=f->is_static;r.volatile_=(f->flags&0x0040)!=0;r.kind=PureWaitField::Ok;return r;
}
static bool pure_wait_native_static(const char* cls,const char* name,const char* desc,bool* retry) {
    const auto loaded=VMS_CL(g_class_index).find(cls);
    if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2){if(retry)*retry=true;return false;}
    const auto* m=find_method(loaded->second,name,desc,false);
    return m&&m->native&&(m->flags&0x0028)==0x0008;
}
// A single exact Java trampoline is an idle-yield identity, never permission
// to skip its original invocation or class initialization. Unknown arbitrary
// callees stay unproved; only already-loaded exact bodies may request retry.
static bool pure_wait_yield_identity(const Class& owner,int cp,bool* retry,bool* trampoline=nullptr) {
    if(trampoline)*trampoline=false;
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return false;
    std::string cls,name,desc;
    if(!pacing_resolve_member(owner,cp,cls,name,desc)||desc!="()V")return false;
    const bool wrapped=cls!="java/lang/Thread"||name!="yield";
    if(wrapped) {
        const auto loaded=VMS_CL(g_class_index).find(cls);
        if(loaded==VMS_CL(g_class_index).end())return false;
        const auto* m=find_method(loaded->second,name,desc,true);
        if(!m||m->native||(m->flags&0x0528)!=0x0008||!m->handlers.empty()||
           m->class_id<0||size_t(m->class_id)>=VMS_CL(g_classes).size()||
           m->code.size()!=4||m->code[0]!=0xb8||m->code[3]!=0xb1)return false;
        const auto& declaring=VMS_CL(g_classes)[m->class_id];
        const int target=(int(m->code[1])<<8)|m->code[2];
        if(target<=0||size_t(target)>=declaring.cp.size()||declaring.cp[target].tag!=10||
           !pacing_resolve_member(declaring,target,cls,name,desc)||
           cls!="java/lang/Thread"||name!="yield"||desc!="()V")return false;
        if(declaring.init_state!=2){if(declaring.init_state<2&&retry)*retry=true;return false;}
    }
    const auto loaded=VMS_CL(g_class_index).find("java/lang/Thread");
    if(loaded==VMS_CL(g_class_index).end()){if(retry)*retry=true;return false;}
    const auto& native_owner=VMS_CL(g_classes)[loaded->second];
    const auto* target=find_method(loaded->second,"yield","()V",false);
    if(native_owner.name!="java/lang/Thread"||!target||target->class_id!=loaded->second||
       !target->native||(target->flags&0x0028)!=0x0008)return false;
    if(native_owner.init_state!=2){if(native_owner.init_state<2&&retry)*retry=true;return false;}
    if(trampoline)*trampoline=wrapped;
    return true;
}
static PureWaitInvoke pure_wait_invoke(const Class& owner,int cp,bool* retry) {
    PureWaitInvoke r;
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return r;
    std::string cls,name,desc;
    if(!pacing_resolve_member(owner,cp,cls,name,desc))return r;
    PureWaitInvoke::Kind k=PureWaitInvoke::Other;
    if(cls=="java/lang/System"&&name=="currentTimeMillis"&&desc=="()J")k=PureWaitInvoke::Clock;
    else {
        bool again=false;
        if(pure_wait_yield_identity(owner,cp,&again))r.kind=PureWaitInvoke::Yield;
        else if(again){if(retry)*retry=true;r.kind=PureWaitInvoke::Retry;}
        return r; // No general Java callee, recursive trampoline, or clock alias.
    }
    bool again=false;
    if(!pure_wait_native_static(cls.c_str(),name.c_str(),desc.c_str(),&again)){if(again){if(retry)*retry=true;r.kind=PureWaitInvoke::Retry;}return r;}
    r.kind=k;return r;
}
static bool pure_wait_ldc(const Class& owner,int cp,bool wide,int64_t& v) {
    if(cp<=0||size_t(cp)>=owner.cp.size())return false;
    const auto& e=owner.cp[cp];
    if(wide){if(e.tag!=5)return false;v=e.l;return true;}
    if(e.tag!=3)return false;v=e.a;return true;
}
static CooperativePollPattern pure_wait_resolve(const Frame& fr,bool* retry) {
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    std::vector<PureWaitHandler> hs;
    for(const auto& h:fr.method->handlers){PureWaitHandler x;x.start=h.start;x.end=h.end;x.pc=h.pc;hs.push_back(x);}
    bool again=false;
    const auto r=prove_pure_wait(fr.method->code,fr.op_pc,(fr.method->flags&0x0008)!=0,hs,
        [&](int cp,bool){return pure_wait_field(owner,cp,&again);},
        [&](int cp){return pure_wait_invoke(owner,cp,&again);},
        [&](int cp,bool wide,int64_t& v){return pure_wait_ldc(owner,cp,wide,v);});
    if(!r.valid()){if(again&&retry)*retry=true;return {};}
    if(r.kind<12||r.kind>18||r.calls)return {};
    CooperativePollPattern v;v.kind=r.kind;v.begin=r.begin;v.end=r.end;v.ready=r.end;v.clock=fr.op_pc;
    return v;
}
// Concrete check used before every kind 12..18 nap: does the original loop
// exit for ANY clock value in [now, now+window_ms]? 1 = would exit (or cannot
// tell) -> do not nap. Reads only; a null local receiver or zero field divisor
// returns "cannot tell", so the game later throws exactly as before.
static bool pure_wait_would_exit(const Frame& fr,const CooperativePollPattern& v,int64_t now,int64_t window_ms) {
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    std::vector<PureWaitVal> st;
    for(const auto& x:fr.stack){PureWaitVal y;y.is_long=x.is_long;y.v=x.is_long?x.l:(x.ref?x.ref:x.i);st.push_back(y);}
    auto local=[&](int idx,char type,PureWaitVal& out){
        if(idx<0||size_t(idx)>=fr.locals.size())return false;const auto& x=fr.locals[size_t(idx)];
        if(type=='J'){if(!x.is_long)return false;out.v=x.l;out.is_long=true;return true;}
        if(x.is_long)return false;out.is_long=false;out.v=type=='L'?x.ref:x.i;return true;};
    auto field_value=[&](const Value& x,char type,PureWaitVal& out){
        if(type=='J'){if(!x.is_long)return false;out.v=x.l;out.is_long=true;return true;}
        if(x.is_long)return false;out.is_long=false;out.v=type=='L'?x.ref:x.i;return true;};
    auto resolve=[&](int cp,bool stat,const Field*& f,char& type){
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9)return false;
        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc)||desc.empty())return false;
        const auto loaded=VMS_CL(g_class_index).find(cls);if(loaded==VMS_CL(g_class_index).end())return false;
        f=find_field(loaded->second,name,desc);if(!f||f->is_static!=stat||(f->flags&0x0040)||f->owner<0||f->slot<0)return false;
        type=desc[0]=='J'?'J':(desc[0]=='L'||desc[0]=='[')?'L':(desc[0]=='F'||desc[0]=='D')?'?':'I';return type!='?';};
    auto gets=[&](int cp,PureWaitVal& out){const Field* f=nullptr;char type=0;if(!resolve(cp,true,f,type))return false;
        const auto& cls=VMS_CL(g_classes)[f->owner];if(cls.init_state!=2||size_t(f->slot)>=cls.statics.size())return false;
        return field_value(cls.statics[size_t(f->slot)],type,out);};
    auto getf=[&](int32_t ref,int cp,PureWaitVal& out){const Field* f=nullptr;char type=0;if(!resolve(cp,false,f,type))return false;
        if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;const auto& obj=VMS_HEAP(g_heap)[size_t(ref)];
        if(!class_assignable(obj.cls,f->owner)||size_t(f->slot)>=obj.fields.size())return false;
        return field_value(obj.fields[size_t(f->slot)],type,out);};
    auto inv=[&](int cp){return pure_wait_invoke(owner,cp,nullptr);};
    auto ldc=[&](int cp,bool wide,int64_t& x){return pure_wait_ldc(owner,cp,wide,x);};
    for(int64_t t=now;t<=now+window_ms;++t)
        if(pure_wait_eval(fr.method->code,v.begin,v.end,v.clock,st,t,local,gets,getf,inv,ldc)!=0)return true;
    return false;
}
static CooperativePollPattern cooperative_poll_resolve(const Frame& fr,bool* retry=nullptr) {
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    auto call=[&](int cp,int kind) {
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return false;
        std::string cls,name,desc;
        if(!pacing_resolve_member(owner,cp,cls,name,desc))return false;
        if(kind==0)return cls=="java/lang/System"&&name=="currentTimeMillis"&&desc=="()J";
        if(kind==1)return pure_wait_yield_identity(owner,cp,retry);
        if(kind==2)return cls=="java/lang/Thread"&&name=="sleep"&&desc=="(J)V";
        if(kind==4) {
            if(cls!="java/lang/Thread"||name!="currentThread"||desc!="()Ljava/lang/Thread;")return false;
            const auto loaded=VMS_CL(g_class_index).find(cls);
            if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2) {
                if(retry)*retry=true;return false;
            }
            const auto* m=find_method(loaded->second,name,desc,false);
            return m&&m->native&&(m->flags&0x0028)==0x0008;
        }
        return cls=="java/lang/Math"&&name=="min"&&desc=="(JJ)J";
    };
    auto v=recognize_cooperative_poll(fr.method->code,fr.op_pc,call,
        [&](int cp)->int64_t{return cp>0&&size_t(cp)<owner.cp.size()&&owner.cp[cp].tag==5?owner.cp[cp].l:0;},
        [&](int pc){return jvm_op_length(fr.method->code,pc);},
        [&](int pc){for(const auto& h:fr.method->handlers)if(h.pc==pc)return true;return false;});
    if(!v.valid())return pure_wait_resolve(fr,retry);
    if(cooperative_poll_kind_frame_capable(v.kind)) {
        // Derive this only from the successful certificate, not failed shape
        // probes elsewhere in the method. New trampoline proofs are idle-only.
        for(int pc=v.begin;pc<v.end;) {
            const int len=jvm_op_length(fr.method->code,size_t(pc));if(len<=0)return {};
            if(fr.method->code[size_t(pc)]==0xb8&&pc+2<v.end) {
                const int cp=(int(fr.method->code[size_t(pc+1)])<<8)|fr.method->code[size_t(pc+2)];
                bool trampoline=false;
                if(pure_wait_yield_identity(owner,cp,nullptr,&trampoline)&&trampoline)return pure_wait_resolve(fr,retry);
            }
            pc+=len;
        }
    }
    if(v.kind==7||v.kind==10||v.kind==11||v.kind==23||(v.kind==8&&v.cached_local<0)) {
        // For these certificates, both the clock and yield calls
        // must already resolve to the original nonthrowing native methods;
        // never initialize a class or execute a Java override speculatively.
        const char* calls[][3]={{"java/lang/Thread","yield","()V"},{"java/lang/System","currentTimeMillis","()J"}};
        for(const auto& entry:calls) {
            const auto loaded=VMS_CL(g_class_index).find(entry[0]);
            if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2) {
                if(retry)*retry=true;return {};
            }
            const auto* m=find_method(loaded->second,entry[1],entry[2],false);
            if(!m||!m->native||(m->flags&0x0028)!=0x0008)return {};
        }
        if(v.kind==10&&(v.anchor_local+1>=fr.method->max_locals||v.period_local>=fr.method->max_locals))return {};
    }
    if(v.kind==8) {
        const auto loaded=VMS_CL(g_class_index).find("java/lang/Thread");
        if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2) {
            if(retry)*retry=true;return {};
        }
        const auto* yield=find_method(loaded->second,"yield","()V",false);
        if(!yield||!yield->native||(yield->flags&0x0028)!=0x0008)return {};
        if(v.cached_local>=0&&v.cached_local+1>=fr.method->max_locals)return {};
    }
    if(v.kind>=6)for(const auto& h:fr.method->handlers)
        if(std::max(v.begin,h.start)<std::min(v.end,h.end)) {
            // A fully enclosing try keeps every original instruction and
            // handler edge. Partial protected waits remain unproved.
            if((v.kind!=7&&v.kind!=10&&v.kind!=11)||h.start>v.begin||h.end<v.end)return {};
        }
    if(v.kind==1) {
        const auto loaded=VMS_CL(g_class_index).find("java/lang/Math");
        if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state<2) {
            // The first original min call may still need to initialize Math.
            // Do not initialize it speculatively or permanently reject the
            // already-valid shape merely because its dependency is not ready.
            if(retry)*retry=true;return {};
        }
        if(VMS_CL(g_classes)[loaded->second].init_state!=2)return {};
        const auto* m=find_method(loaded->second,"min","(JJ)J",false);
        static const uint8_t exact[]={30,32,148,156,0,7,30,167,0,4,32,173};
        if(!m||m->native||(m->flags&0x0528)!=0x0008||!m->handlers.empty()||
           m->code.size()!=sizeof(exact)||!std::equal(m->code.begin(),m->code.end(),exact))return {};
    }
    auto field=[&](int cp,bool stat,int type,int& decl,int& index) {
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9)return false;
        std::string cls,name,desc;
        if(!pacing_resolve_member(owner,cp,cls,name,desc))return false;
        if(type==2?desc!="Ljava/lang/Thread;":type==1?desc!="J":
           (desc!="I"&&desc!="B"&&desc!="S"&&desc!="C"&&desc!="Z"))return false;
        const auto loaded=VMS_CL(g_class_index).find(cls);
        if(loaded==VMS_CL(g_class_index).end()){if(retry)*retry=true;return false;}
        const auto* f=find_field(loaded->second,name,desc);
        if(!f||f->is_static!=stat||(f->flags&0x0040)||f->owner<0||f->slot<0)return false;
        decl=f->owner;
        const auto& fields=VMS_CL(g_classes)[decl].fields;
        for(size_t i=0;i<fields.size();++i)if(&fields[i]==f){index=int(i);return true;}
        return false;
    };
    if(v.anchor_cp>=0&&!field(v.anchor_cp,v.kind==6||v.kind==11,true,v.anchor_owner,v.anchor_field))return {};
    if(v.elapsed_cp>=0){
        if(!field(v.elapsed_cp,false,true,v.elapsed_owner,v.elapsed_field))return {};
        const auto& a=VMS_CL(g_classes)[v.anchor_owner].fields[v.anchor_field];
        const auto& e=VMS_CL(g_classes)[v.elapsed_owner].fields[v.elapsed_field];
        if(a.owner==e.owner&&a.slot==e.slot)return {};
    }
    if(v.period_cp>=0&&!field(v.period_cp,true,false,v.period_owner,v.period_field))return {};
    if(v.thread_cp>=0&&!field(v.thread_cp,true,2,v.thread_owner,v.thread_field))return {};
    return v;
}

// An audio/request worker can remain Runnable while doing nothing except
// testing flags and yielding. Inspect its NEXT saved pc, never its stale
// op_pc. Follow only the currently selected read-only path back to that pc;
// any request, work, unknown instruction, volatile read or lock refuses it.
// This reads metadata/values only: no class initialization, Java execution,
// queue removal, frame mutation, or synthetic blocked-thread state.
static bool cooperative_poll_idle_peer(const JavaThreadContext& peer) {
    if(peer.state!=ThreadState::Runnable||peer.executing||peer.interrupt_exception||peer.frames.empty())return false;
    if(peer.ref>0&&thread_interrupted(peer.ref))return false;
    for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&peer&&m.second.depth>0)return false;
    const auto& fr=peer.frames.back();
    if(!fr.method||fr.method->native||!fr.entry_checked||!fr.stack.empty()||fr.init_super_pending)return false;
    const auto& code=fr.method->code;const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    const int start=fr.pc,n=int(code.size());int pc=start,sp=0,reads=0;int32_t stack[2]={};bool yielded=false;
    for(int steps=0;steps<32;++steps) {
        if(steps&&pc==start)return yielded&&reads>0&&sp==0;
        if(pc<0||pc>=n)return false;
        const int op=code[pc];
        if(op==178) {
            if(pc+2>=n||sp==2)return false;
            const int cp=(int(code[pc+1])<<8)|code[pc+2];
            const auto* field=pacing_loaded_static_integral(owner,cp);
            if(!field||VMS_CL(g_classes)[field->owner].init_state!=2)return false;
            stack[sp++]=VMS_CL(g_classes)[field->owner].statics[field->slot].i;
            ++reads;pc+=3;
        } else if(op>=153&&op<=158) {
            if(pc+2>=n||sp!=1)return false;const int32_t v=stack[--sp];
            const bool take=op==153?v==0:op==154?v!=0:op==155?v<0:op==156?v>=0:op==157?v>0:v<=0;
            pc=take?pc+int16_t((int(code[pc+1])<<8)|code[pc+2]):pc+3;
        } else if(op==167) {
            if(pc+2>=n||sp)return false;pc+=int16_t((int(code[pc+1])<<8)|code[pc+2]);
        } else if(op==184) {
            if(pc+2>=n||sp)return false;const int cp=(int(code[pc+1])<<8)|code[pc+2];
            if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return false;
            std::string cls,name,desc;
            if(!pacing_resolve_member(owner,cp,cls,name,desc)||cls!="java/lang/Thread"||name!="yield"||desc!="()V")return false;
            const auto loaded=VMS_CL(g_class_index).find(cls);
            if(loaded==VMS_CL(g_class_index).end()||VMS_CL(g_classes)[loaded->second].init_state!=2)return false;
            const auto* method=find_method(loaded->second,name,desc,false);
            if(!method||!method->native||(method->flags&0x0028)!=0x0008)return false;
            yielded=true;pc+=3;
        } else return false;
    }
    return false;
}

// Diagnostics only (not VM state; never serialized).
namespace p125pw { static uint64_t naps=0,early_wakes=0,by_kind[32]={},quiet_fail[8]={},spin_naps=0,spin_refused=0,spin_unproved=0; }
static_assert(!cooperative_poll_kind_frame_capable(12)&&!cooperative_poll_kind_frame_capable(18)&&
              !cooperative_poll_kind_frame_capable(19)&&!cooperative_poll_kind_frame_capable(22),"new kinds never frame-pace");
// 0.2.125 review item 2: the relaxed quiet test for kinds 12..22 only. A peer
// in a TIMED sleep/wait counts as idle when the nap ends strictly before its
// wake time; `bound_us` receives the time left until the earliest such wake.
// An indefinite Object.wait has no timer wake and only the VM owner can
// notify/interrupt it. The existing post-nap recheck observes those transitions.
// Joins, monitor blocks, working runnable peers and interrupts still refuse.
static bool pure_wait_peer_ok(const JavaThreadContext& peer,int64_t& bound_us) {
    if(cooperative_poll_idle_peer(peer))return true;
    if(peer.state!=ThreadState::Sleeping&&peer.state!=ThreadState::Waiting)return false;
    if(peer.executing||peer.interrupt_exception||(peer.ref>0&&thread_interrupted(peer.ref)))return false;
    if(peer.state==ThreadState::Waiting&&peer.wake==0&&peer.wake_us==0)return true;
    int64_t left=-1;
    if(peer.wake_us>0) {
        const int64_t now=paint_clock_us();
        if(now<0||peer.wake_us<=now)return false;
        left=peer.wake_us-now;
    } else if(peer.wake>0) {
        const int64_t now=monotonic_ms();
        if(now<0||peer.wake<=now)return false;
        // Keep the earliest possible ms-granularity wake. Long Java
        // timeouts can already have saturated the absolute deadline.
        const int64_t ms=peer.wake-now-1;
        left=ms>INT64_MAX/1000?INT64_MAX:ms*1000;
    }
    if(left<=0)return false;
    bound_us=std::min(bound_us,left);return true;
}
struct SharedPollPeers {
    const Method* method=nullptr;
    int yield_pc=-1;
    bool matched=false;

    bool accepts(const JavaThreadContext& peer) const {
        if(peer.state!=ThreadState::Runnable||peer.executing||peer.ref<=0||peer.frames.empty()||
           peer.interrupt_exception||peer.unhandled||peer.service_repaints_deferred||
           peer.owned_clock_wait.origin||peer.cached_elapsed.active||thread_interrupted(peer.ref))return false;
        const auto& fr=peer.frames.back();
        // The real native yield already ran. Its next opcode is the pure
        // backedge to the same two static fields and the same deadline.
        return fr.method==method&&fr.op_pc==yield_pc&&fr.pc==yield_pc+3&&fr.stack.empty()&&
            fr.entry_checked&&fr.init_class<0&&!fr.init_super_pending&&!fr.sync_acquired&&!fr.cooperative_poll.frame_paced;
    }
};

static bool pure_wait_quiet(JavaThreadContext& ctx,bool worker,int64_t& bound_us,int canvas_monitor=0,
                            SharedPollPeers* shared=nullptr,bool allow_unowned_canvas=false) {
    bound_us=INT64_MAX;
    auto no=[](int why){++p125pw::quiet_fail[why];return false;};
    if(r4::state.active||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed))return no(0);
    if(VMS_RS(g_current)<=0||VMS_RS(g_current)!=VMS_RS(g_shown))return no(1);
    if(!ctx.owned_draws&&!allow_unowned_canvas)return no(2);
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60
    // A new locked wait must never fence or flush the audio worker.
    if(canvas_monitor && p7audio::g_enabled && !p7audio::fast_ends_ok())return no(3);
#endif
    if(VMS_EXEC(g_game_clock).paused||ctx.interrupt_exception||
       (ctx.ref>0&&thread_interrupted(ctx.ref))||p7_pending_ends())return no(3);
    if(worker&&(VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||!VMS_EXEC(g_serial_calls).empty()))return no(4);
    for(const auto& peer:VMS_EXEC(g_threads)) {
        if(&peer==&ctx||peer.state==ThreadState::Terminated)continue;
        if(shared&&(peer.unhandled||peer.service_repaints_deferred))return no(5);
        if(pure_wait_peer_ok(peer,bound_us))continue;
        if(!shared||!shared->accepts(peer))return no(5);
        shared->matched=true;
    }
    const auto& main=VMS_EXEC(g_main_thread);
    if(&main!=&ctx&&!main.frames.empty()&&main.state!=ThreadState::Terminated&&!pure_wait_peer_ok(main,bound_us))return no(6);
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60
    for(const auto& m:VMS_EXEC(g_monitors)) {
        const auto& lock=m.second;
        if(shared&&shared->matched&&lock.owner&&lock.depth>0)return no(7);
        if(lock.owner==&ctx && lock.depth>0 &&
           (!canvas_monitor || m.first!=canvas_monitor || lock.depth!=1 || !lock.waiters.empty()))
            return no(7);
    }
#else
    for(const auto& m:VMS_EXEC(g_monitors)) {
        const auto& lock=m.second;
        if(lock.depth>0&&(lock.owner==&ctx||(shared&&shared->matched&&lock.owner)))return no(7);
    }
#endif
    return true;
}
// Sleep `nap_us` in short pieces; stop at once if anything that quiet()
// depends on changes (notify/interrupt/a thread became runnable/a timed
// sleeper got close/host events). Returns the microseconds actually slept.
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60 || J2ME_OPT_GUARDED_CLOCK_YIELD60 || J2ME_OPT_ELAPSED_YIELD60 || \
    J2ME_OPT_ARRAY_PERIOD_POLL60 || J2ME_OPT_TIGHT_FIELD_CLOCK60
template<bool absolute=false>
#endif
static int64_t pure_wait_sleep(JavaThreadContext& ctx,bool worker,int64_t nap_us,
                               int canvas_monitor=0,bool allow_unowned_canvas=false) {
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60 || J2ME_OPT_GUARDED_CLOCK_YIELD60 || J2ME_OPT_ELAPSED_YIELD60 || \
    J2ME_OPT_ARRAY_PERIOD_POLL60 || J2ME_OPT_TIGHT_FIELD_CLOCK60
    const int64_t start=paint_clock_us(),end=absolute ? nap_us : start+nap_us;
    if(absolute && start>=end)return 0;
#else
    const int64_t start=paint_clock_us(),end=start+nap_us;
#endif
    const auto runnable_before=[&]{int n=0;for(const auto& t:VMS_EXEC(g_threads))n+=t.state==ThreadState::Runnable;return n;}();
    for(;;) {
        const int64_t now=paint_clock_us();if(now>=end)break;
        const int64_t piece=std::min<int64_t>(100,end-now);
        {RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
         P7_SCOPE(Idle);std::this_thread::sleep_for(std::chrono::microseconds(piece));}
        int64_t bound=0;int runnable=0;for(const auto& t:VMS_EXEC(g_threads))runnable+=t.state==ThreadState::Runnable;
        if(runnable!=runnable_before||
           !pure_wait_quiet(ctx,worker,bound,canvas_monitor,nullptr,allow_unowned_canvas)||
           bound<=end-paint_clock_us()){++p125pw::early_wakes;break;}
    }
    return paint_clock_us()-start;
}
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60
#include "canvas_deadline_idle.inc"
#endif
static bool p125_spin_quiet(JavaThreadContext& ctx,bool worker,int64_t& bound_us);
static int64_t pure_wait_spin_sleep(JavaThreadContext& ctx,bool worker,int64_t nap_us) {
    const int64_t start=paint_clock_us(),end=start+nap_us;
    int runnable_before=0;for(const auto& t:VMS_EXEC(g_threads))runnable_before+=t.state==ThreadState::Runnable;
    for(;;) {
        const int64_t now=paint_clock_us();if(now>=end)break;
        const int64_t piece=std::min<int64_t>(100,end-now);
        {RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
         P7_SCOPE(Idle);std::this_thread::sleep_for(std::chrono::microseconds(piece));}
        int64_t bound=0;int runnable=0;for(const auto& t:VMS_EXEC(g_threads))runnable+=t.state==ThreadState::Runnable;
        if(runnable!=runnable_before||!p125_spin_quiet(ctx,worker,bound)||bound<=end-paint_clock_us()){++p125pw::early_wakes;break;}
    }
    return paint_clock_us()-start;
}
static void pure_wait_clock_nap(Frame& fr,int64_t& now,CooperativePollPattern& v,CooperativePollObservation& obs,
        JavaThreadContext& ctx,bool worker,int64_t slice_deadline_ms) {
    auto budget_room=[&]() {
        if(worker) {
            const int64_t us=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
            if(slice_deadline_ms<=us/1000+2||(host>0&&host-us<=2000))return false;
        }
        return true;
    };
    const auto& clock=VMS_EXEC(g_game_clock);
    int64_t bound=0;
    if(!pure_wait_quiet(ctx,worker,bound)){p123_poll_reject(kPollNotQuiet);obs.reset();return;}
    if(!budget_room()){p123_poll_reject(kPollNoBudget);obs.reset();return;}
    if(!std::isfinite(clock.scale)||clock.scale<=0){p123_poll_reject(kPollClock);obs.reset();return;}
    ++VMS_EXEC(g_poll_gate_reads);
    // Multiple clock calls can belong to one proven pure loop. Warm up the
    // region, not alternating call sites; every nap still evaluates the
    // original loop from this call's actual stack and current field values.
    const bool same=obs.site==v.begin&&obs.region_end==v.end&&obs.canvas==VMS_RS(g_current)&&obs.cap==VMS_EXEC(g_speed_cap)&&
        obs.draws==ctx.owned_draws&&obs.epoch==clock.real_us&&obs.scale==clock.scale&&now>=obs.last_ms;
    if(!same) {
        obs.reset();obs.site=v.begin;obs.region_end=v.end;obs.canvas=VMS_RS(g_current);obs.cap=VMS_EXEC(g_speed_cap);
        obs.draws=ctx.owned_draws;obs.epoch=clock.real_us;obs.scale=clock.scale;
    }
    obs.last_ms=now;if(obs.reads<4)++obs.reads;if(obs.reads<4){p123_poll_reject(kPollWarmup);return;}
    if(cooperative_poll_nap_backoff(v,paint_clock_us())){p123_poll_reject(kPollNapFused);obs.reset();return;}
    // Nap length: at most 500us, and strictly before the earliest timed peer wake.
    auto nap_len=[&](int64_t b){int64_t n=500;if(b!=INT64_MAX)n=std::min<int64_t>(n,b-1000);return n>=50?n:int64_t(0);};
    // The Java loop must provably stay inside for the whole nap plus the same
    // 5ms + learned-overrun awake tail as kinds 6..11, at every integer ms.
    auto window=[&](int64_t n){return int64_t(std::ceil((double(n)+5000.0+double(v.overrun_ewma_us))*clock.scale/1000.0))+1;};
    int64_t n=nap_len(bound);
    if(!n){p123_poll_reject(kPollTail);return;}
    if(pure_wait_would_exit(fr,v,now,window(n))){p123_poll_reject(kPollTail);return;}
    audio_pump();now=game_current_ms();
    if(!pure_wait_quiet(ctx,worker,bound)||!budget_room()||clock.real_us!=obs.epoch||clock.scale!=obs.scale||
       ctx.owned_draws!=obs.draws||VMS_RS(g_current)!=obs.canvas||VMS_EXEC(g_speed_cap)!=obs.cap||now<obs.last_ms){p123_poll_reject(kPollRecheck);obs.reset();return;}
    n=nap_len(bound);
    if(!n||pure_wait_would_exit(fr,v,now,window(n))){p123_poll_reject(kPollTail);return;}
    const int64_t before=paint_clock_us();
    pure_wait_sleep(ctx,worker,n);
    const int64_t after=paint_clock_us();
    if(after>=before&&before>=0)VMS_EXEC(g_poll_wait_us)+=after-before;
    ++VMS_EXEC(g_poll_waits);++p125pw::naps;++p125pw::by_kind[v.kind];
    if(cooperative_poll_nap_feedback(v,before,after,n,paint_clock_us())){p123_poll_reject(kPollFuseTrip);obs.reset();}
    now=game_current_ms();obs.last_ms=now;
}
// ---------------------------------------------------------------------------
// 0.2.125 C4/C5: read-only flag / yield / isShown spins (kinds 19..22).
// Proof: pure_spin_eval() on the frame's CURRENT values (see the header). Only
// idle naps, never frame_mode, never a Java write, never a deadline change.
// Hooks: Thread.yield (C4b/C4c/C5 with yield) and the interpreter's existing
// 1024-op slice checkpoint (no-yield spins); both require 4 consecutive
// observations at the same site before the first nap.
struct P125SpinObs { const Method* method=nullptr; int pc=-1; size_t depth=0; int seen=0; };
static std::unordered_map<const JavaThreadContext*,P125SpinObs> g_p125_spin_obs;
static std::set<std::pair<const Method*,int>> g_p125_c5_logged;
static int p125_spin_prove(const Frame& fr,int start,int target) {
    if(!fr.method||fr.method->native)return 0;
    const auto& owner=VMS_CL(g_classes)[fr.method->class_id];
    // The first instruction is unavoidable. A flag-spin proof only permits
    // Thread.yield()V as an invokestatic; clock/sleep/other calls always fail.
    // Reject those entries from immutable CP strings before allocating a copy
    // of the operand stack or member names. This is not a cached dynamic result:
    // allowed entries still recheck native identity, fields and branches below.
    const auto& code=fr.method->code;
    if(start>=0&&size_t(start)<code.size()&&code[size_t(start)]==184){
        const int cp=pure_wait_detail::u2(code,start);
        auto tag=[&](int i,int kind){return i>0&&size_t(i)<owner.cp.size()&&owner.cp[size_t(i)].tag==kind;};
        if(!tag(cp,10))return 0;
        const auto& ref=owner.cp[size_t(cp)];
        if(!tag(ref.a,7)||!tag(ref.b,12))return 0;
        const auto& nt=owner.cp[size_t(ref.b)];const int cls=owner.cp[size_t(ref.a)].a;
        if(!tag(cls,1)||!tag(nt.a,1)||!tag(nt.b,1))return 0;
        if(owner.cp[size_t(cls)].utf!="java/lang/Thread"||owner.cp[size_t(nt.a)].utf!="yield"||
           owner.cp[size_t(nt.b)].utf!="()V")return 0;
    }
    std::vector<PureWaitVal> st;
    for(const auto& x:fr.stack){PureWaitVal y;y.is_long=x.is_long;y.v=x.is_long?x.l:(x.ref?x.ref:x.i);st.push_back(y);}
    auto local=[&](int idx,char type,PureWaitVal& out){
        if(idx<0||size_t(idx)>=fr.locals.size())return false;const auto& x=fr.locals[size_t(idx)];
        if(type=='J'){if(!x.is_long)return false;out.v=x.l;out.is_long=true;return true;}
        if(x.is_long)return false;out.is_long=false;out.v=type=='L'?x.ref:x.i;return true;};
    auto resolve=[&](int cp,bool stat,const Field*& f,char& type){
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9)return false;
        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc)||desc.empty())return false;
        const auto loaded=VMS_CL(g_class_index).find(cls);if(loaded==VMS_CL(g_class_index).end())return false;
        f=find_field(loaded->second,name,desc);if(!f||f->is_static!=stat||(f->flags&0x0040)||f->owner<0||f->slot<0)return false;
        type=desc[0]=='J'?'J':(desc[0]=='L'||desc[0]=='[')?'L':(desc[0]=='F'||desc[0]=='D')?'?':'I';return type!='?';};
    auto value=[&](const Value& x,char type,PureWaitVal& out){
        if(type=='J'){if(!x.is_long)return false;out.v=x.l;out.is_long=true;return true;}
        if(x.is_long)return false;out.is_long=false;out.v=type=='L'?x.ref:x.i;return true;};
    auto gets=[&](int cp,PureWaitVal& out){const Field* f=nullptr;char type=0;if(!resolve(cp,true,f,type))return false;
        const auto& cls=VMS_CL(g_classes)[f->owner];if(cls.init_state!=2||size_t(f->slot)>=cls.statics.size())return false;
        return value(cls.statics[size_t(f->slot)],type,out);};
    auto getf=[&](int32_t ref,int cp,PureWaitVal& out){const Field* f=nullptr;char type=0;if(!resolve(cp,false,f,type))return false;
        if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;const auto& obj=VMS_HEAP(g_heap)[size_t(ref)];
        if(!class_assignable(obj.cls,f->owner)||size_t(f->slot)>=obj.fields.size())return false;
        return value(obj.fields[size_t(f->slot)],type,out);};
    auto call=[&](int op,int cp,std::vector<PureWaitVal>& s)->int{
        if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=10)return 0;
        std::string cls,name,desc;if(!pacing_resolve_member(owner,cp,cls,name,desc))return 0;
        if(op==184){
            if(cls!="java/lang/Thread"||name!="yield"||desc!="()V")return 0;
            return pure_wait_native_static("java/lang/Thread","yield","()V",nullptr)?1:0;}
        const bool shown=name=="isShown"&&desc=="()Z",current=name=="getCurrent"&&desc=="()Ljavax/microedition/lcdui/Displayable;";
        if(!shown&&!current)return 0;
        if(s.empty())return 0;const int32_t recv=int32_t(s.back().v);
        if(recv<=0||size_t(recv)>=VMS_HEAP(g_heap).size())return 0;
        // The receiver's ACTUAL class must resolve to the host's native method
        // (an override in game code is Java and is never evaluated).
        const auto* m=find_method(VMS_HEAP(g_heap)[size_t(recv)].cls,name,desc,true);
        if(!m||!m->native)return 0;
        const std::string& decl=VMS_CL(g_classes)[m->class_id].name;
        if(shown&&decl!="javax/microedition/lcdui/Displayable")return 0;
        if(current&&decl!="javax/microedition/lcdui/Display")return 0;
        s.pop_back();PureWaitVal r;
        if(shown){r.v=VMS_RS(g_shown)==recv&&VMS_RS(g_shown)!=0&&!VMS_PLAT(g_host_paused)&&
            (VMS_EXEC(g_midlet_state)==MidletState::Active||VMS_EXEC(g_midlet_state)==MidletState::Empty||startup_ui_allowed(recv,false));s.push_back(r);return 2;}
        r.v=VMS_RS(g_current);s.push_back(r);return 3;};
    return pure_spin_eval(fr.method->code,start,target,st,local,gets,getf,call);
}
// quiet() for spins: as pure_wait_quiet, minus the drawing/visibility gates
// (a flag spin needs not be the drawing thread; a C5 spin waits FOR shown).
static bool p125_spin_quiet(JavaThreadContext& ctx,bool worker,int64_t& bound_us) {
    bound_us=INT64_MAX;
    if(r4::state.active||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed))return false;
    if(VMS_EXEC(g_game_clock).paused||ctx.interrupt_exception||(ctx.ref>0&&thread_interrupted(ctx.ref))||p7_pending_ends())return false;
    if(worker&&(VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||!VMS_EXEC(g_serial_calls).empty()))return false;
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&ctx&&peer.state!=ThreadState::Terminated&&!pure_wait_peer_ok(peer,bound_us))return false;
    const auto& main=VMS_EXEC(g_main_thread);
    if(&main!=&ctx&&!main.frames.empty()&&main.state!=ThreadState::Terminated&&!pure_wait_peer_ok(main,bound_us))return false;
    for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&ctx&&m.second.depth>0)return false;
    return true;
}
// Observe one spin site; nap up to `max_us` when proven, quiet and warmed up.
// The nap ends early on any change quiet() depends on. Returns true if napped.
static bool p125_spin_site(JavaThreadContext& ctx,const Frame& fr,size_t depth,int start,int target,bool worker,int64_t max_us,bool key_pc=true) {
    auto& o=g_p125_spin_obs[&ctx];
    const int key=key_pc?target:-1;
    if(o.method!=fr.method||o.pc!=key||o.depth!=depth){o.method=fr.method;o.pc=key;o.depth=depth;o.seen=0;}
    if(++o.seen<4)return false;
    int64_t bound=0;
    if(!p125_spin_quiet(ctx,worker,bound)){++p125pw::spin_refused;return false;}
    const int kind=p125_spin_prove(fr,start,target);
    if(!kind){o.seen=0;++p125pw::spin_unproved;return false;}
    if(kind==kSpinShown&&g_p125_c5_logged.insert({fr.method,target}).second)
        log_line("C5SPIN method="+VMS_CL(g_classes)[fr.method->class_id].name+"."+fr.method->name+" pc="+std::to_string(target)+
                 " current="+std::to_string(VMS_RS(g_current))+" shown="+std::to_string(VMS_RS(g_shown))+
                 " this="+std::to_string(fr.locals.empty()?0:fr.locals[0].ref));
    int64_t n=std::min<int64_t>(max_us,bound==INT64_MAX?max_us:bound-1000);
    if(n<50)return false;
    const int64_t before=paint_clock_us();
    pure_wait_spin_sleep(ctx,worker,n);
    const int64_t after=paint_clock_us();
    if(after>=before&&before>=0)VMS_EXEC(g_poll_wait_us)+=after-before;
    ++VMS_EXEC(g_poll_waits);++p125pw::spin_naps;++p125pw::by_kind[kind];
    return true;
}
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60 && J2ME_OPT_CANVAS_DEADLINE_WAIT60
static bool hidden_repaint_ack_before_yield(JavaThreadContext& ctx,const Frame& fr) {
    const auto& exec=VMS_EXEC(g_exec_ctx);
    if(!hidden_canvas_idle_mode()||VMS_EXEC(g_running_thread)!=&ctx||
       VMS_EXEC(g_active_stack)!=&ctx.frames||exec.g_run_depth!=1||exec.g_pump_depth!=1||
       !VMS_EXEC(g_can_suspend)||!exec.startup.inputs.empty()||VMS_EXEC(g_thrown)||
       ctx.state!=ThreadState::Runnable||ctx.ref<=0||ctx.unhandled||ctx.service_repaints_deferred||
       ctx.owned_clock_wait.origin||ctx.cached_elapsed.active||!fr.entry_checked||fr.init_class>=0||
       fr.sync_acquired||fr.sync_monitor||!fr.stack.empty()||fr.locals.empty()||fr.locals[0].is_long||
       fr.pc!=fr.op_pc+3||fr.op_pc<12)return false;
    const int ref=fr.locals[0].ref;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    if(ref<=0||ref==VMS_RS(g_shown)||size_t(ref)>=heap.size()||heap[ref].is_array||
       heap[ref].cls<0||size_t(heap[ref].cls)>=classes.size())return false;
    auto& ack=ctx.hidden_repaint_ack;
    if(ack.method!=fr.method||ack.epoch!=resver::g_epoch||ack.yield!=fr.op_pc||
       (ack.ack.slot<0&&ack.class_count!=classes.size())) {
        ack={};ack.method=fr.method;ack.epoch=resver::g_epoch;ack.yield=fr.op_pc;ack.class_count=classes.size();
        const auto& m=*fr.method;
        const HiddenCanvasLoopCode code{m.code};const int y=fr.op_pc,b=y-12,end=y+10;
        // this.ack=0; this.repaint(); goto read; yield(); read: if (this.ack==0) goto yield.
        if(m.name!="run"||m.desc!="()V"||(m.flags&0x0028)||
           !code.matches(b,{42,3,181,-1,-1,42,182,-1,-1,167,-1,-1,184,-1,-1,42,180,-1,-1,153,-1,-1})||
           size_t(end)>=m.code.size()||code.branch(y-3)!=y+3||code.branch(y+7)!=y||
           code.member(y-10)!=code.member(y+4))return false;
        const auto& owner=classes[m.class_id];
        const auto canvas=VMS_CL(g_class_index).find("javax/microedition/lcdui/Canvas");
        if(canvas==VMS_CL(g_class_index).end()||!class_assignable(m.class_id,canvas->second)||
           !worker_idle_member_is(owner,code.member(y-6),10,"javax/microedition/lcdui/Canvas","repaint","()V"))return false;
        bool wrapped=false;
        if(!pure_wait_yield_identity(owner,code.member(y),nullptr,&wrapped)||wrapped)return false;
        for(const auto& h:m.handlers)
            if((h.pc>=b&&h.pc<end)||(h.start<end&&h.end>b&&(h.start>b||h.end<end)))return false;
        ack.ack=hidden_canvas_field(owner,code.member(y+4),m.class_id,"I");
    }
    if(ack.ack.slot<0)return false;
    const auto* value=hidden_canvas_live_field(ref,ack.ack);
    if(!value||value->is_long||value->ref||value->i||
       thread_field(ctx.ref,"target","Ljava/lang/Runnable;").ref!=ref)return false;
    const auto* repaint=find_method(heap[ref].cls,"repaint","()V",true);
    if(!repaint||!repaint->native||(repaint->flags&0x0028)||
       classes[repaint->class_id].name!="javax/microedition/lcdui/Canvas")return false;
    const auto& monitors=VMS_EXEC(g_monitors);
    const auto lock=monitors.find(ref);
    if(lock==monitors.end()||lock->second.owner!=&ctx||lock->second.depth!=1||!lock->second.waiters.empty())return false;
    const int64_t before=paint_clock_us(),host=exec.native_poll_host_deadline_us;
    if(host<=before||host-before<=2000||cooperative_poll_nap_backoff(ack.fuse,before))return false;
    int64_t peer=0;
    if(!pure_wait_quiet(ctx,true,peer,ref,nullptr,true))return false;
    const int64_t now=paint_clock_us();
    if(now<before||host<=now||peer<=1000||now-before>=peer-1000)return false;
    const int64_t nap=std::min<int64_t>({500,host-now-2000,peer-1000-(now-before)});
    if(nap<50||now>INT64_MAX-nap||pure_wait_sleep<true>(ctx,true,now+nap,ref,true)<=0)return false;
    const int64_t after=paint_clock_us();
    ++VMS_EXEC(g_poll_waits);
    if(after>=now)VMS_EXEC(g_poll_wait_us)+=after-now;
    cooperative_poll_nap_feedback(ack.fuse,now,after,nap,after);
    return true;
}
#endif
// Thread.yield hook: the caller frame's op_pc is the yield site.
static void p125_spin_at_yield(JavaThreadContext& ctx,bool worker) {
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!stack||stack->empty())return;
    const Frame& fr=stack->back();
    if(!fr.method||fr.method->native||fr.pc!=fr.op_pc+3)return;
#if J2ME_OPT_HIDDEN_CANVAS_IDLE60 && J2ME_OPT_CANVAS_DEADLINE_WAIT60
    if(worker&&hidden_repaint_ack_before_yield(ctx,fr))return;
#endif
    p125_spin_site(ctx,fr,stack->size(),fr.pc,fr.op_pc,worker,500);
}
// Slice-checkpoint hook (every 1024 interpreted ops): a no-yield spin. The
// thread would have spun until `slice_deadline_ms` anyway; it naps instead
// (never past that deadline, never past a timed peer's wake).
static void p125_spin_at_checkpoint(JavaThreadContext& ctx,const std::vector<Frame>& stack,bool worker,int64_t slice_deadline_ms) {
    if(stack.empty())return;
    const Frame& fr=stack.back();
    if(!fr.method||fr.method->native||!fr.entry_checked)return;
    const int64_t left=slice_deadline_ms*1000-monotonic_ms()*1000-1000;
    if(left<100)return;
    p125_spin_site(ctx,fr,stack.size(),fr.pc,fr.pc,worker,std::min<int64_t>(left,4000),false);
}
#include "pure_cfg_runtime.inc"
// A Canvas may receive its first host paint before its Runnable owns a draw.
// For the thread-identity idle loop, require the shown Canvas itself to be
// both the anchor receiver and the active Thread target. No peer may be live.
static bool cooperative_poll_host_canvas(const Frame& fr,const CooperativePollPattern& v,
                                         const JavaThreadContext& ctx,bool worker) {
    if(v.kind!=8||v.cached_local<0||!worker||VMS_EXEC(g_speed_cap)!=60||
       !VMS_RS(g_present_frames)||!VMS_EXEC(g_can_suspend)||VMS_EXEC(g_run_depth)!=1||
       VMS_EXEC(g_running_thread)!=&ctx||VMS_EXEC(g_active_stack)!=&ctx.frames||
       ctx.frames.empty()||&ctx.frames.back()!=&fr||ctx.state!=ThreadState::Runnable||
       ctx.unhandled||ctx.service_repaints_deferred||VMS_EXEC(g_thrown)||
       VMS_EXEC(g_lifecycle_busy)||!VMS_EXEC(g_exec_ctx).startup.inputs.empty()||
       fr.init_class>=0||fr.init_super_pending||!fr.entry_checked||fr.sync_acquired||
       v.receiver<0||size_t(v.receiver)>=fr.locals.size()||fr.locals[v.receiver].is_long)return false;
    const int canvas=VMS_RS(g_current);
    const auto& receipt=VMS_DIAG(g_p1);
    if(!receipt.draw_id||receipt.draw_id!=receipt.present_draw_id||!(receipt.draw_canvas==resource_key_of(canvas)))return false;
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0||canvas!=VMS_RS(g_shown)||size_t(canvas)>=heap.size()||
       fr.locals[v.receiver].ref!=canvas||ctx.ref<=0||size_t(ctx.ref)>=heap.size()||
       thread_field(ctx.ref,"target","Ljava/lang/Runnable;").ref!=canvas)return false;
    const auto base=VMS_CL(g_class_index).find("javax/microedition/lcdui/Canvas");
    if(base==VMS_CL(g_class_index).end()||heap[canvas].is_array||heap[canvas].cls<0||
       !class_assignable(heap[canvas].cls,base->second))return false;
    for(const auto& peer:VMS_EXEC(g_threads))
        if(&peer!=&ctx&&peer.state!=ThreadState::Terminated)return false;
    const auto& main=VMS_EXEC(g_main_thread);
    return &main==&ctx||main.frames.empty()||main.state==ThreadState::Terminated;
}
static void cooperative_poll_clock(Frame& fr,int64_t& now,QuickSite& site,bool worker,int64_t slice_deadline_ms) {
    auto& obs=fr.cooperative_poll;
    auto& ctx=current_context();
    // The rollback clock can exit a wait without revisiting its first clock.
    // Cancel stale proof even at an otherwise-unrecognized secondary clock.
    if(ctx.owned_clock_wait.origin&&(!obs.frame_paced||ctx.owned_clock_wait.origin!=fr.method||
       !speed_owned_clock_pending_valid(ctx,ctx.owned_clock_wait,paint_clock_us()))) {
        ctx.owned_clock_wait.reset();ctx.frame_prep.woke(paint_clock_us());obs.reset();
    }
    if(site.cooperative_poll<0) {
        bool retry=false;const auto v=cooperative_poll_resolve(fr,&retry);site.cooperative_poll=retry?-1:0;
        if(!v.valid())p123_poll_reject(retry?kPollShapeRetry:kPollShape); // C6 diagnostics only
        if(v.valid()){fr.method->cooperative_polls.push_back(v);site.cooperative_poll=int(fr.method->cooperative_polls.size());}
    }
    if(site.cooperative_poll<=0){pure_cfg_clock(fr,now,site,worker,slice_deadline_ms);return;}
    auto& v=fr.method->cooperative_polls[size_t(site.cooperative_poll-1)];
    auto cancel_frame=[&]() {
        if(obs.frame_paced) {
            if(ctx.owned_clock_wait.origin==fr.method)ctx.owned_clock_wait.reset();
            ctx.frame_prep.woke(paint_clock_us());
        }
        obs.frame_paced=false;
    };
    const bool instance_frame=v.kind==1&&v.receiver>=0&&size_t(v.receiver)<fr.locals.size()&&
        !fr.locals[v.receiver].is_long&&fr.locals[v.receiver].ref==VMS_RS(g_current);
    const bool frame_mode=(v.kind==10||v.kind==11||instance_frame)&&speed_period_us();
    if(v.kind>=12&&v.kind<=18) {
        // Kinds 12..18 can never pace frames: frame_mode above stays exactly
        // the 0.2.124 expression and is false for them (asserted + tested).
        if(frame_mode){p123_poll_reject(kPollShape);fr.pure_poll.reset();return;}
        if(VMS_DIAG(g_p1_profile).active){p123_poll_reject(kPollP1Profile);fr.pure_poll.reset();return;}
        // The rollback/secondary clock in an accelerated wait may also have
        // a pure-loop certificate. It must neither reset the primary site's
        // warmup nor discard its earned clock receipt. That receipt already
        // owns pacing; idle fallback uses separate transient evidence.
        if(obs.frame_paced)return;
        // An explicit no-nap certificate for this same loop also covers its
        // secondary clocks. Frame pacing keeps its independent earned credit.
        for(const auto& peer:fr.method->cooperative_polls)
            if(peer.sleep_disabled&&peer.begin==v.begin&&peer.end==v.end)return;
        if(pure_cfg_legacy_guard(fr,v,site))pure_cfg_clock(fr,now,site,worker,slice_deadline_ms,&v);
        else pure_wait_clock_nap(fr,now,v,fr.pure_poll,ctx,worker,slice_deadline_ms);
        return;
    }
    // Optional idle naps keep their original fuse. Accelerated owned frames
    // use the already-established cap deadline, independently of that fuse.
    if(cooperative_poll_nap_backoff(v,paint_clock_us())&&!frame_mode){p123_poll_reject(kPollFuse);cancel_frame();obs.reset();return;}
    if(v.kind>=6&&VMS_DIAG(g_p1_profile).active){p123_poll_reject(kPollP1Profile);cancel_frame();obs.reset();return;}
    auto budget_room=[&]() {
        if(worker) {
            const int64_t us=paint_clock_us(),host=VMS_EXEC(g_exec_ctx).native_poll_host_deadline_us;
            if(slice_deadline_ms<=us/1000+2||(host>0&&host-us<=2000))return false;
        }
        return true;
    };
    const bool timed_peers=worker&&v.kind==7&&VMS_EXEC(g_speed_cap)==60;
    int64_t peer_room=INT64_MAX, quiet_started=0;
    auto quiet_peer=[&](const JavaThreadContext& peer) {
        if(timed_peers&&(peer.unhandled||peer.service_repaints_deferred))return false;
        if(cooperative_poll_idle_peer(peer))return true;
        // A Canvas SerialRun can pace its owned completed draw while a peer
        // sleeps. Every original Java yield still pumps workers and refreshes
        // their real timers; no timer, continuation or worker call is skipped.
        // Recheck peer quiescence on each original clock read.
        if(frame_mode&&v.kind==1&&!worker&&owned_clock_serial_context(ctx,fr.method)&&
           peer.state==ThreadState::Sleeping&&!peer.executing&&!peer.interrupt_exception&&
           !peer.unhandled&&!peer.service_repaints_deferred&&!peer.owned_clock_wait.active&&!peer.owned_clock_wait.origin&&
           !peer.cached_elapsed.active&&peer.ref>0&&!thread_interrupted(peer.ref)) {
            for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&peer&&m.second.depth>0)return false;
            return true;
        }
        if(timed_peers)return pure_wait_peer_ok(peer,peer_room);
        // The deadline-only kind7 never paces frames. An indefinite Java
        // Object.wait has no timer deadline and can only be released by the
        // VM owner. Keep the existing 500us nap/5ms tail and all interrupt
        // checks; timed waits, joins and blocked/runnable work still refuse.
        if(v.kind!=7||peer.state!=ThreadState::Waiting||peer.wake!=0||peer.wake_us!=0)return false;
        int64_t bound=INT64_MAX;return pure_wait_peer_ok(peer,bound);
    };
    auto quiet=[&]() {
        if(timed_peers){peer_room=INT64_MAX;quiet_started=paint_clock_us();}
        if(r4::state.active||VMS_RS(g_paint_depth)||VMS_PLAT(g_host_paused)||
           VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
           VMS_RS(g_current)<=0||VMS_RS(g_current)!=VMS_RS(g_shown)||
           (!ctx.owned_draws&&!cooperative_poll_host_canvas(fr,v,ctx,worker))||
           VMS_EXEC(g_game_clock).paused||ctx.interrupt_exception||
           (ctx.ref>0&&thread_interrupted(ctx.ref))||p7_pending_ends())return false;
        // A synchronous callSerially callback already owns run-to-completion.
        // Its pending repaint remains queued until its ORIGINAL branch exits.
        if(worker&&(VMS_RS(g_repaint)||VMS_RS(g_fb_dirty)||!VMS_EXEC(g_serial_calls).empty()))return false;
        for(const auto& peer:VMS_EXEC(g_threads))
            if(&peer!=&ctx&&peer.state!=ThreadState::Terminated&&!quiet_peer(peer))return false;
        const auto& main=VMS_EXEC(g_main_thread);
        if(&main!=&ctx&&!main.frames.empty()&&main.state!=ThreadState::Terminated&&!quiet_peer(main))return false;
        for(const auto& m:VMS_EXEC(g_monitors))if(m.second.owner==&ctx&&m.second.depth>0)return false;
        return true;
    };
    auto values=[&](int64_t& anchor,int64_t& period,int& receiver,uint32_t& generation) {
        period=v.period_ms;receiver=0;generation=0;
        if(v.cached_local>=0&&size_t(v.cached_local+1)>=fr.locals.size())return false;
        if(v.deadline_local>=0) {
            if(size_t(v.deadline_local)>=fr.locals.size()||!fr.locals[v.deadline_local].is_long||
               !cooperative_poll_deadline_window(fr.locals[v.deadline_local].l,now,anchor,period))return false;
        } else if(v.kind==6||v.kind==11) {
            const auto& cls=VMS_CL(g_classes)[v.anchor_owner];const auto& field=cls.fields[v.anchor_field];
            if(cls.init_state!=2||(field.flags&0x0040)||field.slot<0||size_t(field.slot)>=cls.statics.size()||
               !cls.statics[field.slot].is_long)return false;
            anchor=cls.statics[field.slot].l;
        } else if(v.anchor_local>=0) {
            if(size_t(v.anchor_local)>=fr.locals.size()||!fr.locals[v.anchor_local].is_long)return false;
            if(v.kind==10&&size_t(v.anchor_local+1)>=fr.locals.size())return false;
            anchor=fr.locals[v.anchor_local].l;
        } else {
            if(v.receiver<0||size_t(v.receiver)>=fr.locals.size())return false;
            receiver=fr.locals[v.receiver].ref;
            if(receiver<=0||size_t(receiver)>=VMS_HEAP(g_heap).size())return false;
            const auto& obj=VMS_HEAP(g_heap)[receiver];
            const auto& field=VMS_CL(g_classes)[v.anchor_owner].fields[v.anchor_field];
            if((field.flags&0x0040)||field.slot<0||size_t(field.slot)>=obj.fields.size()||
               !class_assignable(obj.cls,v.anchor_owner)||!obj.fields[field.slot].is_long)return false;
            anchor=obj.fields[field.slot].l;generation=obj.generation;
        }
        if(v.period_cp>=0) {
            const auto& cls=VMS_CL(g_classes)[v.period_owner];const auto& field=cls.fields[v.period_field];
            if(cls.init_state!=2||(field.flags&0x0040)||field.slot<0||size_t(field.slot)>=cls.statics.size())return false;
            period=cls.statics[field.slot].i;
            if(frame_mode&&v.kind==1&&(cls.statics[field.slot].is_long||cls.statics[field.slot].ref))return false;
        }
        if(v.period_local>=0) {
            if(size_t(v.period_local)>=fr.locals.size()||fr.locals[v.period_local].is_long||fr.locals[v.period_local].ref)return false;
            period=fr.locals[v.period_local].i;
        }
        if(v.thread_cp>=0) {
            const auto& cls=VMS_CL(g_classes)[v.thread_owner];const auto& field=cls.fields[v.thread_field];
            if(cls.init_state!=2||(field.flags&0x0040)||field.slot<0||size_t(field.slot)>=cls.statics.size()||
               ctx.ref<=0||cls.statics[field.slot].is_long||cls.statics[field.slot].ref!=ctx.ref)return false;
        }
        if(!(anchor>=0&&period>=2&&period<=120&&anchor<=INT64_MAX-period&&
            now>=anchor&&now<anchor+period&&(v.kind!=3||now>anchor)))return false;
        const bool top_long=!fr.stack.empty()&&fr.stack.back().is_long;
        if(v.kind==23){
            const auto& obj=VMS_HEAP(g_heap)[receiver];
            const auto& elapsed=VMS_CL(g_classes)[v.elapsed_owner].fields[v.elapsed_field];
            if((elapsed.flags&0x0040)||elapsed.slot<0||size_t(elapsed.slot)>=obj.fields.size()||
               !class_assignable(obj.cls,v.elapsed_owner)||!obj.fields[size_t(elapsed.slot)].is_long)return false;
            return fr.stack.size()==1&&!top_long&&fr.stack[0].ref==receiver;
        }
        return cooperative_poll_stack_matches(v.kind,fr.stack.size(),top_long,top_long?fr.stack.back().l:0,anchor+period);
    };
    int64_t anchor=0,period=0;int receiver=0;uint32_t generation=0;
    const auto& clock=VMS_EXEC(g_game_clock);
    // C6: the original short-circuit chain, split only to name the first failing test.
    int reject=-1;
    if(!quiet())reject=kPollNotQuiet;
    else if(!obs.frame_paced&&!budget_room())reject=kPollNoBudget;
    else if(!values(anchor,period,receiver,generation))reject=kPollValues;
    else if(!std::isfinite(clock.scale)||clock.scale<=0)reject=kPollClock;
    if(reject>=0) {p123_poll_reject(P123PollReject(reject));cancel_frame();obs.reset();return;}
    ++VMS_EXEC(g_poll_gate_reads);
    const bool same=obs.site==fr.op_pc&&obs.canvas==VMS_RS(g_current)&&obs.cap==VMS_EXEC(g_speed_cap)&&
        obs.receiver==receiver&&obs.generation==generation&&obs.draws==ctx.owned_draws&&
        obs.anchor==anchor&&obs.period==period&&obs.epoch==clock.real_us&&obs.scale==clock.scale&&now>=obs.last_ms;
    if(!same) {
        cancel_frame();
        obs.reset();obs.site=fr.op_pc;obs.canvas=VMS_RS(g_current);obs.cap=VMS_EXEC(g_speed_cap);
        obs.receiver=receiver;obs.generation=generation;obs.draws=ctx.owned_draws;
        obs.anchor=anchor;obs.period=period;obs.epoch=clock.real_us;obs.scale=clock.scale;
    }
    obs.last_ms=now;if(obs.reads<4)++obs.reads;if(obs.reads<4){p123_poll_reject(kPollWarmup);return;}
    if(frame_mode&&period>=8&&anchor+period<=INT64_MAX/1000) {
        const int64_t target=(anchor+period)*1000;
        if(!obs.frame_paced) {
            auto proof=v.kind==1&&!VMS_EXEC(g_can_suspend)?speed_owned_clock_prepare_serial(target,fr):speed_owned_clock_prepare(target);
            if(proof.active) {
                const int pacing=speed_period_us();const int64_t host=paint_clock_us();
                ctx.frame_prep.arm(VMS_RS(g_current),pacing,fr.method,fr.op_pc);
                const int64_t left=std::max<int64_t>(0,target-clock.value_us(host));
                const int64_t natural_due=host+int64_t(std::ceil(double(left)/clock.scale));
                proof.wake_due_us=std::min(ctx.frame_prep.wake_deadline(proof.credit_due_us,host,pacing),natural_due);
                proof.origin=fr.method;proof.anchor=anchor;proof.period=period;
                if(v.kind==11){proof.anchor_owner=v.anchor_owner;proof.anchor_slot=VMS_CL(g_classes)[v.anchor_owner].fields[v.anchor_field].slot;}
                if(v.kind==1){
                    proof.anchor_instance=true;proof.anchor_owner=v.anchor_owner;
                    proof.anchor_slot=VMS_CL(g_classes)[v.anchor_owner].fields[v.anchor_field].slot;
                    proof.period_owner=v.period_owner;proof.period_slot=VMS_CL(g_classes)[v.period_owner].fields[v.period_field].slot;
                }
                ctx.frame_due_us=0;ctx.owned_clock_wait=proof;obs.frame_paced=true;
            }
        }
        if(obs.frame_paced&&ctx.owned_clock_wait.active&&ctx.owned_clock_wait.origin==fr.method&&
           ctx.owned_clock_wait.target_us==target&&ctx.owned_clock_wait.draws==obs.draws) {
            const int64_t due=ctx.owned_clock_wait.wake_due_us,host=paint_clock_us();
            // Return through the original yield/clock loop between short chunks,
            // so the regular host scheduler still gets its cooperative turns.
            if(due>host) {
                // A short scheduler budget postpones the next chunk; it is
                // not loss of the already-earned, still-valid wait receipt.
                if(!budget_room()){p123_poll_reject(kPollFrameBudget);return;}
                speed_wait_until_us(std::min(due,host+2000),false);
            }
            if(paint_clock_us()>=due) {
                speed_owned_clock_resume(ctx);ctx.frame_prep.woke(paint_clock_us());obs.reset();
            }
            now=game_current_ms();return;
        }
        cancel_frame();
    }
    if(cooperative_poll_nap_backoff(v,paint_clock_us())){p123_poll_reject(kPollNapFused);obs.reset();return;}
    auto bound_for_peer=[&](int64_t nap,int64_t at) -> int64_t {
        if(peer_room==INT64_MAX||!nap)return nap;
        if(quiet_started<0||at<quiet_started)return 0;
        const int64_t elapsed=at-quiet_started;
        if(peer_room<=1000||elapsed>=peer_room-1000)return 0;
        const int64_t bounded=std::min(nap,peer_room-1000-elapsed);
        return bounded>=50?bounded:0;
    };
    auto requested=[&]()->int64_t {
        // Stop napping earlier for the new shapes: the shorter awake tail
        // increased frame jitter in host tests. Keep the original Java loop
        // running through this tail; this is not an OS wake-time guarantee.
        const double real_left=double(anchor+period-now)*1000.0/clock.scale;
        const double reserve=v.kind>=6?5000.0:1000.0;
        const double guard=reserve+double(v.overrun_ewma_us); // C1: learned host overrun
        const int64_t nap=real_left>guard?int64_t(std::min(500.0,real_left-guard)):0;
        // All sleeping/waiting peers retain their original wakeups. Use the
        // oldest time in the quiet scan and stop before the earliest wake.
        return timed_peers&&peer_room!=INT64_MAX?bound_for_peer(nap,paint_clock_us()):nap;
    };
    if(!requested()){p123_poll_reject(kPollTail);return;}
    audio_pump();now=game_current_ms();
    if(!quiet()||!budget_room()||!values(anchor,period,receiver,generation)||anchor!=obs.anchor||period!=obs.period||
       receiver!=obs.receiver||generation!=obs.generation||clock.real_us!=obs.epoch||clock.scale!=obs.scale||
       ctx.owned_draws!=obs.draws||VMS_RS(g_current)!=obs.canvas||VMS_EXEC(g_speed_cap)!=obs.cap||now<obs.last_ms) {p123_poll_reject(kPollRecheck);obs.reset();return;}
    int64_t nap=requested();if(nap<=0)return;
    const int64_t before=paint_clock_us();
    if(timed_peers&&!(nap=bound_for_peer(nap,before)))return;
    {RuntimeProfileScope wait(VMS_EXEC(g_runtime_profile),RuntimeProfile::Kind::PollWait);
     P7_SCOPE(Idle);std::this_thread::sleep_for(std::chrono::microseconds(nap));}
    const int64_t after=paint_clock_us();
    if(after>=before&&before>=0)VMS_EXEC(g_poll_wait_us)+=after-before;
    ++VMS_EXEC(g_poll_waits);
#ifdef J2ME_TIMED_LOCAL_DEADLINE_OBSERVER
    if(timed_peers&&peer_room!=INT64_MAX)J2ME_TIMED_LOCAL_DEADLINE_OBSERVER(nap,after-before);
#endif
    if(cooperative_poll_nap_feedback(v,before,after,nap,paint_clock_us())){p123_poll_reject(kPollFuseTrip);obs.reset();}
    now=game_current_ms();obs.last_ms=now;
}
