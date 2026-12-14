#pragma once
// Lightweight, pthread-free host I/O hook bridge shared between standalone
// unit tests (where hooks remain null -> exact synchronous semantics) and the
// Switch host runtime (where hooks route through Core 2 host_io::Broker).
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace host_display { struct Preferences; }

namespace host_io_hook {

enum DomainId : int {
    DisplayView = 0,
    DisplayRotation = 1,
    SpeedConfig = 2,
    PlaytimeSuspend = 3,
    MenuPack = 4,
    MenuOrder = 5,
    GlobalDefaults = 6,
    SpeedHashCache = 7,
    InstantSave = 8
};

struct L3SettingsSession {
    std::string path;
    std::string keymap_id;
    bool display_primed = false;
    bool display_cacheable = false;
    bool view_readable = false;
    bool rotation_readable = false;
    bool has_view = false;
    bool has_rotation = false;
    int rotation = 0;
    int screen_state = 0;
    int w = 240, h = 320;
    int view_bezel = 4;
    int view_filter = 0;
    bool view_show_fps = true;
    // One immutable file image per open editor and SHA. A coalesced
    // request needs just the base plus this game's new scalar value.
    std::shared_ptr<const std::map<std::string, int>> speed_base;
    int selected_speed = 0;
    void clear() { *this = L3SettingsSession{}; }
};

inline L3SettingsSession& l3_session() {
    static L3SettingsSession state;
    return state;
}

using SubmitP1Fn = bool(*)(int domain, std::function<bool()> commit, const char* err_msg, unsigned debounce_ms);
using FlushP1Fn = void(*)();
using FlushDomainFn = void(*)(int domain);
using StartReloadP0Fn = bool(*)(const std::string& path, const std::string& id);
using CancelReloadP0Fn = void(*)();

inline SubmitP1Fn& submit_p1() {
    static SubmitP1Fn fn = nullptr;
    return fn;
}

inline FlushP1Fn& flush_p1_fn() {
    static FlushP1Fn fn = nullptr;
    return fn;
}

inline FlushDomainFn& flush_domain_fn() {
    static FlushDomainFn fn = nullptr;
    return fn;
}

inline StartReloadP0Fn& start_reload_p0() {
    static StartReloadP0Fn fn = nullptr;
    return fn;
}

inline CancelReloadP0Fn& cancel_reload_p0() {
    static CancelReloadP0Fn fn = nullptr;
    return fn;
}

inline void flush_p1() {
    if (auto fn = flush_p1_fn()) fn();
}

inline void flush_domain(int domain) {
    if (auto fn = flush_domain_fn()) fn(domain);
}

} // namespace host_io_hook
