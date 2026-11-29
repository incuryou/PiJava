#pragma once

#include <cstdint>

struct Method;

// One independently drawn frame belongs to the render iteration and the one
// following update-only iteration of a proved Java loop.
struct PairedFrameSleep {
    enum Phase { None, Requested, Sleeping, Paced, Followup } phase=None;
    const Method* loop=nullptr;
    const Method* delay=nullptr;
    int midlet=0,canvas=0,cap=0;
    int canvas_slot=-1,stop_slot=-1,pause_slot=-1,state_slot=-1;
    int counter_slot=-1,scene_slot=-1,next_scene_slot=-1,latch_slot=-1,message_slot=-1;
    int anchor_slot=-1,deadline_slot=-1,remainder_slot=-1;
    uint32_t midlet_generation=0,canvas_generation=0,worker_generation=0;
    uint64_t request=0,draws=0,epoch=0;
    int64_t started_us=0,clock_epoch=0,original_wake=0,wake_us=0,frame_due_us=0;
    void reset() {*this={};}
};
