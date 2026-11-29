#pragma once
#include "menu_directory.h"
#include <unordered_set>
#include <unordered_map>
#include <fstream>
#include "api_state_envelope.h"
#include "speed_keys.h"

namespace menu_saved_marks {
// This index feeds only the list badge. Resume/delete always open the real
// state via the original validator. A primary path shadows its journal.
class Index {
    std::unordered_set<std::string> jars_, legacy_ids_;
    std::unordered_map<std::string,std::string> bindings_;
    static std::string key(std::string name) {
#ifdef __SWITCH__
        // SD filenames and their extensions are ASCII case-insensitive.
        for(char& c:name)if(c>='A'&&c<='Z')c=char(c+('a'-'A'));
#endif
        return name;
    }
    static std::string basename(const std::string& path) {
        const size_t pos = path.find_last_of('/');
        return key(pos == std::string::npos ? path : path.substr(pos + 1));
    }
public:
    void refresh(const std::string& directory) {
        std::unordered_set<std::string> found, blocked, old_ids;
        const bool complete = menu_directory::entries(directory, [&](const char* raw, bool regular) {
            std::string name=key(raw);
            const auto tail = [&](const std::string& suffix) {
                return name.size() > suffix.size() && !name.compare(name.size() - suffix.size(), suffix.size(), suffix);
            };
            // Old filename slots have no identity in their directory entry.
            // Read only the bounded envelope prefix, never an archive. Raw
            // J2S5 owners are established by the explicit load/delete action.
            if (regular && (tail(".jar.sav") || tail(".jar.sav.previous"))) {
                std::ifstream in(directory + "/" + raw, std::ios::binary);
                char header[136]{};
                if (in.read(header,sizeof(header)) && !std::memcmp(header,"J2S6",4)) {
                    const std::string sha(header+72,64);
                    if (api_state_envelope::fingerprint(sha)) old_ids.insert(sha);
                }
            }
            if (tail(".sav.previous")) {
                if (regular) found.insert(name.substr(0, name.size() - 13));
            } else if (tail(".sav")) {
                (regular ? found : blocked).insert(name.substr(0, name.size() - 4));
            }
        });
        if (complete) {
            for (const auto& name : blocked) found.erase(name);
            jars_.swap(found); legacy_ids_.swap(old_ids);
        } else {
            struct stat st{};
            if(stat(directory.c_str(),&st)!=0&&errno==ENOENT){ jars_.clear(); legacy_ids_.clear(); }
        }
    }
    bool has_identity(const std::string& sha) const {
        return api_state_envelope::fingerprint(sha) && (jars_.count("sha256-" + sha) || legacy_ids_.count(sha));
    }
    void clear_bindings() { bindings_.clear(); }
    void bind(const std::string& path, const std::string& sha) {
        if (sha.empty()) bindings_.erase(path); else bindings_[path]=sha;
    }
    bool verified(const std::string& path) const {
        const auto it=bindings_.find(path);
        return it!=bindings_.end() && has_identity(it->second);
    }
    // Called by the visible page. A known archive with a matching saved digest
    // gets at most one stat per catalog scan. Unknown archives are never hashed.
    bool verified(const std::string& path,const speed_keys::State& keys) {
        const auto cached=keys.cache.find(path);
        if (cached==keys.cache.end() || !has_identity(cached->second.sha)) return false;
        const auto binding=bindings_.find(path);
        if (binding!=bindings_.end()) {
            if (binding->second==cached->second.sha) return true;
            if (binding->second.empty()) return false;
        }
        speed_keys::CacheEntry stamp;
        const auto& old=cached->second;
        const bool stable=speed_keys::file_stamp(path,stamp) && stamp.size==old.size && stamp.mtime==old.mtime;
        bindings_[path]=stable ? old.sha : "";
        return stable;
    }
    bool contains(const std::string& path) const { return jars_.count(basename(path)) != 0; }
    void set(const std::string& path, bool present) {
        const auto name = basename(path);
        if (present) jars_.insert(name); else jars_.erase(name);
    }
};
}
