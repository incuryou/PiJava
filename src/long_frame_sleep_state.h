#pragma once
#include "long_frame_sleep.h"
struct Method;
// Weak, transient proof. No Java values, serialized fields or clocks are edited.
struct LongFrameSleepState {
    const Method* method=nullptr;
    LongFrameSleepPattern pattern;
    size_t depth=0;
    int canvas=0,cap=0;
    uint32_t generation=0;
    int scene_ref=0;
    uint32_t scene_generation=0;
    uint64_t epoch=0,request=0,draws=0;
    int64_t start_us=0,start_ms=0,elapsed_ms=0,period_ms=0,requested_ms=0;
    int64_t clock_epoch=0,split_wake_us=0,split_frame_due_us=0;
    bool active=false,complete=false,awaiting=false;
    void reset(){*this=LongFrameSleepState{};}
};
