#pragma once
// Estimate the actual speedup only from the current drawing worker or the existing Java clock.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace input_window {

inline bool capped(int cap) { return cap==30 || cap==60; }

class EffectiveSpeedup {
    int cap_=0,samples_=0;
    double requested_=0,saved_=0;
    std::array<int64_t,4> recent_saved_{};
    unsigned next_=0;
    uint64_t last_draw_=0;
    int64_t last_sample_us_=0;
    static constexpr int64_t FreshUs=1000000;
    void select_cap(int cap) {
        if(cap!=cap_){reset();cap_=cap;}
    }
public:
    void observe_sleep(int cap,int64_t requested_us) {
        if(!capped(cap) || requested_us<16000 || requested_us>250000)return;
        select_cap(cap);
        requested_=requested_ ? requested_+(requested_us-requested_)/8 : double(requested_us);
    }
    void discard_measurement() { samples_=0;next_=0;saved_=0;last_sample_us_=0; }
    // draw belongs to this worker. Count at most one actual dispatch per completed
    // draw, even when Java splits its sleep into several calls.
    void observe_dispatch(int cap,uint64_t draw,int64_t requested_us,int64_t waited_us,int64_t now_us) {
        if(!capped(cap) || !draw || requested_us<16000 || requested_us>250000)return;
        select_cap(cap);
        if(draw==last_draw_)return;
        if(draw<last_draw_ || now_us<=last_sample_us_ || now_us-last_sample_us_>FreshUs)
            discard_measurement();
        last_draw_=draw;
        const int64_t saved=requested_us-waited_us;
        if(waited_us<=0 || saved<=2000){discard_measurement();return;}
        recent_saved_[next_]=saved;
        next_=(next_+1)%recent_saved_.size();
        if(samples_<4)++samples_;
        if(samples_==4){
            auto ordered=recent_saved_;
            std::sort(ordered.begin(),ordered.end());
            // The middle pair keeps alternating frame costs but removes one
            // unusually early/late dispatch from either end of the window.
            const double median=(ordered[1]+ordered[2])/2.0;
            saved_=saved_ ? saved_+(median-saved_)/8 : median;
        }
        last_sample_us_=now_us;
    }
    int measured_samples() const { return samples_; }
    double saved_sleep_us() const { return saved_; }
    double measured_period_us(int64_t now_us) const {
        if(samples_<4 || now_us<last_sample_us_ || now_us-last_sample_us_>FreshUs)return 0;
        return 1000000.0/cap_+saved_;
    }
    double requested_us() const { return requested_; }
    double value(int cap,double clock_scale,int64_t now_us=0) const {
        if(!capped(cap))return 1;
        const double period=cap==cap_ ? std::max(requested_,measured_period_us(now_us)) : 0;
        return std::clamp(std::max(period*cap/1000000.0,clock_scale),1.0,8.0);
    }
    void reset() { *this={}; }
};

} // namespace input_window
