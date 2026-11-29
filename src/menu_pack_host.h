#pragma once
#include "menu_pack.h"
#include "game_title_cache.h"
#include "host_display_preferences.h"
#include "speed_keys.h"
#include <chrono>
#include <map>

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

inline File gather(const game_titles::Service& svc, const speed_keys::State& s,
                   const std::vector<Identity>& catalog, const File& previous = {}) {
    File f;
    std::map<std::string, size_t> index;
    std::map<std::string, const Entry*> prev;
    for (const auto& e : previous.entries) prev[e.id.path] = &e;
    f.entries.reserve(catalog.size());
    for (const auto& id : catalog) {
        Entry e; e.id = id;
        auto pit = prev.find(id.path);
        if (pit != prev.end() && identity_match(pit->second->id, id)) e = *(pit->second);
        index[id.path] = f.entries.size();
        f.entries.push_back(std::move(e));
    }
    for (const auto& item : svc.export_icons()) {
        auto it = index.find(item.first.path);
        if (it == index.end()) continue;
        auto& e = f.entries[it->second];
        if (e.id.size != item.first.size || e.id.mtime != item.first.mtime) continue;
        if (!item.second) continue;
        e.set_decoded();
        e.icon = item.second->pixels;
    }
    for (const auto& id : svc.export_absents()) {
        auto it = index.find(id.path);
        if (it == index.end()) continue;
        auto& e = f.entries[it->second];
        if (e.id.size != id.size || e.id.mtime != id.mtime) continue;
        if (e.icon_status == IconStatus::Decoded || e.has_icon) continue;
        e.set_absent();
    }
    for (auto& e : f.entries) {
        auto found = host_display::cache().find(e.id.path);
        if (found != host_display::cache().end()) {
            e.has_display = true;
            e.display = from_prefs(found->second);
        }
        auto memo = s.memo.find(e.id.path);
        if (memo != s.memo.end() && memo->second.size() == 7 + int(kShaLen) &&
            memo->second.compare(0, 7, "sha256:") == 0) {
            e.has_speed = true;
            e.speed_sha = memo->second.substr(7);
        } else {
            auto c = s.cache.find(e.id.path);
            if (c != s.cache.end() && c->second.sha.size() == kShaLen) {
                e.has_speed = true;
                e.speed_sha = c->second.sha;
            }
        }
    }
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
