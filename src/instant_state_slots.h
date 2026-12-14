#pragma once
#include "instant_state_file.h"
#include "menu_directory.h"
#include <algorithm>
#include <set>
#include <unordered_map>
#include <vector>

namespace instant_slots {
enum class Result { Ready, Missing, Unreadable, WrongGame, WrongMidlet, Checking, Partial };
struct Paths { std::string keyed, legacy; };
// An immutable directory snapshot narrows discovery only. Opening, ownership,
// journal precedence and ambiguity still go through the original inspector.
struct LegacyCandidates {
    std::unordered_map<std::string,std::vector<std::string>> by_identity;
    std::vector<std::string> unknown;
    void add(const std::string& identity,const std::string& base) {
        (identity.empty()?unknown:by_identity[identity]).push_back(base);
    }
    void remove(const std::string& identity,const std::string& base) {
        const auto erase_base=[&](std::vector<std::string>& paths){
            paths.erase(std::remove(paths.begin(),paths.end(),base),paths.end());
        };
        if(identity.empty()){erase_base(unknown);return;}
        auto it=by_identity.find(identity);
        if(it!=by_identity.end()){
            erase_base(it->second);
            if(it->second.empty())by_identity.erase(it);
        }
    }
    bool may_match(const std::string& identity)const {
        return !unknown.empty()||by_identity.count(identity)!=0;
    }
    std::vector<std::string> candidates(const std::string& identity)const {
        auto out=unknown;
        const auto found=by_identity.find(identity);
        if(found!=by_identity.end())out.insert(out.end(),found->second.begin(),found->second.end());
        std::sort(out.begin(),out.end());out.erase(std::unique(out.begin(),out.end()),out.end());
        return out;
    }
};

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
Result locate_legacy(const Paths& paths, Inspect inspect, const LegacyCandidates* index=nullptr,
                     const std::string& identity={}) {
    Result named = inspect_pair(paths.legacy, true, inspect);
    if (named != Result::Missing && named != Result::WrongGame) return named;
    std::vector<std::string> aliases;
    if(index&&!identity.empty()) aliases=index->candidates(identity);
    else if (!legacy_names(paths.legacy, aliases)) return Result::Unreadable;
    bool found = false;
    for (const auto& path : aliases) {
        if (same_path(path,paths.legacy)) continue;
        const auto candidate=inspect_pair(path,true,inspect);
        if (candidate==Result::WrongMidlet) named=candidate;
        // Alias discovery has no claim on unreadable files of unknown ownership.
        if (candidate==Result::Ready) {
            if (found) return Result::Unreadable; // Multiple renamed originals are ambiguous.
            found = true;
        }
    }
    return found ? Result::Ready : named;
}

template<class Inspect>
Result locate(const Paths& paths, Inspect inspect, const LegacyCandidates* index=nullptr,
              const std::string& identity={}) {
    Result canonical = inspect_pair(paths.keyed, false, inspect);
    if (canonical != Result::Missing || same_path(paths.keyed,paths.legacy)) return canonical;
    return locate_legacy(paths,inspect,index,identity);
}

// Discover every owned persistent old copy before deleting the keyed copy.
// A foreign basename collision is preserved, including mixed old journals.
template<class Inspect>
Result erase(const Paths& paths, Inspect inspect, const LegacyCandidates* index=nullptr,
             const std::string& identity={},std::vector<std::string>* removed=nullptr) {
    if(removed)removed->clear();
    std::vector<std::string> owned;
    auto collect = [&](const std::string& base, bool shared, bool direct) {
        for (const std::string suffix : {".previous", ".tmp", ""}) {
            const auto file = base + suffix;
            const Result result = inspect(file);
            if (result == Result::Ready) owned.push_back(file);
            else if (result == Result::WrongMidlet) return result;
            else if (!shared && result == Result::WrongGame) return result;
            else if (result == Result::Unreadable && (!shared || direct)) return result;
        }
        return Result::Ready;
    };
    if (!same_path(paths.keyed,paths.legacy)) {
        std::vector<std::string> aliases;
        if(index&&!identity.empty())aliases=index->candidates(identity);
        else if(!legacy_names(paths.legacy,aliases))return Result::Unreadable;
        const auto direct=collect(paths.legacy,true,true);
        if (direct != Result::Ready) return direct;
        for (const auto& path : aliases) {
            if (same_path(path,paths.legacy)) continue;
            const auto alias=collect(path,true,false);
            if (alias != Result::Ready) return alias;
        }
    }
    const auto result = collect(paths.keyed, false, true);
    if (result != Result::Ready) return result;
    if (owned.empty()) return Result::Missing;
    for(const auto& file:owned){
        if(std::remove(file.c_str())!=0)return Result::Unreadable;
        if(removed)removed->push_back(file);
    }
    return Result::Ready;
}
} // namespace instant_slots
