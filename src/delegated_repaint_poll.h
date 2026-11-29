#pragma once
#include <cstdint>

struct Method;
struct DelegatedRepaintPoll {
    enum Phase {None,Requested,Sleeping,Drawn,Paced,Ready} phase=None;
    const Method* loop=nullptr;
    int canvas=0,scene=0,canvas_owner=-1,display_owner=-1,display_slot=-1,scene_slot=-1,show_slot=-1,blocked_slot=-1;
    int receiver_slot=-1,stamp_slot=-1,period_slot=-1,event_slot=-1,repeat_slot=-1,exit_slot=-1;
    int display=0,period=0;
    uint32_t worker_generation=0,canvas_generation=0,scene_generation=0;
    uint64_t epoch=0,request=0,paint_id=0,draw_id=0,draws=0;
    int64_t stamp=0,started_us=0,original_wake=0,due_us=0,sample=-1,clock_real_us=0,clock_game_us=0;
    double clock_scale=0;
    bool existing_wake=false;
};
