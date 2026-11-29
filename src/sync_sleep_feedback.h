#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct SyncSleepFeedback {
    int before=0,after=0,elapsed=0,error=0,debt=0,period=0;
    static constexpr int paint_pc=12,sleep_pc=22,shortfall_pc=100,overrun_pc=143;
};

// The elapsed field retains the real clock difference. Only the two error
// calculations for the private sleep budget may receive the measured cut.
template<class Call,class Handlers,class Catch>
SyncSleepFeedback recognize_sync_sleep_feedback(const std::vector<uint8_t>& code,int flags,
        Call call,const Handlers& handlers,Catch caught) {
    constexpr int16_t shape[]={
        // Clock, synchronous paint, yield and one sleep from the carried budget.
        0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb8,
        -1,-1,0x2a,0xb4,-1,-1,0xb8,-1,-1,0xa7,0,32,0x4c,0xb2,-1,-1,
        0xbb,-1,-1,0x59,0xb7,-1,-1,0x12,-1,0xb6,-1,-1,0x2b,0xb6,-1,-1,
        0xb6,-1,-1,0xb6,-1,-1,0xb6,-1,-1,
        // Publish the real elapsed value before comparing it with the period.
        0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,
        0x65,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x85,0x94,0x9c,0,33,
        // Below period: add the shortfall. Above period: subtract the overrun,
        // clamped at zero. Equal period: keep the prior sleep budget.
        0x2a,0x2a,0xb4,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,
        0x2a,0x59,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x61,0xb5,-1,-1,0xa7,0xff,0x8b,
        0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x85,0x94,0x9e,0xff,0x7e,
        0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x85,0x65,0xb5,-1,-1,
        0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x65,0x09,0x94,0x9e,0,19,
        0x2a,0x59,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0xa7,0xff,0x52,
        0x2a,0x09,0xb5,-1,-1,0xa7,0xff,0x4a,
    };
    static_assert(sizeof(shape)/sizeof(shape[0])==185);
    if(code.size()!=185||flags!=0x0011||handlers.size()!=1)return {};
    for(size_t i=0;i<code.size();++i)if(shape[i]>=0&&shape[i]!=code[i])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto& h=handlers.front();
    if(h.start!=18||h.end!=25||h.pc!=28||!caught(h.catch_cp)||
       !call(cp(1),"currentTimeMillis")||cp(58)!=cp(1)||!call(cp(8),"repaint")||
       !call(cp(12),"serviceRepaints")||!call(cp(15),"yield")||!call(cp(22),"sleep"))return {};
    const SyncSleepFeedback p{cp(4),cp(61),cp(74),cp(101),cp(19),cp(82)};
    const int refs[]={p.before,p.after,p.elapsed,p.error,p.debt,p.period};
    for(size_t i=0;i<6;++i){
        if(!refs[i])return {};
        for(size_t j=0;j<i;++j)if(refs[i]==refs[j])return {};
    }
    if(cp(66)!=p.after||cp(70)!=p.before)return {};
    for(int pc:{78,97,121,135})if(cp(pc)!=p.elapsed)return {};
    for(int pc:{110,144,152,167})if(cp(pc)!=p.error)return {};
    for(int pc:{106,114,148,163,171,179})if(cp(pc)!=p.debt)return {};
    for(int pc:{92,125,139})if(cp(pc)!=p.period)return {};
    return p;
}

struct SyncSleepFeedbackState {
    const void* method=nullptr;
    // Resolved instance slots. The binding verifies private feedback field uses.
    int before=-1,after=-1,elapsed=-1,debt=-1,period=-1;
    int service_pc=-1,sleep_pc=-1;
    bool publishes_anchor=false;
    int canvas=0,nominal_ms=0;
    uint32_t generation=0;
    size_t depth=0;
    uint64_t draw=0,epoch=0,disruptions=0;
    int64_t clock_epoch=0,anchor_ms=0,requested_ms=0,start_us=0,due_us=0,waited_us=0;
    void cancel(){draw=0;due_us=waited_us=0;}
};
