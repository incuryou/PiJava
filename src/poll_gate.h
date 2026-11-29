#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Recognize a time subtraction followed by a constant comparison whose waiting
// path contains only yield/nop/goto. Never skip Java instructions or side effects.
struct TimeGatePattern {
    int local = -1;
    int64_t millis = 0;
    int static_field = -1, anchor_clock_pc = -1, site_pc = -1;
    bool nested_frame_wait = false;
    int ready_pc = -1;
    bool guarded_absolute = false;
};

// An absolute poll with a separate clock check for a backwards timestamp:
// yield(); if (clock() < anchor) goto ready;
// if (clock() < anchor + constant) goto yield;
// ready: anchor = clock();
template<class LongConstant,class IsClock,class IsYield>
TimeGatePattern recognize_guarded_absolute_time_gate(const std::vector<uint8_t>& code,int clock,
                                                    LongConstant constant,IsClock is_clock,IsYield is_yield) {
    if(clock<11||size_t(clock+15)>=code.size())return {};
    const auto cp=[&](int p){return (int(code[p+1])<<8)|code[p+2];};
    const auto jump=[&](int p){return p+int16_t(cp(p));};
    const int load=code[clock+3];
    const int ready=clock+12;
    if(load<0x1f||load>0x21||code[clock-11]!=0xb8||!is_yield(cp(clock-11))||
       code[clock-8]!=0xb8||cp(clock-8)!=cp(clock)||!is_clock(cp(clock))||
       code[clock-5]!=load||code[clock-4]!=0x94||code[clock-3]!=0x9b||jump(clock-3)!=ready||
       code[clock+4]!=0x14||code[clock+7]!=0x61||code[clock+8]!=0x94||
       code[clock+9]!=0x9b||jump(clock+9)!=clock-11||code[ready]!=0xb8||cp(ready)!=cp(clock)||
       code[ready+3]!=0x3f+load-0x1e)return {};
    const auto period=constant(cp(clock+4));
    if(period<17||period>120)return {};
    TimeGatePattern gate;gate.local=load-0x1e;gate.millis=period;gate.site_pc=clock;
    gate.guarded_absolute=true;return gate;
}

// Entire static (J)V helper: add this invocation's current clock to its long
// argument, then only compare/yield until that absolute deadline. The caller
// also rejects synchronized methods and handlers. No Java instruction is
// skipped, and this proof is independent of paced-frame certification.
template<class IsClock,class IsYield>
bool recognize_bounded_deadline_helper(const std::vector<uint8_t>& code,
                                      IsClock is_clock,IsYield is_yield) {
    if(code.size()!=21)return false;
    static constexpr uint8_t shape[]={0x1e,0xb8,0,0,0x61,0x3f,0x1e,0xb8,0,0,
                                      0x94,0x9e,0,9,0xb8,0,0,0xa7,0xff,0xf5,0xb1};
    for(size_t i=0;i<code.size();++i) {
        if(i==2||i==3||i==8||i==9||i==15||i==16)continue;
        if(code[i]!=shape[i])return false;
    }
    auto cp=[&](int at){return (int(code[at+1])<<8)|code[at+2];};
    return is_clock(cp(1))&&is_clock(cp(7))&&is_yield(cp(14));
}

// Native-speed only: recognize one narrowly bounded deadline loop. The static
// integral field is validated as already loaded and non-volatile by the caller;
// its value is never cached. Control-flow/handler safety is checked separately.
template<class IsStaticIntegral, class IsYield, class IsClock, class SafeFlow>
int recognize_native_deadline_gate(const std::vector<uint8_t>& code,int clock_pc,int next_pc,
        IsStaticIntegral is_static_integral,IsYield is_yield,IsClock is_clock,SafeFlow safe_flow) {
    const int n=int(code.size());
    auto op=[&](int p,int v){return p>=0&&p<n&&code[p]==v;};
    auto operand=[&](int p){return p>=0&&p+2<n?(int(code[p+1])<<8)|code[p+2]:-1;};
    auto jump=[&](int p){const int v=operand(p);return v<0?-1:p+int16_t(v);};
    if(!op(clock_pc,0xb8)||!is_clock(operand(clock_pc))||next_pc!=clock_pc+3||
       !op(next_pc,0x94)||!op(next_pc+1,0x9e))return -1; // lcmp; ifle ready
    const int branch=next_pc+1,yield_pc=branch+3,back=yield_pc+3,end=back+3;
    if(!op(yield_pc,0xb8)||!is_yield(operand(yield_pc))||!op(back,0xa7)||
       jump(branch)!=end||end>=n)return -1;
    const int start=jump(back);int p=start,local=-1;
    if(p<0||p>=n)return -1;
    if(code[p]>=0x1e&&code[p]<=0x21)local=int(code[p++])-0x1e;
    else if(op(p,0x16)&&p+1<n){local=code[p+1];p+=2;}
    else return -1;
    if(!op(p,0xb2)||!is_static_integral(operand(p)))return -1;
    p+=3;
    if(!op(p,0x85)||!op(p+1,0x61)||p+2!=clock_pc)return -1;
    if(!safe_flow(start,end))return -1;
    return local;
}

// No switches, subroutines, handler entries or alternative branches into the
// middle of a proof are accepted. This runs once when a call site is decoded.
template<class OpLength>
bool native_deadline_flow_safe(const std::vector<uint8_t>& code,int start,int end,
                              bool has_handlers,OpLength length) {
    const int n=int(code.size());
    if(has_handlers||start<0||end<=start||end>=n)return false;
    std::vector<bool> boundary(size_t(n)+1,false);
    std::vector<std::pair<int,int>> edges;
    for(int p=0;p<n;) {
        const int len=length(p);if(len<=0||len>n-p)return false;
        boundary[size_t(p)]=true;const int op=code[p];
        if(op==0xa8||op==0xa9||op==0xaa||op==0xab||op==0xc4||op==0xc8||op==0xc9)return false;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(len!=3)return false;
            edges.push_back({p,p+int16_t((int(code[p+1])<<8)|code[p+2])});
        }
        p+=len;
    }
    if(!boundary[size_t(start)]||!boundary[size_t(end)])return false;
    for(const auto& edge:edges) {
        if(edge.second<0||edge.second>=n||!boundary[size_t(edge.second)])return false;
        if(edge.second>start&&edge.second<end&&(edge.first<start||edge.first>=end))return false;
    }
    return true;
}

inline int clock_long_local_store(const std::vector<uint8_t>& code,int next_pc) {
    if(next_pc<0||next_pc>=int(code.size()))return -1;
    const int op=code[next_pc];
    if(op>=0x3f&&op<=0x42)return op-0x3f;
    return op==0x37&&next_pc+1<int(code.size())?code[next_pc+1]:-1;
}

// This is a value provenance record, not a gate proof. A short Java sleep can
// discard polling evidence while the same update still owns its clock anchor.
struct FieldGateAnchor {
    const void* method=nullptr;
    int clock_pc=-1, field=-1;
    int64_t value=0, real_us=0;
    uint64_t draws=0;
    void reset() {*this={};}
    void record(const void* m,int pc,int cp,int64_t v,int64_t now,uint64_t drawn) {
        method=m;clock_pc=pc;field=cp;value=v;real_us=now;draws=drawn;
    }
    bool matches(const void* m,const TimeGatePattern& gate,int64_t current,int64_t now) const {
        return method==m && clock_pc==gate.anchor_clock_pc && field==gate.static_field &&
            current==value && now>=real_us && now-real_us<=120000;
    }
    bool owns(const void* m,const TimeGatePattern& gate,int64_t current,int64_t now,uint64_t drawn) const {
        return drawn>draws && matches(m,gate,current,now);
    }
};
inline int field_clock_store(const std::vector<uint8_t>& code,int next_pc) {
    int p=next_pc;
    if(p>=0 && p<int(code.size()) && code[p]==0x5c)++p; // dup2: one additional timestamp alias
    return p>=0 && p+2<int(code.size()) && code[p]==0xb3 ? (int(code[p+1])<<8)|code[p+2] : -1;
}
template<class LongConstant, class IsYield>
TimeGatePattern recognize_time_gate(const std::vector<uint8_t>& code, int clock_pc,
                                    int next_pc, LongConstant constant, IsYield is_yield) {
    const int size = int(code.size());
    int p = next_pc;
    TimeGatePattern result;
    if (p < 0 || p >= size) return {};
    const int load = code[p++];
    if (load == 0x16) { if (p >= size) return {}; result.local = code[p++]; }
    else if (load >= 0x1e && load <= 0x21) result.local = load - 0x1e;
    else return {};
    if (p + 7 > size || code[p++] != 0x65 || code[p++] != 0x14) return {};
    const int index = (int(code[p]) << 8) | code[p+1]; p += 2;
    result.millis = constant(index);
    if (result.millis < 2 || result.millis > 120 || code[p++] != 0x94) return {};
    const int branch_pc = p, branch = code[p++];
    if (p + 2 > size) return {};
    const int offset = int16_t((int(code[p]) << 8) | code[p+1]); p += 2;
    if (branch == 0x9b || branch == 0x9e) p = branch_pc + offset; // iflt/ifle: wait
    else if (branch != 0x9c && branch != 0x9d) return {}; // ifge/ifgt: ready
    if (branch == 0x9e || branch == 0x9d) ++result.millis;
    for (int n = 0; n < 8 && p >= 0 && p < size; ++n) {
        const int op_pc = p, op = code[p++];
        if (op == 0) continue;
        if (op == 0xb8) {
            if (p + 2 > size) return {};
            const int cp = (int(code[p]) << 8) | code[p+1]; p += 2;
            if (!is_yield(cp)) return {};
            continue;
        }
        if (op == 0xa7) {
            if (p + 2 > size) return {};
            const int target = op_pc + int16_t((int(code[p]) << 8) | code[p+1]);
            return target >= 0 && target <= clock_pc ? result : TimeGatePattern{};
        }
        return {};
    }
    return {};
}

// A yield timeout renewed inside a longer Canvas repaint deadline measures an
// inner timer tick. The CPU-idle wait still applies. Let the existing drawing
// learner measure the whole update instead of certifying the tick as a frame.
template<class Length, class IsClock, class IsCanvas, class LongConstant>
bool nested_repaint_tick(const std::vector<uint8_t>& code, int poll, const TimeGatePattern& gate,
                         Length length, IsClock is_clock, IsCanvas is_canvas, LongConstant constant) {
    if (gate.local < 0 || poll < 0 || code.size() > 512) return false;
    std::vector<int> at;
    for (int pc = 0; pc < int(code.size());) {
        const int len = length(pc);
        if (len <= 0 || len > int(code.size()) - pc) return false;
        at.push_back(pc);
        pc += len;
    }
    const auto found = std::lower_bound(at.begin(), at.end(), poll);
    if (found == at.end() || *found != poll) return false;
    const int tick = int(found - at.begin());
    auto op = [&](int i) { return code[at[i]]; };
    auto cp = [&](int i) { return (int(code[at[i]+1]) << 8) | code[at[i]+2]; };
    auto branch = [&](int i) { return at[i] + int16_t(cp(i)); };
    auto clock = [&](int i) { return op(i) == 0xb8 && is_clock(cp(i)); };
    auto store = [&](int i) { return clock_long_local_store(code, at[i]); };
    auto load = [&](int i) {
        if (op(i) == 0x16) return int(code[at[i]+1]);
        return op(i) >= 0x1e && op(i) <= 0x21 ? int(op(i))-0x1e : -1;
    };
    if (tick < 18 || !clock(tick-2) || store(tick-1) != gate.local) return false;
    for (int i = 0; i + 15 < tick-2; ++i) {
        if (!clock(i) || op(i+2) != 0x2a || op(i+3) != 0xb6 ||
            !is_canvas(cp(i+3), "repaint") || op(i+4) != 0x2a || op(i+5) != 0xb6 ||
            !is_canvas(cp(i+5), "serviceRepaints") || !clock(i+6) || op(i+8) != 0x09 ||
            op(i+12) != 0x65 || op(i+13) != 0x14 || op(i+14) != 0x94 || op(i+15) != 0x9c) continue;
        const int start = store(i+1), current = store(i+7), previous = store(i+9);
        std::array<int,4> locals = {start, current, previous, gate.local};
        std::sort(locals.begin(), locals.end());
        if (locals[0] < 0 || locals[0]+1 >= locals[1] || locals[1]+1 >= locals[2] ||
            locals[2]+1 >= locals[3] || load(i+10) != current || load(i+11) != start) continue;
        const auto period = constant(cp(i+13));
        if (period <= gate.millis || period > 120) continue;
        const int exit = branch(i+15);
        auto end = std::lower_bound(found, at.end(), exit);
        if (end == at.end() || *end != exit || end - found < 8) continue;
        const int back = int(end-at.begin())-1;
        if (op(back) == 0xa7 && branch(back) == at[i+10] &&
            store(back-1) == current && clock(back-2)) return true;
    }
    return false;
}

// Two deliberately narrow extensions: a static-long anchor followed by the
// existing pure wait path, or a cached static-long difference guarded by
// `difference > 0 && difference < constant`. No arbitrary field expression,
// call, write or extra loop is accepted on the waiting path.
template<class LongConstant,class IsYield,class IsClock,class IsLongStatic,class OpLength>
TimeGatePattern recognize_field_time_gate(const std::vector<uint8_t>& code,int clock_pc,int next_pc,
        LongConstant constant,IsYield is_yield,IsClock is_clock,IsLongStatic is_long_static,OpLength op_length) {
    const int size=int(code.size());
    auto cp=[&](int p){return p>=0 && p+2<size?(int(code[p+1])<<8)|code[p+2]:-1;};
    auto jump=[&](int p){return p>=0 && p+2<size?p+int16_t((int(code[p+1])<<8)|code[p+2]):-1;};
    auto op=[&](int p,int value){return p>=0 && p<size && code[p]==value;};
    if(!op(next_pc,0xb2) || !is_long_static(cp(next_pc)) || !op(next_pc+3,0x65))return {};
    const int anchor=cp(next_pc);
    int p=next_pc+4,site=clock_pc,ready_pc=-1;int64_t period=0;
    if(op(p,0x14)) {
        period=constant(cp(p));p+=3;
        if(period<8 || period>120)return {};
        if(!op(p,0x94))return {};
        const int branch=++p;
        const int ready=(op(branch,0x9b)||op(branch,0x9e))?branch+3:jump(branch);
        if(ready<0 || ready>=size)return {};
        if(op(branch,0x9b)||op(branch,0x9e))p=jump(branch);
        else if(op(branch,0x9c)||op(branch,0x9d))p=branch+3;
        else return {};
        if(op(branch,0x9e)||op(branch,0x9d))++period;
        bool closed=false;
        for(int n=0;n<8 && p>=0 && p<size;++n) {
            if(p==clock_pc){closed=true;break;}
            if(op(p,0)){++p;continue;}
            if(op(p,0xb8)&&is_yield(cp(p))){p+=3;continue;}
            if(op(p,0xa7)&&jump(p)==clock_pc){closed=true;break;}
            return {};
        }
        if(!closed)return {};
        ready_pc=ready;
    } else if(op(p,0xb3)&&is_long_static(cp(p))) {
        const int difference=cp(p);p+=3;
        if(difference==anchor)return {};
        if(op(p,0xa7))p=jump(p);
        const int guard=p;
        if(!op(p,0xb2)||cp(p)!=difference||!op(p+3,0x09)||!op(p+4,0x94)||!op(p+5,0x9e))return {};
        const int exit=jump(p+5);p+=8;
        if(exit<0 || exit>=size)return {};
        if(!op(p,0xb2)||cp(p)!=difference||!op(p+3,0x14)||!op(p+6,0x94)||!op(p+7,0x9c)||jump(p+7)!=exit)return {};
        period=constant(cp(p+3));p+=10;
        if(!op(p,0xb8)||!is_yield(cp(p)))return {};
        p+=3;site=p;
        if(!op(p,0xb8)||!is_clock(cp(p))||!op(p+3,0xb2)||cp(p+3)!=anchor||
           !op(p+6,0x65)||!op(p+7,0xb3)||cp(p+7)!=difference||!op(p+10,0xa7)||jump(p+10)!=guard)return {};
        if(exit>=guard && exit<p+13)return {};
        // A separate initial read and the repeated read share one logical site.
        if(clock_pc!=site && next_pc+7!=guard)return {};
    } else return {};
    if(period<8 || period>120)return {};
    int anchor_clock=-1,writes=0;
    for(int at=0;at<size;) {
        const int length=op_length(at);
        if(length<=0 || at+length>size)return {};
        if(op(at,0xb3)&&cp(at)==anchor)++writes;
        if(at<clock_pc&&op(at,0xb8)&&is_clock(cp(at))&&field_clock_store(code,at+3)==anchor)anchor_clock=at;
        at+=length;
    }
    if(anchor_clock<0 || writes!=1)return {};
    TimeGatePattern gate;gate.millis=period;gate.static_field=anchor;
    gate.anchor_clock_pc=anchor_clock;gate.site_pc=site;gate.ready_pc=ready_pc;return gate;
}

// Two different, completed tick deadlines with no intervening drawing are
// evidence for this activation. Require the previous complete drawing gap
// and carry its evidence only as far as the next owned drawing.
struct NestedTickObservation {
    const void* method = nullptr;
    int site = -1, canvas = 0;
    uint64_t owner_draws = 0, all_draws = 0;
    int64_t last_anchor = -1;
    bool multiple = false, previous_multiple = false, observed = false;

    void reject() { *this = {}; observed = true; }

    bool subframe(const void* m, int pc, int shown, uint64_t owned, uint64_t total, int64_t anchor) {
        if (!owned || !total || !shown || anchor < 0) { reject(); return false; }
        if (m!=method || pc!=site || shown!=canvas || anchor<last_anchor ||
            owned<owner_draws || total<all_draws || owned-owner_draws!=total-all_draws ||
            owned-owner_draws>1) {
            // Only the very first expiry is held for observation. A subsequent
            // foreign draw, identity change or multi-draw update always takes
            // the original path, even when it occurs on every update.
            const bool first=!observed;
            reject(); method=m; site=pc; canvas=shown;
            owner_draws=owned; all_draws=total; last_anchor=anchor;
            return first;
        }
        if (owned != owner_draws) {
            previous_multiple=multiple;
            multiple=false; last_anchor=-1; owner_draws=owned; all_draws=total;
        }
        if (last_anchor>=0 && anchor>last_anchor) multiple=true;
        last_anchor=anchor;
        return previous_multiple || multiple;
    }
};

struct PollGateState {
    const void* method = nullptr;
    int pc = -1;
    int64_t previous_ms = 0, deadline_ms = 0;
    unsigned reads = 0;
    bool waiting = false, certified = false, fresh_ready = false;
    // Only actual naps of a certified paced gate contribute latency. Age by
    // gate cycle so a large margin cannot keep itself alive by preventing naps.
    std::array<int64_t, 8> nap_late_us{};
    unsigned nap_next = 0;
    void note_wait(int64_t requested, int64_t observed) {
        if(requested<=0 || observed<requested)return;
        nap_late_us[nap_next]=std::max(nap_late_us[nap_next],std::min<int64_t>(2000,observed-requested));
    }
    int64_t nap_margin_us() const { return 250+*std::max_element(nap_late_us.begin(),nap_late_us.end()); }
    void reset() { *this = {}; }
    bool observe(const void* owner, int site, int64_t previous, int64_t period,
                 int64_t now_ms, bool has_drawn) {
        fresh_ready=false;
        if (!has_drawn || previous < 0 || period > INT64_MAX - previous) { reset(); return false; }
        if (method != owner || pc != site) { reset(); method = owner; pc = site; }
        if (previous_ms != previous) {
            previous_ms = previous; reads = 0; waiting = false;
            nap_next=(nap_next+1)%nap_late_us.size();nap_late_us[nap_next]=0;
        }
        deadline_ms = previous + period;
        if (now_ms < deadline_ms) {
            waiting = true; reads = std::min(1000000u, reads+1); return false;
        }
        fresh_ready=waiting && reads>=4;
        certified = certified || fresh_ready;
        const bool verified = certified;
        waiting = false; reads = 0;
        return verified;
    }
    bool observe_deadline(const void* owner,int site,int64_t anchor,int64_t deadline,
                          int64_t now_ms,bool has_drawn) {
        if(!has_drawn||anchor<0||deadline<anchor||now_ms<anchor||deadline-anchor<2||deadline-anchor>120) {
            reset();return false;
        }
        // A non-final Java period may change while the anchor remains the same.
        if(method==owner&&pc==site&&previous_ms==anchor&&deadline_ms!=deadline)reset();
        return observe(owner,site,anchor,deadline-anchor,now_ms,has_drawn);
    }
    int64_t wait_us(int64_t now_ms, double scale, bool paced_verified = false) const {
        if (!waiting || reads < 4 || !std::isfinite(scale) || scale < 1.0 || now_ms >= deadline_ms) return 0;
        const double remaining = double(deadline_ms-now_ms)*1000.0/scale;
        // Only a certified gate owned by the paced drawing thread earns the
        // measured margin. Native and unverified loops retain one ms.
        // Each bounded nap still returns to Java and services audio normally.
        const double margin = paced_verified && certified ? double(nap_margin_us()) : 1000.0;
        return remaining > margin ? int64_t(std::min(500.0, remaining-margin)) : 0;
    }
};

// All fields are transient numeric provenance, not Java roots or save data.
// The static-field deadline requires a completed owner paint after its anchor.
// The whole pure helper instead requires a prior owner paint and an unchanged
// draw count throughout this fresh bounded invocation.
struct NativeDeadlineEvidence {
    uint64_t activation=0,draws=0;
    int local=-1,canvas=0;
    int64_t value=0;
    double scale=0;
    bool bounded_delay=false;
    int64_t target_ms=0,last_ms=0;
    PollGateState poll;
    void reset(){*this={};}
    void record(uint64_t id,int slot,int64_t time,int shown,uint64_t count,double rate) {
        reset();
        if(!id||slot<0||time<0||shown<=0||!std::isfinite(rate)||rate<1.0)return;
        activation=id;local=slot;value=time;canvas=shown;draws=count;scale=rate;
    }
    bool owns(uint64_t id,int slot,int64_t time,int shown,uint64_t count,double rate) const {
        return !bounded_delay&&activation&&id==activation&&slot==local&&time==value&&shown==canvas&&
            count>draws&&rate==scale&&std::isfinite(rate)&&rate>=1.0;
    }
    void record_bounded_delay(uint64_t id,int64_t delay,int64_t now,int shown,uint64_t count,double rate) {
        reset();
        if(delay<2||delay>120||now<0||now>INT64_MAX-delay||!count)return;
        record(id,0,now,shown,count,rate);
        if(!activation)return;
        bounded_delay=true;target_ms=now+delay;last_ms=now;
    }
    bool owns_bounded_delay(uint64_t id,int64_t target,int shown,uint64_t count,double rate,int64_t now) const {
        return bounded_delay&&activation&&id==activation&&target==target_ms&&shown==canvas&&
            count==draws&&rate==scale&&std::isfinite(rate)&&rate>=1.0&&now>=last_ms;
    }
};
