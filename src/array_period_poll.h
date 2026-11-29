#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// Read-only recognition for a native clock read followed by
// (now - anchor) < receiver.intArray[constant]. The Java loop still runs.
namespace array_period_poll {
struct Loop {
    int anchor = -1, receiver = -1, field_pc = -1, index = -1, end = -1;
};

inline Loop match(const std::vector<uint8_t>& code, int clock, int locals) {
    const int end = int(code.size());
    if (clock < 0 || clock > end - 3 || code[clock] != 0xb8) return {};
    int p = clock + 3;
    auto take = [&](int op) { if (p >= end || code[p] != op) return false; ++p; return true; };
    auto slot = [&](int full, int compact) {
        if (p < end && code[p] >= compact && code[p] < compact + 4) return int(code[p++]) - compact;
        if (p + 1 >= end || code[p] != full) return -1;
        p += 2; return int(code[p-1]);
    };
    int saved = -1;
    if (take(0x5c)) { // dup2 / lstore: preserve the visible last clock sample
        saved = slot(0x37, 0x3f);
        if (saved < 0 || saved + 1 >= locals) return {};
    }
    const int anchor = slot(0x16, 0x1e);
    if (anchor < 0 || anchor + 1 >= locals || !take(0x65)) return {};
    const int receiver = slot(0x19, 0x2a);
    if (receiver < 0 || receiver >= locals || receiver == anchor || receiver == anchor + 1) return {};
    if (saved >= 0 && (saved == anchor || saved + 1 == anchor || anchor + 1 == saved ||
                       receiver == saved || receiver == saved + 1)) return {};
    const int field_pc = p;
    if (!take(0xb4) || p + 2 >= end) return {};
    p += 2;
    int index = -1;
    if (code[p] >= 0x03 && code[p] <= 0x08) index = int(code[p++]) - 0x03;
    else if (take(0x10)) { if (p >= end || code[p] > 127) return {}; index = code[p++]; }
    else if (take(0x11)) {
        if (p + 1 >= end || code[p] > 127) return {};
        index = (int(code[p]) << 8) | code[p+1]; p += 2;
    }
    if (index < 0 || !take(0x2e) || !take(0x85) || !take(0x94)) return {};
    const int branch = p;
    if (!take(0x9b) || p + 1 >= end) return {};
    const int offset = (int(code[p]) << 8) | code[p+1];
    if (offset < 0x8000 || branch + offset - 0x10000 != clock) return {};
    return {anchor, receiver, field_pc, index, p + 2};
}

// Reversed operands: the VM already evaluated array[index] before the clock.
struct YieldLoop { int begin = -1, end = -1, anchor = -1; };
inline YieldLoop match_yield(const std::vector<uint8_t>& code, int clock, int locals) {
    const int begin=clock-10, end=clock+15;
    if(clock<10 || size_t(end)>=code.size())return {};
    const int anchor=int(code[clock+3])-0x1e;
    if(anchor<1 || anchor>3 || anchor+1>=locals)return {};
    const auto is=[&](int offset,int op){return code[clock+offset]==op;};
    if(!is(-10,0x2a)||!is(-9,0xb4)||!is(-6,0x2a)||!is(-5,0xb4)||
       !is(-2,0x2e)||!is(-1,0x85)||!is(0,0xb8)||!is(4,0x65)||!is(5,0x94)||
       !is(6,0x9e)||!is(7,0)||!is(8,9)||!is(9,0xb8)||!is(12,0xa7)||
       !is(13,0xff)||!is(14,0xea))return {};
    return {begin,end,anchor};
}

// A relative sleep authorization expires while the host is descheduled.
inline int64_t remaining(int64_t allowance, int64_t sampled, int64_t before) {
    if (allowance <= 0 || sampled < 0 || before < sampled || before - sampled >= allowance) return 0;
    return allowance - (before - sampled);
}

// Strictly inside a short positive period for every clock tick in the window.
// Subtract only ordered, nonnegative timestamps. Never form anchor + period.
inline bool inside(int64_t anchor, int64_t now, int64_t horizon, int32_t period) {
    return anchor >= 0 && now >= anchor && horizon >= 0 &&
        now <= std::numeric_limits<int64_t>::max() - horizon &&
        period > 6 && period <= 120 && now - anchor < period &&
        horizon < period - (now - anchor);
}

// Millisecond clock samples lose their fractional part. Subtract that
// uncertainty before converting the remaining Java time to host time.
inline int64_t host_room_us(int64_t anchor, int64_t now, int32_t period, double scale) {
    if (!inside(anchor, now, 0, period) || !std::isfinite(scale) || scale < 1.0 || scale > 8.0)
        return 0;
    return static_cast<int64_t>(double(period - (now - anchor) - 1) * 1000.0 / scale);
}
}
