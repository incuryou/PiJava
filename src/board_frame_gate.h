#pragma once

#include <cstdint>

struct Method;

struct BoardFrameGate {
    enum Phase { None, Requested, Sleeping, Paced, Ready } phase=None;
    const Method* method=nullptr;
    int canvas=0,cap=0;
    int repaint_pc=250,compare_pc=205,scene_value=10;
    int now_slot=-1,last_slot=-1,scene_slot=-1,exit_slot=-1;
    int worker_slot=-1,period_owner=-1,period_slot=-1,period_ms=80;
    int awaited_sleep_pc=-1;
    int clock_cycle=0,visible_slot=-1;
    bool post_request() const {return period_owner>=0;}
    int sleep_site() const {return awaited_sleep_pc>=0?awaited_sleep_pc:post_request()?13:repaint_pc+6;}
    int sleep_ms() const {return awaited_sleep_pc>=0?25:post_request()?50:20;}
    uint32_t canvas_generation=0,thread_generation=0;
    uint64_t repaint=0,draws=0,epoch=0;
    int64_t clock_epoch=0,started_us=0,last_ms=0,original_wake=0,wake_us=0;
    double clock_scale=1;
    void reset(){*this={};}
};
