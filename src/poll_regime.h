#pragma once
#include <cmath>
#include <cstdint>
#include "auto_fps.h"

// 0.2.118-zxfml1: short-lived memory of an ESTABLISHED,
// uncertified poll-cycle rate. Generic: keyed only by owner thread, cap and the
// learner's own evidence; no game name, suite or JAR hash.
//
// Problem it addresses: in a mixed poll+sleep loop the learner can briefly lose
// stable>=5 (one irregular cycle reseeds the candidate, or >=8 ungated draws
// reset it). If an owned sleep arrives in that instant, speed_note_paint drops
// the Java clock from ~5x to 1x and the rate is relearned from zero (+0.2 per
// drawing), i.e. about 1-1.5 s of ~80 ms frame intervals.
//
// Contract:
// - Remembered only while the learner itself is established (stable>=5,
//   uncertified, candidate 8..120 ms, active scale >1.01). Refreshed each such
//   drawing; refresh clears the bridge count.
// - May bridge a sleep drawing only if the SAME cycle still polled the clock at
//   least twice (polls>=2: still a mixed loop, not a sleep-only scene), within
//   ttl of the last established drawing, same cap, active scale unchanged.
// - At most 2 bridged sleep drawings before the learner re-establishes; the third
//   resets exactly as before. A sleep-only scene (polls<2) resets immediately as
//   before. The bridge never raises or changes the scale.
struct PollRegimeMemory {
    double candidate=0, rate=0;
    unsigned stable=0, bridges=0;
    int cap=0;
    int64_t saved_us=0;
    static constexpr int64_t ttl_us=1000000;
    void reset(){*this={};}
    void note(const AutoFpsLearner& a,double active_rate,int cap_period,int64_t now) {
        if(a.verified_gate_seen || a.stable<5 || a.candidate<8000 || a.candidate>120000 ||
           !std::isfinite(active_rate) || active_rate<=1.01 || active_rate>8 || cap_period<=0)return;
        candidate=a.candidate;stable=a.stable;rate=active_rate;cap=cap_period;saved_us=now;bridges=0;
    }
    bool valid(double active_rate,int cap_period,int64_t now) const {
        return saved_us>0 && cap_period>0 && cap==cap_period && now>=saved_us && now-saved_us<=ttl_us &&
               rate>1.01 && std::fabs(active_rate-rate)<=0.25;
    }
    bool bridge(const AutoFpsLearner& a,double active_rate,int cap_period,int64_t now) {
        if(a.verified_gate_seen || a.polls<2 || bridges>=2 || !valid(active_rate,cap_period,now)) {
            if(!valid(active_rate,cap_period,now))reset();
            return false;
        }
        ++bridges;return true;
    }
};
