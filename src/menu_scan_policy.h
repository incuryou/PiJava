#pragma once
// Cheap games-directory fingerprint for the host menu. Used to skip a full
// JAR rescan when returning from a game: compare directory mtime and the
// regular .jar names found during the existing directory walk.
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
    uint64_t name_hash = 0;
};

inline bool is_jar_name(const char* name) {
    if (!name) return false;
    const size_t n = std::strlen(name);
    if (n <= 4) return false;
    char ext[5] = {name[n - 4], name[n - 3], name[n - 2], name[n - 1], 0};
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return std::strcmp(ext, ".jar") == 0;
}

inline uint64_t hash_name(const char* name) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (; *name; ++name) {
        hash ^= static_cast<unsigned char>(*name);
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

// Both discovery and return checks must count the same regular JARs.
inline bool collect_entry(Stamp& stamp, const char* name, bool regular) {
    if (!regular || !is_jar_name(name)) return false;
    ++stamp.jars;
    stamp.name_hash += hash_name(name); // independent of directory order
    return true;
}

inline Stamp directory_stamp(const std::string& games_dir) {
    struct stat st{};
    if (games_dir.empty() || games_dir.find('\0') != std::string::npos ||
        stat(games_dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return {};
    return {true, int64_t(st.st_mtime), 0};
}
inline Stamp inspect(const std::string& games_dir, const Stamp* previous = nullptr) {
    auto stamp = directory_stamp(games_dir);
    // If reuse is already impossible, leave the single full walk to discovery.
    // Equal mtimes still need the name/count check (FAT timestamps are coarse).
    if (previous && (!previous->ok || previous->mtime != stamp.mtime)) return {};
    if (stamp.ok) stamp.ok = menu_directory::entries(games_dir, [&](const char* name, bool regular) {
        collect_entry(stamp, name, regular);
    });
    return stamp;
}

inline bool unchanged(const Stamp& previous, const Stamp& current) {
    return previous.ok && current.ok && previous.mtime == current.mtime &&
           previous.jars == current.jars && previous.name_hash == current.name_hash;
}

// Update the known entry removal without scanning the rest of the directory.
inline Stamp after_removal(const Stamp& previous,const std::string& games_dir,const std::string& path) {
    if(!previous.ok||!previous.jars)return {};
    const auto current=directory_stamp(games_dir);
    const auto slash=path.find_last_of("/\\");
    const char* name=path.c_str()+(slash==std::string::npos ? 0 : slash+1);
    if(!current.ok||!is_jar_name(name))return {};
    return {true,current.mtime,previous.jars-1,previous.name_hash-hash_name(name)};
}

inline bool should_reuse(const Stamp& previous, const Stamp& current, bool have_items) {
    return have_items && unchanged(previous, current);
}

} // namespace menu_scan_policy
