#pragma once
#include <cstdint>

struct Method;

enum class NestedCanvasSleepSite { Unmatched, AwaitPaint, Paid };

struct NestedCanvasSleep {
    enum class Phase { Idle, Requested, Sleeping, Paced, Paid };
    Phase phase = Phase::Idle;
    const Method* loop = nullptr;
    const Method* child = nullptr;
    int canvas = 0;
    int canvas_cp = 0;
    int anchor_cp = 0;
    int repaint_pc = 0;
    int period_ms = 0;
    int delay_ms = 0;
    uint32_t generation = 0;
    uint32_t epoch = 0;
    uint64_t request = 0;
    uint64_t draws = 0;
    uint64_t budget = 0;
    int64_t clock_epoch = 0;
    int64_t anchor_ms = 0;
    int64_t requested_us = 0;
    int64_t due_us = 0;
    int64_t wake_us = 0;
};
