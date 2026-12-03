#pragma once
#include "host_menu.h"
#include "menu_present_pace.h"
#include <algorithm>
#include <climits>
#include <cstdint>
#include <string>

// P0 event-driven host UI cadence and dirty tracking for Main Menu, Modals, and L3.
// Keeps menu_present_pace.h constants/functions untouched for existing unit contracts.
namespace menu_ui_pace {

constexpr int64_t idle_poll_ns = 4000000;      // 4 ms idle HID wake (was 8 ms / 16 ms)
constexpr int64_t active_max_yield_ns = 8000000; // cap animation sleep so HID stays <= 8 ms
constexpr int64_t data_scan_paint_ms = 100;    // 10 Hz progress repaint while memory scanning

inline int64_t interactive_yield_ns(bool moving_anim, int64_t already_us, bool just_submitted_input = false) {
    if (just_submitted_input) return 0;
    if (!moving_anim) return idle_poll_ns;
    const int64_t target_us = menu_present_pace::anim_interval_ms * 1000;
    const int64_t left_us = target_us - already_us;
    if (left_us <= 0) return 0;
    return std::min<int64_t>(left_us * 1000, active_max_yield_ns);
}

inline uint32_t surface_tag(int host_surface, bool exit_sheet, bool l3_open, int l3_page,
                            bool data_open, bool delete_open, bool display_open,
                            bool chapter_open, bool startup_open) {
    uint32_t tag = uint32_t(host_surface & 0x7);
    if (exit_sheet) tag |= 1u << 3;
    if (l3_open) {
        tag |= 1u << 4;
        tag |= uint32_t(l3_page & 0x7) << 5;
    }
    if (data_open) tag |= 1u << 8;
    if (delete_open) tag |= 1u << 9;
    if (display_open) tag |= 1u << 10;
    if (chapter_open) tag |= 1u << 11;
    if (startup_open) tag |= 1u << 12;
    return tag;
}

inline bool is_cacheable_host_ui(bool is_menu, bool is_import, bool l3_open, bool exit_sheet) {
    return (is_menu || is_import || l3_open) && !exit_sheet;
}

// Tracks exact integer scroll offsets for both selected row name (cycle) and
// bottom detail line (ping-pong). Produces dirty ticks ONLY when the visible
// pixel offset actually changes — 0 redraws during 1.2s stationary end-pauses.
struct ScrollState {
    int cached_sel = -1;
    std::string cached_name;
    std::string cached_detail;
    bool cached_has_status = false;
    bool cached_saved = false;
    bool cached_fav = false;
    int cached_name_w = 0;
    int cached_name_box = 0;
    int cached_detail_w = 0;
    int last_name_off = -1;
    int last_detail_off = -1;
    bool name_overflows = false;
    bool detail_overflows = false;
    bool moving = false;

    void reset_offsets() {
        last_name_off = -1;
        last_detail_off = -1;
        moving = false;
    }

    void invalidate_cache() {
        cached_sel = -1;
        cached_name.clear();
        cached_detail.clear();
        reset_offsets();
    }

    template <class Measure>
    void sync_metrics(int sel, const std::string& name, const std::string& detail,
                      bool has_status, bool saved, bool fav, int name_box,
                      const Measure& measure) {
        if (cached_sel == sel && cached_name == name && cached_detail == detail &&
            cached_has_status == has_status && cached_saved == saved &&
            cached_fav == fav && cached_name_box == name_box) {
            return;
        }
        cached_sel = sel;
        cached_name = name;
        cached_detail = detail;
        cached_has_status = has_status;
        cached_saved = saved;
        cached_fav = fav;
        cached_name_box = name_box;
        cached_name_w = name.empty() ? 0 : measure(name, 24);
        name_overflows = name_box > 0 && cached_name_w > name_box;
        const std::string& bottom = detail.empty() ? name : detail;
        cached_detail_w = (has_status || bottom.empty()) ? 0 : measure(bottom, 20);
        detail_overflows = !has_status && cached_detail_w > host_menu::status_width;
        reset_offsets();
    }

    bool any_overflow() const { return name_overflows || detail_overflows; }

    // Returns true strictly when an integer pixel offset changed since the last
    // drawn offset. During 1.2s pauses (offset constant), returns false.
    bool poll_changed(int64_t elapsed_ms) {
        if (!any_overflow()) {
            moving = false;
            return false;
        }
        const int name_off = name_overflows
            ? host_menu::name_cycle_offset(cached_name_w, cached_name_box, elapsed_ms) : 0;
        const int detail_off = detail_overflows
            ? host_menu::scroll_offset(cached_detail_w, host_menu::status_width, elapsed_ms) : 0;
        if (last_name_off < 0) {
            last_name_off = name_off;
            last_detail_off = detail_off;
            moving = false;
            return false; // Initial offset 0 was already painted by compose.
        }
        const bool changed = (name_off != last_name_off) || (detail_off != last_detail_off);
        last_name_off = name_off;
        last_detail_off = detail_off;
        // Consider actively moving only when offsets are outside stationary 0 pause
        // or just stepped to a new pixel.
        const bool detail_end_pause = detail_overflows &&
            (detail_off == 0 || detail_off == cached_detail_w - host_menu::status_width);
        const bool name_end_pause = !name_overflows || name_off == 0;
        moving = changed || !(name_end_pause && (!detail_overflows || detail_end_pause));
        return changed;
    }
};

} // namespace menu_ui_pace
