// N1 (0.2.67-n1): SD layout for the Pi Java NSP/NRO. Paths only; no behavior change.
// Games: <root>/games/*.jar only (0.2.107 removed the legacy <root>/*.jar scan).
// Log: <root>/logs/j2me-vm.log; previous rotated to logs/j2me-vm.prev.log. Old sdmc:/switch/j2me-vm.log untouched.
#pragma once
#include "menu_diagnostics.h"
#include "menu_directory.h"
#include "menu_scan_policy.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>
#include <utility>
#include <dirent.h>
#include <sys/stat.h>
namespace n1paths {
struct GameEntry { std::string label, path; bool duplicate=false; uint64_t size=0; int64_t mtime=0; };
inline bool is_jar_file(const std::string& dir,const std::string& n,std::string& path,uint64_t& size,int64_t& mtime){
    if(n.size()<=4)return false; std::string ext=n.substr(n.size()-4);
    for(char& c:ext)c=char(std::tolower(static_cast<unsigned char>(c)));
    if(ext!=".jar")return false; path=dir+"/"+n; struct stat st{};
    MENU_DIAG_SCOPE(discovery_stat,DiscoveryStat);
    if(stat(path.c_str(),&st)!=0||!S_ISREG(st.st_mode))return false;
    size=uint64_t(st.st_size);mtime=int64_t(st.st_mtime);return true;
}
inline void scan_dir(const std::string& dir,std::vector<GameEntry>& out){
    DIR* d=opendir(dir.c_str()); if(!d)return;
    while(dirent* e=readdir(d)){std::string n=e->d_name,p;uint64_t sz=0;int64_t mt=0; if(is_jar_file(dir,n,p,sz,mt))out.push_back({n,p,false,sz,mt});}
    closedir(d);
}
// 0.2.107: only <root>/games/*.jar is scanned; JARs left in <root> are no longer listed.
inline std::vector<GameEntry> scan_games(const std::string& root){
    MENU_DIAG_SCOPE(discovery_scan,Scan);
    std::vector<GameEntry> items; scan_dir(root+"/games",items);
    std::sort(items.begin(),items.end(),[](const GameEntry& a,const GameEntry& b){return a.label<b.label;});
    return items;
}
// Keep eager icon-pack work below 128 * 6400 bytes of thumbnail payload.
constexpr size_t eager_pack_limit = 128;
struct MenuListing {
    std::vector<GameEntry> games;
    menu_scan_policy::Stamp stamp;
    bool page_assets = false;
    bool complete = false;
};
inline MenuListing list_for_menu(const std::string& root) {
    MenuListing result;
    const auto directory = root + "/games";
    const auto before = menu_scan_policy::directory_stamp(directory);
    auto stamp = before;
    // Keep only names until the read succeeds. Sort the lighter array once,
    // then materialize paths in display order without a temporary prefix per row.
    std::vector<std::string> names;
    const bool complete = menu_directory::entries(directory, [&](const char* name, bool regular) {
        if (menu_scan_policy::collect_entry(stamp, name, regular)) names.emplace_back(name);
    });
    if (!complete) return result;
    result.complete = true;
    const auto after = menu_scan_policy::directory_stamp(directory);
    if (before.ok && after.ok && before.mtime == after.mtime)
        result.stamp = stamp;
    if (!std::is_sorted(names.begin(), names.end())) std::sort(names.begin(), names.end());
    result.games.reserve(names.size());
    const auto prefix = directory + "/";
    for (auto& name : names) {
        std::string path;
        path.reserve(prefix.size() + name.size());
        path.append(prefix).append(name);
        result.games.push_back({std::move(name), std::move(path)});
    }
    result.page_assets = result.games.size() > eager_pack_limit;
    if (!result.page_assets) {
        // The small legacy pack is trusted only with a fresh size and mtime.
        for (auto& game : result.games) {
            struct stat st{};
            if (stat(game.path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
                game.size = uint64_t(st.st_size); game.mtime = int64_t(st.st_mtime);
            } else {
                result.page_assets = true;
                break;
            }
        }
    }
    return result;
}
// Creates <root>/logs, rotates the previous log. Returns the new log path.
inline std::string prepare_log(const std::string& root,bool* rotated=nullptr){
    mkdir(root.c_str(),0777); const std::string dir=root+"/logs"; mkdir(dir.c_str(),0777);
    const std::string cur=dir+"/j2me-vm.log",prev=dir+"/j2me-vm.prev.log"; struct stat st{};
    bool r=false;
    if(stat(cur.c_str(),&st)==0&&S_ISREG(st.st_mode)){ std::remove(prev.c_str()); r=std::rename(cur.c_str(),prev.c_str())==0; }
    if(rotated)*rotated=r; return cur;
}
inline std::string legacy_log_note(const std::string& legacy){
    struct stat st{}; const bool exists=stat(legacy.c_str(),&st)==0;
    return "LOGPATH new=logs/j2me-vm.log prev=logs/j2me-vm.prev.log legacy="+legacy+(exists?" legacy_state=kept_untouched":" legacy_state=absent")+" legacy_written=0";
}
}
