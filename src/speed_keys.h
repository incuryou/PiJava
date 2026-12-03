#pragma once
#include "menu_diagnostics.h"
// P8.3 (current build 0.2.77-p8.11-r2): speed.cfg keyed by JAR SHA256 ("sha256:<hex>") instead of full path.
// Old path keys are migrated once (jar hashed if it still exists); unresolvable keys are kept
// verbatim (preserved, ignored). speed.cfg.bak is written once before the first rewrite.
// Hash cache (speed-hash.cache next to speed.cfg): path+size+mtime unchanged -> reuse hash.
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>
#include "host_speed.h"
#include "suite_identity.h"
#include "menu_io.h"

namespace speed_keys {

inline std::string norm_path_key(std::string p) {
#ifdef __SWITCH__
    for (char& c : p) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
#endif
    return p;
}

struct CacheEntry { uint64_t size = 0; int64_t mtime = 0; std::string sha; };
struct State {
    std::string dir;                       // e.g. sdmc:/switch/j2me
    std::map<std::string, CacheEntry> cache;
    std::unordered_map<std::string, std::string> norm_index; // normalized path -> canonical cache key
    bool cache_dirty = false;
    std::map<std::string, std::string> memo; // per-session path->key, avoids per-frame stat
    int hashed = 0, hits = 0;              // stats for logging/tests
    std::string cfg() const { return dir + "/speed.cfg"; }
    std::string bak() const { return dir + "/speed.cfg.bak"; }
    std::string cache_path() const { return dir + "/speed-hash.cache"; }
};

inline const CacheEntry* find_cached(const State& s, const std::string& path) {
    auto it = s.cache.find(path);
    if (it != s.cache.end()) return &it->second;
#ifdef __SWITCH__
    auto ni = s.norm_index.find(norm_path_key(path));
    if (ni != s.norm_index.end()) {
        auto it2 = s.cache.find(ni->second);
        if (it2 != s.cache.end()) return &it2->second;
    }
#endif
    return nullptr;
}

inline bool is_hash_key(const std::string& k) {
    if (k.size() != 71 || k.compare(0, 7, "sha256:") != 0) return false;
    for (size_t i = 7; i < k.size(); ++i) { char c = k[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false; }
    return true;
}

inline void load_cache(State& s) {
    s.cache.clear();
    s.norm_index.clear();
    std::ifstream in(s.cache_path().c_str(), std::ios::binary);
    std::string line;
    if (!in || !std::getline(in, line) || line != "J2ME_HASHCACHE 1") return;
    while (std::getline(in, line)) {
        size_t a = line.rfind('\t'); if (a == std::string::npos || a == 0) continue;
        size_t b = line.rfind('\t', a - 1); if (b == std::string::npos || b == 0) continue;
        size_t c = line.rfind('\t', b - 1); if (c == std::string::npos || c == 0) continue;
        CacheEntry e; e.sha = line.substr(a + 1);
        if (e.sha.size() != 64) continue;
        e.size = std::strtoull(line.substr(c + 1, b - c - 1).c_str(), nullptr, 10);
        e.mtime = std::strtoll(line.substr(b + 1, a - b - 1).c_str(), nullptr, 10);
        const std::string key = line.substr(0, c);
        s.cache[key] = e;
        s.norm_index[norm_path_key(key)] = key;
    }
}

inline std::string serialize_cache(const State& s) {
    std::string data;
    data.reserve(24 + s.cache.size() * 160);
    data.append("J2ME_HASHCACHE 1\n");
    for (const auto& kv : s.cache) {
        data.append(kv.first);
        data.push_back('\t');
        data.append(std::to_string(kv.second.size));
        data.push_back('\t');
        data.append(std::to_string(kv.second.mtime));
        data.push_back('\t');
        data.append(kv.second.sha);
        data.push_back('\n');
    }
    return data;
}

inline bool save_cache_bytes(const std::string& cache_path, const std::string& data) {
    if (cache_path.empty()) return false;
    const std::string tmp = cache_path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    std::vector<char> io_buf(262144);
    (void)std::setvbuf(f, io_buf.data(), _IOFBF, io_buf.size());
    bool failed = std::fwrite(data.data(), 1, data.size(), f) != data.size();
    failed = std::fflush(f) != 0 || failed;
    failed = std::fclose(f) != 0 || failed;
    if (failed) { std::remove(tmp.c_str()); return false; }
    if (std::rename(tmp.c_str(), cache_path.c_str()) != 0) {
        std::remove(cache_path.c_str());
        if (std::rename(tmp.c_str(), cache_path.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
    }
    return true;
}

inline bool save_cache(State& s) {
    if (!s.cache_dirty) return true;
    if (!save_cache_bytes(s.cache_path(), serialize_cache(s))) return false;
    s.cache_dirty = false;
    return true;
}

// Returns "" if the jar cannot be read.
inline std::string jar_sha(State& s, const std::string& path) {
    struct stat st;
    { MENU_DIAG_SCOPE(speed_stat,SpeedStat);
      menu_io::note(menu_io::Source::SpeedKey,'s');
      if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return ""; }
    auto it = s.cache.find(path);
    if (it != s.cache.end() && it->second.size == (uint64_t)st.st_size && it->second.mtime == (int64_t)st.st_mtime) { s.hits++; return it->second.sha; }
    MENU_DIAG_SCOPE(speed_hash,SpeedHash);
    FILE* f = std::fopen(path.c_str(), "rb");
    menu_io::note(menu_io::Source::SpeedKey,'o');
    if (!f) return "";
    rms_suite_identity_detail::Sha256 h;
    static uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) { MENU_DIAG_BYTES(speed_hash,n); menu_io::note(menu_io::Source::SpeedKey,'r',n); h.update(buf, n); }
    const bool err = std::ferror(f) != 0;
    std::fclose(f);
    if (err) return "";
    CacheEntry e; e.size = (uint64_t)st.st_size; e.mtime = (int64_t)st.st_mtime; e.sha = h.finish();
    s.cache[path] = e; s.norm_index[norm_path_key(path)] = path; s.cache_dirty = true; s.hashed++;
    return e.sha;
}

inline std::string key_for(State& s, const std::string& path) {
    auto m = s.memo.find(path); if (m != s.memo.end()) return m->second;
    const std::string h = jar_sha(s, path);
    const std::string k = h.empty() ? std::string() : "sha256:" + h;
    if (!k.empty()) s.memo[path] = k;
    return k;
}
// RAM-only: fill hash cache and memo from a pack. No stat or JAR read.
inline void install(State& s, const std::string& path, uint64_t size, int64_t mtime, const std::string& sha) {
    if (path.empty() || sha.size() != 64) return;
    CacheEntry e; e.size = size; e.mtime = mtime; e.sha = sha;
    s.cache[path] = e; s.norm_index[norm_path_key(path)] = path; s.memo[path] = "sha256:" + sha;
}
// Capture metadata before the archive read, then verify it again before
// associating its exact loaded-byte digest with a reusable path cache entry.
inline bool file_stamp(const std::string& path, CacheEntry& stamp) {
    MENU_DIAG_SCOPE(speed_stat,SpeedStat);
    menu_io::note(menu_io::Source::SpeedKey,'s');
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    stamp.size = uint64_t(st.st_size); stamp.mtime = int64_t(st.st_mtime);
    return true;
}
inline bool remember_loaded(State& s, const std::string& path, size_t size,
                            const std::string& sha, const CacheEntry* before) {
    CacheEntry after;
    const bool stable = before && file_stamp(path, after) &&
        before->size == size && after.size == size && before->mtime == after.mtime;
    if (!stable || !is_hash_key("sha256:" + sha)) {
        s.memo.erase(path);
        s.norm_index.erase(norm_path_key(path));
        if (s.cache.erase(path)) s.cache_dirty = true;
        return false;
    }
    auto found = s.cache.find(path);
    if (found == s.cache.end() || found->second.size != after.size ||
        found->second.mtime != after.mtime || found->second.sha != sha) {
        after.sha = sha; s.cache[path] = after; s.norm_index[norm_path_key(path)] = path; s.cache_dirty = true;
    }
    s.memo[path] = "sha256:" + sha;
    return true;
}
inline int lookup_sha(const std::map<std::string, int>& speeds, const std::string& sha, int default_speed=60) {
    const auto found = speeds.find("sha256:" + sha);
    return host_speed::normalize(found == speeds.end() ? default_speed : found->second);
}
inline bool memoized(const State& s, const std::string& path) { return s.memo.count(path)!=0; }

inline bool copy_file(const std::string& from, const std::string& to) {
    std::ifstream in(from.c_str(), std::ios::binary); if (!in) return false;
    std::ofstream out(to.c_str(), std::ios::binary | std::ios::trunc); if (!out) return false;
    out << in.rdbuf(); out.close(); return !out.fail();
}
inline bool exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

struct MigrateResult { int migrated = 0, kept = 0; bool rewritten = false, bak_written = false, save_ok = true; };

// Write speed.cfg; speed.cfg.bak is created once (only if it does not exist yet) from the pre-rewrite file.
inline bool rewrite(State& s, const std::map<std::string, int>& speeds, bool* bak_written = nullptr) {
    if (exists(s.cfg()) && !exists(s.bak())) { bool ok = copy_file(s.cfg(), s.bak()); if (bak_written) *bak_written = ok; }
    return host_speed::save(s.cfg(), speeds);
}

inline MigrateResult migrate(State& s, std::map<std::string, int>& speeds) {
    MigrateResult r;
    std::map<std::string, int> out;
    for (auto& kv : speeds) if (is_hash_key(kv.first)) out[kv.first] = kv.second;
    for (auto& kv : speeds) {
        if (is_hash_key(kv.first)) continue;
        const std::string k = key_for(s, kv.first);
        if (k.empty()) { out[kv.first] = kv.second; r.kept++; continue; }   // unresolvable: preserved
        if (!out.count(k)) out[k] = kv.second;                             // existing hash entry wins
        r.migrated++;
    }
    if (r.migrated) { r.rewritten = true; r.save_ok = rewrite(s, out, &r.bak_written); }
    speeds.swap(out);
    return r;
}

inline int lookup(State& s, std::map<std::string, int>& speeds, const std::string& path) {
    if (speeds.empty()) return 60; // New games default to 60; no JAR I/O for an empty override map.
    const std::string k = key_for(s, path);
    auto it = k.empty() ? speeds.end() : speeds.find(k);
    return it == speeds.end() ? 60 : host_speed::normalize(it->second);
}

} // namespace speed_keys
