#pragma once
#include <cstdint>
#include <string>

// Owner-side present waits, for MENU_FPS / MENU_ACQUIRE. The long R9 stalls
// were nwindowDequeueBuffer inside dkQueueAcquireImage (swapchain/display
// releasing a buffer), not the per-slot command fence and not per-icon GPU
// textures (icons are CPU 40x40 composited into chrome).
namespace menu_acquire_log {
constexpr int64_t slow_us = 50000;

inline const char* reason(uint64_t acquire_us, uint64_t fence_us, uint64_t upload_us) {
    if (acquire_us >= fence_us && acquire_us >= upload_us)
        return acquire_us ? "swapchain" : "-";
    if (fence_us >= upload_us) return "slot_fence";
    return "upload";
}

inline bool is_slow(uint64_t acquire_us, uint64_t total_us) {
    return acquire_us >= uint64_t(slow_us) || total_us >= uint64_t(slow_us);
}

inline std::string slow_line(uint64_t acquire_us, uint64_t fence_us, uint64_t upload_us,
                             uint64_t total_us) {
    return "MENU_ACQUIRE acquire_us=" + std::to_string(acquire_us) +
        " reason=" + std::string(reason(acquire_us, fence_us, upload_us)) +
        " slot_fence_us=" + std::to_string(fence_us) +
        " upload_us=" + std::to_string(upload_us) +
        " owner_us=" + std::to_string(total_us);
}

struct Window {
    uint64_t max_acquire_us = 0, max_fence_us = 0, max_upload_us = 0, max_owner_us = 0;
    uint64_t slow_count = 0;
    const char* max_reason = "-";
    void note(uint64_t acquire_us, uint64_t fence_us, uint64_t upload_us, uint64_t total_us) {
        if (acquire_us > max_acquire_us) {
            max_acquire_us = acquire_us;
            max_reason = reason(acquire_us, fence_us, upload_us);
        }
        if (fence_us > max_fence_us) max_fence_us = fence_us;
        if (upload_us > max_upload_us) max_upload_us = upload_us;
        if (total_us > max_owner_us) max_owner_us = total_us;
        if (is_slow(acquire_us, total_us)) ++slow_count;
    }
};
}
