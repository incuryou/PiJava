#pragma once
#include <cstdint>

// The desktop simulates a 60 Hz display while the game and input scheduler
// can take several turns per refresh. Anchor slots at launch so those turns
// count toward the same refresh. Skip missed slots after a slow frame or pause.
inline int64_t desktop_refresh_wait_us(int64_t elapsed_us) {
    constexpr int64_t refresh_period_us = 16667;
    return refresh_period_us - elapsed_us % refresh_period_us;
}
