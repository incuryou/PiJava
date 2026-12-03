#pragma once
#include "menu_pack.h"
#include "game_title_cache.h"
#include "host_display_preferences.h"
#include "speed_keys.h"
#include <chrono>
#include <string_view>
#include <unordered_map>

// Apply / gather a menu pack against the live RAM caches. No SD I/O here —
// load_path / save_path sit at the call site (startup, idle, enter-game, exit).
namespace menu_pack {

inline size_t apply_icons(game_titles::Service& svc, const File& f) {
    std::vector<std::pair<menu_metadata::FileIdentity, game_icons::Ptr>> items;
    items.reserve(f.entries.size());
    for (const auto& e : f.entries) {
        if (!e.has_icon) continue;
        auto icon = std::make_shared<game_icons::Icon>();
        icon->pixels = e.icon;
        items.push_back({{e.id.path, e.id.size, e.id.mtime}, std::move(icon)});
    }
    return svc.install_icons(items);
}

inline size_t apply_absents(game_titles::Service& svc, const File& f) {
    std::vector<menu_metadata::FileIdentity> items;
    items.reserve(f.entries.size());
    for (const auto& e : f.entries) {
        if (e.has_icon || e.icon_status != IconStatus::Absent) continue;
        items.push_back({e.id.path, e.id.size, e.id.mtime});
    }
    return svc.install_absents(items);
}

inline size_t apply_display(const File& f) {
    size_t n = 0;
    for (const auto& e : f.entries) {
        if (!e.has_display) continue;
        host_display::Preferences p;
        p.has_rotation = e.display.rotation >= 0 && e.display.rotation < 4;
        p.rotation = p.has_rotation ? e.display.rotation : 0;
        p.screen_state = e.display.screen_state;
        p.w = e.display.w; p.h = e.display.h;
        p.has_view = e.display.has_view;
        p.view.bezel = e.display.bezel;
        p.view.filter = static_cast<display_filter::Filter>(e.display.filter);
        p.view.show_fps = e.display.show_fps != 0;
        host_display::install(e.id.path, p);
        ++n;
    }
    return n;
}

inline size_t apply_speed(speed_keys::State& s, const File& f) {
    size_t n = 0;
    for (const auto& e : f.entries) {
        if (!e.has_speed || e.speed_sha.size() != kShaLen) continue;
        speed_keys::install(s, e.id.path, e.id.size, e.id.mtime, e.speed_sha);
        ++n;
    }
    return n;
}

inline Display from_prefs(const host_display::Preferences& p) {
    Display d;
    // Value 4 denotes inherited rotation in the disposable menu cache.
    d.rotation = p.has_rotation ? p.rotation : 4; d.screen_state = p.screen_state;
    d.w = p.w; d.h = p.h; d.has_view = p.has_view;
    d.bezel = p.view.bezel; d.filter = static_cast<int>(p.view.filter);
    d.show_fps = p.view.show_fps ? 1 : 0;
    return d;
}

inline bool same_display(const Display& a, const Display& b) {
    return a.rotation == b.rotation && a.screen_state == b.screen_state &&
           a.w == b.w && a.h == b.h && a.has_view == b.has_view &&
           a.bezel == b.bezel && a.filter == b.filter && a.show_fps == b.show_fps;
}

// In-place update against existing RAM pack: avoids allocating a full second
// 10+ MiB File copy and comparing every unchanged icon pixel on launch/idle.
// Returns true iff durable pack content actually changed.
inline bool update_in_place(File& f, const game_titles::Service& svc, const speed_keys::State& s,
                            const std::vector<Identity>& catalog) {
    bool changed = false;
    bool aligned = (f.entries.size() == catalog.size());
    if (aligned) {
        for (size_t i = 0; i < catalog.size(); ++i) {
            if (!identity_match(f.entries[i].id, catalog[i])) { aligned = false; break; }
        }
    }
    if (!aligned) {
        File rebuilt;
        std::unordered_map<std::string_view, Entry*> prev;
        prev.reserve(f.entries.size() * 2 + 1);
        for (auto& e : f.entries) prev.emplace(e.id.path, &e);
        rebuilt.entries.reserve(catalog.size());
        for (const auto& id : catalog) {
            auto pit = prev.find(id.path);
            if (pit != prev.end() && identity_match(pit->second->id, id)) {
                rebuilt.entries.push_back(std::move(*pit->second));
            } else {
                Entry e; e.id = id;
                rebuilt.entries.push_back(std::move(e));
            }
        }
        f = std::move(rebuilt);
        changed = true;
    }
    std::unordered_map<std::string_view, size_t> index;
    index.reserve(f.entries.size() * 2 + 1);
    for (size_t i = 0; i < f.entries.size(); ++i) index.emplace(f.entries[i].id.path, i);

    for (const auto& item : svc.export_icons()) {
        auto it = index.find(item.first.path);
        if (it == index.end()) continue;
        auto& e = f.entries[it->second];
        if (e.id.size != item.first.size || e.id.mtime != item.first.mtime || !item.second) continue;
        const bool was_decoded = e.has_icon && e.icon_status == IconStatus::Decoded;
        if (!was_decoded || e.icon != item.second->pixels) {
            e.set_decoded();
            e.icon = item.second->pixels;
            changed = true;
        }
    }
    for (const auto& id : svc.export_absents()) {
        auto it = index.find(id.path);
        if (it == index.end()) continue;
        auto& e = f.entries[it->second];
        if (e.id.size != id.size || e.id.mtime != id.mtime) continue;
        if (e.icon_status == IconStatus::Decoded || e.has_icon) continue;
        if (e.icon_status != IconStatus::Absent) {
            e.set_absent();
            changed = true;
        }
    }
    const auto& dcache = host_display::cache();
    for (auto& e : f.entries) {
        auto found = dcache.find(e.id.path);
        if (found != dcache.end()) {
            const Display next_disp = from_prefs(found->second);
            if (!e.has_display || !same_display(e.display, next_disp)) {
                e.has_display = true;
                e.display = next_disp;
                changed = true;
            }
        }
        auto memo = s.memo.find(e.id.path);
        if (memo != s.memo.end() && memo->second.size() == 7 + int(kShaLen) &&
            memo->second.compare(0, 7, "sha256:") == 0) {
            const std::string_view sha_sv(memo->second.data() + 7, kShaLen);
            if (!e.has_speed || e.speed_sha != sha_sv) {
                e.has_speed = true;
                e.speed_sha.assign(sha_sv.data(), sha_sv.size());
                changed = true;
            }
        } else {
            auto c = s.cache.find(e.id.path);
            if (c != s.cache.end() && c->second.sha.size() == kShaLen) {
                if (!e.has_speed || e.speed_sha != c->second.sha) {
                    e.has_speed = true;
                    e.speed_sha = c->second.sha;
                    changed = true;
                }
            }
        }
    }
    return changed;
}

inline File gather(const game_titles::Service& svc, const speed_keys::State& s,
                   const std::vector<Identity>& catalog, const File& previous = {}) {
    File f = previous;
    update_in_place(f, svc, s, catalog);
    return f;
}

inline std::string load_log(size_t loaded, size_t stale, size_t missing,
                            size_t icons, size_t displays, size_t speeds,
                            size_t bytes, int64_t us) {
    return "MENU_PACK loaded="+std::to_string(loaded)+
        " stale="+std::to_string(stale)+
        " missing="+std::to_string(missing)+
        " icons="+std::to_string(icons)+
        " displays="+std::to_string(displays)+
        " speeds="+std::to_string(speeds)+
        " bytes="+std::to_string(bytes)+
        " memory="+std::to_string(budget_bytes(loaded))+
        " us="+std::to_string(us);
}
}
