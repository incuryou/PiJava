#pragma once
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>
#include "paint_bracket_sleep.h"

// Call and field answers come from actual loaded member resolution. In
// particular Repaint must resolve to Canvas's native ()V implementation;
// Work is a non-native instance ()V call, never an arbitrary API name.
enum class LongFrameCall {Clock,Sleep,Repaint,Work,Trace,Blocking};
struct LongFrameSleepPattern {
    enum class CanvasDelay { None, Fixed, Leading, Rectangle };
    int kind=0,loop_pc=-1,start_pc=-1,end_pc=-1,repaint_pc=-1,sleep_pc=-1,backedge_pc=-1;
    int anchor_field=0,period_field=0,guard_field=0,exit_field=0;
    int period_ms=0,base_ms=0,step_ms=0,request_local=-1;
    int option_slot=-1,scene_slot=-1,pause_slot=-1,running_slot=-1;
    int sample_field=0,scene_field=0,scene_value=0;
    const void* repaint_helper=nullptr;
    const void* repaint_wrapper=nullptr;
    int service_pc=-1;
    const void* sleep_wrapper=nullptr;
    CanvasDelay canvas_delay=CanvasDelay::None;
    int holder_field=0;
    int seat_array_field=0,served_array_field=0;
    int phase_holder_slot=-1,phase_owner=-1,phase_slot=-1;
    bool direct_canvas_sleep() const {return canvas_delay!=CanvasDelay::None;}
    bool valid() const {return (kind!=0||direct_canvas_sleep())&&sleep_pc>=0;}
    bool split_sleep() const {return kind==3||complement_sleep();}
    bool complement_sleep() const {return kind==14;}
    bool leading_remainder() const {return kind==18;}
    bool wrapped_repaint_gate() const {return kind==16;}
    bool nested_split_remainder() const {return kind==17;}
    bool repaint_deadline() const {return kind==4||static_repaint_deadline()||paint_bracket()||regular_repaint_sleep()||static_int_repaint()||sync_remainder()||direct_canvas_sleep()||wrapped_repaint_gate()||nested_split_remainder()||leading_remainder();}
    bool static_repaint_deadline() const {return kind==5;}
    bool paint_bracket() const {return kind==6;}
    bool regular_repaint_sleep() const {return kind==7;}
    bool static_int_repaint() const {return kind==8||kind==9;}
    bool sync_remainder() const {return service_pc>=0;}
    bool static_sync_deadline() const {return kind==14||kind==15||kind==16;}
    bool scene_sleep() const {return kind==10;}
    bool synchronous_canvas_sleep() const {return kind==13;}
};

// Pure source certificate, not a runtime admission decision. eligible_method
// must certify an ordinary non-static/non-native/non-synchronized run()V on
// the visible Canvas. Runtime separately checks receiver/owner/generation,
// request identity, completed paint, Java values, interrupts and the guard.
// field_kind: 1=nonvolatile instance long; 2=nonvolatile instance B/S/C/I;
// 3=nonvolatile instance boolean; 4=nonvolatile static long in this class.
// is_catch accepts only the resolved
// exception classes that the caller can preserve through ordinary dispatch.
// Handlers expose start/end/pc/catch_cp, matching the VM Method representation.
template<class Length,class IsCall,class FieldKind,class Constant,class Handlers,class IsCatch>
LongFrameSleepPattern recognize_long_frame_sleep(const std::vector<uint8_t>& c,bool eligible_method,
        Length length,IsCall is_call,FieldKind field_kind,Constant constant,
        const Handlers& handlers,IsCatch is_catch) {
    if(!eligible_method||c.empty()||c.size()>size_t(std::numeric_limits<int>::max()))return {};
    const int n=int(c.size());
    auto op=[&](int p,int b){return p>=0&&p<n&&c[size_t(p)]==b;};
    auto cp=[&](int p){return p>=0&&p+1<n?(int(c[size_t(p)])<<8)|c[size_t(p+1)]:-1;};
    auto jump=[&](int p){return p>=0&&p+2<n?p+int16_t(cp(p+1)):-1;};
    if(n==2069) {
        constexpr int operand=-1;
        constexpr int16_t head[]={
            0x2a,0xb4,operand,operand,0x99,0x07,0xeb,
            0x2a,0x59,0xb4,operand,operand,0x04,0x60,0xb5,operand,operand,
            0x2a,0xb4,operand,operand,0x12,operand,0xa4,0,8,0x2a,0x03,0xb5,operand,operand,
            0xb8,operand,operand,0x5c,0xb3,operand,operand,0xb2,operand,operand,0xb2,operand,operand,
            0x61,0x94,0x9b,0x07,0xb4,0xb2,operand,operand,0x58,0xb2,operand,operand,0x58,
            0xb8,operand,operand,0xb3,operand,operand,
        };
        constexpr int16_t tail[]={
            0x2a,0xb6,operand,operand,0xb2,operand,operand,0xb8,operand,operand,
            0xa7,0xf8,0x18,0x57,0xa7,0xf8,0x14,
        };
        auto matches=[&](int from,const auto& bytes){
            for(const int16_t byte:bytes){
                if(byte!=operand&&!op(from,byte))return false;
                ++from;
            }
            return true;
        };
        // The update body remains opaque. The only changed decision is the
        // gate after the original clock sample, reached from the proven sleep.
        if(!matches(0,head)||!matches(2014,tail)||handlers.size()!=4)return {};
        const auto& retry=handlers[1];
        if(retry.start!=7||retry.end!=2024||retry.pc!=2027||!is_catch(retry.catch_cp))return {};
        for(size_t i:{size_t(0),size_t(2),size_t(3)})
            if(handlers[i].start<2031||handlers[i].end>n||handlers[i].pc<2031||handlers[i].pc>=n)return {};
        const int guard=cp(2),counter=cp(10),sample=cp(36),anchor=cp(39),period=cp(42),clock=cp(32);
        if(field_kind(guard)!=3||field_kind(counter)!=2||field_kind(sample)!=4||
           field_kind(anchor)!=4||field_kind(period)!=4||anchor==sample||anchor==period||sample==period||
           cp(15)!=counter||cp(19)!=counter||cp(29)!=counter||constant(c[22],false)!=65532||
           cp(50)!=sample||cp(54)!=anchor||cp(61)!=anchor||cp(2019)!=period||cp(58)!=clock||
           !is_call(clock,LongFrameCall::Clock)||!is_call(cp(2016),LongFrameCall::Repaint)||
           !is_call(cp(2022),LongFrameCall::Sleep))return {};
        LongFrameSleepPattern result;
        result.kind=5;result.loop_pc=0;result.start_pc=57;result.end_pc=45;result.backedge_pc=2024;
        result.repaint_pc=2015;result.sleep_pc=2021;result.guard_field=guard;
        result.anchor_field=anchor;result.sample_field=sample;result.period_field=period;result.period_ms=50;
        return result;
    }
    auto local=[&](int& p,int generic,int compact){
        if(p<0||p>=n)return -1;
        const int b=c[size_t(p++)];
        if(b>=compact&&b<compact+4)return b-compact;
        return b==generic&&p<n?int(c[size_t(p++)]):-1;
    };
    auto long_value=[&](int& p)->int64_t {
        if(op(p,0x09)||op(p,0x0a))return c[size_t(p++)]-0x09;
        if(op(p,0x14)&&p+2<n){const auto v=constant(cp(p+1),true);p+=3;return v;}
        return -1;
    };
    auto int_value=[&](int& p)->int64_t {
        if(p>=0&&p<n&&c[size_t(p)]>=0x02&&c[size_t(p)]<=0x08)return int(c[size_t(p++)])-3;
        if(op(p,0x10)&&p+1<n){const int v=int8_t(c[size_t(p+1)]);p+=2;return v;}
        if(op(p,0x11)&&p+2<n){const int v=int16_t(cp(p+1));p+=3;return v;}
        if(op(p,0x12)&&p+1<n){const auto v=constant(c[size_t(p+1)],false);p+=2;return v;}
        if(op(p,0x13)&&p+2<n){const auto v=constant(cp(p+1),false);p+=3;return v;}
        return std::numeric_limits<int64_t>::min();
    };
    // Decode the complete method before following any edge. A second timing
    // call is disqualifying even when it is in a normally untaken setup arm.
    std::vector<int> boundaries(size_t(n)+1,0);
    std::vector<std::pair<int,int>> edges;
    int sleeps=0,repaints=0,clocks=0;
    for(int p=0;p<n;) {
        const int b=c[size_t(p)],len=length(c,p);
        if(len<=0||len>n-p||b>0xc9||b==0xba)return {};
        boundaries[size_t(p)]=len;
        if((b>=0x99&&b<=0xa7)||b==0xc6||b==0xc7) {
            if(len!=3)return {};
            edges.emplace_back(p,jump(p));
        } else if(b==0xa8||b==0xa9||b==0xaa||b==0xab||b==0xc2||b==0xc3||b==0xc4||b==0xc8||b==0xc9)return {};
        if(b>=0xb6&&b<=0xb9) {
            if(len<3)return {};
            const int member=cp(p+1);
            if(is_call(member,LongFrameCall::Blocking))return {};
            if(is_call(member,LongFrameCall::Sleep)){if(b!=0xb8)return {};++sleeps;}
            if(is_call(member,LongFrameCall::Repaint)){if(b!=0xb6)return {};++repaints;}
            if(is_call(member,LongFrameCall::Clock)){if(b!=0xb8)return {};++clocks;}
        }
        p+=len;
    }
    boundaries[size_t(n)]=1;
    if(sleeps!=1||repaints!=1)return {};
    for(const auto& e:edges)if(e.second<0||e.second>=n||!boundaries[size_t(e.second)])return {};
    for(const auto& h:handlers)if(h.start<0||h.end<=h.start||h.end>n||h.pc<0||h.pc>=n||
        !boundaries[size_t(h.start)]||!boundaries[size_t(h.end)]||!boundaries[size_t(h.pc)]||
        h.catch_cp<=0||!is_catch(h.catch_cp))return {};
    auto invoke=[&](int& p,int byte,LongFrameCall kind) {
        if(!op(p,byte)||!is_call(cp(p+1),kind))return false;
        p+=3;return true;
    };
    auto field=[&](int& p,int byte,int kind) {
        if(!op(p,byte)||field_kind(cp(p+1))!=kind)return 0;
        const int value=cp(p+1);p+=3;return value;
    };
    // A: timestamp field is intentionally reused for elapsed and the clamp.
    // This entire method is closed, including its sole catch-and-retry arm.
    if(clocks==2) {
        LongFrameSleepPattern r;r.kind=1;r.loop_pc=0;
        int p=0;
        if(!op(p++,0x2a))return {};
        r.start_pc=p;if(!invoke(p,0xb8,LongFrameCall::Clock))return {};
        r.anchor_field=field(p,0xb5,1);if(!r.anchor_field||!op(p++,0x2a))return {};
        if(p>=n||(c[size_t(p)]!=0xb6&&c[size_t(p)]!=0xb7)||!is_call(cp(p+1),LongFrameCall::Work))return {};
        p+=3;if(!op(p++,0x2a))return {};
        r.repaint_pc=p;if(!invoke(p,0xb6,LongFrameCall::Repaint)||!op(p++,0x2a))return {};
        r.end_pc=p;if(!invoke(p,0xb8,LongFrameCall::Clock)||!op(p++,0x2a)||field(p,0xb4,1)!=r.anchor_field||
            !op(p++,0x65)||field(p,0xb5,1)!=r.anchor_field||!op(p++,0x2a)||field(p,0xb4,1)!=r.anchor_field)return {};
        const auto period=long_value(p);if(period<121||period>250)return {};
        r.period_ms=int(period);
        if(!op(p++,0x94)||!op(p,0x9b))return {};
        const int clamp_branch=p,after_clamp=jump(p);p+=3;
        if(!op(p++,0x2a)||long_value(p)!=period||field(p,0xb5,1)!=r.anchor_field||p!=after_clamp)return {};
        const int request=p;
        if(long_value(p)!=period||!op(p++,0x2a)||field(p,0xb4,1)!=r.anchor_field||!op(p++,0x65))return {};
        r.sleep_pc=p;if(!invoke(p,0xb8,LongFrameCall::Sleep))return {};
        const int after_sleep=p;
        r.backedge_pc=p;if(!op(p,0xa7)||jump(p)!=r.loop_pc)return {};
        p+=3;const int handler_pc=p;
        const int exception=local(p,0x3a,0x4b);
        if(exception<=0||local(p,0x19,0x2a)!=exception||!invoke(p,0xb6,LongFrameCall::Trace))return {};
        const int catch_backedge=p;
        if(!op(p,0xa7)||jump(p)!=r.loop_pc||p+3!=n||handlers.size()!=1)return {};
        const auto& h=handlers[0];
        if(h.pc!=handler_pc||h.end!=after_sleep||(h.start!=r.loop_pc&&h.start!=request))return {};
        for(const auto& e:edges)if(e.first!=clamp_branch&&e.first!=r.backedge_pc&&e.first!=catch_backedge)return {};
        return r;
    }
    if(clocks!=0)return {};
    // B: affine integral period, with a guarded pure backedge. Setup/exit
    // work stays opaque and is never part of an admitted dynamic cycle.
    LongFrameSleepPattern r;r.kind=2;
    int p=0;
    if(op(p,0x2a)&&op(p+1,0x03)&&op(p+2,0xb5)) {
        p+=2;if(!field(p,0xb5,2))return {};
    }
    r.loop_pc=p;
    if(!op(p++,0x2a))return {};
    r.exit_field=field(p,0xb4,3);if(!r.exit_field)return {};
    int entry_branch=-1,exit_branch=-1,exit_pc=-1;
    if(op(p,0x04)) {
        ++p;entry_branch=p;
        if(op(p,0xa0)) {
            const int body=jump(p);p+=3;exit_branch=p;
            if(!op(p,0xa7))return {};
            exit_pc=jump(p);p+=3;if(p!=body)return {};
        } else if(op(p,0x9f)) {
            // javac may branch directly to exit on exit == true.
            exit_pc=jump(p);p+=3;
        } else return {};
    } else {
        entry_branch=p;
        if(!op(p,0x9a))return {};
        exit_pc=jump(p);p+=3;
    }
    const int body_pc=p;
    if(!op(p++,0x2a))return {};
    r.repaint_pc=p;if(!invoke(p,0xb6,LongFrameCall::Repaint))return {};
    const auto base=int_value(p);if(base<121||base>250||!op(p++,0x2a))return {};
    r.base_ms=int(base);r.period_field=field(p,0xb4,2);if(!r.period_field)return {};
    const auto step=int_value(p);if(step<1||step>250)return {};
    r.step_ms=int(step);
    if(!op(p++,0x68)||!op(p++,0x64)||!op(p++,0x85))return {};
    r.request_local=local(p,0x37,0x3f);
    const int sleep_begin=p;
    if(r.request_local<=0||local(p,0x16,0x1e)!=r.request_local)return {};
    r.sleep_pc=p;if(!invoke(p,0xb8,LongFrameCall::Sleep))return {};
    const int after_sleep=p;
    if(!op(p++,0x2a))return {};
    r.guard_field=field(p,0xb4,3);
    if(!r.guard_field||r.guard_field==r.exit_field||!op(p,0x9a))return {};
    const int guard_branch=p;r.backedge_pc=jump(p);p+=3;
    const int guarded_begin=p;
    if(r.backedge_pc<=guarded_begin||exit_pc<=r.backedge_pc||!op(r.backedge_pc,0xa7)||!op(n-1,0xb1))return {};
    const bool shared_retry=jump(r.backedge_pc)!=r.loop_pc;
    const int retry_pc=shared_retry?jump(r.backedge_pc):r.backedge_pc;
    // The only supported extra pure edge is a forward goto joining the
    // catch retry. It must skip the catch's astore, never execute it or
    // enter the period/sleep body. The handler check below proves the join.
    if(shared_retry&&(retry_pc<=r.backedge_pc+3||retry_pc>=exit_pc||
        !op(retry_pc,0xa7)||jump(retry_pc)!=r.loop_pc))return {};
    // Only the original ordinary sleep catch may re-enter the loop. Other
    // catches must be entirely within the guard=false arm, never its entry.
    std::vector<int> catch_backedges;
    bool sleep_handler=false;
    for(const auto& h:handlers) {
        if(h.start<=r.sleep_pc&&h.end>r.sleep_pc) {
            if(sleep_handler||h.start<body_pc||h.start>sleep_begin||h.end<after_sleep||h.end>r.backedge_pc||
                h.pc!=r.backedge_pc+3||h.pc>=exit_pc)return {};
            int q=h.pc;const int exception=local(q,0x3a,0x4b);
            if(exception<=0||!op(q,0xa7)||jump(q)!=r.loop_pc||q+3!=exit_pc||
                (shared_retry&&q!=retry_pc))return {};
            catch_backedges.push_back(q);sleep_handler=true;
        } else if(h.start<guarded_begin||h.end>r.backedge_pc||h.pc<guarded_begin||h.pc>=r.backedge_pc)return {};
    }
    if(!sleep_handler)return {};
    for(const auto& e:edges) {
        const int from=e.first,to=e.second;
        bool caught=false;for(int back:catch_backedges)if(from==back)caught=true;
        if(from==entry_branch||from==exit_branch||from==guard_branch||from==r.backedge_pc||caught)continue;
        // Opaque setup/exit branches never enter a certified instruction or
        // form another loop. The only allowed retry is the validated catch.
        if(from<guarded_begin||from>=r.backedge_pc||to<guarded_begin||to<=from||
            (to>=r.backedge_pc&&to!=exit_pc))return {};
    }
    // The tail reached on exit is straight-line return work; a handler entry
    // after the pure backedge may not be reached by normal fallthrough.
    if(r.backedge_pc+3>=exit_pc)return {};
    return r;
}
