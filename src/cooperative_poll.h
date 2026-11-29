#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// Bounded wait certificates leave the original Java bytecode intact. Idle naps
// keep Java time; accelerated frame waits require a separate earned-frame proof.
struct CooperativePollPattern {
    int kind=0,begin=-1,end=-1,ready=-1,clock=-1;
    int receiver=-1,anchor_local=-1,deadline_local=-1,anchor_cp=-1,period_cp=-1;
    int anchor_owner=-1,anchor_field=-1,period_owner=-1,period_field=-1;
    int thread_cp=-1,thread_owner=-1,thread_field=-1;
    int cached_local=-1,period_local=-1;
    int elapsed_cp=-1,elapsed_owner=-1,elapsed_field=-1,sample_guard=-1;
    int64_t period_ms=0;
    // Transient resolved-site fuse, cleared only with the method/cache lifecycle.
    // A set flag is the old permanent fuse (kept for tests and explicit callers).
    bool sleep_disabled=false;
    // C1 (0.2.124): adaptive nap backoff. Only host nap length/admission; never
    // Java state, deadlines, branches or clock learning.
    int64_t overrun_ewma_us=0,backoff_until_us=0,overrun_decay_us=-1;
    int overrun_streak=0,backoff_level=0;
    bool valid() const {return kind!=0;}
};
// 0.2.125: mirror of the (unchanged) frame_mode kind test in
// cooperative_poll_clock: only kinds 10/11 and instance kind 1 may pace frames.
constexpr bool cooperative_poll_kind_frame_capable(int kind){return kind==10||kind==11||kind==1;}
// kind4's original Java guard has already pushed its deadline before calling
// the clock. The caller validates anchor/period overflow before forming it.
inline bool cooperative_poll_stack_matches(int kind,std::size_t size,bool is_long,int64_t value,int64_t deadline){
    return (kind==4||kind==7)?size==1&&is_long&&value==deadline:size==0;
}

// A requested <=500us sleep is not a promise about actual host wake time.
// One >1ms excess or an invalid measurement disables this resolved site's
// optional naps until its method cache is rebuilt. Never change Java state,
// clock learning, branches, or the original deadline to compensate for it.
inline bool cooperative_poll_sleep_overrun(int64_t before,int64_t after,int64_t requested) {
    if(before<0||after<before||requested<=0||requested>500)return true;
    return after-before>requested+1000; // nonnegative subtraction; <= INT64_MAX
}

// C1 (0.2.124): replaces "one overrun fuses forever". Overrun excess feeds an
// EWMA (alpha 1/8) that shortens later requests; only 3 consecutive overruns
// (or invalid measurements) enter a backoff of 250ms*2^level (max 8s), after
// which naps are retried. Each good nap resets the streak and lowers the level.
constexpr int kCooperativePollOverrunStreak=3,kCooperativePollMaxBackoffLevel=5;
constexpr int64_t kCooperativePollBackoffBaseUs=250000;
inline bool cooperative_poll_nap_backoff(CooperativePollPattern& v,int64_t now_us){
    if(v.sleep_disabled||(v.backoff_until_us>0&&now_us<v.backoff_until_us))return true;
    // A long host stall may make the learned guard larger than the whole
    // wait. No further nap can then provide a good sample. Age stale excess
    // by host time (one half per second), retaining the fixed awake tail,
    // overrun streak and explicit/backoff fuses. This permits bounded retries
    // without touching Java time or requiring a method-cache rebuild.
    if(v.overrun_decay_us>=0&&now_us>=v.overrun_decay_us){
        const int64_t elapsed=now_us-v.overrun_decay_us,steps=elapsed/1000000;
        if(steps>0){
            v.overrun_ewma_us=steps>=63?0:v.overrun_ewma_us>>steps;
            v.overrun_decay_us=now_us-elapsed%1000000;
        }
    }
    return false;
}
inline bool cooperative_poll_nap_feedback(CooperativePollPattern& v,int64_t before,int64_t after,int64_t requested,int64_t now_us){
    const bool over=cooperative_poll_sleep_overrun(before,after,requested);
    if(before>=0&&after>=before&&requested>0) {
        int64_t excess=after-before-requested;excess=excess<0?0:excess>100000?100000:excess;
        v.overrun_ewma_us+=(excess-v.overrun_ewma_us)/8;
        v.overrun_decay_us=now_us>=0?now_us:-1;
    }
    if(!over){v.overrun_streak=0;if(v.backoff_level>0)--v.backoff_level;return false;}
    if(++v.overrun_streak<kCooperativePollOverrunStreak)return false;
    v.overrun_streak=0;
    const int level=v.backoff_level<kCooperativePollMaxBackoffLevel?v.backoff_level:kCooperativePollMaxBackoffLevel;
    v.backoff_until_us=(now_us>0?now_us:0)+(kCooperativePollBackoffBaseUs<<level);
    if(v.backoff_level<kCooperativePollMaxBackoffLevel)++v.backoff_level;
    return true;
}

// A native certificate window, NOT the source Java period. The original
// deadline remains untouched; compare safely before subtracting signed values.
inline bool cooperative_poll_deadline_window(int64_t deadline,int64_t now,int64_t& anchor,int64_t& period){
    if(now<0||deadline<=now||deadline-now>120)return false;
    const int64_t a=deadline>=120?deadline-120:0,p=deadline-a;
    if(p<2)return false;
    anchor=a;period=p;return true;
}

template<class IsCall,class Constant,class Length,class HandlerEntry>
CooperativePollPattern recognize_cooperative_poll(const std::vector<uint8_t>& code,int clock,
        IsCall call,Constant constant,Length length,HandlerEntry handler_entry) {
    const int n=int(code.size());
    auto op=[&](int p,int value){return p>=0&&p<n&&code[p]==value;};
    auto cp=[&](int p){return p>=0&&p+2<n?(int(code[p+1])<<8)|code[p+2]:-1;};
    auto jump=[&](int p){return p>=0&&p+2<n?p+int16_t(cp(p)):-1;};
    auto local=[&](int& p,int generic,int first)->int {
        if(p<0||p>=n)return -1;
        if(code[p]>=first&&code[p]<=first+3)return code[p++]-first;
        if(code[p]==generic&&p+1<n){const int v=code[p+1];p+=2;return v;}
        return -1;
    };
    auto invoke=[&](int& p,int which){
        if(!op(p,184)||!call(cp(p),which))return false;p+=3;return true;
    };
    auto finish=[&](CooperativePollPattern v)->CooperativePollPattern {
        if(v.begin<0||v.end>n||v.begin>=v.end||v.ready<0||v.ready>=n||
           (v.ready>=v.begin&&v.ready<v.end))return {};
        bool c=false,b=false,e=v.end==n,r=false;
        std::vector<bool> boundaries(size_t(n)+1,false);
        for(int p=0;p<n;) {
            const int len=length(p);if(len<=0||len>n-p)return {};
            boundaries[size_t(p)]=true;
            if(p==clock)c=true;if(p==v.begin)b=true;if(p==v.end)e=true;if(p==v.ready)r=true;
            if(p>=v.begin&&p<v.end&&handler_entry(p))return {};
            p+=len;
        }
        // These guarded waits admit only their original entry. Reject
        // branches into operands or the middle of the guard, and opaque flow.
        if(v.kind==8||v.kind==10||v.kind==11||v.kind==23)for(int p=0;p<n;p+=length(p)) {
            const int instruction=code[p];
            if(instruction==168||instruction==169||instruction==170||instruction==171||
               instruction==196||instruction==200||instruction==201)return {};
            if((instruction>=153&&instruction<=167)||instruction==198||instruction==199) {
                const int target=jump(p);
                if(target<0||target>=n||!boundaries[size_t(target)])return {};
                if(target>v.begin&&target<v.end&&(p<v.begin||p>=v.end)&&
                   !(v.kind==23&&target==v.sample_guard))return {};
            }
        }
        return c&&b&&e&&r?v:CooperativePollPattern{};
    };
    if(!op(clock,184)||!call(cp(clock),0))return {};

    // yield(); while(clock()-localLongAnchor < localIntPeriod) repeat.
    // The period is checked again at runtime; neither local is written here.
    {
        int p=clock-3;
        if(invoke(p,1)&&p==clock) {
            p=clock+3;const int anchor=local(p,22,30);
            if(anchor>=0&&op(p++,101)) {
                const int period=local(p,21,26);
                if(period>=0&&period!=anchor&&period!=anchor+1&&op(p++,133)&&op(p++,148)&&
                   op(p,155)&&jump(p)==clock-3) {
                    CooperativePollPattern v;v.kind=10;v.begin=clock-3;v.end=v.ready=p+3;
                    v.clock=clock;v.anchor_local=anchor;v.period_local=period;return finish(v);
                }
            }
        }
    }
    // yield(); if(clock()>=staticAnchor+constant) ready;
    // if(clock()>=staticAnchor) repeat; otherwise take the original rollback exit.
    // Only the first clock naps: the second must execute its own Java read.
    {
        int p=clock-3;
        if(invoke(p,1)&&p==clock) {
            p=clock+3;const int anchor=cp(p);
            if(op(p,178)) {
                p+=3;
                if(op(p,20)) {
                    const int64_t period=constant(cp(p));p+=3;
                    if(period>=2&&period<=120&&op(p++,97)&&op(p++,148)&&op(p,156)) {
                        const int ready=jump(p);p+=3;
                        if(invoke(p,0)&&op(p,178)&&cp(p)==anchor) {
                            p+=3;
                            if(op(p++,148)&&op(p,156)&&jump(p)==clock-3&&ready==p+3) {
                                CooperativePollPattern v;v.kind=11;v.begin=clock-3;v.end=v.ready=ready;
                                v.clock=clock;v.anchor_cp=anchor;v.period_ms=period;return finish(v);
                            }
                        }
                    }
                }
            }
        }
    }

    // currentThread()==mainThread; yield; now=clock();
    // if(now-receiver.anchor<constant) goto thread guard. Both exits keep
    // their original Java branches; no draw/update body belongs to this proof.
    {
        int p=clock+3;const int cached=local(p,55,63);
        if(cached>=0&&local(p,22,30)==cached) {
            const int receiver=local(p,25,42),anchor=cp(p);
            if(receiver>=0&&receiver!=cached&&receiver!=cached+1&&op(p,180)) {
                p+=3;
                if(op(p++,101)&&op(p,20)) {
                    const int64_t period=constant(cp(p));p+=3;
                    if(period>=2&&period<=120&&op(p++,148)&&op(p,156)) {
                        const int ready=jump(p);p+=3;
                        const int begin=jump(p),end=p+3;
                        if(op(p,167)&&ready==end&&begin<clock) {
                            p=begin;
                            if(invoke(p,4)&&op(p,178)) {
                                const int thread=cp(p);p+=3;
                                const int exit=jump(p);
                                if(op(p,166)&&exit>=end&&exit<n) {
                                    p+=3;
                                    if(invoke(p,1)&&p==clock) {
                                        CooperativePollPattern v;v.kind=8;v.begin=begin;v.end=end;v.ready=ready;
                                        v.clock=clock;v.receiver=receiver;v.anchor_cp=anchor;v.period_ms=period;
                                        v.thread_cp=thread;v.cached_local=cached;return finish(v);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // Same thread-guarded idle prefix without a cached clock local:
    // currentThread()==thread; yield(); if(clock()-receiver.anchor<period)
    // return to the identity guard. The following update stays outside it.
    {
        int p=clock+3;const int receiver=local(p,25,42),anchor=cp(p);
        if(receiver>=0&&op(p,180)) {
            p+=3;
            if(op(p++,101)&&op(p,20)) {
                const int64_t period=constant(cp(p));p+=3;
                if(period>=2&&period<=120&&op(p++,148)&&op(p,155)) {
                    const int begin=jump(p),end=p+3;
                    if(begin>=0&&begin<clock) {
                        p=begin;
                        if(invoke(p,4)&&op(p,178)) {
                            const int thread=cp(p);p+=3;const int exit=jump(p);
                            if(op(p,166)&&exit>=end&&exit<n) {
                                p+=3;
                                if(invoke(p,1)&&p==clock) {
                                    CooperativePollPattern v;v.kind=8;v.begin=begin;v.end=v.ready=end;
                                    v.clock=clock;v.receiver=receiver;v.anchor_cp=anchor;v.period_ms=period;
                                    v.thread_cp=thread;return finish(v);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // clock() - a loaded static long anchor < a constant short period.
    // The exit may return to the outer loop; only the pure wait is certified.
    {
        int p=clock+3;
        if(op(p,178)) {
            const int anchor=cp(p);p+=3;
            if(op(p++,101)&&op(p,20)) {
                const int64_t period=constant(cp(p));p+=3;
                if(period>=2&&period<=120&&op(p++,148)&&op(p,156)) {
                    const int ready=jump(p);p+=3;
                    if(invoke(p,1)&&op(p,167)&&jump(p)==clock) {
                        CooperativePollPattern v;v.kind=6;v.begin=clock;v.end=p+3;v.ready=ready;
                        v.clock=clock;v.anchor_cp=anchor;v.period_ms=period;return finish(v);
                    }
                }
            }
        }
    }
    // A previously computed local deadline is already on the original stack.
    // Admit direct deadline<=clock or (deadline-clock)<=0, never a changed body.
    for(int begin=std::max(0,clock-2);begin<clock;++begin){
        int p=begin;const int deadline=local(p,22,30);if(deadline<0||p!=clock)continue;
        p=clock+3;if(op(p,101)){++p;if(!op(p++,9))continue;}
        if(!op(p++,148)||!op(p,158))continue;
        const int ready=jump(p);p+=3;
        if(!invoke(p,1)||!op(p,167)||jump(p)!=begin)continue;
        CooperativePollPattern v;v.kind=7;v.begin=begin;v.end=p+3;v.ready=ready;
        v.clock=clock;v.deadline_local=deadline;return finish(v);
    }

    // while (localAnchor + staticIntegralPeriod > clock()) yield();
    // Only this exact read-only guard/body/exit is admitted, including the
    // original i2l/ladd and operand ordering. No Java instruction is skipped.
    for(int begin=std::max(0,clock-8);begin<clock;++begin){
        int p=begin;const int anchor=local(p,22,30);
        if(anchor<0||!op(p,178))continue;
        const int period=cp(p);p+=3;
        if(!op(p++,133)||!op(p++,97)||p!=clock)continue;
        p=clock+3;if(!op(p++,148)||!op(p,158))continue;
        const int ready=jump(p);p+=3;
        if(!invoke(p,1)||!op(p,167)||jump(p)!=begin||ready!=p+3)continue;
        CooperativePollPattern v;v.kind=4;v.begin=begin;v.end=ready;v.ready=ready;
        v.clock=clock;v.anchor_local=anchor;v.period_cp=period;
        return finish(v);
    }

    // while (clock() - localAnchor < staticIntegralPeriod) yield();
    // Keep the exact subtraction/i2l/comparison polarity and original exit.
    // Clock is the first instruction: its original operand stack is empty.
    {
        int p=clock+3;const int anchor=local(p,22,30);
        if(anchor>=0&&op(p++,101)&&op(p,178)) {
            const int period=cp(p);p+=3;
            if(op(p++,133)&&op(p++,148)&&op(p,156)) {
                const int ready=jump(p);p+=3;
                if(invoke(p,1)&&op(p,167)&&jump(p)==clock&&ready==p+3) {
                    CooperativePollPattern v;v.kind=5;v.begin=clock;v.end=ready;v.ready=ready;
                    v.clock=clock;v.anchor_local=anchor;v.period_cp=period;
                    return finish(v);
                }
            }
        }
    }

    // now=clock; anchor=min(anchor,now); while(now-anchor<period) yield.
    // The exact loaded Math.min implementation is checked separately.
    {
        int p=clock+3;const int now_local=local(p,55,63);
        const int receiver=local(p,25,42),duplicate=local(p,25,42);
        const int field=cp(p);
        if(now_local>=0&&receiver>=0&&receiver==duplicate&&op(p,180)) {
            p+=3;
            if(local(p,22,30)==now_local&&invoke(p,3)&&op(p,181)&&cp(p)==field) {
                p+=3;const int guard=jump(p),end=p+3;
                if(op(p,167)) {
                    p=guard;
                    if(local(p,22,30)==now_local&&local(p,25,42)==receiver&&op(p,180)&&cp(p)==field) {
                        p+=3;
                        if(op(p++,101)&&op(p,178)) {
                            const int period=cp(p);p+=3;
                            if(op(p++,133)&&op(p++,148)&&op(p,156)&&jump(p)==end) {
                                p+=3;
                                if(invoke(p,1)&&p==clock) {
                                    CooperativePollPattern v;v.kind=1;v.begin=guard;v.end=end;v.ready=end;
                                    v.clock=clock;v.receiver=receiver;v.anchor_cp=field;v.period_cp=period;
                                    return finish(v);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // Cached local clock, rollback exit, sleep(0), and an unchanged deadline.
    {
        int p=clock+3;const int cached=local(p,55,63),guard=p;
        if(cached>=0&&local(p,22,30)==cached) {
            const int anchor=local(p,22,30);
            if(anchor>=0&&anchor!=cached&&op(p++,101)&&op(p,20)) {
                const int64_t period=constant(cp(p));p+=3;
                if(period>=2&&period<=120&&op(p++,148)&&op(p,155)) {
                    const int body=jump(p);p+=3;const int end=p+3,ready=jump(p);
                    if(op(p,167)&&body<clock&&guard>clock) {
                        p=body;
                        if(local(p,22,30)==cached&&local(p,22,30)==anchor&&op(p++,148)&&op(p,156)) {
                            const int positive=jump(p);p+=3;
                            if(op(p,167)&&jump(p)==ready&&positive==p+3) {
                                p=positive;
                                if(op(p++,9)&&invoke(p,2)&&p==clock) {
                                    CooperativePollPattern v;v.kind=2;v.begin=body;v.end=end;v.ready=ready;
                                    v.clock=clock;v.anchor_local=anchor;v.period_ms=period;
                                    return finish(v);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // elapsed=clock-anchor; repeat only while 0<elapsed<bounded period.
    {
        int p=clock+3;const int receiver=local(p,25,42),field=cp(p);
        if(receiver>=0&&op(p,180)) {
            p+=3;
            if(op(p++,101)&&op(p++,92)) {
                const int elapsed=local(p,55,63);
                if(elapsed>=0&&op(p,20)) {
                    const int64_t period=constant(cp(p));p+=3;
                    if(period>=2&&period<=120&&op(p++,148)&&op(p,156)) {
                        const int ready=jump(p);p+=3;
                        if(local(p,22,30)==elapsed&&op(p++,9)&&op(p++,148)&&op(p,157)) {
                            const int repeat=jump(p);p+=3;
                            if(op(p,167)&&jump(p)==ready) {
                                const int end=p+3;p=repeat;
                                if(invoke(p,1)&&p==clock) {
                                    CooperativePollPattern v;v.kind=3;v.begin=repeat;v.end=end;v.ready=ready;
                                    v.clock=clock;v.receiver=receiver;v.anchor_cp=field;v.period_ms=period;
                                    return finish(v);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // An elapsed sample stored in an instance field is still executed by
    // Java. Only its bounded clock call may nap; no field write is skipped.
    // Accumulation, different receivers, extra calls and mid-stack entries
    // are excluded. Runtime also rejects volatile/aliased fields and peers.
    for(int begin=std::max(0,clock-2);begin<clock;++begin){
        int q=begin;const int receiver=local(q,25,42);
        if(receiver<0||q!=clock)continue;
        int p=clock+3;
        if(local(p,25,42)!=receiver||!op(p,180))continue;
        const int anchor=cp(p);p+=3;
        if(!op(p++,101)||!op(p,181))continue;
        const int elapsed=cp(p);p+=3;
        if(elapsed==anchor||!invoke(p,1))continue;
        const int guard=p;
        if(local(p,25,42)!=receiver||!op(p,180)||cp(p)!=elapsed)continue;
        p+=3;if(!op(p,20))continue;
        const int64_t period=constant(cp(p));p+=3;
        if(period<2||period>120||!op(p++,148)||!op(p,155)||jump(p)!=begin)continue;
        p+=3;
        CooperativePollPattern v;v.kind=23;v.begin=begin;v.end=v.ready=p;v.clock=clock;
        v.receiver=receiver;v.anchor_cp=anchor;v.elapsed_cp=elapsed;v.sample_guard=guard;v.period_ms=period;
        return finish(v);
    }
    return {};
}

struct CooperativePollObservation {
    int site=-1,region_end=-1,canvas=0,cap=0,receiver=0;
    uint32_t generation=0;
    unsigned reads=0;
    uint64_t draws=0;
    int64_t anchor=0,period=0,epoch=0,last_ms=0;
    double scale=0;
    bool frame_paced=false;
    void reset(){*this={};}
};
