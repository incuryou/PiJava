#pragma once
#include "local_sleep_gate.h"
#include <cstddef>
struct LocalSleepGateState {
    const void* method=nullptr;
    LocalSleepGatePattern pattern;
    uint64_t cycle=0,request=0,draws=0,epoch=0;
    uint32_t canvas_generation=0;
    int canvas=0,cap=0;
    int period_owner=-1,period_slot=-1,stop_owner=-1,stop_slot=-1;
    size_t depth=0;
    int64_t start_ms=0,start_us=0,anchor=0,deadline_ms=0,latest_ms=0,clock_epoch=0;
    uint64_t published_clock_offset=0;
    int64_t paint_due_us=0,ack_wake_us=0;
    bool active=false,painted=false,sampled=false,awaiting=false;
    void cancel(){active=painted=sampled=awaiting=false;request=0;ack_wake_us=0;}
    void reset(){const auto id=cycle;*this={};cycle=id;}
};
