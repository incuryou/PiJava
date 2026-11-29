#pragma once
#include "instant_state_file.h"
#include "menu_directory.h"
#include <algorithm>
#include <set>
#include <vector>

namespace instant_slots {
enum class Result { Ready, Missing, Unreadable, WrongGame };
struct Paths { std::string keyed, legacy; };

// The .previous file is the reader's journal only when the main is absent.
// An identifiable foreign old primary may share a basename with our journal.
template<class Inspect>
Result inspect_pair(const std::string& path, bool shared, Inspect inspect) {
    Result main = inspect(path);
    if (main != Result::Missing && !(shared && main == Result::WrongGame)) return main;
    Result prior = inspect(path + ".previous");
    return prior == Result::Missing ? main : prior;
}

inline bool legacy_names(const std::string& primary, std::vector<std::string>& names) {
    const auto slash = primary.find_last_of('/');
    const std::string directory = slash == std::string::npos ? "." : primary.substr(0, slash);
    std::set<std::string> bases;
    if (!menu_directory::entries(directory, [&](const char* raw, bool regular) {
        if (!regular) return;
        std::string name(raw), lower(name);
        for (char& c : lower) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        const std::string journal=".previous", suffix=".jar.sav";
        if (lower.size()>journal.size() && lower.compare(lower.size()-journal.size(),journal.size(),journal)==0) {
            name.resize(name.size()-journal.size()); lower.resize(name.size());
        }
        if (lower.size()>suffix.size() && lower.compare(lower.size()-suffix.size(),suffix.size(),suffix)==0)
            bases.insert(name);
    })) {
        struct stat st{};
        return stat(directory.c_str(), &st) != 0 && errno == ENOENT;
    }
    for (const auto& base : bases) names.push_back(slash == std::string::npos ? base : directory + "/" + base);
    return true;
}

inline bool same_path(const std::string& a, const std::string& b) {
#ifdef __SWITCH__
    auto lower=[](char c){return c>='A' && c<='Z' ? c+('a'-'A') : int(c);};
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),[&](char x,char y){
        return lower(x)==lower(y);
    });
#else
    return a==b;
#endif
}

inline bool other_basename(const Paths& paths,const std::string& file) {
    for (const auto* base : {&paths.keyed,&paths.legacy}) {
        if (same_path(file,*base) || same_path(file,*base+".previous") || same_path(file,*base+".tmp")) return false;
    }
    return true;
}

template<class Inspect>
Result locate(const Paths& paths, Inspect inspect) {
    Result canonical = inspect_pair(paths.keyed, false, inspect);
    if (canonical != Result::Missing || same_path(paths.keyed,paths.legacy)) return canonical;
    Result named = inspect_pair(paths.legacy, true, inspect);
    if (named == Result::Ready || named == Result::Unreadable) return named;
    std::vector<std::string> aliases;
    if (!legacy_names(paths.legacy, aliases)) return Result::Unreadable;
    bool found = false;
    for (const auto& path : aliases) {
        if (same_path(path,paths.legacy)) continue;
        const auto candidate=inspect_pair(path,true,inspect);
        // Alias discovery has no claim on unreadable files of unknown ownership.
        if (candidate==Result::Ready) {
            if (found) return Result::Unreadable; // Multiple renamed originals are ambiguous.
            found = true;
        }
    }
    return found ? Result::Ready : named;
}

// Discover every owned persistent old copy before deleting the keyed copy.
// A foreign basename collision is preserved, including mixed old journals.
template<class Inspect>
Result erase(const Paths& paths, Inspect inspect) {
    std::vector<std::string> owned;
    auto collect = [&](const std::string& base, bool shared, bool direct) {
        for (const std::string suffix : {".previous", ".tmp", ""}) {
            const auto file = base + suffix;
            const Result result = inspect(file);
            if (result == Result::Ready) owned.push_back(file);
            else if (!shared && result == Result::WrongGame) return result;
            else if (result == Result::Unreadable && (!shared || direct)) return result;
        }
        return Result::Ready;
    };
    if (!same_path(paths.keyed,paths.legacy)) {
        std::vector<std::string> aliases;
        if (!legacy_names(paths.legacy, aliases)) return Result::Unreadable;
        if (collect(paths.legacy, true, true) != Result::Ready) return Result::Unreadable;
        for (const auto& path : aliases)
            if (!same_path(path,paths.legacy)) collect(path,true,false);
    }
    const auto result = collect(paths.keyed, false, true);
    if (result != Result::Ready) return result;
    if (owned.empty()) return Result::Missing;
    for (const auto& file : owned) if (std::remove(file.c_str()) != 0) return Result::Unreadable;
    return Result::Ready;
}
} // namespace instant_slots
