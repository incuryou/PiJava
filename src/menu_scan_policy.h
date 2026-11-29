#pragma once
// Cheap games-directory fingerprint for the host menu. Used to skip a full
// JAR rescan when returning from a game: compare directory mtime and a
// readdir-only .jar count (no per-file stat).
#include "menu_directory.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <dirent.h>
#include <sys/stat.h>

namespace menu_scan_policy {

struct Stamp {
    bool ok = false;
    int64_t mtime = 0;
    uint64_t jars = 0;
};

inline bool is_jar_name(const char* name) {
    if (!name) return false;
    const size_t n = std::strlen(name);
    if (n <= 4) return false;
    char ext[5] = {name[n - 4], name[n - 3], name[n - 2], name[n - 1], 0};
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return std::strcmp(ext, ".jar") == 0;
}

inline Stamp directory_stamp(const std::string& games_dir) {
    struct stat st{};
    if (games_dir.empty() || games_dir.find('\0') != std::string::npos ||
        stat(games_dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return {};
    return {true, int64_t(st.st_mtime), 0};
}
inline Stamp inspect(const std::string& games_dir) {
    auto stamp = directory_stamp(games_dir);
    if (stamp.ok) stamp.ok = menu_directory::entries(games_dir, [&](const char* name, bool) {
        if (is_jar_name(name)) ++stamp.jars;
    });
    return stamp;
}

inline bool unchanged(const Stamp& previous, const Stamp& current) {
    return previous.ok && current.ok && previous.mtime == current.mtime &&
           previous.jars == current.jars;
}

// One known successful unlink changes the count by one. Refresh only the
// directory timestamp; the next ordinary inspect still checks external edits.
inline Stamp after_removal(const Stamp& previous,const std::string& games_dir) {
    if(!previous.ok||!previous.jars)return {};
    struct stat st{};
    if(stat(games_dir.c_str(),&st)!=0||!S_ISDIR(st.st_mode))return {};
    return {true,int64_t(st.st_mtime),previous.jars-1};
}

inline bool should_reuse(const Stamp& previous, const Stamp& current, bool have_items) {
    return have_items && unchanged(previous, current);
}

} // namespace menu_scan_policy
