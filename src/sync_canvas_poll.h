#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

struct SyncCanvasPollPattern {
    enum class Kind { None, LocalDeadline, LocalElapsed, StaticElapsed, YieldWithTail, PriorSleepElapsed,
                      YieldThenSleep, FieldPeriodYield } kind=Kind::None;
    int anchor_pc=0,repaint_pc=0,service_pc=0,poll_pc=0,compare_pc=0,sleep_pc=0;
    int period_slot=-1,stamp_slot=-1;
    int64_t period_ms=0;
    int outer_sleep_ms=0;
    bool strict_exit=false;
    int exit_slot=-1,restart_slot=-1;
    int period_cp=0;
    bool valid() const {return kind!=Kind::None;}
};

inline bool sync_canvas_poll_candidate_size(size_t bytes) {
    return bytes==61||bytes==68||bytes==76||bytes==99||bytes==131||bytes==188||bytes==1767;
}

// The whole method fixes the control-flow and monitor boundaries. Only
// constant-pool operands are wildcards. The caller resolves every operand
// used by the timing proof and verifies the exception table separately.
inline SyncCanvasPollPattern sync_canvas_poll_shape(const std::vector<uint8_t>& code,int flags) {
    constexpr int c=-1;
    constexpr int16_t deadline[]={
        0xb2,c,c,0x9a,0,0x2f,0xb8,c,c,0x14,c,c,0x61,0x40,0x2a,0xb6,
        c,c,0x2a,0xb6,c,c,0x1f,0xb8,c,c,0x94,0x9e,0,0x14,0x14,c,
        c,0xb8,c,c,0xa7,0xff,0xf2,0x59,0x4e,0xb6,c,c,0xa7,0xff,0xea,0xa7,
        0xff,0xd1,0xa7,0,4,0x57,0xb2,c,c,0xb6,c,c,0xb1,
    };
    constexpr int16_t local_elapsed[]={
        0x03,0xb3,c,c,0x09,0x40,0xb2,c,c,0x9a,0,0x52,0x14,c,c,0xb8,
        c,c,0xa7,0,4,0x4e,0xb2,c,c,0x99,0,6,0xa7,0xff,0xea,0xb2,
        c,c,0x9e,0,0x0b,0xb2,c,c,0x04,0x64,0xb3,c,c,0xb8,c,c,
        0x40,0x2a,0xb6,c,c,0x2a,0xb6,c,c,0xb8,c,c,0x1f,0x65,0x2a,0xb4,
        c,c,0x11,0x03,0xe8,0x68,0x10,0x0f,0x6c,0x85,0x94,0x9c,0xff,0xbb,0x14,c,
        c,0xb8,c,c,0xa7,0xff,0xe5,0x4e,0xa7,0xff,0xe1,0xb2,c,c,0x04,0xb6,
        c,c,0xb1,
    };
    constexpr int16_t static_elapsed[]={
        0x03,0xb3,c,c,0xb2,c,c,0x9a,0,0x35,0xb2,c,c,0x99,0,6,
        0xa7,0xff,0xf4,0x2a,0xb6,c,c,0x2a,0xb6,c,c,0xb8,c,c,0xb3,c,
        c,0xb8,c,c,0xb2,c,c,0x65,0x14,c,c,0x94,0x9c,0xff,0xd8,0x14,
        c,c,0xb8,c,c,0xa7,0xff,0xec,0x4c,0xa7,0xff,0xe8,0xb2,c,c,0x04,
        0xb6,c,c,0xb1,
    };
    constexpr int16_t polled_yield_tail[]={
        0x2a,0xb4,c,c,0x99,0,0x1e,0x2a,0xb7,c,c,0x3c,0x2a,0xb4,c,c,0x59,0x4d,
        0xc2,0x2a,0x1b,0xb5,c,c,0x2c,0xc3,0xa7,0,0x9e,0x4e,0x2c,0xc3,0x2d,0xbf,0x2a,4,
        0xb5,c,c,0x2a,0xbb,c,c,0x59,0xb7,c,c,0xb5,c,c,0x2a,0xb4,c,c,
        0x99,0,0x82,0xb8,c,c,0x40,0x2a,0xb7,c,c,0x2a,0xb6,c,c,0x2a,0xb6,c,
        c,0x14,c,c,0xb8,c,c,0xb8,c,c,0xb8,c,c,0x1f,0x65,0x14,c,c,
        0x94,0x9c,0,9,0xb8,c,c,0xa7,0xff,0xf1,0x2a,0xb4,c,c,0x99,0,0x32,0x2a,
        0x59,0xb4,c,c,0x85,0xb8,c,c,0x1f,0x65,0x61,0x88,0xb5,c,c,0x2a,0xb4,c,
        c,0x14,c,c,0x7f,9,0x94,0x9a,0,0x15,0x2a,0xb4,c,c,0x13,c,c,0xa1,
        0,0xb,0x2a,0xb4,c,c,0x10,0x1f,4,0x4f,0x2a,0x59,0xb4,c,c,0xa,0x61,0xb5,
        c,c,0xb8,c,c,0x14,c,c,0xb8,c,c,0xa7,0xff,0x85,0x59,0x4c,0xb6,c,
        c,0xa7,0xff,0x7d,0xb8,c,c,0xb1,
    };
    constexpr int16_t prior_sleep[]={
        0x2a,0xb4,c,c,0xb2,c,c,0xb6,c,c,0x09,0x40,0xb8,c,c,
        0xb2,c,c,0x9a,0,109,0xb8,c,c,0x03,0xb3,c,c,0x09,0x40,
        0xb2,c,c,0x9a,0,91,0xb8,c,c,0x5c,0x42,0x1f,0x65,
        0x11,0x03,0xe8,0xb2,c,c,0x6c,0x85,0x94,0x9e,0,59,
        0xb2,c,c,0xb3,c,c,0xb2,c,c,0x59,0xb3,c,c,
        0xb2,c,c,0x02,0x82,0x7e,0xb3,c,c,0x21,0x40,
        0x2a,0xb6,c,c,0x2a,0xb6,c,c,0x14,c,c,0xb8,c,c,
        0xa7,0,4,0x57,0xb8,c,c,0xb2,c,c,0x04,0x60,0xb3,c,c,
        0xa7,0xff,0xb2,0x14,c,c,0xb8,c,c,0xa7,0xff,0xa9,0x57,
        0xa7,0xff,0xa5,0xa7,0xff,0x93,0xb8,c,c,0xb1,
    };
    constexpr int16_t yield_then_sleep[]={
        0x2a,0xb4,c,c,0x99,0,63,0x2a,0xb4,c,c,0x9a,0xff,0xf5,
        0xb8,c,c,0xb3,c,c,0xb2,c,c,0xb3,c,c,0x2a,0xb6,c,c,0x2a,0xb6,c,c,
        0xb8,c,c,0xb2,c,c,0x65,0x14,c,c,0x94,0x9c,0,9,0xb8,c,c,0xa7,0xff,0xef,
        0x14,c,c,0xb8,c,c,0xa7,0xff,0xc4,0x4c,0xa7,0xff,0xc0,0x2a,0xb4,c,c,0x04,0xb6,c,c,0xb1,
    };
    constexpr int16_t field_period_yield[]={
        0xb8,c,c,0x40,0x2a,0xb6,c,c,0x2a,0xb6,c,c,
        0xb8,c,c,0x1f,0x65,0xb2,c,c,0x85,0x94,0x9c,0,9,
        0xb8,c,c,0xa7,0xff,0xf0,0xa7,0xff,0xe1,
        0x4c,0xb2,c,c,0xbb,c,c,0x59,0xb7,c,c,0x12,c,0xb6,c,c,
        0x2b,0xb6,c,c,0xb6,c,c,0xb6,c,c,0xb6,c,c,0x2b,0xb6,c,c,0xb1,
    };
    const auto same=[](int16_t expected,uint8_t actual){return expected==c||expected==actual;};
    const auto matches=[&](const auto& bytes,int expected_flags){
        return flags==expected_flags&&code.size()==sizeof(bytes)/sizeof(*bytes)&&
            std::equal(std::begin(bytes),std::end(bytes),code.begin(),same);
    };
    using Kind=SyncCanvasPollPattern::Kind;
    if(matches(field_period_yield,0x0011)) {
        SyncCanvasPollPattern p{Kind::FieldPeriodYield,0,5,9,12,21,-1};
        p.period_cp=(int(code[18])<<8)|code[19];
        return p;
    }
    if(matches(prior_sleep,0x0011))return {Kind::PriorSleepElapsed,36,80,84,36,51,90};
    if(matches(polled_yield_tail,0x0011))return {Kind::YieldWithTail,57,66,70,82,90,76,-1,-1,0,20};
    if(matches(yield_then_sleep,0x0001))return {Kind::YieldThenSleep,14,27,31,34,44,57,-1,-1,0,10};
    if(matches(deadline,0x0031))return {Kind::LocalDeadline,6,15,19,23,26,33};
    if(matches(local_elapsed,0x0001))return {Kind::LocalElapsed,45,50,54,57,74,81,-1,-1,0,10};
    if(matches(static_elapsed,0x0001))return {Kind::StaticElapsed,27,20,24,33,43,50};
    return {};
}

// Some workers compute their local deadline at the start of a longer
// update. Keep that update opaque, but verify its instruction boundaries,
// branches and local stores before trusting the common repaint/poll tail.
template<class Length>
SyncCanvasPollPattern sync_canvas_update_poll_shape(const std::vector<uint8_t>& code,int flags,Length length) {
    if(code.size()!=1767||flags!=0x0011)return {};
    constexpr int c=-1,anchor=3,paint=1702,poll=1710,end=1727;
    constexpr int16_t head[]={0xa7,6,0xdc,0xb8,c,c,0x14,c,c,0x61,0x40};
    constexpr int16_t tail[]={
        0x2a,0xb6,c,c,0x2a,0xb6,c,c,0x1f,0xb8,c,c,0x94,0x9b,0,0x0c,
        0x14,c,c,0xb8,c,c,0xa7,0xff,0xf2,0xa7,0,0x1d,
    };
    const auto same=[](int16_t expected,uint8_t actual){return expected==c||expected==actual;};
    if(!std::equal(std::begin(head),std::end(head),code.begin(),same)||
       !std::equal(std::begin(tail),std::end(tail),code.begin()+paint,same))return {};
    const int size=int(code.size());
    std::vector<bool> boundaries(code.size(),false);
    std::vector<int> edges;
    const auto offset4=[&](int at){
        const uint32_t value=(uint32_t(code[at])<<24)|(uint32_t(code[at+1])<<16)|
            (uint32_t(code[at+2])<<8)|code[at+3];
        return value&0x80000000u?int64_t(value)-0x100000000LL:value;
    };
    const auto edge=[&](int pc,int64_t target) {
        if(target<0||target>=size||(target>anchor&&target<11)||
           (target>paint&&target<=end&&pc!=1715&&pc!=1724))return false;
        edges.push_back(int(target));
        return true;
    };
    for(int pc=0;pc<size;) {
        const int op=code[pc],n=length(code,size_t(pc));
        if(n<=0||n>size-pc||op==0xa8||op==0xa9||op==0xc4||op==0xc8||op==0xc9)return {};
        boundaries[pc]=true;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(n!=3||!edge(pc,pc+int16_t((int(code[pc+1])<<8)|code[pc+2])))return {};
        } else if(op==0xaa||op==0xab) {
            const int start=(pc+4)&~3,header=op==0xaa?12:8,stride=op==0xaa?4:8;
            if(start+header>pc+n||(pc+n-start-header)%stride||!edge(pc,pc+offset4(start)))return {};
            for(int slot=start+header;slot<pc+n;slot+=stride)
                if(!edge(pc,pc+offset4(slot+(op==0xab?4:0))))return {};
        }
        if(pc>=11&&pc<paint) {
            int local=-1,width=1;
            if((op>=0x36&&op<=0x3a)||op==0x84) {
                if(n<2)return {};
                local=code[pc+1];width=(op==0x37||op==0x39)?2:1;
            } else if(op>=0x3b&&op<=0x4e) {
                local=(op-0x3b)%4;width=(op>=0x3f&&op<=0x42)||(op>=0x47&&op<=0x4a)?2:1;
            }
            if(local>=0&&local<=2&&local+width>1)return {};
        }
        pc+=n;
    }
    if(!boundaries[anchor]||!boundaries[paint]||!boundaries[end])return {};
    for(int target:edges)if(!boundaries[target])return {};
    SyncCanvasPollPattern p{SyncCanvasPollPattern::Kind::LocalDeadline,anchor,1703,1707,poll+1,1714,1721};
    p.strict_exit=true;
    return p;
}

struct SyncCanvasPollState {
    const void* method=nullptr;
    std::size_t depth=0;
    int canvas=0;
    uint32_t generation=0;
    uint64_t epoch=0,draws=0,request=0,paint_id=0,draw_id=0,clock_offset=0;
    int64_t started_us=0,anchor_ms=-1,sample_ms=-1,due_us=0,wake_us=0;
    bool at_sleep=false;
    int64_t first_sleep_us=0;
    int64_t period_ms=0;
};
