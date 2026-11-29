#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>

// A short, pure Java helper may recheck the same deadline after a shortened
// owned-frame sleep. Preserve the Java code and repay only its removed time.
struct CompoundSleepPattern {
    int kind=0,anchor_cp=-1,period_cp=-1,elapsed_local=-1;
    int sleep=-1,positive=-1,after=-1,handler=-1,ready=-1;
    int64_t constant_ms=0;
    bool valid()const{return kind!=0;}
};
struct OwnedClockWait {
    bool active=false;
    bool anchor_instance=false; // Optional instance anchor guard.
    const void* origin=nullptr; // Transient admission identity; never dereferenced or saved.
    int canvas=0,cap=0,anchor_owner=-1,anchor_slot=-1,period_owner=-1,period_slot=-1;
    uint32_t canvas_generation=0;
    int deadline_midlet=0;
    uint32_t deadline_midlet_generation=0;
    int deadline_canvas_slot=-1,deadline_thread_slot=-1;
    uint64_t deadline_request=0;
    bool deadline_painted=false;
    bool deadline_requires_paint=false;
    bool rechecked_deadline=false;
    int carried_subtract_pc=-1;
    int carried_local_slot=-1;
    int64_t carried_local_value=0;
    int step_active_slot=-1;
    uint64_t draws=0,epoch=0;
    uint64_t serial_task=0,serial_epoch=0; // Optional synchronous SerialRun identity.
    int64_t anchor=0,period=0,target_us=0,clock_epoch=0,started_us=0,credit_due_us=0,wake_due_us=0;
    double scale=0;
    // Optional local-clock protocol. Old compound/poll receipts leave these unset.
    int local_anchor=-1,local_elapsed=-1,local_sleep_pc=-1,canvas_lock_depth=0;
    std::size_t local_depth=0;
    uint64_t local_cycle=0;
    int64_t local_elapsed_value=0;
    bool preserves_deadline() const {return deadline_requires_paint||rechecked_deadline||carried_local_slot>=0;}
    void reset(){*this={};}
};

struct RecurringFrameWait {
    int anchor_cp=0,canvas_cp=0,thread_cp=0;
    int64_t period_ms=0;
    int sleep=-1,try_start=-1,handler=-1;
    bool requires_paint=false;
    int carried_subtract_pc=-1;
};

// An instance loop carries its scheduled frame end into the next iteration.
// Decode the original control flow and the repeated field/constant operands.
// Resolve member identities and the live owned frame separately in the VM.
template<class Call,class Constant>
RecurringFrameWait recognize_recurring_frame_wait(const std::vector<uint8_t>& code,Call call,Constant constant){
    static constexpr int operand=-1;
    static constexpr int16_t shape[]={
        // Initialize a zero deadline from currentTimeMillis().
        0xa7,0,3,0x2a,0xb4,operand,operand,0x09,0x94,0x9a,0,10,
        0x2a,0xb8,operand,operand,0xb5,operand,operand,
        // Increment the update counter and request a Canvas repaint.
        0xb2,operand,operand,0x04,0x60,0xb3,operand,operand,
        0x2a,0xb4,operand,operand,0xb6,operand,operand,
        // Read time, compute elapsed, then store the current timestamp.
        0xb8,operand,operand,0x40,0x1f,0x2a,0xb4,operand,operand,0x65,0x42,
        0x2a,0x1f,0xb5,operand,operand,
        // When elapsed < period, store now + (period - elapsed), then sleep.
        0x21,0x14,operand,operand,0x94,0x9c,0,31,0x14,operand,operand,
        0x21,0x65,0x37,5,0x2a,0x59,0xb4,operand,operand,0x16,5,0x61,
        0xb5,operand,operand,0x2a,0xb4,operand,operand,0x57,0x16,5,0xb8,operand,operand,
        // Normal and exception paths both return to the loop header.
        0xa7,0,11,0x4c,0x2b,0xb6,operand,operand,0xa7,0,3,0xa7,0xff,0xa2,
    };
    constexpr size_t full_size=sizeof(shape)/sizeof(*shape), counter_start=19, counter_end=27;
    const bool counted=code.size()==full_size;
    const size_t skipped=counted?0:counter_end-counter_start;
    if(code.size()!=full_size-skipped)return {};
    auto offset=[&](size_t pc){return pc>=counter_end?pc-skipped:pc;};
    for(size_t i=0;i<full_size;++i){
        if(!counted&&i>=counter_start&&i<counter_end)continue;
        const int expected=i==full_size-1?shape[i]+int(skipped):shape[i];
        if(expected!=operand&&code[offset(i)]!=expected)return {};
    }
    auto cp=[&](size_t pc){const auto pos=offset(pc);return (int(code[pos+1])<<8)|code[pos+2];};
    const int anchor=cp(4);
    if(!anchor||cp(16)!=anchor||cp(40)!=anchor||cp(47)!=anchor||cp(67)!=anchor||cp(73)!=anchor||
       (counted&&cp(19)!=cp(24))||cp(13)!=cp(34)||cp(51)!=cp(58)||
       !call(cp(13),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(31),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(83),"java/lang/Thread","sleep","(J)V")||
       !call(cp(91),"java/lang/Throwable","printStackTrace","()V"))return {};
    const int64_t period=constant(cp(51));
    if(period<8||period>120)return {};
    return {anchor,cp(28),cp(77),period,int(offset(83)),int(offset(27)),int(offset(89)),!counted};
}

template<class Call,class Constant>
CompoundSleepPattern recognize_compound_sleep(const std::vector<uint8_t>& c,int sleep,Call call,Constant constant){
    const int n=int(c.size());if(n<20||n>64)return {};
    auto op=[&](int p,int v){return p>=0&&p<n&&c[p]==v;};
    auto cp=[&](int p){return p>=0&&p+2<n?(int(c[p+1])<<8)|c[p+2]:-1;};
    auto jump=[&](int p){return p+int16_t(cp(p));};
    auto invoke=[&](int& p,int k){if(!op(p,184)||!call(cp(p),k))return false;p+=3;return true;};
    auto local=[&](int& p,int generic,int first){if(p<0||p>=n)return -1;if(c[p]>=first&&c[p]<=first+3)return c[p++]-first;if(op(p,generic)&&p+1<n){int v=c[p+1];p+=2;return v;}return -1;};
    int p=0;if(!invoke(p,0)||!op(p,178))return {};const int anchor=cp(p);p+=3;
    // while(clock()<staticDeadline){yield();sleep(constant);} catch{retry;}
    if(op(p,148)&&op(p+1,156)){
        const int ready=jump(p+1);p+=4;
        if(!invoke(p,1))return {};const int positive=p;
        if(!op(p,20))return {};const int64_t duration=constant(cp(p));p+=3;
        if(duration<8||duration>120||p!=sleep||!invoke(p,2))return {};
        const int after=p;if(!op(p,167)||jump(p)!=0)return {};p+=3;const int handler=p;
        // No handler side effects: discard/store exception, then original retry.
        if(op(p,87))++p;else if(local(p,58,75)<0)return {};
        if(!op(p,167)||jump(p)!=0||p+3!=ready)return {};
        p=ready;
        if(op(p,184))p+=3; // Opaque original tail executes after the wait.
        if(!op(p,177)||p+1!=n)return {};
        CompoundSleepPattern v;v.kind=1;v.anchor_cp=anchor;v.constant_ms=duration;v.sleep=sleep;
        v.positive=positive;v.after=after;v.handler=handler;v.ready=ready;return v;
    }
    // elapsed=clock()-staticAnchor; if(elapsed<staticPeriod) sleep(period-elapsed).
    if(!op(p++,101)||!op(p++,92))return {};const int elapsed=local(p,55,63);
    if(elapsed<0||!op(p,178))return {};const int period=cp(p);p+=3;
    if(!op(p++,133)||!op(p++,148)||!op(p,156))return {};const int ready=jump(p);p+=3;const int positive=p;
    if(!op(p,178)||cp(p)!=period)return {};p+=3;
    if(!op(p++,133)||local(p,22,30)!=elapsed||!op(p++,101)||p!=sleep||!invoke(p,2))return {};
    const int after=p;if(!op(p++,177))return {};const int handler=p;
    if(!op(p++,87)||!op(p++,177)||p!=ready||!invoke(p,1)||!op(p++,177)||p!=n)return {};
    CompoundSleepPattern v;v.kind=2;v.anchor_cp=anchor;v.period_cp=period;v.elapsed_local=elapsed;
    v.sleep=sleep;v.positive=positive;v.after=after;v.handler=handler;v.ready=ready;return v;
}
