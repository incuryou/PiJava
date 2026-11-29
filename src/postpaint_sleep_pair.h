#pragma once
#include <cstdint>

struct Method;

struct PostpaintSleepPair {
    const Method* method = nullptr;
    int canvas = 0;
    int period_ms = 0;
    uint32_t canvas_generation = 0;
    uint32_t resource_epoch = 0;
    uint64_t request = 0;
    uint64_t draws = 0;
    uint64_t budget = 0;
    int64_t clock_epoch = 0;
    int64_t completed_us = 0;
    uint64_t present_request = 0;
    uint64_t present_draw = 0;
};
