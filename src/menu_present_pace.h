#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Host-menu present cadence. When the selected name is cycling, dirty and
// present on a stable 60 Hz grid (16 ms, matching Switch swap_interval=1)
// so a time-based scroll offset advances by ~0.7 px per frame instead of
// jumping across skipped vsyncs. When nothing is animating, this helper
// does not dirty, and the existing skip-unchanged / 8 ms yield remains for
// power saving. Game canvas, clock, 3D and frame_mode are out of scope.
namespace menu_present_pace {
constexpr int64_t anim_interval_ms = 16;
constexpr int64_t idle_yield_ns = 8000000;
constexpr int64_t fps_log_ms = 5000;
constexpr int64_t idle_io_quiet_ms = 2000;
// Sidecar / JAR SHA only when the name is not animating and no recent input
// (R10 used 250 ms; R11 log showed DISPLAY still ran in paging gaps ≥293 ms).
inline bool allow_idle_io(bool scrolling, int64_t now_ms, int64_t last_input_ms) {
    if (scrolling) return false;
    if (last_input_ms >= 0 && now_ms - last_input_ms < idle_io_quiet_ms) return false;
    return true;
}


// True when the menu scheduler must mark the chrome dirty so present()
// recomposes and submits a new frame. last_tick_ms < 0 means "never
// ticked": the first scrolling frame is always dirty. last_tick_ms == 0
// is a real timestamp (boot), so it only dirties again after 16 ms.
inline bool should_dirty(bool scrolling, int64_t now_ms, int64_t last_tick_ms) {
    if (!scrolling) return false;
    if (last_tick_ms < 0) return true;
    return now_ms - last_tick_ms >= anim_interval_ms;
}

// Nanoseconds for svcSleepThread after a menu present or an identical-frame
// skip. Scrolling: pad the remainder of a 16 ms slot. Idle: keep the
// historical 8 ms yield.
inline int64_t yield_ns(bool scrolling, int64_t already_us) {
    if (!scrolling) return idle_yield_ns;
    const int64_t target_us = anim_interval_ms * 1000;
    const int64_t left = target_us - already_us;
    return left > 0 ? left * 1000 : 0;
}

// How much of the 16 ms slot has already elapsed since the last dirty tick.
inline int64_t elapsed_since_tick_us(int64_t now_ms, int64_t last_tick_ms) {
    if (last_tick_ms < 0) return 0;
    const int64_t ms = now_ms - last_tick_ms;
    return ms > 0 ? ms * 1000 : 0;
}

constexpr int64_t slow_frame_us = 50000;

inline const char* dominant_stage(int64_t compose_us, int64_t submit_us, int64_t poll_us) {
    if (compose_us >= submit_us && compose_us >= poll_us && compose_us > 0) return "compose";
    if (submit_us >= poll_us && submit_us > 0) return "submit";
    if (poll_us > 0) return "poll";
    return "-";
}

inline const char* dominant_compose(int64_t clear_us, int64_t rows_us, int64_t text_us,
                                    int64_t icons_us, int64_t oblique_us) {
    const int64_t vals[] = {clear_us, rows_us, text_us, icons_us, oblique_us};
    const char* names[] = {"clear", "rows", "text", "icons", "oblique"};
    int best = 0;
    for (int i = 1; i < 5; ++i) if (vals[i] > vals[best]) best = i;
    return vals[best] > 0 ? names[best] : "-";
}

struct FpsLog {
    int presents = 0;
    int scrolling_presents = 0;
    int64_t window_start_ms = 0;
    int64_t last_present_ms = 0;
    int64_t max_interval_ms = 0;
    int64_t slowest_frame_us = 0;
    int64_t slowest_compose_us = 0;
    int64_t slowest_submit_us = 0;
    int64_t slowest_poll_us = 0;
    const char* slowest_stage = "-";
    int64_t slowest_clear_us = 0, slowest_rows_us = 0, slowest_text_us = 0;
    int64_t slowest_icons_us = 0, slowest_oblique_us = 0;
    const char* slowest_compose_part = "-";
    int64_t cur_compose_us = 0;
    int64_t cur_submit_us = 0;
    int64_t cur_poll_us = 0;
    int64_t cur_clear_us = 0, cur_rows_us = 0, cur_text_us = 0;
    int64_t cur_icons_us = 0, cur_oblique_us = 0;
    std::string pending_slow;
    // Owner and cache totals for this 5 s window (set just before take()).
    int owner_completed = 0, owner_cancelled = 0;
    int64_t owner_us = 0;
    size_t cache_icons = 0, cache_layouts = 0;
    uint64_t acquire_max_us = 0, fence_max_us = 0, acquire_upload_max_us = 0;
    uint64_t acquire_slow_count = 0;
    const char* acquire_reason = "-";

    void ensure_start(int64_t now_ms) {
        if (window_start_ms == 0) window_start_ms = now_ms;
    }
    void begin_frame() {
        cur_compose_us = cur_submit_us = cur_poll_us = 0;
        cur_clear_us = cur_rows_us = cur_text_us = cur_icons_us = cur_oblique_us = 0;
    }
    void add_compose(int64_t us) { if (us > 0) cur_compose_us += us; }
    void add_submit(int64_t us) { if (us > 0) cur_submit_us += us; }
    void add_poll(int64_t us) { if (us > 0) cur_poll_us += us; }
    void set_owner_window(int completed, int cancelled, int64_t us) {
        owner_completed = completed; owner_cancelled = cancelled; owner_us = us;
    }
    void set_caches(size_t icons, size_t layouts) {
        cache_icons = icons; cache_layouts = layouts;
    }
    void set_acquire_window(uint64_t acquire_max, uint64_t fence_max, uint64_t upload_max,
                            uint64_t slow_count, const char* reason) {
        acquire_max_us = acquire_max; fence_max_us = fence_max;
        acquire_upload_max_us = upload_max; acquire_slow_count = slow_count;
        acquire_reason = reason ? reason : "-";
    }
    void add_split(int64_t clear_us, int64_t rows_us, int64_t text_us,
                   int64_t icons_us, int64_t oblique_us) {
        if (clear_us > 0) cur_clear_us += clear_us;
        if (rows_us > 0) cur_rows_us += rows_us;
        if (text_us > 0) cur_text_us += text_us;
        if (icons_us > 0) cur_icons_us += icons_us;
        if (oblique_us > 0) cur_oblique_us += oblique_us;
    }
    std::string split_fields(int64_t clear_us, int64_t rows_us, int64_t text_us,
                             int64_t icons_us, int64_t oblique_us) const {
        return "clear_us=" + std::to_string(clear_us) +
            " rows_us=" + std::to_string(rows_us) +
            " text_us=" + std::to_string(text_us) +
            " icons_us=" + std::to_string(icons_us) +
            " oblique_us=" + std::to_string(oblique_us);
    }
    void finish_present(int64_t now_ms, bool scrolling) {
        if (last_present_ms > 0) {
            const int64_t iv = now_ms - last_present_ms;
            if (iv > max_interval_ms) max_interval_ms = iv;
        }
        last_present_ms = now_ms;
        ++presents;
        if (scrolling) ++scrolling_presents;
        const int64_t total = cur_compose_us + cur_submit_us + cur_poll_us;
        if (total >= slowest_frame_us) {
            slowest_frame_us = total;
            slowest_compose_us = cur_compose_us;
            slowest_submit_us = cur_submit_us;
            slowest_poll_us = cur_poll_us;
            slowest_stage = dominant_stage(cur_compose_us, cur_submit_us, cur_poll_us);
            slowest_clear_us = cur_clear_us;
            slowest_rows_us = cur_rows_us;
            slowest_text_us = cur_text_us;
            slowest_icons_us = cur_icons_us;
            slowest_oblique_us = cur_oblique_us;
            slowest_compose_part = dominant_compose(cur_clear_us, cur_rows_us, cur_text_us,
                                                    cur_icons_us, cur_oblique_us);
        }
        if (cur_compose_us >= slow_frame_us || total >= slow_frame_us) {
            pending_slow = "MENU_SLOW compose_us=" + std::to_string(cur_compose_us) +
                " " + split_fields(cur_clear_us, cur_rows_us, cur_text_us, cur_icons_us, cur_oblique_us) +
                " slowest=" + std::string(dominant_compose(cur_clear_us, cur_rows_us, cur_text_us,
                                                          cur_icons_us, cur_oblique_us)) +
                " submit_us=" + std::to_string(cur_submit_us) +
                " poll_us=" + std::to_string(cur_poll_us);
        }
        cur_compose_us = cur_submit_us = cur_poll_us = 0;
        cur_clear_us = cur_rows_us = cur_text_us = cur_icons_us = cur_oblique_us = 0;
    }
    bool due(int64_t now_ms) const {
        return window_start_ms != 0 && now_ms - window_start_ms >= fps_log_ms;
    }
    std::string take(int64_t now_ms) {
        std::string line = "MENU_FPS presents=" + std::to_string(presents) +
            " scrolling_presents=" + std::to_string(scrolling_presents) +
            " interval_max_ms=" + std::to_string(max_interval_ms) +
            " slowest_us=" + std::to_string(slowest_frame_us) +
            " slowest=" + std::string(slowest_stage) +
            " compose_us=" + std::to_string(slowest_compose_us) +
            " " + split_fields(slowest_clear_us, slowest_rows_us, slowest_text_us,
                               slowest_icons_us, slowest_oblique_us) +
            " compose_part=" + std::string(slowest_compose_part) +
            " submit_us=" + std::to_string(slowest_submit_us) +
            " poll_us=" + std::to_string(slowest_poll_us) +
            " owner_completed=" + std::to_string(owner_completed) +
            " owner_cancelled=" + std::to_string(owner_cancelled) +
            " owner_us=" + std::to_string(owner_us) +
            " icons=" + std::to_string(cache_icons) +
            " layouts=" + std::to_string(cache_layouts) +
            " acquire_max_us=" + std::to_string(acquire_max_us) +
            " acquire_reason=" + std::string(acquire_reason) +
            " slot_fence_max_us=" + std::to_string(fence_max_us) +
            " acquire_slow=" + std::to_string(acquire_slow_count);
        const int64_t next = now_ms;
        *this = FpsLog{};
        window_start_ms = next;
        return line;
    }
};
} // namespace menu_present_pace
