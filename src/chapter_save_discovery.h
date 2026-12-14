#pragma once
#include "chapter_save.h"
#include "speed_keys.h"
#include <unordered_map>

namespace chapter_ui {
struct Entry {
    std::string label, path, identity;
    size_t stores = 0;
};

struct Candidate {
    std::string label, path;
    speed_keys::CacheEntry cached;
};

struct DiscoveryRequest {
    std::string root, target_path;
    std::vector<Candidate> candidates;
    bool search_unmatched = false;
};

enum class TargetStores { Unknown, Empty, Present };
struct Discovery {
    std::vector<Entry> sources;
    std::string target_id, error;
    TargetStores target_stores = TargetStores::Unknown;
    size_t rejected = 0;
    bool complete = true, search_available = false;
    std::vector<Candidate> learned;
};
using Publish = std::function<void(Discovery)>;

// The picker supplements the existing V8 identity cache with session-only
// results for older files. A cache hit is enough to list a row. Prepare and
// import still verify both JARs and the actual RMS files without this cache.
struct DiscoveryCache {
    std::unordered_map<std::string, speed_keys::CacheEntry> jars;
    std::unordered_map<std::string, struct stat> checked_stores;

    const speed_keys::CacheEntry* cached(const Candidate& candidate) const {
        const auto found = jars.find(candidate.path);
        if (found != jars.end()) return &found->second;
        return chapter_save::identity(candidate.cached.sha) ? &candidate.cached : nullptr;
    }

    speed_keys::CacheEntry resolve(const Candidate& candidate, const chapter_save::Continue& current,
                                  bool hash_missing) {
        const auto* entry = cached(candidate);
        if (!entry && !hash_missing) return {};
        struct stat before{}, after{};
        if (lstat(candidate.path.c_str(), &before) != 0 || !S_ISREG(before.st_mode)) return {};
        const auto current_stamp = [&](const speed_keys::CacheEntry& known) {
            return known.size == uint64_t(before.st_size) && known.mtime == int64_t(before.st_mtime);
        };
        if (entry && current_stamp(*entry)) return *entry;
        if (chapter_save::identity(candidate.cached.sha) && current_stamp(candidate.cached))
            return candidate.cached;
        if (!hash_missing) return {};
        auto identity = chapter_save::jar_identity(candidate.path, current);
        if (identity.empty() || lstat(candidate.path.c_str(), &after) != 0 || !same(before, after)) return {};
        speed_keys::CacheEntry verified{uint64_t(after.st_size), int64_t(after.st_mtime), std::move(identity)};
        remember(jars, candidate.path, verified);
        return verified;
    }

    bool check_store(const std::string& path, const struct stat& observed) {
        const auto found = checked_stores.find(path);
        if (found != checked_stores.end() && same(found->second, observed)) return true;
        if (!j2me_rms::valid_snapshot(path)) {
            checked_stores.erase(path);
            return false;
        }
        remember(checked_stores, path, observed);
        return true;
    }

private:
    static bool same(const struct stat& left, const struct stat& right) {
        if (left.st_mode != right.st_mode || left.st_ino != right.st_ino ||
            left.st_size != right.st_size || left.st_mtime != right.st_mtime || left.st_ctime != right.st_ctime)
            return false;
#if defined(__linux__) || defined(__SWITCH__)
        return left.st_mtim.tv_nsec == right.st_mtim.tv_nsec && left.st_ctim.tv_nsec == right.st_ctim.tv_nsec;
#else
        return true;
#endif
    }

    template<class T>
    static void remember(std::unordered_map<std::string, T>& cache, const std::string& key, const T& value) {
        if (cache.size() >= 16384) cache.clear();
        cache.insert_or_assign(key, value);
    }
};

// The initial page matches the saved identities already known to the launcher.
// A separate, cancellable pass resolves older files that have no cached match.
inline Discovery discover(const DiscoveryRequest& request, const chapter_save::Continue& current,
                          DiscoveryCache& cache, const Publish& progress = {}) {
    Discovery result;
    const std::string suites = request.root + "/suites";
    const int root_kind = chapter_save::directory(request.root);
    const int suites_kind = root_kind == 1 ? chapter_save::directory(suites) : root_kind;
    if (suites_kind == 0) { result.target_stores = TargetStores::Empty; return result; }
    std::vector<std::string> names;
    if (suites_kind < 0 || !chapter_save::names(suites, names)) {
        result.error = "无法读取存档目录";
        return result;
    }
    std::unordered_map<std::string, size_t> available;
    for (auto& name : names) {
        if (!current()) return {};
        if (chapter_save::identity(name)) available.emplace(std::move(name), 0);
    }
    if (available.empty()) { result.target_stores = TargetStores::Empty; return result; }

    const auto target = std::find_if(request.candidates.begin(), request.candidates.end(),
                                     [&](const Candidate& item) { return item.path == request.target_path; });
    const Candidate fallback{{}, request.target_path, {}};
    const auto& target_candidate = target != request.candidates.end() ? *target : fallback;
    const bool known_sources = std::any_of(request.candidates.begin(), request.candidates.end(),
        [&](const Candidate& item) {
            if (item.path == request.target_path) return false;
            const auto* known = cache.cached(item);
            return known && available.count(known->sha);
        });
    const bool need_target = known_sources || request.search_unmatched;
    result.target_id = cache.resolve(target_candidate, current, need_target).sha;
    if (!current()) return {};
    if (need_target && result.target_id.empty()) { result.error = "无法读取目标游戏文件"; return result; }

    const chapter_save::SnapshotCheck verify = [&](const std::string& path, const struct stat& st) {
        return cache.check_store(path, st);
    };
    const auto count_stores = [&](const std::string& identity) -> size_t {
        std::vector<chapter_save::Store> stores;
        std::string error;
        bool empty = false;
        if (chapter_save::inspect(request.root, identity, stores, error, current, &empty, verify))
            return stores.size();
        if (!empty && current()) ++result.rejected;
        return 0;
    };
    if (available.erase(result.target_id)) {
        if (count_stores(result.target_id)) result.target_stores = TargetStores::Present;
    } else if (!result.target_id.empty() &&
               chapter_save::directory(suites + "/" + result.target_id + ".chapter-old") == 0) {
        result.target_stores = TargetStores::Empty;
    }

    std::map<size_t, Entry> matches;
    std::vector<size_t> unbound;
    bool preview_sent = false;
    const auto preview = [&] {
        if (preview_sent || !progress || matches.empty() || available.empty() || !current()) return;
        Discovery first = result;
        first.complete = false;
        for (const auto& row : matches) first.sources.push_back(row.second);
        progress(std::move(first));
        preview_sent = true;
    };
    const auto bind = [&](size_t index, speed_keys::CacheEntry identity) {
        if (identity.sha.empty()) return false;
        const auto save = available.find(identity.sha);
        if (save == available.end()) return true;
        const auto& item = request.candidates[index];
        const auto count = save->second ? save->second : count_stores(identity.sha);
        if (count) {
            matches.emplace(index, Entry{item.label, item.path, identity.sha, count});
            if (item.cached.sha != identity.sha || item.cached.size != identity.size || item.cached.mtime != identity.mtime)
                result.learned.push_back({{}, item.path, std::move(identity)});
        }
        available.erase(save); // Aliases of a suite share the same RMS files.
        preview();
        return true;
    };
    for (size_t i = 0; i < request.candidates.size() && !available.empty(); ++i) {
        if (!current()) return {};
        const auto& item = request.candidates[i];
        if (item.path == request.target_path) continue;
        const auto* cached = cache.cached(item);
        if (!cached || !available.count(cached->sha) || !bind(i, cache.resolve(item, current, false)))
            unbound.push_back(i);
    }
    if (request.search_unmatched && !unbound.empty()) {
        // The archive reads in this pass run only on explicit demand. Skip
        // suites without usable data before spending time on unknown JARs.
        for (auto it = available.begin(); it != available.end();) {
            if (!current()) return {};
            const auto count = count_stores(it->first);
            if (count) { it->second = count; ++it; }
            else it = available.erase(it);
        }
        for (const size_t i : unbound) {
            if (available.empty()) break;
            if (!current()) return {};
            const auto& item = request.candidates[i];
            bind(i, cache.resolve(item, current, true));
        }
    }
    if (!current()) return {};
    result.search_available = !request.search_unmatched && !available.empty() && !unbound.empty();
    result.sources.reserve(matches.size());
    for (auto& row : matches) result.sources.push_back(std::move(row.second));
    return result;
}

inline Discovery discover(const DiscoveryRequest& request, const chapter_save::Continue& current) {
    DiscoveryCache cache;
    return discover(request, current, cache);
}
}  // namespace chapter_ui
