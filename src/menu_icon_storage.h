#pragma once
#include "game_icon_cache.h"
#include <memory>
#include <string_view>
#ifdef __linux__
#include <sys/syscall.h>
#endif

namespace game_icon_cache {
// Combined quotas for the 64 writable thumbnail directories.
inline constexpr Limits menu_disk_limits{16384, 128 * 1024 * 1024, 160 * 1024 * 1024};

// Single metadata-worker owner. A directory rename moves the record and its
// journals together without decoding, copying, or enumerating any thumbnails.
class MenuStore {
    static constexpr size_t groups = 64;
    using Proceed = std::function<bool()>;
    enum class Directory { Missing, Present, Unsafe };
    struct History {
        bool top=true,previous=true;
        std::vector<Store> archived;
    };
    std::array<std::unique_ptr<Store>,groups> shards_{};
    std::array<History,groups> history_{};
    Store legacy_, compatibility_;
    std::string root_, parent_;
    Limits per_group_{};
    bool paged_=false;
    size_t migration_cursor_=0;
    std::vector<std::string> pins_;
    uint64_t hits_=0,misses_=0,layout_write_failures_=0;

    static bool running(const Proceed& p) {return !p||p();}
    static std::string child(const std::string& dir,const std::string& name) {
        return dir.empty()?std::string():dir+(dir.back()=='/'?"":"/")+name;
    }
    static std::string shard_name(size_t i) {return "game-icons-"+std::to_string(i);}
    static std::string previous_name(size_t i) {return "previous-"+std::to_string(i);}
    static bool managed_child(const std::string& name) {
        std::string_view value=name;
        for(std::string_view prefix:{"game-icons-","previous-"}) {
            if(value.substr(0,prefix.size())!=prefix)continue;
            value.remove_prefix(prefix.size());
            if(value.empty()||value.size()>2||(value.size()>1&&value[0]=='0'))return false;
            unsigned index=0;
            for(char c:value){if(c<'0'||c>'9')return false;index=index*10+unsigned(c-'0');}
            return index<groups;
        }
        return false;
    }
    static Directory directory(const std::string& path,const Proceed& p) {
        if(path.empty()||!running(p)||!GAME_ICON_CACHE_OS_GATE("layout_stat",path))return Directory::Unsafe;
        struct stat st{};
        if(::lstat(path.c_str(),&st)==0)return S_ISDIR(st.st_mode)?Directory::Present:Directory::Unsafe;
        return errno==ENOENT?Directory::Missing:Directory::Unsafe;
    }
    static bool load_parent(const std::string& path,const Proceed& p) {
#if defined(__SWITCH__) && !defined(__linux__)
        // Horizon SD has directory/file entries and no symlinks. Store checks
        // its leaf directory, so an extra IPC for each ancestor buys nothing.
        return !path.empty()&&running(p);
#else
        return directory(path,p)==Directory::Present;
#endif
    }
    bool ensure_parent(const Proceed& p) const {
        const auto state=directory(parent_,p);
        if(state!=Directory::Missing)return state==Directory::Present;
        if(!running(p)||!GAME_ICON_CACHE_OS_GATE("layout_mkdir",parent_))return false;
        if(::mkdir(parent_.c_str(),0700)!=0&&errno!=EEXIST)return false;
        return directory(parent_,p)==Directory::Present;
    }
    static bool move_directory(const std::string& from,const std::string& to,const Proceed& p) {
        if(!running(p)||!GAME_ICON_CACHE_OS_GATE("layout_rename",from)||!running(p))return false;
#if defined(__linux__) && defined(SYS_renameat2)
        return ::syscall(SYS_renameat2,AT_FDCWD,from.c_str(),AT_FDCWD,to.c_str(),RENAME_NOREPLACE)==0;
#elif defined(__SWITCH__)
        FsFileSystem *source=nullptr,*target=nullptr;
        char old_path[FS_MAX_PATH]{},new_path[FS_MAX_PATH]{};
        return fsdevTranslatePath(from.c_str(),&source,old_path)==0&&
               fsdevTranslatePath(to.c_str(),&target,new_path)==0&&source&&source==target&&
               running(p)&&R_SUCCEEDED(fsFsRenameDirectory(source,old_path,new_path));
#elif defined(__APPLE__) && defined(RENAME_EXCL)
        return ::renamex_np(from.c_str(),to.c_str(),RENAME_EXCL)==0;
#else
        // Leave the old location readable on systems without exclusive rename.
        return false;
#endif
    }
    // A later downgrade can create another old shard. Nesting each generation
    // under the previous one makes every predecessor discoverable after a
    // restart without a manifest or a directory scan. The OS path-length
    // bound and one cancellation checkpoint per component bound this walk.
    bool find_history(size_t i,const Proceed& p,std::string* vacant=nullptr) {
        auto& h=history_[i];
        if(!h.previous&&!vacant)return true;
        std::string base=parent_,name=previous_name(i);
        size_t depth=0;
        for(;;){
            auto path=child(base,name);
            const auto state=directory(path,p);
            if(state==Directory::Unsafe)return false;
            if(state==Directory::Missing){
                h.archived.resize(depth);h.previous=depth!=0;
                if(vacant)*vacant=std::move(path);
                return true;
            }
            if(depth==h.archived.size()){
                h.archived.emplace_back();
                h.archived.back().configure(base,{0,0,0},name);
            }
            ++depth;base=std::move(path);name="previous";
        }
    }
    bool migrate(size_t i,const Proceed& p) {
        auto& history=history_[i];
        const auto name=shard_name(i),from=child(root_,name);
        const auto old=directory(from,p);
        if(old==Directory::Missing){history.top=false;return true;}
        if(old!=Directory::Present||!ensure_parent(p))return false;
        const auto target=child(parent_,name);
        const auto current=directory(target,p);
        if(current==Directory::Unsafe)return false;
        const bool collision=current==Directory::Present;
        auto to=target;
        if(collision&&!find_history(i,p,&to))return false;
        if(!move_directory(from,to,p))return false;
        history.top=false;
        if(collision)history.previous=true;
        return true;
    }
    Store& shard(size_t i) {
        if(!shards_[i]){
            shards_[i]=std::make_unique<Store>();
            shards_[i]->configure(parent_,per_group_,shard_name(i));
        }
        return *shards_[i];
    }
    static size_t group(const std::string& path) {
        uint32_t hash=2166136261u;
        for(unsigned char c:path){hash^=c;hash*=16777619u;}
        return (hash^(hash>>16))%groups;
    }
    Lookup load_from(const std::string& dir,const std::string& name,bool& possible,
                     const menu_metadata::FileIdentity& id,const Proceed& p) {
        if(!possible)return {};
        const auto state=directory(child(dir,name),p);
        if(state==Directory::Missing)possible=false;
        if(state!=Directory::Present)return {};
        compatibility_.configure(dir,{0,0,0},name);
        return compatibility_.load(id,p);
    }
    static bool clear_old(Store& store,const Proceed& p){
        const auto& path=store.directory_path();
        if(!store.clear(p,true)||!running(p)||!GAME_ICON_CACHE_OS_GATE("layout_rmdir",path))return false;
        if(::rmdir(path.c_str())==0)return true;
        return errno==ENOENT||errno==ENOTEMPTY||errno==EEXIST;
    }
public:
    void configure(const std::string& root,Limits limits={}) {
        shards_={};history_={};pins_.clear();hits_=misses_=layout_write_failures_=0;migration_cursor_=0;
        root_=root.find('\0')==std::string::npos?root:std::string();
        while(root_.size()>1&&root_.back()=='/'&&root_[root_.size()-2]!=':')root_.pop_back();
        parent_=child(root_,"game-icons");paged_=limits.entries>2048;
        per_group_={std::min(limits.entries,menu_disk_limits.entries)/groups,
                    std::min(limits.live_bytes,menu_disk_limits.live_bytes)/groups,
                    std::min(limits.peak_bytes,menu_disk_limits.peak_bytes)/groups};
        legacy_.configure(root_,paged_?Limits{}:limits,"game-icons",&managed_child);
    }
    bool migration_pending() const {return paged_&&!root_.empty()&&migration_cursor_<groups;}
    void migrate_next(const Proceed& p={}) {
        bool cancelled=false;
        const auto active=[&]{if(!cancelled&&!running(p))cancelled=true;return !cancelled;};
        if(!migration_pending()||!active())return;
        if(directory(root_,active)==Directory::Present)migrate(migration_cursor_,active);
        // An error on one slot cannot starve the rest. Old files stay readable
        // and a subsequent write or next start can retry that slot.
        if(active())++migration_cursor_;
    }
    Lookup load(const menu_metadata::FileIdentity& id,const Proceed& p={}) {
        if(!paged_)return legacy_.load(id,p);
        Lookup result;
        if(load_parent(root_,p)){
            const auto i=group(id.path);
            const bool parent_ok=load_parent(parent_,p);
            if(parent_ok)result=shard(i).load(id,p);
            if(!result.hit)result=load_from(root_,shard_name(i),history_[i].top,id,p);
            if(!result.hit&&parent_ok&&find_history(i,p)){
                auto& older=history_[i].archived;
                for(auto it=older.rbegin();!result.hit&&it!=older.rend()&&running(p);++it)result=it->load(id,p);
            }
            if(!result.hit&&parent_ok&&running(p))result=legacy_.load(id,p);
        }
        if(result.hit)++hits_;else ++misses_;
        return result;
    }
    void pin(const std::vector<std::string>& paths) {
        if(!paged_){legacy_.pin(paths);return;}
        pins_.assign(paths.begin(),paths.begin()+std::min(paths.size(),size_t(10)));
    }
    bool save(const menu_metadata::FileIdentity& id,const menu_metadata::IconResult& result,
              const Proceed& p={}) {
        if(!paged_)return legacy_.save(id,result,p);
        const auto i=group(id.path);
        if(directory(root_,p)!=Directory::Present||(history_[i].top&&!migrate(i,p))||!ensure_parent(p)){
            ++layout_write_failures_;return false;
        }
        if(!find_history(i,p)){++layout_write_failures_;return false;}
        auto& older=history_[i].archived;
        auto& target=shard(i);target.pin(pins_);
        return target.save(id,result,p,older.empty()?nullptr:&older);
    }
    bool clear(const Proceed& p={}) {
        if(!paged_)return legacy_.clear(p);
        if(directory(root_,p)!=Directory::Present||directory(parent_,p)==Directory::Unsafe||!legacy_.clear(p))return false;
        for(size_t i=0;i<groups;++i){
            auto& h=history_[i];
            h.previous=true;
            if(!find_history(i,p)||!shard(i).clear(p,!h.archived.empty()))return false;
            const auto top=directory(child(root_,shard_name(i)),p);
            if(top==Directory::Unsafe)return false;
            if(top==Directory::Present){
                compatibility_.configure(root_,{0,0,0},shard_name(i));
                if(!clear_old(compatibility_,p))return false;
            }
            h.top=false;
            for(auto it=h.archived.rbegin();it!=h.archived.rend();++it)if(!clear_old(*it,p))return false;
            h.archived.clear();h.previous=true;
        }
        return true;
    }
    Stats stats() const {
        auto total=legacy_.stats();
        if(!paged_)return total;
        total.hits=hits_;total.misses=misses_;total.write_failures+=layout_write_failures_;
        for(size_t i=0;i<groups;++i){
            for(const auto& old:history_[i].archived){
                const auto part=old.stats();total.live_entries+=part.live_entries;
                total.live_bytes+=part.live_bytes;total.file_bytes+=part.file_bytes;
            }
            const auto& s=shards_[i];
            if(!s){total.inventory_complete=false;continue;}
            const auto part=s->stats();
            total.writes+=part.writes;total.write_failures+=part.write_failures;total.evictions+=part.evictions;
            total.live_entries+=part.live_entries;total.live_bytes+=part.live_bytes;total.file_bytes+=part.file_bytes;
            total.recency_entries+=part.recency_entries;total.recency_bytes+=part.recency_bytes;
            total.inventory_complete=total.inventory_complete&&part.inventory_complete;
        }
        return total;
    }
};
}
