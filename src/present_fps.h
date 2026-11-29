#pragma once
#include <climits>
#include <cstdint>

// Counted new-frame presentations per elapsed host microsecond. The selected speed
// cap is deliberately absent: rounding must not disguise a slower renderer.
inline int rounded_present_fps(uint64_t frames, int64_t elapsed_us) {
    if (elapsed_us <= 0) return 0;
    const long double value = static_cast<long double>(frames) * 1000000.0L / elapsed_us;
    return value >= INT_MAX ? INT_MAX : int(value + 0.5L);
}

// Sample before each presentation. The present that is about to run belongs
// to the next window, as on the original Switch display.
inline bool update_present_fps(uint64_t frames, int64_t now_us, bool& reset,
                               uint64_t& seen, int64_t& start_us, int& shown) {
    if (!start_us || reset || frames < seen || now_us < start_us) {
        start_us = now_us;
        seen = frames;
        shown = 0;
        reset = false;
        return false;
    }
    const int64_t elapsed = now_us - start_us;
    if (elapsed < 500000) return false;
    shown = rounded_present_fps(frames - seen, elapsed);
    seen = frames;
    start_us = now_us;
    return true;
}
