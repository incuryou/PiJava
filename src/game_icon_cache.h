#pragma once
#include "menu_metadata_state.h"
#include "menu_directory.h"
#include "suite_identity.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// Fault tests may deny a single OS boundary while retaining real file effects.
#ifndef GAME_ICON_CACHE_OS_GATE
#define GAME_ICON_CACHE_OS_GATE(op,path) true
#endif

namespace game_icon_cache {
struct Limits { size_t entries=2048,live_bytes=16*1024*1024,peak_bytes=32*1024*1024; };
struct Lookup { bool hit=false; menu_metadata::IconResult result; };
struct Stats {
    uint64_t hits=0,misses=0,writes=0,write_failures=0,evictions=0;
    size_t live_entries=0,live_bytes=0,file_bytes=0;
    size_t recency_entries=0,recency_bytes=0;
    // Byte/entry values describe the last complete inventory, updated by
    // successful mutations. If false, values must not authorize a write.
    bool inventory_complete=false;
};

// Single metadata-worker owner. configure/pin are memory-only and must not race
// an operation. No source JAR is opened: identity is caller-provided metadata.
class Store {
    static constexpr size_t max_entries=2048,max_artifacts=16,max_directory_steps=8192;
    static constexpr size_t header_bytes=48,pixel_bytes=6400,max_path=1024;
    static constexpr size_t max_record=header_bytes+max_path+pixel_bytes+4;
    static constexpr uint32_t legacy_extractor=1,negative_extractor=2;
    struct Entry { std::string name,key; char kind=0; size_t bytes=0; int64_t age=0; uint64_t recency=0; };
    struct Record { menu_metadata::FileIdentity identity; menu_metadata::IconResult result; bool stale_negative=false; };
    std::string directory_;
    using DirectoryFilter = bool (*)(const std::string&);
    DirectoryFilter skip_directory_ = nullptr;
    Limits limits_;
    Stats stats_;
    std::vector<Entry> inventory_;
    std::vector<std::string> pins_;
    // Sorted by digest, never owns paths or pixel references. The table is an
    // in-process hint only; restart falls back to persisted record write age.
    struct Touch { std::array<char,64> key{}; uint64_t size=0; int64_t mtime=0; uint64_t serial=0; };
    std::vector<Touch> touches_;
    uint64_t touch_serial_=0;
    using TouchIterator=std::vector<Touch>::iterator;
    TouchIterator touch_position(const std::string& k) {
        return std::lower_bound(touches_.begin(),touches_.end(),k,[](const Touch& t,const std::string& value) {
            return std::memcmp(t.key.data(),value.data(),64)<0;
        });
    }
    static bool same_key(const Touch& t,const std::string& k) {return std::memcmp(t.key.data(),k.data(),64)==0;}
    void forget_touch(const std::string& k) {
        const auto it=touch_position(k);
        if(it!=touches_.end()&&same_key(*it,k)) touches_.erase(it);
    }
    void forget_changed_touch(const std::string& k,const menu_metadata::FileIdentity& id) {
        const auto it=touch_position(k);
        if(it!=touches_.end()&&same_key(*it,k)&&(it->size!=id.size||it->mtime!=id.mtime)) touches_.erase(it);
    }
    void touch(const std::string& k,const menu_metadata::FileIdentity& id) {
        if(!limits_.entries) return;
        // Losing hints on theoretical serial overflow is safe: disk write age
        // remains available, and no wraparound can promote an old serial.
        if(touch_serial_==std::numeric_limits<uint64_t>::max()) {touches_.clear();touch_serial_=0;}
        auto it=touch_position(k);
        if(it!=touches_.end()&&same_key(*it,k)) {
            it->size=id.size;it->mtime=id.mtime;it->serial=++touch_serial_;return;
        }
        if(touches_.size()==limits_.entries) {
            const auto oldest=std::min_element(touches_.begin(),touches_.end(),[](const Touch& a,const Touch& b) {return a.serial<b.serial;});
            touches_.erase(oldest);it=touch_position(k);
        }
        Touch t;std::copy_n(k.data(),64,t.key.data());t.size=id.size;t.mtime=id.mtime;t.serial=++touch_serial_;
        touches_.insert(it,t);
    }
    uint64_t recency(const std::string& k) const {
        const auto it=std::lower_bound(touches_.begin(),touches_.end(),k,[](const Touch& t,const std::string& value) {
            return std::memcmp(t.key.data(),value.data(),64)<0;
        });
        return it!=touches_.end()&&same_key(*it,k)?it->serial:0;
    }
    static bool running(const std::function<bool()>& p) { return !p || p(); }
    static bool gate(const char* op,const std::string& path) {
        (void)op; (void)path;
        return GAME_ICON_CACHE_OS_GATE(op,path);
    }
    static bool valid_path(const std::string& path) {
        return !path.empty() && path.size()<=max_path && path.find('\0')==std::string::npos;
    }
    static std::string key(const std::string& path) {
        rms_suite_identity_detail::Sha256 hash;
        hash.update(reinterpret_cast<const uint8_t*>(path.data()),path.size());
        return hash.finish();
    }
    std::string file(const std::string& k,const char* suffix) const { return directory_+"/"+k+suffix; }
    static uint32_t crc32(const uint8_t* p,size_t n) {
        uint32_t crc=~uint32_t(0);
        for(size_t i=0;i<n;++i) {
            crc^=p[i];
            for(int bit=0;bit<8;++bit) crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
        }
        return ~crc;
    }
    static void put32(std::vector<uint8_t>& b,size_t at,uint32_t x) {
        for(size_t i=0;i<4;++i) b[at+i]=uint8_t(x>>(8*i));
    }
    static void put64(std::vector<uint8_t>& b,size_t at,uint64_t x) {
        for(size_t i=0;i<8;++i) b[at+i]=uint8_t(x>>(8*i));
    }
    static uint32_t get32(const uint8_t* b,size_t at) {
        uint32_t x=0; for(size_t i=0;i<4;++i) x|=uint32_t(b[at+i])<<(8*i); return x;
    }
    static uint64_t get64(const uint8_t* b,size_t at) {
        uint64_t x=0; for(size_t i=0;i<8;++i) x|=uint64_t(b[at+i])<<(8*i); return x;
    }
    static bool close_file(FILE* f,const std::string& name) {
        // Even an injected close failure really closes the descriptor.
        const int rc=std::fclose(f);
        const bool allowed=gate("close",name);
        return rc==0 && allowed;
    }
    bool info(const std::string& path,struct stat& st,const std::function<bool()>& proceed) const {
        if(!running(proceed)) {errno=ECANCELED;return false;}
        errno=0;
        return gate("stat",path) && ::lstat(path.c_str(),&st)==0;
    }
    enum class RecordStatus { Valid, Missing, Malformed, Uncertain };
    RecordStatus inspect_record(const std::string& name,const std::string& expected_key,Record& result,
                     const std::function<bool()>& proceed) const {
        struct stat st{};
        if(!info(name,st,proceed))return errno==ENOENT?RecordStatus::Missing:RecordStatus::Uncertain;
        if(!S_ISREG(st.st_mode))return RecordStatus::Uncertain;
        if(st.st_size<off_t(header_bytes+4)||uint64_t(st.st_size)>max_record)return RecordStatus::Malformed;
        if(!running(proceed) || !gate("open_read",name)) return RecordStatus::Uncertain;
        int flags=O_RDONLY;
#ifdef O_NOFOLLOW
        flags|=O_NOFOLLOW;
#endif
        const int fd=::open(name.c_str(),flags);
        if(fd<0) return RecordStatus::Uncertain;
        struct stat opened{};
        if(::fstat(fd,&opened)!=0 || !S_ISREG(opened.st_mode)
           || opened.st_dev!=st.st_dev || opened.st_ino!=st.st_ino || opened.st_size!=st.st_size) {
            ::close(fd);return RecordStatus::Uncertain;
        }
        FILE* f=::fdopen(fd,"rb");
        if(!f) {::close(fd);return RecordStatus::Uncertain;}
        // File length checked before allocation. The fixed stack buffer also
        // bounds memory if a file changes between lstat and read.
        std::array<uint8_t,max_record> b{};
        const size_t n=size_t(st.st_size);
        bool ok=true;
        for(size_t at=0;at<n && ok;) {
            const size_t chunk=std::min(size_t(512),n-at);
            ok=running(proceed) && gate("read",name) && std::fread(b.data()+at,1,chunk,f)==chunk;
            at+=chunk;
        }
        if(ok) ok=running(proceed) && gate("read",name) && std::fgetc(f)==EOF && !std::ferror(f);
        if(!close_file(f,name)) ok=false;
        if(!ok || !running(proceed)) return RecordStatus::Uncertain;
        const uint8_t magic[8]={'G','I','C','A','C','H','E','1'};
        if(std::memcmp(b.data(),magic,8) || get32(b.data(),8)!=1 || get32(b.data(),16)!=40)
            return RecordStatus::Malformed;
        const uint32_t extractor=get32(b.data(),12);
        const uint32_t state=get32(b.data(),20),path_length=get32(b.data(),24),pixels=get32(b.data(),28);
        if((extractor!=legacy_extractor && (extractor!=negative_extractor || state==0))
           || !path_length || path_length>max_path || state>2
           || pixels!=(state==0?pixel_bytes:0)
           || n!=header_bytes+size_t(path_length)+size_t(pixels)+4
           || get32(b.data(),n-4)!=crc32(b.data(),n-4)) return RecordStatus::Malformed;
        std::string path(reinterpret_cast<const char*>(b.data()+header_bytes),path_length);
        if(!valid_path(path) || key(path)!=expected_key) return RecordStatus::Malformed;
        const uint64_t size=get64(b.data(),32);
        if(size==uint64_t(-1)) return RecordStatus::Malformed;
        result.identity={path,size,int64_t(get64(b.data(),40))};
        result.result={state==0?menu_metadata::ReadState::Ready:
                      state==1?menu_metadata::ReadState::Absent:menu_metadata::ReadState::Invalid,{},0};
        // Legacy negatives remain valid records for recovery and eviction.
        result.stale_negative=state!=0 && extractor==legacy_extractor;
        if(pixels) {
            auto icon=std::make_shared<game_icons::Icon>();
            static_assert(sizeof(icon->pixels)==pixel_bytes,"40px RGBA record");
            std::memcpy(icon->pixels.data(),b.data()+header_bytes+path_length,pixel_bytes);
            result.result.pixels=icon;
        }
        return RecordStatus::Valid;
    }
    bool read_record(const std::string& name,const std::string& expected_key,Record& result,
                     const std::function<bool()>& proceed) const {
        return inspect_record(name,expected_key,result,proceed)==RecordStatus::Valid;
    }
    static bool own_name(const std::string& name,Entry& e) {
        if(name.size()<68 || name.size()>69) return false;
        for(size_t i=0;i<64;++i) if(!((name[i]>='0'&&name[i]<='9')||(name[i]>='a'&&name[i]<='f'))) return false;
        const std::string suffix=name.substr(64);
        if(suffix==".gic") e.kind='m';
        else if(suffix==".tmp") e.kind='t';
        else if(suffix==".prev") e.kind='p';
        else return false;
        e.name=name; e.key=name.substr(0,64); return true;
    }
    bool scan(const std::function<bool()>& proceed,bool create,bool allow_foreign=false) {
        stats_.inventory_complete=false;
        inventory_.clear();
        if(directory_.empty() || !running(proceed)) return false;
        struct stat ds{};
        if(!info(directory_,ds,proceed)) {
            // Only ENOENT can justify creating our own child directory.
            if(!create || errno!=ENOENT || !running(proceed) || !gate("mkdir",directory_)
               || ::mkdir(directory_.c_str(),0700)!=0 || !info(directory_,ds,proceed)) return false;
        }
        if(!S_ISDIR(ds.st_mode) || !running(proceed) || !gate("inventory_open",directory_)) return false;
        size_t mains=0,artifacts=0,total=0,live=0,steps=0;
        const auto add=[&](const std::string& name,bool regular,int64_t size,int64_t age){
            if(++steps>max_directory_steps)return false;
            Entry e;
            if(!own_name(name,e))return allow_foreign;
            if(!regular||size<0||uint64_t(size)>std::numeric_limits<size_t>::max()-total)return false;
            e.bytes=size_t(size);e.age=age;total+=e.bytes;
            if(e.kind=='m'){++mains;live+=e.bytes;}else ++artifacts;
            if(mains>max_entries||artifacts>max_artifacts)return false;
            inventory_.push_back(std::move(e));return true;
        };
#ifdef __SWITCH__
        // FAT provides file types and sizes with directory entries. Read
        // timestamps only if a capacity eviction actually needs disk age.
        bool ok=menu_directory::batches(directory_,true,[&](const char* name,bool regular,int64_t size){
            if(!running(proceed)||!gate("inventory_read",directory_))return false;
            if(!regular&&skip_directory_&&skip_directory_(name)){
                struct stat child{};
                return info(directory_+"/"+name,child,proceed)&&S_ISDIR(child.st_mode);
            }
            return add(name,regular,size,0);
        });
#else
        DIR* dir=::opendir(directory_.c_str());if(!dir)return false;
        bool ok=true;
        for(size_t steps=0;;++steps) {
            if(!running(proceed)||!gate("inventory_read",directory_)||steps>=max_directory_steps){ok=false;break;}
            errno=0;dirent* item=::readdir(dir);
            if(!item){if(errno)ok=false;break;}
            const std::string name=item->d_name;
            if(name=="."||name=="..")continue;
            struct stat st{};
            if(!info(directory_+"/"+name,st,proceed)){ok=false;break;}
            if(S_ISDIR(st.st_mode)&&skip_directory_&&skip_directory_(name))continue;
            if(!add(name,S_ISREG(st.st_mode),st.st_size,st.st_mtime)){ok=false;break;}
        }
        if(::closedir(dir)!=0)ok=false;
#endif
        if(!gate("inventory_close",directory_))ok=false;
        if(!ok) { inventory_.clear();return false; }
        stats_.live_entries=mains;stats_.live_bytes=live;stats_.file_bytes=total;
        stats_.inventory_complete=true;
        return true;
    }
    bool remove_file(const std::string& name,const std::function<bool()>& proceed) {
        if(!running(proceed)) return false;
        struct stat st{};
        if(!info(name,st,proceed)) return errno==ENOENT && running(proceed);
        if(!S_ISREG(st.st_mode) || !running(proceed) || !gate("remove",name)) return false;
        errno=0; const int rc=std::remove(name.c_str());
        return rc==0 || errno==ENOENT;
    }
    bool rename_file(const std::string& from,const std::string& to,const std::function<bool()>& proceed) {
        return running(proceed) && gate("rename",from) && std::rename(from.c_str(),to.c_str())==0;
    }
    using Keys=std::vector<std::string>;
    static bool contains(const Keys& keys,const std::string& k) {
        return std::find(keys.begin(),keys.end(),k)!=keys.end();
    }
    bool has_key(const std::string& k) const {
        return std::any_of(inventory_.begin(),inventory_.end(),[&](const Entry& e){return e.key==k;});
    }
    bool recover(const std::function<bool()>& proceed,const Keys& protected_keys,bool allow_foreign) {
        // All artifacts were counted before any mutation. A tmp is never a
        // committed record. At most 16 artifacts can be visited here.
        if(std::none_of(inventory_.begin(),inventory_.end(),[](const Entry& e){return e.kind!='m';}))
            return running(proceed);
        for(const Entry& e:inventory_) {
            if(!running(proceed)) return false;
            if(contains(protected_keys,e.key))continue;
            if(e.kind=='t') {
                if(!remove_file(directory_+"/"+e.name,proceed)) return false;
            } else if(e.kind=='p') {
                const auto main=file(e.key,".gic"),previous=file(e.key,".prev");
                Record record;
                const auto current=inspect_record(main,e.key,record,proceed);
                if(current==RecordStatus::Uncertain)return false;
                if(current==RecordStatus::Missing&&std::any_of(inventory_.begin(),inventory_.end(),
                   [&](const Entry& entry){return entry.kind=='m'&&entry.key==e.key;}))return false;
                if(current==RecordStatus::Valid){
                    if(!remove_file(previous,proceed))return false;
                }else{
                    const auto saved=inspect_record(previous,e.key,record,proceed);
                    if(saved==RecordStatus::Uncertain||saved==RecordStatus::Missing)return false;
                    if(saved==RecordStatus::Valid){
                        // FAT can't rename over a corrupt main. An I/O error
                        // on either record leaves both copies untouched.
                        if(!remove_file(main,proceed)||!rename_file(previous,main,proceed))return false;
                    }else if(!remove_file(previous,proceed))return false;
                }
            }
        }
        return scan(proceed,false,allow_foreign);
    }
    bool pinned(const std::string& k) const { return std::find(pins_.begin(),pins_.end(),k)!=pins_.end(); }
    bool fits(const std::string& target,size_t bytes,Limits budget) const {
        size_t old=0;bool exists=false;
        for(const Entry& e:inventory_)if(e.kind=='m'&&e.key==target){old=e.bytes;exists=true;break;}
        return stats_.live_entries+size_t(!exists)<=budget.entries
            && stats_.live_bytes-old<=budget.live_bytes
            && bytes<=budget.live_bytes-(stats_.live_bytes-old)
            && stats_.file_bytes<=budget.peak_bytes
            && bytes<=budget.peak_bytes-stats_.file_bytes;
    }
    // A downgrade or interrupted manual copy can leave two sets of records
    // for one shard. Only verified, unpinned committed files are reclaimable
    // from the previous tree. Its journals and other files stay in place.
    bool reserve_previous(std::vector<Store>& previous,const std::string& target,size_t bytes,const Keys& protected_keys,
                          Limits& budget,const std::function<bool()>& proceed) {
        const auto remaining=[](size_t limit,size_t used){return limit-std::min(limit,used);};
        const auto update=[&]{
            budget=limits_;
            for(const auto& old:previous){
                budget.entries=remaining(budget.entries,old.stats_.live_entries);
                budget.live_bytes=remaining(budget.live_bytes,old.stats_.live_bytes);
                budget.peak_bytes=remaining(budget.peak_bytes,old.stats_.file_bytes);
            }
        };
        update();
        for(auto& old:previous){
            if(fits(target,bytes,budget))break;
            for(Entry& e:old.inventory_)e.recency=has_key(e.key)?0:1;
            std::sort(old.inventory_.begin(),old.inventory_.end(),[](const Entry& a,const Entry& b){
                if(a.recency!=b.recency)return a.recency<b.recency;
                return a.age!=b.age?a.age<b.age:a.name<b.name;
            });
            for(const Entry& e:old.inventory_){
                if(!running(proceed))return false;
                if(e.kind!='m'||e.key==target||pinned(e.key)||contains(protected_keys,e.key))continue;
                Record record;
                const auto path=old.directory_+"/"+e.name;
                if(!old.read_record(path,e.key,record,proceed))continue;
                if(!old.remove_file(path,proceed))return false;
                --old.stats_.live_entries;old.stats_.live_bytes-=e.bytes;old.stats_.file_bytes-=e.bytes;
                ++stats_.evictions;
                update();
                if(fits(target,bytes,budget))break;
            }
        }
        return running(proceed);
    }
    bool evict_for(const std::string& target,size_t bytes,Limits budget,const Keys& protected_keys,
                   bool verify_victims,const std::function<bool()>& proceed) {
        if(fits(target,bytes,budget))return running(proceed);
        // One binary hint lookup per record, then constant-time comparisons.
        // Untouched records are colder than validated accesses this process.
        for(Entry& e:inventory_) {
            e.recency=recency(e.key);
#ifdef __SWITCH__
            if(!e.recency && e.kind=='m' && e.key!=target && !pinned(e.key)){
                struct stat st{};
                if(!info(directory_+"/"+e.name,st,proceed)||!S_ISREG(st.st_mode)||st.st_size<0||uint64_t(st.st_size)!=e.bytes)return false;
                e.age=int64_t(st.st_mtime);
            }
#endif
        }
        std::sort(inventory_.begin(),inventory_.end(),[](const Entry& a,const Entry& b) {
            if(a.recency!=b.recency) return a.recency<b.recency;
            return a.age!=b.age?a.age<b.age:a.name<b.name;
        });
        for(size_t i=0;!fits(target,bytes,budget)&&i<inventory_.size();) {
            const Entry e=inventory_[i];
            if(e.kind!='m'||e.key==target||pinned(e.key)||contains(protected_keys,e.key)){++i;continue;}
            if(verify_victims){
                Record record;
                if(!read_record(directory_+"/"+e.name,e.key,record,proceed)){++i;continue;}
            }
            if(!remove_file(directory_+"/"+e.name,proceed)) return false;
            forget_touch(e.key);
            --stats_.live_entries;stats_.live_bytes-=e.bytes;stats_.file_bytes-=e.bytes;++stats_.evictions;
            inventory_.erase(inventory_.begin()+i);
        }
        return running(proceed)&&fits(target,bytes,budget);
    }
    bool write_record(const std::string& name,const std::vector<uint8_t>& b,const std::function<bool()>& proceed) {
        if(!running(proceed) || !gate("open_write",name)) return false;
        // Exclusive creation refuses existing tmp files, links and nonregular
        // objects even if they appeared after inventory/recovery.
        const int fd=::open(name.c_str(),O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0) return false;
        FILE* f=::fdopen(fd,"wb");
        if(!f) {::close(fd);return false;}
        bool ok=true;
        for(size_t at=0;at<b.size()&&ok;) {
            const size_t chunk=std::min(size_t(512),b.size()-at);
            ok=running(proceed)&&gate("write",name)&&std::fwrite(b.data()+at,1,chunk,f)==chunk;
            at+=chunk;
        }
        if(ok) ok=running(proceed)&&gate("flush",name)&&std::fflush(f)==0;
        if(ok) ok=running(proceed)&&gate("sync",name)&&::fsync(::fileno(f))==0;
        if(!close_file(f,name)) ok=false;
        return ok && running(proceed);
    }
    bool save_impl(const menu_metadata::FileIdentity& identity,const menu_metadata::IconResult& result,
                   const std::function<bool()>& proceed,std::vector<Store>* previous) {
        if(!valid_path(identity.path) || identity.size==uint64_t(-1) || !menu_metadata::terminal(result.state)
           || (result.state==menu_metadata::ReadState::Ready && !result.pixels) || !running(proceed)) return false;
        const bool ready=result.state==menu_metadata::ReadState::Ready;
        const size_t bytes=header_bytes+identity.path.size()+(ready?pixel_bytes:0)+4;
        if(!limits_.entries || bytes>limits_.live_bytes || bytes>limits_.peak_bytes) return false;
        if(!scan(proceed,true,previous!=nullptr))return false;
        const auto k=key(identity.path);
        Keys protected_keys;
        if(previous){
            for(auto& old:*previous){
                if(!old.scan(proceed,false,true))return false;
                for(const auto& e:old.inventory_)if(e.kind!='m')protected_keys.push_back(e.key);
                for(const auto& e:inventory_)if(e.kind!='m'&&old.has_key(e.key))protected_keys.push_back(e.key);
            }
            if(contains(protected_keys,k)&&has_key(k))return false;
            for(const auto& e:inventory_)if(e.key==k&&e.kind=='m'){
                Record record;
                if(!read_record(directory_+"/"+e.name,k,record,proceed))return false;
                break;
            }
        }
        if(!recover(proceed,protected_keys,previous!=nullptr))return false;
        Limits budget=limits_;
        if(previous&&!reserve_previous(*previous,k,bytes,protected_keys,budget,proceed))return false;
        if(!budget.entries||bytes>budget.live_bytes||bytes>budget.peak_bytes)return false;
        if(!evict_for(k,bytes,budget,protected_keys,previous!=nullptr,proceed))return false;
        std::vector<uint8_t> b(bytes,0);
        std::memcpy(b.data(),"GICACHE1",8);put32(b,8,1);put32(b,12,ready?legacy_extractor:negative_extractor);put32(b,16,40);
        put32(b,20,ready?0:result.state==menu_metadata::ReadState::Absent?1:2);
        put32(b,24,uint32_t(identity.path.size()));put32(b,28,ready?pixel_bytes:0);
        put64(b,32,identity.size);put64(b,40,uint64_t(identity.mtime));
        std::memcpy(b.data()+header_bytes,identity.path.data(),identity.path.size());
        if(ready) std::memcpy(b.data()+header_bytes+identity.path.size(),result.pixels->pixels.data(),pixel_bytes);
        put32(b,bytes-4,crc32(b.data(),bytes-4));
        const auto main=file(k,".gic"),tmp=file(k,".tmp"),prev=file(k,".prev");
        stats_.inventory_complete=false;
        if(!write_record(tmp,b,proceed)) return false;
        bool exists=false;
        for(const Entry& e:inventory_) if(e.kind=='m'&&e.key==k) {exists=true;break;}
        // Move the committed main away first. This also works on FAT rename,
        // which need not support replacing an existing destination.
        if(exists && !rename_file(main,prev,proceed)) return false;
        if(!rename_file(tmp,main,proceed)) return false;
        // Commit is valid even if cleanup is interrupted. Failure is conservative:
        // caller may retry, and the next inventory counts the remaining previous.
        if(exists && !remove_file(prev,proceed)) return false;
        if(!scan(proceed,false,previous!=nullptr))return false;
        if(previous&&!contains(protected_keys,k))for(auto& old:*previous){
            if(!old.has_key(k))continue;
            // Only an identical committed duplicate can be removed after this
            // commit. An interrupted cleanup leaves independently valid copies.
            const auto older=old.file(k,".gic");Record record;
            if(old.read_record(older,k,record,proceed)&&record.identity==identity&&
               record.result.state==result.state&&(!ready||record.result.pixels->pixels==result.pixels->pixels)&&
               old.remove_file(older,proceed)){
                --old.stats_.live_entries;old.stats_.live_bytes-=bytes;old.stats_.file_bytes-=bytes;
            }
        }
        return true;
    }
public:
    Store()=default;
    void configure(const std::string& root,Limits limits={},const std::string& dirname="game-icons",
                   DirectoryFilter skip_directory=nullptr) {
        directory_=root.empty()?std::string():root+(root.back()=='/'?"":"/")+dirname;
        skip_directory_=skip_directory;
        limits_={std::min(limits.entries,max_entries),std::min(limits.live_bytes,size_t(16*1024*1024)),
                 std::min(limits.peak_bytes,size_t(32*1024*1024))};
        stats_={};inventory_.clear();inventory_.reserve(limits_.entries+max_artifacts);pins_.clear();pins_.reserve(10);
        std::vector<Touch>().swap(touches_);touches_.reserve(limits_.entries);touch_serial_=0;
    }
    Lookup load(const menu_metadata::FileIdentity& identity,const std::function<bool()>& proceed={}) {
        Lookup lookup;
        if(!directory_.empty() && valid_path(identity.path) && identity.size!=uint64_t(-1) && running(proceed)) {
            const auto k=key(identity.path);
            forget_changed_touch(k,identity);
            struct stat dir{};
            if(!info(directory_,dir,proceed) || !S_ISDIR(dir.st_mode)) {++stats_.misses;return lookup;}
            for(const char* suffix:{".gic",".prev"}) {
                Record record;
                if(read_record(file(k,suffix),k,record,proceed) && record.identity==identity && !record.stale_negative) {
                    touch(k,identity);
                    lookup.hit=true;lookup.result=std::move(record.result);++stats_.hits;return lookup;
                }
                if(!running(proceed)) break;
            }
        }
        ++stats_.misses;return lookup; // Never turn a miss or disk I/O failure into a typed negative.
    }
    bool save(const menu_metadata::FileIdentity& identity,const menu_metadata::IconResult& result,
              const std::function<bool()>& proceed={},std::vector<Store>* previous=nullptr) {
        if(valid_path(identity.path) && running(proceed)) forget_changed_touch(key(identity.path),identity);
        if(save_impl(identity,result,proceed,previous)) {touch(key(identity.path),identity);++stats_.writes;return true;}
        ++stats_.write_failures;stats_.inventory_complete=false;return false;
    }
    bool invalidate(const std::string& path,const std::function<bool()>& proceed={}) {
        if(directory_.empty() || !valid_path(path) || !running(proceed)) return false;
        stats_.inventory_complete=false;
        forget_touch(key(path));
        struct stat dir{};
        if(!info(directory_,dir,proceed)) return errno==ENOENT && running(proceed);
        if(!S_ISDIR(dir.st_mode)) return false;
        const auto k=key(path);
        for(const char* suffix:{".gic",".prev",".tmp"}) if(!remove_file(file(k,suffix),proceed)) return false;
        return true;
    }
    const std::string& directory_path() const {return directory_;}
    bool clear(const std::function<bool()>& proceed={},bool allow_foreign=false) {
        if(directory_.empty() || !running(proceed)) return false;
        touches_.clear();touch_serial_=0;
        struct stat dir{};
        if(!info(directory_,dir,proceed)) {
            if(errno!=ENOENT || !running(proceed)) return false;
            inventory_.clear();stats_.live_entries=0;stats_.live_bytes=0;stats_.file_bytes=0;
            stats_.inventory_complete=true;return true;
        }
        if(!S_ISDIR(dir.st_mode) || !scan(proceed,false,allow_foreign)) return false;
        stats_.inventory_complete=false;
        for(const Entry& e:inventory_) if(!remove_file(directory_+"/"+e.name,proceed)) return false;
        return scan(proceed,false,allow_foreign);
    }
    void pin(const std::vector<std::string>& paths) {
        pins_.clear();
        for(size_t i=0;i<std::min(paths.size(),size_t(10));++i) {
            const auto& path=paths[i];
            if(valid_path(path)) {
                const auto k=key(path);
                if(!pinned(k)) pins_.push_back(k);
            }
        }
    }
    Stats stats() const {
        Stats result=stats_;result.recency_entries=touches_.size();
        // Actual reserved element storage only: vector object and allocator
        // bookkeeping, if any, are additional implementation overhead.
        result.recency_bytes=touches_.capacity()*sizeof(Touch);return result;
    }
};
} // namespace game_icon_cache
