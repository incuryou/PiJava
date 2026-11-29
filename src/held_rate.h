#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "auto_fps.h"

// 0.2.119-zxfml2: restore a recently HELD learned rate in one
// step instead of the +0.2-per-drawing ramp. Generic: keyed only by owner thread,
// speed cap and the learner's own evidence; no game name, suite or JAR hash.
//
// Problem: after a legitimate sleep_reset (sleep-only scene) or a transient
// multi-draw phase that lowers the target, the learner re-proves the same rate
// but the clock climbs back only +0.2 per drawing (~0.3-0.6 s at 1.0-1.6x, i.e.
// 13-20 drawings/s). Java time stays continuous (GameClock::rate reanchors).
//
// Contract:
// - note(): remembered only at equilibrium (learner established, uncertified,
//   no rate change requested, active scale >1.01). A lower equilibrium never
//   replaces a higher one that is still within ttl.
// - restore(): only upward, only to the learner's OWN new target, only when that
//   target is within max(0.1, 10%) of the held rate, same cap, within ttl, and
//   only after two consecutive drawings ask for it. Never exceeds the learned
//   target, never changes a downward step, never applies to certified gates.
// - Survives sleep_reset/auto_fps.reset(); cleared by speed_reset_learning()
//   (cap change, pause, menu, launch) like every other learner state.
struct HeldRate {
    double rate=0;
    int cap=0;
    unsigned agree=0;
    int64_t saved_us=0;
    static constexpr int64_t ttl_us=3000000;
    void reset(){*this={};}
    bool valid(int cap_period,int64_t now) const {
        return saved_us>0 && cap_period>0 && cap==cap_period && now>=saved_us && now-saved_us<=ttl_us && rate>1.01;
    }
    void note(const AutoFpsLearner& a,double learned,double active_rate,int cap_period,int64_t now) {
        if(a.verified_gate_seen || a.stable<5 || (learned!=0 && std::fabs(learned-active_rate)>0.03) || !std::isfinite(active_rate) ||
           active_rate<=1.01 || active_rate>8 || cap_period<=0)return;
        if(valid(cap_period,now) && active_rate<rate-std::max(0.1,rate*0.1))return; // keep the higher hold
        rate=active_rate;cap=cap_period;saved_us=now;
    }
    // Returns the rate to jump to, or 0 to keep the normal +-0.2 step.
    double restore(const AutoFpsLearner& a,double learned,double active_rate,int cap_period,int64_t now) {
        const bool ask=!a.verified_gate_seen && a.stable>=5 && std::isfinite(learned) && learned>active_rate+0.2 &&
            valid(cap_period,now) && std::fabs(learned-rate)<=std::max(0.1,rate*0.1);
        if(!ask){agree=0;return 0;}
        if(++agree<2)return 0;
        agree=0;return std::min(learned,8.0);
    }
};
