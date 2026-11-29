#pragma once
#include "host_speed.h"
#include "host_display_preferences.h"
#include "host_menu.h"
#include "speed_keys.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>

// Inputs the menu compose path is allowed to read. Every helper here is
// RAM-only: no fopen, no stat, no JAR SHA, no sidecar, no icon decode.
// Unready values return a placeholder (default speed label, empty prefs,
// empty icon). The host fills caches on an idle path after present.
namespace menu_compose_inputs {

inline constexpr const char* default_speed = "60帧";

// Speed shown on the option pane. Only a memo hit is used; a miss must
// not call speed_keys::key_for / jar_sha (those read and hash the JAR).
inline std::string speed_label(const speed_keys::State& keys,
                               const std::map<std::string, int>& speeds,
                               const std::string& path) {
    if (speeds.empty() || path.empty()) return default_speed;
    const auto memo = keys.memo.find(path);
    if (memo == keys.memo.end() || memo->second.empty()) return default_speed;
    const auto it = speeds.find(memo->second);
    return host_speed::label(it == speeds.end() ? 60 : host_speed::normalize(it->second));
}

inline bool speed_needs_hash(const speed_keys::State& keys,
                             const std::map<std::string, int>& speeds,
                             const std::string& path) {
    return !speeds.empty() && !path.empty() && keys.memo.count(path) == 0;
}

// Display preferences for the compose/draw path: cache hit only.
// A miss leaves `settings` unchanged and reports cache_hit=false so the
// caller can queue an idle sidecar read.
inline bool display_from_cache(const std::string& jar, host_menu::Settings& settings,
                               const host_menu::Settings& defaults) {
    if (!host_display::valid_path(jar)) return false;
    const auto& values = host_display::cache();
    const auto found = values.find(jar);
    if (found == values.end()) return false;
    const auto& choice = found->second;
    const auto& view = choice.has_view ? choice.view : defaults;
    settings.bezel = view.bezel;
    settings.filter = view.filter;
    settings.show_fps = view.show_fps;
    settings.rotation = choice.has_rotation ? choice.rotation : defaults.rotation;
    settings.canvas = choice.screen_state == 1 ? -1 : 0;
    if (choice.screen_state == 1) for (int i = 1; i < host_menu::canvas_count; ++i)
        if (host_menu::canvas_size(i) == std::make_pair(choice.w, choice.h)) {
            settings.canvas = i;
            break;
        }
    return true;
}

// Selected-row name overflow against the same box render_menu uses
// (title starts at the default icon column, no badges). Conservative:
// a slightly smaller box still 60 Hz dirties, it never under-reports
// a name that the list actually cycles.
inline int list_name_box() {
    const auto columns = host_menu::game_columns(0);
    return std::max(1, 648 - columns.title_x);
}

inline bool name_overflows(const std::string& label, int advance_px) {
    return !label.empty() && advance_px > list_name_box();
}

} // namespace menu_compose_inputs
