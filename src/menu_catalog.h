#pragma once
#include "menu_diagnostics.h"
// Host menu metadata only; never serialized into a Java instant state.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "game_names.h"

namespace menu_catalog {
template<class Map>
inline auto reserve_index(Map& map, size_t n, int) -> decltype(map.reserve(n), void()) { map.reserve(n); }
template<class Map>
inline void reserve_index(Map&, size_t, long) {}

struct State {
    game_names::Cache names;
    std::vector<std::string> details;
    std::vector<uint8_t> saved_known;
    bool dirty = true, name_pending = false;
    bool preserve_cache = false, indices_dirty = false;
    int selected = -1;
    int previous_page = -1, page_direction = 1;
    std::string title(const std::string& path,const std::string& fallback)const {
        const auto found=names.names.find(path);
        return found==names.names.end()||found->second.empty()?fallback:found->second;
    }

    template<class Entries>
    void rebuild(const Entries& items, std::vector<std::string>& labels,
                 std::vector<std::string>& paths, std::vector<uint8_t>& saved) {
        const bool keep = preserve_cache;
        preserve_cache = false;
        labels.clear(); paths.clear();
        labels.reserve(items.size()); paths.reserve(items.size());
        for (const auto& item : items) { labels.push_back(item.label); paths.push_back(item.path); }
        if (details.size() == items.size()) {
            for (auto& d : details) if (!d.empty()) d.clear();
        } else {
            details.assign(items.size(), {});
        }
        saved.assign(items.size(), 0);
        saved_known.assign(items.size(), 0);
        if (!keep) names = game_names::Cache{}; // A rescan may replace a JAR at the same path.
        selected = previous_page = -1;page_direction = 1;name_pending = false;dirty = false;
    }
    template<class Service,class Entries>
    void request_page(Service& service,const Entries& items,int selection,int rows,bool preload) {
        std::vector<std::string> visible,ahead;
        if(!items.empty()&&rows>0){
            const int count=int(items.size());
            selection=std::clamp(selection,0,count-1);
            const int page=selection/rows,pages=(count-1)/rows+1;
            const auto add=[&](std::vector<std::string>& out,int which,int selected_row){
                const int first=which*rows,end=first+std::min(rows,count-first);
                const int focus=std::min(end-1,first+selected_row);
                out.reserve(end-first);out.push_back(items[focus].path);
                for(int i=first;i<end;++i)if(i!=focus)out.push_back(items[i].path);
            };
            add(visible,page,selection%rows);
            if(preload&&pages>1){
                if(previous_page>=0&&previous_page!=page){
                    if(page==(previous_page+1)%pages)page_direction=1;
                    else if(previous_page==(page+1)%pages)page_direction=-1;
                    else page_direction=page>previous_page?1:-1;
                }
                add(ahead,(page+pages+page_direction)%pages,selection%rows);
            }
            previous_page=page;
        }
        service.prioritize(visible,ahead);
    }
    template<class Exists>
    void prepare_page(const std::vector<std::string>& paths, std::vector<uint8_t>& saved,
                      int sel, size_t rows, const Exists& exists) {
        if (paths.empty() || rows == 0) return;
        const size_t index = std::min<size_t>(std::max(0, sel), paths.size() - 1);
        const size_t first = index / rows * rows, end = std::min(paths.size(), first + rows);
        for (size_t i = first; i < end; ++i) if (!saved_known[i]) {
            MENU_DIAG_SCOPE(state_stat,StateStat);
            saved[i] = exists(paths[i]) ? 1 : 0; saved_known[i] = 1;
        }
    }
    void invalidate_saved() { std::fill(saved_known.begin(), saved_known.end(), 0); }
    void select(const std::vector<std::string>& paths, int sel, int64_t /*now*/) {
        const int next = paths.empty() ? -1 : std::min<int>(std::max(0, sel), int(paths.size()) - 1);
        if (next == selected) return;
        selected = next; name_pending = false;
        if (selected < 0) return;
        const auto found = names.details.find(paths[size_t(selected)]);
        if (found != names.details.end()) details[size_t(selected)] = found->second;
        else name_pending = true;
    }
    bool poll_name(const std::vector<std::string>& paths, int64_t /*now*/, bool browsing = false) {
        // Continuous navigation defers only uncached I/O; stationary selection is immediate.
        if (!name_pending || browsing) return false;
        details[size_t(selected)] = names.get_detail(paths[size_t(selected)]);
        name_pending = false; return true;
    }
};
}
