#pragma once
// Persistent boot cache for legacy bare J2S5 slot identities.
// Maps (filename_key, file_size, file_mtime) -> 64-hex suite SHA-256 so the
// Core 2 SAVE_INDEX worker avoids re-reading and parsing multi-MB legacy .sav
// files on every boot when their stat metadata is unchanged.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <sys/stat.h>
#include "api_state_envelope.h"

namespace legacy_save_cache {

struct Entry {
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string sha;
};

class Store {
    std::string path_;
    std::unordered_map<std::string, Entry> entries_;
    std::unordered_set<std::string> seen_;
    bool loaded_ = false;
    bool dirty_ = false;
    size_t hits_ = 0;
    size_t misses_ = 0;

    static constexpr size_t kMaxEntries = 8192;

    static std::string key_for(const std::string& file_path) {
        const size_t pos = file_path.find_last_of('/');
        std::string name = (pos == std::string::npos) ? file_path : file_path.substr(pos + 1);
#ifdef __SWITCH__
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
#endif
        return name;
    }

public:
    explicit Store(std::string cache_path = {}) : path_(std::move(cache_path)) {}

    void set_path(std::string cache_path) {
        if (path_ == cache_path) return;
        path_ = std::move(cache_path);
        entries_.clear();
        seen_.clear();
        loaded_ = false;
        dirty_ = false;
    }

    void begin_scan() {
        seen_.clear();
        hits_ = 0;
        misses_ = 0;
        if (!loaded_ && !path_.empty()) load();
    }

    size_t hits() const { return hits_; }
    size_t misses() const { return misses_; }
    size_t size() const { return entries_.size(); }

    void load() {
        loaded_ = true;
        entries_.clear();
        dirty_ = false;
        if (path_.empty()) return;
        std::ifstream in(path_.c_str(), std::ios::binary);
        std::string line;
        if (!in || !std::getline(in, line)) return;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line != "J2ME_LEGACYSAVE 1") return;
        while (entries_.size() < kMaxEntries && std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t a = line.rfind('\t');
            if (a == std::string::npos || a == 0) continue;
            const size_t b = line.rfind('\t', a - 1);
            if (b == std::string::npos || b == 0) continue;
            const size_t c = line.rfind('\t', b - 1);
            if (c == std::string::npos || c == 0) continue;
            Entry e;
            e.sha = line.substr(a + 1);
            if (!api_state_envelope::fingerprint(e.sha)) continue;
            e.size = std::strtoull(line.substr(c + 1, b - c - 1).c_str(), nullptr, 10);
            e.mtime = std::strtoll(line.substr(b + 1, a - b - 1).c_str(), nullptr, 10);
            const std::string key = line.substr(0, c);
            if (!key.empty()) entries_[key] = std::move(e);
        }
    }

    bool lookup(const std::string& file_path, uint64_t& out_size, int64_t& out_mtime, std::string& out_sha) {
        struct stat st{};
        if (stat(file_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
        out_size = uint64_t(st.st_size);
        out_mtime = int64_t(st.st_mtime);
        const std::string k = key_for(file_path);
        seen_.insert(k);
        const auto it = entries_.find(k);
        if (it != entries_.end() && it->second.size == out_size && it->second.mtime == out_mtime &&
            api_state_envelope::fingerprint(it->second.sha)) {
            out_sha = it->second.sha;
            ++hits_;
            return true;
        }
        ++misses_;
        return false;
    }

    void record(const std::string& file_path, uint64_t size, int64_t mtime, const std::string& sha) {
        if (!api_state_envelope::fingerprint(sha)) return;
        const std::string k = key_for(file_path);
        if (k.empty()) return;
        seen_.insert(k);
        auto it = entries_.find(k);
        if (it != entries_.end() && it->second.size == size && it->second.mtime == mtime && it->second.sha == sha)
            return;
        if (it == entries_.end() && entries_.size() >= kMaxEntries) return;
        entries_[k] = {size, mtime, sha};
        dirty_ = true;
    }

    bool finish_scan(bool complete) {
        if (complete) {
            for (auto it = entries_.begin(); it != entries_.end(); ) {
                if (!seen_.count(it->first)) {
                    it = entries_.erase(it);
                    dirty_ = true;
                } else {
                    ++it;
                }
            }
        }
        if (!dirty_ || path_.empty()) return true;
        std::string buf;
        buf.reserve(20 + entries_.size() * 128);
        buf.append("J2ME_LEGACYSAVE 1\n");
        for (const auto& kv : entries_) {
            buf.append(kv.first);
            buf.push_back('\t');
            buf.append(std::to_string(kv.second.size));
            buf.push_back('\t');
            buf.append(std::to_string(kv.second.mtime));
            buf.push_back('\t');
            buf.append(kv.second.sha);
            buf.push_back('\n');
        }
        const std::string tmp = path_ + ".tmp";
        FILE* f = std::fopen(tmp.c_str(), "wb");
        if (!f) return false;
        std::vector<char> io_buf(65536);
        (void)std::setvbuf(f, io_buf.data(), _IOFBF, io_buf.size());
        bool failed = std::fwrite(buf.data(), 1, buf.size(), f) != buf.size();
        failed = std::fflush(f) != 0 || failed;
        failed = std::fclose(f) != 0 || failed;
        if (failed) { std::remove(tmp.c_str()); return false; }
        if (std::rename(tmp.c_str(), path_.c_str()) != 0) {
            std::remove(path_.c_str());
            if (std::rename(tmp.c_str(), path_.c_str()) != 0) {
                std::remove(tmp.c_str());
                return false;
            }
        }
        dirty_ = false;
        return true;
    }
};

} // namespace legacy_save_cache
