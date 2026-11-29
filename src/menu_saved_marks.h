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
    std::unordered_set<std::string> jars_, legacy_ids_, legacy_j2s5_names_;
    std::unordered_map<std::string,std::string> bindings_;
    bool has_sha_slots_ = false;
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
        std::unordered_set<std::string> found, blocked, old_ids, j2s5_names;
        bool any_sha_slot = false;
        const bool complete = menu_directory::entries(directory, [&](const char* raw, bool regular) {
            std::string name=key(raw);
            const auto tail = [&](const std::string& suffix) {
                return name.size() > suffix.size() && !name.compare(name.size() - suffix.size(), suffix.size(), suffix);
            };
            // Old filename slots have no identity in their directory entry.
            // Read only the bounded header prefix, never an archive.
            // - J2S6 enveloped slots bind via their embedded 64-hex jar SHA-256.
            // - Legacy J2S5 slots (no J2S6 envelope) bind their filename for the
            //   list badge only; resume/delete always run full payload validation.
            if (regular && (tail(".jar.sav") || tail(".jar.sav.previous"))) {
                std::ifstream in(directory + "/" + raw, std::ios::binary);
                char header[136]{};
                in.read(header, sizeof(header));
                const std::streamsize got = in.gcount();
                if (got >= 136 && !std::memcmp(header, "J2S6", 4)) {
                    const std::string sha(header + 72, 64);
                    if (api_state_envelope::fingerprint(sha)) old_ids.insert(sha);
                } else if (got >= 4 && !std::memcmp(header, "J2S5", 4)) {
                    const size_t cut = tail(".sav.previous") ? 13 : 4;
                    j2s5_names.insert(name.substr(0, name.size() - cut));
                }
            }
            if (tail(".sav.previous")) {
                if (regular) {
                    const std::string stem = name.substr(0, name.size() - 13);
                    found.insert(stem);
                    if (stem.size() == 71 && !stem.compare(0, 7, "sha256-") && api_state_envelope::fingerprint(stem.substr(7)))
                        any_sha_slot = true;
                }
            } else if (tail(".sav")) {
                const std::string stem = name.substr(0, name.size() - 4);
                (regular ? found : blocked).insert(stem);
                if (regular && stem.size() == 71 && !stem.compare(0, 7, "sha256-") && api_state_envelope::fingerprint(stem.substr(7)))
                    any_sha_slot = true;
            }
        });
        if (complete) {
            for (const auto& name : blocked) { found.erase(name); j2s5_names.erase(name); }
            jars_.swap(found); legacy_ids_.swap(old_ids); legacy_j2s5_names_.swap(j2s5_names);
            has_sha_slots_ = any_sha_slot;
        } else {
            struct stat st{};
            if(stat(directory.c_str(),&st)!=0&&errno==ENOENT){
                jars_.clear(); legacy_ids_.clear(); legacy_j2s5_names_.clear(); has_sha_slots_ = false;
            }
        }
    }
    bool has_identity(const std::string& sha) const {
        return api_state_envelope::fingerprint(sha) && (jars_.count("sha256-" + sha) || legacy_ids_.count(sha));
    }
    bool has_j2s5(const std::string& path) const { return legacy_j2s5_names_.count(basename(path)) != 0; }
    bool has_any_sha_slots() const { return has_sha_slots_ || !legacy_ids_.empty(); }
    void clear_bindings() { bindings_.clear(); }
    void bind(const std::string& path, const std::string& sha) {
        const std::string k = key(path);
        if (sha.empty()) bindings_.erase(k); else bindings_[k]=sha;
    }
    void note_saved_identity(const std::string& path, const std::string& sha) {
        if (!api_state_envelope::fingerprint(sha)) return;
        jars_.insert("sha256-" + sha);
        has_sha_slots_ = true;
        if (!path.empty()) bindings_[key(path)] = sha;
    }
    bool verified(const std::string& path) const {
        const auto it=bindings_.find(key(path));
        if (it!=bindings_.end() && has_identity(it->second)) return true;
        return has_j2s5(path);
    }
    // Called by the visible page. A known archive with a matching saved digest
    // gets at most one stat per catalog scan. Unknown archives are never hashed
    // on the main thread; *needs_hash signals the background worker instead.
    bool verified(const std::string& path,const speed_keys::State& keys,bool* needs_hash=nullptr) {
        if (needs_hash) *needs_hash = false;
        const std::string k = key(path);
        const auto binding = bindings_.find(k);
        if (binding != bindings_.end() && !binding->second.empty() && has_identity(binding->second))
            return true;
        const speed_keys::CacheEntry* cached = speed_keys::find_cached(keys, path);
        if (cached) {
            if (has_identity(cached->sha)) {
                speed_keys::CacheEntry stamp;
                const bool stable = speed_keys::file_stamp(path, stamp) &&
                    stamp.size == cached->size && stamp.mtime == cached->mtime;
                if (stable) {
                    bindings_[k] = cached->sha;
                    return true;
                }
                // mtime/size drifted (e.g. SD card copy): schedule background re-hash
                // rather than permanently hiding the badge for this session.
                bindings_.erase(k);
                if (needs_hash && has_any_sha_slots()) *needs_hash = true;
            }
            return has_j2s5(path);
        }
        if (has_j2s5(path)) return true;
        if (needs_hash && has_any_sha_slots()) *needs_hash = true;
        return false;
    }
    bool contains(const std::string& path) const { return jars_.count(basename(path)) != 0; }
    void set(const std::string& path, bool present) {
        const auto name = basename(path);
        if (present) jars_.insert(name); else jars_.erase(name);
    }
};
}
