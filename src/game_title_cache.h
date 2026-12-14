#pragma once
#include "menu_diagnostics.h"
#include "game_names.h"
#include "game_icons.h"
#include "menu_icon_storage.h"
#include "host_menu_settings.h"
#include "suite_identity.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <list>
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unordered_set>
#include <vector>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <pthread.h>
#endif
namespace game_titles {
// Display metadata only: never an alias, save identity, or JAR mutation.
struct Record { std::string path, name, detail; uint64_t size=uint64_t(-1); int64_t mtime=0; };
struct HashRecord { std::string path, sha; uint64_t size=0; int64_t mtime=0; };
using menu_metadata::ReadState;
struct VerifiedMetadata {
    menu_metadata::FileIdentity identity;uint64_t catalog_epoch=0;
    Record title;ReadState title_state=ReadState::Pending;menu_metadata::IconResult icon;
};
struct Hooks {
    std::function<bool(const std::string&,uint64_t&,int64_t&)> stat;
    std::function<bool(const std::string&,std::string&)> manifest;
    std::function<bool(const std::string&,const std::string&)> save;
    std::function<game_icons::Ptr(const std::string&)> icon;
    // Appended to retain compatibility with existing four-field hook aggregates.
    std::function<menu_metadata::ManifestResult(const std::string&)> typed_manifest;
    std::function<menu_metadata::IconResult(const std::string&)> typed_icon;
};
inline constexpr size_t library_title_capacity=32768;
struct Limits { size_t records=library_title_capacity, results=128; unsigned delay_ms=4, save_after=64, save_delay_ms=1000;
    bool persistent_icons=true;game_icon_cache::Limits icon_disk;
    // Experimental, icon Store saves only. Title-cache policy is unchanged.
    bool interactive_icon_writes=false;unsigned icon_quiet_ms=200,icon_spacing_ms=100;
    // Background (non-visible) icon fill resumes after this many ms with no
    // input and no name-scroll. 0 keeps older on-demand behaviour (tests).
    // Visible-page missing icons may decode immediately even while input is
    // held. Host uses 400 ms.
    unsigned browse_idle_ms=0;
    // Walk the whole library for unresolved icons once visible work is idle.
    // Tests leave this off so existing page-demand cases stay bounded.
    bool background_icon_fill=false;
};
struct IconCacheState {
    bool enabled=false,clear_pending=false,clear_failed=false,title_save_failed=false;
    size_t pending_writes=0;game_icon_cache::Stats disk;
};
// RAM ownership counts, not a claim about external shared_ptr lifetimes or
// physically free memory. persisted means successful prior commit/load only.
struct IconRamState {size_t limit=0,entries=0,unpersisted=0,pending_writes=0;};
struct IconTrimReport {size_t before=0,after=0,retired_persisted=0,retired_unpersisted=0;};
class Service {
    static constexpr size_t max_file=16*1024*1024, max_records=library_title_capacity, max_path=1024;
    static constexpr char cache_magic[]="J2ME_TITLES 3\n";
    static constexpr char recent_magic[]="J2ME_TITLES 4\n";
    static constexpr size_t max_recent_icons=40;
    static constexpr size_t pixel_bytes=sizeof(game_icons::Icon::pixels);
    static constexpr size_t recent_file_allowance=8+max_recent_icons*(max_path+512+2048+72+pixel_bytes);
    using Clock=std::chrono::steady_clock;
    struct Entry {
        Record record;bool known=false,pending=false;
        ReadState title_state=ReadState::Pending,icon_state=ReadState::Pending;
        bool classified=false;uint64_t verified_epoch=0,failure_epoch=0;int icon_error=0;
    };
    struct RecentIcon {
        Record title;
        ReadState title_state,icon_state;
        game_icons::Ptr pixels;
        bool sharded; // Also committed in the ordinary per-icon store.
    };
    // Keep the previous session's pages readable for this whole session.
    // New lookahead may change what we will save without evicting that input.
    std::vector<RecentIcon> startup_icons_,recent_icons_;
    std::vector<std::string> startup_pins_;
    bool recent_dirty_=false;
    Hooks hooks_;
    Limits limits_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
#ifdef __SWITCH__
    Thread worker_{};
    static void entry(void* self) {static_cast<Service*>(self)->run();}
#else
    pthread_t worker_{};
    static void* entry(void* self) {static_cast<Service*>(self)->run();return nullptr;}
#endif
    using EntryMap=std::map<std::string,Entry>;
    EntryMap entries_;
    struct StartupTitle { Record record;ReadState state;bool classified; };
    struct StartupCache {
        std::vector<StartupTitle> entries;
        std::vector<RecentIcon> recent;
    };
    bool catalog_initialized_=false,startup_cache_pending_=false,startup_cache_cancelled_=false;
    std::atomic<uint64_t> known_title_ver_{1};
    std::vector<std::string> order_;
    // Beyond the persistent title budget, register just paths. Only a visible
    // page gets records and I/O, regardless of its directory position.
    std::unordered_set<std::string> overflow_paths_;
    std::deque<std::string> priority_, results_;
    std::set<std::string> queued_;
    // Demand-only visible-page SHA-256 hashing for menu save badges (core 2 only).
    std::deque<std::string> hash_priority_;
    std::unordered_set<std::string> hash_seen_;
    std::deque<HashRecord> hash_results_;
    // Demand-only icons share the existing worker, never the full-library cursor.
    using Recency=std::list<std::string>;
    struct IconEntry {
        game_icons::Ptr pixels;uint64_t used=0;
        menu_metadata::FileIdentity identity;ReadState state=ReadState::Pending;bool persisted=false;
        // RAM-only: a failed attempt is not retried by repeated redraw demand.
        // Cancelled work is re-armed; a new epoch/identity remains eligible.
        uint64_t write_attempt_epoch=0;
        bool linked=false;
        Recency::iterator position{};
    };
    // 40x40 RGBA = 6400 B each. 1573 games ≈ 9.6 MiB; 4096 cap ≈ 25 MiB.
    // R9's 256 evicted after ~23 s of paging (log icons=256 then 0.7–1.4 s
    // nwindowDequeueBuffer stalls). Resident icons avoid trim/reload/disk.
    static constexpr size_t max_icons=4096, max_visible_icons=10;
    static constexpr size_t max_icon_writes=64;
    using IconMap=std::map<std::string,IconEntry>;
    IconMap icons_;
    Recency icon_recency_;
    size_t icon_ram_limit_=max_icons;
    std::deque<std::string> icon_priority_;
    std::vector<std::string> icon_visible_,icon_ahead_;
    std::string icon_inflight_;
    uint64_t icon_inflight_generation_=0;
    uint64_t icon_clock_=0;
    bool icons_changed_=false,visible_icons_changed_=false;
    std::string cache_;
    // Worker-owned filesystem Store; main observes only mutex-protected copies.
    game_icon_cache::MenuStore icon_store_;game_icon_cache::Stats icon_disk_stats_;
    std::deque<std::string> icon_writes_;bool icon_write_inflight_=false;
    bool rescan_icon_writes_=false;
    std::string icon_write_cursor_;
    bool icon_disk_enabled_=false,icon_disk_read_allowed_=true,icon_clear_pending_=false,icon_clear_failed_=false;
    bool prefer_icon_write_=true;
    bool menu_input_active_=false,menu_scrolling_=false;uint64_t menu_input_revision_=0,trim_count_=0;
    std::atomic<bool> input_active_fast_{false},scrolling_fast_{false};
    Clock::time_point last_activity_=Clock::now();
    Clock::time_point icon_quiet_until_=Clock::now(),icon_next_write_=Clock::now();
    size_t cursor_=0, dirty_=0, icon_fill_cursor_=0;
    static constexpr size_t scan_batch=32;
    bool page_icons_only_=false;
    uint64_t generation_=0, revision_=0;
    bool running_=false, enabled_=false, stopping_=false, save_failed_=false;
    Clock::time_point last_save_=Clock::now();

    static bool path_ok(const std::string& p) { return !p.empty()&&p.size()<=max_path&&p.find('\0')==std::string::npos; }
    static bool valid_text(const std::string& text,size_t chars,size_t bytes,std::vector<uint32_t>& cps) {
        cps.clear();
        if(text.size()>bytes||!game_names::utf8_codepoints(text,&cps)||cps.size()>chars)return false;
        for(uint32_t c:cps)if(c<32||(c>=127&&c<=159)||c==0x2028||c==0x2029)return false;
        return true;
    }
    static std::string safe(const std::string& text,size_t chars,size_t bytes) {
        std::vector<uint32_t> cps;
        if(!valid_text(text,chars,bytes,cps))return {};
        return game_names::trim(text);
    }
    static menu_metadata::FileIdentity identity(const Record& r){return {r.path,r.size,r.mtime};}
    static Record read(const std::string& path,const Hooks& hooks,int& error) {
        Record r;r.path=path;uint64_t size=uint64_t(-1);int64_t stamp=0;
        MENU_DIAG_SCOPE(title_stat,TitleStat);
        errno=0;const bool exists=hooks.stat(path,size,stamp);error=exists?0:(errno?errno:EIO);
        if(exists){r.size=size;r.mtime=stamp;}return r;
    }
    static void detail(Record& r,const std::string& version={}) {
        std::string label=r.name.empty()?safe(game_names::strip_jar(r.path),256,1024):r.name;
        if(label.empty())label="?";
        r.detail=label+u8" · "+(version.empty()?u8"版本未知":u8"版本 "+version)+u8" · "+
            (r.size==uint64_t(-1)?u8"大小未知":std::to_string(r.size/1024+(r.size%1024!=0))+" KB");
    }
    static ReadState describe(Record& r,const Hooks& hooks) {
        MENU_DIAG_SCOPE(title_read,TitleRead);
        const auto result=hooks.typed_manifest(r.path);std::string version;
        ReadState state=result.state;r.name.clear();
        if(state==ReadState::Ready){
            const auto props=game_names::parse_manifest(result.text);const auto chosen=game_names::choose_name(props);
            r.name=safe(chosen,128,512);
            if(r.name.empty())state=chosen.empty()?ReadState::Absent:ReadState::Invalid;
            auto it=props.find("MIDlet-Version");if(it!=props.end())version=safe(it->second,64,256);
        }
        detail(r,version);return state;
    }
    bool icon_matches(const std::string& path,const Entry& entry)const {
        const auto icon=icons_.find(path);
        // Preserve full identity equality without allocating a temporary path.
        return entry.verified_epoch==generation_&&icon!=icons_.end()&&
            menu_metadata::terminal(icon->second.state)&&
            icon->second.identity.path==entry.record.path&&
            icon->second.identity.size==entry.record.size&&
            icon->second.identity.mtime==entry.record.mtime;
    }
    // Decoded RAM hit, or a terminal Absent/Invalid already verified this epoch
    // (JAR has no icon). Unloaded/Pending is not resolved and must be filled.
    bool icon_resolved_locked(const std::string& path,const Entry& entry)const {
        if(icon_matches(path,entry))return true;
        return entry.verified_epoch==generation_&&
            (entry.icon_state==ReadState::Absent||entry.icon_state==ReadState::Invalid)&&
            menu_metadata::terminal(entry.icon_state);
    }
    bool visible_icon(const std::string& path)const {
        return std::find(icon_visible_.begin(),icon_visible_.end(),path)!=icon_visible_.end();
    }
    bool requested_icon(const std::string& path)const {
        return visible_icon(path)||std::find(icon_ahead_.begin(),icon_ahead_.end(),path)!=icon_ahead_.end();
    }
    void mark_icon_changed(const std::string& path) {
        icons_changed_=true;
        if(visible_icon(path))visible_icons_changed_=true;
    }
    void touch_icon(IconMap::iterator item) {
        auto& icon=item->second;
        if(icon.linked)icon_recency_.splice(icon_recency_.end(),icon_recency_,icon.position);
        else {icon.position=icon_recency_.insert(icon_recency_.end(),item->first);icon.linked=true;}
        icon.used=++icon_clock_;
    }
    void unlink_icon(IconMap::iterator item) {
        if(item->second.linked)icon_recency_.erase(item->second.position);
    }
    void replace_icon(const std::string& path,IconEntry value) {
        auto item=icons_.try_emplace(path).first;
        value.linked=item->second.linked;value.position=item->second.position;
        item->second=std::move(value);touch_icon(item);
        mark_icon_changed(path);
    }
    void retire_icon(IconMap::iterator item,IconMap& retired) {
        mark_icon_changed(item->first);unlink_icon(item);
        retired.insert(icons_.extract(item));
    }
    void retire_icon(const std::string& path,IconMap& retired) {
        const auto it=icons_.find(path);
        if(it!=icons_.end())retire_icon(it,retired);
    }
    // Browsing at the RAM limit evicts one unpinned least-recently-used
    // thumbnail. At most the ten visible pins can precede the victim.
    void make_icon_room(IconMap& retired) {
        if(icons_.size()<icon_ram_limit_)return;
        const auto victim=std::find_if(icon_recency_.begin(),icon_recency_.end(),
            [&](const auto& path){return !visible_icon(path);});
        if(victim!=icon_recency_.end()){retire_icon(*victim,retired);++trim_count_;}
    }
    // Caller holds mutex_. Node handles move ownership without allocating;
    // retired must outlive that lock so destructors never run inside it.
    void trim_icons_locked(size_t target,IconMap& retired,bool prefer_persisted,
                           IconTrimReport* report=nullptr) {
        if(icons_.size()<=target)return;
        // Iterators remain valid when other map nodes are extracted. Snapshot
        // candidates once; the previous repeated scan selected this same
        // persisted/LRU/path order, excluding visible pins on every pass.
        std::vector<IconMap::iterator> candidates;
        candidates.reserve(icons_.size());
        for(auto i=icons_.begin();i!=icons_.end();++i)
            if(std::find(icon_visible_.begin(),icon_visible_.end(),i->first)==icon_visible_.end())
                candidates.push_back(i);
        std::sort(candidates.begin(),candidates.end(),[prefer_persisted](const auto& a,const auto& b){
            if(prefer_persisted&&a->second.persisted!=b->second.persisted)return a->second.persisted;
            if(a->second.used!=b->second.used)return a->second.used<b->second.used;
            return a->first<b->first;
        });
        const size_t count=std::min(icons_.size()-target,candidates.size());
        for(size_t i=0;i<count;++i) {
            const auto victim=candidates[i];
            if(report){if(victim->second.persisted)++report->retired_persisted;else ++report->retired_unpersisted;}
            retire_icon(victim,retired);++trim_count_;
        }
    }
    void notify(const std::string& path) {
        if(queued_.count(path))return;
        if(results_.size()>=limits_.results){queued_.erase(results_.front());results_.pop_front();}
        results_.push_back(path);queued_.insert(path);
    }
    static void number(std::string& out,uint64_t n) {for(int i=0;i<8;++i){out+=char(n);n>>=8;}}
    static bool number(const std::string& in,size_t& pos,uint64_t& n) {
        if(pos>in.size()||in.size()-pos<8)return false;
        n=0;for(int i=0;i<8;++i)n|=uint64_t((unsigned char)in[pos++])<<(i*8);return true;
    }
    static void field(std::string& out,const std::string& s) {number(out,s.size());out+=s;}
    static bool field(const std::string& in,size_t& pos,std::string& s,size_t max) {
        uint64_t len;if(!number(in,pos,len)||len>max||len>in.size()-pos)return false;s.assign(in,pos,size_t(len));pos+=size_t(len);return true;
    }
    static uint64_t checksum(const std::string& s,size_t length) {
        uint64_t hash=1469598103934665603ull;for(size_t i=0;i<length;++i){hash^=(unsigned char)s[i];hash*=1099511628211ull;}return hash;
    }
    static void put_title(std::string& out,const Record& r,ReadState state) {
        field(out,r.path);field(out,r.name);field(out,r.detail);
        number(out,r.size);number(out,uint64_t(r.mtime));number(out,uint64_t(state));
    }
    static bool get_title(const std::string& data,size_t& pos,bool typed,Record& r,ReadState& state,
                          std::vector<uint32_t>& scratch) {
        uint64_t time;
        if(!field(data,pos,r.path,max_path)||!path_ok(r.path)||!field(data,pos,r.name,512)||
           !field(data,pos,r.detail,2048)||!number(data,pos,r.size)||!number(data,pos,time))return false;
        r.mtime=int64_t(time);
        // Stored text must already be trimmed. valid_text rejects all other
        // whitespace trimmed by game_names (tab and CR) as control characters.
        const auto canonical=[&](const std::string& s,size_t chars,size_t bytes){
            return (s.empty()||(s.front()!=' '&&s.back()!=' '))&&valid_text(s,chars,bytes,scratch);
        };
        if(!canonical(r.name,128,512)||!canonical(r.detail,1024,2048))return false;
        state=r.name.empty()?ReadState::Pending:ReadState::Ready;
        if(!typed)return true;
        uint64_t raw;
        if(!number(data,pos,raw)||raw>uint64_t(ReadState::Cancelled))return false;
        state=ReadState(raw);
        return menu_metadata::terminal(state)&&((state==ReadState::Ready)==!r.name.empty());
    }
    static auto recent_position(std::vector<RecentIcon>& rows,const std::string& path) {
        return std::find_if(rows.begin(),rows.end(),
                            [&](const RecentIcon& row){return row.title.path==path;});
    }
    // One bounded appendix shares the title snapshot's checksum and commit.
    // A fast exit during a held page key need not issue forty SD transactions.
    void remember_recent(const Record& title,ReadState state,const menu_metadata::IconResult& icon,bool sharded) {
        if(!page_icons_only_||!icon_disk_enabled_||!icon_disk_read_allowed_||icon_clear_pending_||
           ((icon.state==ReadState::Ready)!=bool(icon.pixels)))return;
        auto it=recent_position(recent_icons_,title.path);
        if(it!=recent_icons_.end()&&it->title.size==title.size&&it->title.mtime==title.mtime&&it->pixels==icon.pixels&&
           it->icon_state==icon.state&&it->title_state==state&&it->title.name==title.name&&it->title.detail==title.detail&&
           it->sharded==sharded){
            std::rotate(recent_icons_.begin(),it,std::next(it));
            return;
        }
        if(it!=recent_icons_.end())recent_icons_.erase(it);
        else if(recent_icons_.size()==max_recent_icons){
            auto victim=std::find_if(recent_icons_.rbegin(),recent_icons_.rend(),[&](const RecentIcon& row){
                return std::find(startup_pins_.begin(),startup_pins_.end(),row.title.path)==startup_pins_.end();
            });
            recent_icons_.erase(std::prev(victim.base()));
        }
        recent_icons_.insert(recent_icons_.begin(),{title,state,icon.state,icon.pixels,sharded});
        recent_dirty_=true;++revision_;
    }
    bool load_file(const std::string& path,StartupCache& output) {
        MENU_DIAG_SCOPE(cache_load,CacheLoad);
        FILE* f=std::fopen(path.c_str(),"rb");if(!f)return false;
        std::string data;char buffer[4096];size_t count;
        struct stat stamp{};
        if(::fstat(fileno(f),&stamp)==0&&S_ISREG(stamp.st_mode)&&stamp.st_size>0 &&
           uint64_t(stamp.st_size)<=max_file+recent_file_allowance)data.reserve(size_t(stamp.st_size));
        while((count=std::fread(buffer,1,sizeof(buffer),f))!=0){MENU_DIAG_BYTES(cache_load,count);data.append(buffer,count);if(data.size()>max_file+recent_file_allowance)break;}
        bool ok=!std::ferror(f)&&data.size()<=max_file+recent_file_allowance;ok=std::fclose(f)==0&&ok;
        constexpr size_t magic_size=sizeof(cache_magic)-1;
        const bool has_icons=data.compare(0,magic_size,recent_magic)==0;
        const bool current=has_icons||data.compare(0,magic_size,cache_magic)==0;
        const bool typed=current||data.compare(0,magic_size,"J2ME_TITLES 2\n")==0;
        if(!ok||(!has_icons&&data.size()>max_file)||data.size()<magic_size+16||
           (!typed&&data.compare(0,magic_size,"J2ME_TITLES 1\n")!=0))return false;
        size_t end=data.size()-8,pos=end;uint64_t sum;
        if(!number(data,pos,sum)||sum!=checksum(data,end))return false;
        pos=magic_size;uint64_t count_records;
        if(!number(data,pos,count_records)||count_records>limits_.records)return false;
        std::vector<StartupTitle> loaded;std::vector<uint32_t> scratch;
        // The shortest valid encoded title has six 8-byte scalar/length
        // fields and at least one path byte. Never reserve from count alone.
        if(pos>end||count_records>(end-pos)/(typed?49:41))return false;
        loaded.reserve(size_t(count_records));
        for(uint64_t i=0;i<count_records;++i){
            Record r;ReadState state;
            if(!get_title(data,pos,typed,r,state,scratch))return false;
            // Keep legacy fallback text visible while the worker rechecks empty names.
            const bool classified=current||state==ReadState::Ready;
            loaded.push_back({std::move(r),classified?state:ReadState::Pending,classified});
        }
        // Our writer emits sorted paths. Older unordered files are accepted;
        // duplicate records fail atomically rather than choosing one title.
        const auto by_path=[](const StartupTitle& a,const StartupTitle& b){return a.record.path<b.record.path;};
        if(!std::is_sorted(loaded.begin(),loaded.end(),by_path))std::sort(loaded.begin(),loaded.end(),by_path);
        if(std::adjacent_find(loaded.begin(),loaded.end(),[](const auto& a,const auto& b){
                return a.record.path==b.record.path;
            })!=loaded.end())return false;
        std::vector<RecentIcon> recent;
        if(has_icons){
            uint64_t rows;
            if(pos+8>max_file||!number(data,pos,rows)||rows>max_recent_icons)return false;
            for(uint64_t i=0;i<rows;++i){
                RecentIcon row{};uint64_t flags;
                if(!get_title(data,pos,true,row.title,row.title_state,scratch)||row.title.size==uint64_t(-1)||
                   !number(data,pos,flags)||(flags&~uint64_t(0x1ff)))return false;
                const auto raw=flags&255;
                if(raw>uint64_t(ReadState::Cancelled))return false;
                row.icon_state=ReadState(raw);row.sharded=(flags&256)!=0;
                if(!menu_metadata::terminal(row.icon_state))return false;
                if(row.icon_state==ReadState::Ready){
                    if(pos>end||end-pos<pixel_bytes)return false;
                    auto pixels=std::make_shared<game_icons::Icon>();
                    std::memcpy(pixels->pixels.data(),data.data()+pos,pixel_bytes);
                    pos+=pixel_bytes;row.pixels=std::move(pixels);
                }
                if(std::any_of(recent.begin(),recent.end(),[&](const RecentIcon& other){return other.title.path==row.title.path;}))return false;
                recent.push_back(std::move(row));
            }
        }
        if(pos!=end)return false;
        output.entries.swap(loaded);output.recent.swap(recent);return true;
    }
    // Advisory metadata only. Never replace a stamp or thumbnail already
    // verified by menu-pack, and never reintroduce a path erased since boot.
    // Called under the catalog lock; parsed buffers die outside it.
    void publish_startup_cache(StartupCache& parsed) {
        bool changed=false;
        if(!catalog_initialized_){
            for(auto& old:parsed.entries){
                auto& live=entries_.try_emplace(entries_.end(),old.record.path)->second;
                live.record=std::move(old.record);live.known=true;
                live.title_state=old.state;live.classified=old.classified;
            }
            changed=!parsed.entries.empty();
        } else {
            auto dest=entries_.begin();
            auto cached=parsed.entries.begin();
            while(dest!=entries_.end()&&cached!=parsed.entries.end()){
                const int cmp=dest->first.compare(cached->record.path);
                if(cmp<0){++dest;continue;}
                if(cmp>0){++cached;continue;}
                auto& live=dest->second;
                auto& old=*cached;
                const bool verified=live.verified_epoch==generation_;
                if(!live.known&&(!verified||(live.record.size==old.record.size&&live.record.mtime==old.record.mtime))){
                    live.record=std::move(old.record);live.known=true;
                    live.title_state=old.state;live.classified=old.classified;
                    changed=true;
                }
                ++dest;++cached;
            }
        }
        if(!catalog_initialized_||page_icons_only_){
            for(auto& row:parsed.recent){
                if(!catalog_initialized_||entries_.count(row.title.path)||overflow_paths_.count(row.title.path))
                    startup_icons_.push_back(std::move(row));
            }
            recent_icons_=startup_icons_;
        }
        if(changed)known_title_ver_.fetch_add(1,std::memory_order_release);
    }
    std::string snapshot() {
        // Copy one bounded record per lock; menus never wait for an entire
        // library snapshot. A concurrent reset keeps revision dirty for retry.
        std::string body,last;size_t count=0;
        while(count<limits_.records){
            Record r;ReadState state=ReadState::Pending;bool found=false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if(!stopping_&&(!enabled_||menu_input_active_||menu_scrolling_||!icon_priority_.empty()))return {};
                auto it=entries_.upper_bound(last);
                if(it==entries_.end())break;
                for(size_t i=0;i<scan_batch&&it!=entries_.end();++i,++it){
                    last=it->first;
                    if(!it->second.known||!it->second.classified||!menu_metadata::terminal(it->second.title_state)||
                       overflow_paths_.count(last))continue;
                    r=it->second.record;state=it->second.title_state;found=true;break;
                }
            }
            if(!found)continue;
            std::string row;put_title(row,r,state);
            if(body.size()+row.size()+64>max_file)break;
            body+=row;++count;}
        std::vector<RecentIcon> recent;
        {std::lock_guard<std::mutex> lock(mutex_);recent=recent_icons_;}
        std::string result=recent.empty()?cache_magic:recent_magic;
        number(result,count);result+=body;
        if(!recent.empty()){
            number(result,recent.size());
            for(const auto& row:recent){
                put_title(result,row.title,row.title_state);
                number(result,uint64_t(row.icon_state)|(row.sharded?256u:0u));
                if(row.pixels)result.append(reinterpret_cast<const char*>(row.pixels->pixels.data()),pixel_bytes);
            }
        }
        number(result,checksum(result,result.size()));return result;
    }
    // A title checkpoint serializes the entire cache. For large libraries,
    // coalesce a cold-import burst into one checkpoint, with a bounded
    // 12-second cadence while the sweep is incomplete. Shutdown still drains.
    Clock::time_point title_checkpoint_deadline() const {
        if(!dirty_||cache_.empty())return Clock::time_point::max();
        if(page_icons_only_&&order_.size()>=4096&&cursor_<order_.size())
            return last_save_+std::chrono::milliseconds(std::max(12000u,limits_.save_delay_ms));
        if(!cache_.empty()&&!save_failed_&&dirty_>=limits_.save_after)
            return last_save_+std::chrono::milliseconds(10);
        return last_save_+std::chrono::milliseconds(limits_.save_delay_ms);
    }
    void persist() {
        uint64_t revision;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if((!dirty_&&!(stopping_&&recent_dirty_))||cache_.empty())return;
            // Stopping must still flush. Otherwise defer while a visible page
            // is waiting for thumbnails, or while the user is holding a menu
            // input — a growing cache write must not stall the tenth icon.
            if(!stopping_&&(!enabled_||!icon_priority_.empty()||menu_input_active_||menu_scrolling_))return;
            revision=revision_;
        }
        const auto data=snapshot();
        if(data.empty())return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(!stopping_&&(!enabled_||!icon_priority_.empty()||menu_input_active_||menu_scrolling_))return;
        }
        const bool saved=hooks_.save(cache_,data);
        std::lock_guard<std::mutex> lock(mutex_);last_save_=Clock::now();save_failed_=!saved;
        if(saved&&revision==revision_){dirty_=0;recent_dirty_=false;}
    }
    bool next(std::string& path) {
        while(!priority_.empty()){
            path=std::move(priority_.front());priority_.pop_front();auto it=entries_.find(path);
            if(it!=entries_.end()&&it->second.pending){it->second.pending=false;return true;}
        }
        for(size_t i=0;i<scan_batch&&cursor_<order_.size();++i){
            path=order_[cursor_++];auto it=entries_.find(path);
            if(it!=entries_.end()&&it->second.pending){it->second.pending=false;return true;}
        }
        return false;
    }
    bool phase_allowed(uint64_t generation)const {
        std::lock_guard<std::mutex> lock(mutex_);return enabled_&&!stopping_&&generation==generation_;
    }
    bool maintenance_allowed(uint64_t generation)const {
        std::lock_guard<std::mutex> lock(mutex_);
        return enabled_&&!stopping_&&generation==generation_&&icon_priority_.empty();
    }
    Clock::time_point icon_write_deadline()const {
        return limits_.interactive_icon_writes?std::max(icon_quiet_until_,icon_next_write_):Clock::time_point::min();
    }
    bool icon_write_ready()const {
        return !limits_.interactive_icon_writes||(!menu_input_active_&&!menu_scrolling_&&Clock::now()>=icon_write_deadline());
    }
    bool io_allowed_locked()const {
        if(stopping_||limits_.browse_idle_ms==0)return true;
        // Visible-page demand is allowed during input so a held stick or page
        // flip still gets thumbnails; background fill waits for the resume gap.
        if(!icon_priority_.empty())return true;
        if(menu_input_active_||menu_scrolling_)return false;
        return Clock::now()-last_activity_>=std::chrono::milliseconds(limits_.browse_idle_ms);
    }
    bool next_unfilled_icon(std::string& path) {
        // One pass per catalog epoch. Once RAM is full, further icons are
        // demand-loaded. An idle worker must not evict and reread forever.
        if(icons_.size()>=icon_ram_limit_)return false;
        for(size_t i=0;i<scan_batch&&icon_fill_cursor_<order_.size();++i) {
            const std::string& cand=order_[icon_fill_cursor_++];
            auto item=entries_.find(cand);
            if(item==entries_.end())continue;
            if(icon_resolved_locked(cand,item->second))continue;
            if(item->second.failure_epoch==generation_)continue;
            path=cand;return true;
        }
        return false;
    }
    bool write_allowed(uint64_t generation,const std::vector<std::string>& pins,uint64_t input_revision)const {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!enabled_||stopping_||generation!=generation_||!icon_priority_.empty()||pins.size()!=icon_visible_.size())return false;
        if(limits_.interactive_icon_writes&&(input_revision!=menu_input_revision_||!icon_write_ready()))return false;
        // Navigation to an already-RAM-ready page adds no read job, but its
        // active pin set still supersedes an older maintenance snapshot.
        for(const auto& path:pins)if(std::find(icon_visible_.begin(),icon_visible_.end(),path)==icon_visible_.end())return false;
        return true;
    }
    void queue_icon_write(const std::string& path) {
        if(!icon_disk_enabled_||std::find(icon_writes_.begin(),icon_writes_.end(),path)!=icon_writes_.end())return;
        // Queue identifiers only. An evicted icon is dropped, not retained by
        // an extra pixel buffer; at most one in-flight write owns a copy.
        if(icon_writes_.size()>=max_icon_writes){
            icon_writes_.pop_front();rescan_icon_writes_=true;icon_write_cursor_.clear();
        }
        icon_writes_.push_back(path);
    }
    // Rescan only when the bounded queue dropped an identifier. A saved or
    // failed entry does not repeatedly trigger a full walk on the input lock.
    void supplement_icon_writes() {
        if(!rescan_icon_writes_||!icon_writes_.empty())return;
        auto it=icons_.upper_bound(icon_write_cursor_);
        for(size_t i=0;i<scan_batch&&it!=icons_.end();++i,++it){
            icon_write_cursor_=it->first;
            const auto record=entries_.find(it->first);
            if(generation_&&record!=entries_.end()&&!it->second.persisted&&
               it->second.write_attempt_epoch!=generation_&&icon_matches(it->first,record->second))
                queue_icon_write(it->first);
        }
        if(it==icons_.end()){rescan_icon_writes_=false;icon_write_cursor_.clear();}
    }
    void copy_disk_stats() {
        const auto stats=icon_store_.stats();std::lock_guard<std::mutex> lock(mutex_);icon_disk_stats_=stats;
    }
    void run() {
        MENU_DIAG_WORKER();
        if(startup_cache_pending_){
            // Neither I/O, checksum nor UTF-8 validation needs the menu lock.
            StartupCache parsed;
            const bool ok=load_file(cache_,parsed)||load_file(cache_+".previous",parsed);
            std::lock_guard<std::mutex> lock(mutex_);
            if(ok&&!stopping_&&!startup_cache_cancelled_)publish_startup_cache(parsed);
            startup_cache_pending_=false;
        }
        size_t cached_title_checks=0,cold_title_checks=0;
        auto cold_title_slice=Clock::now();
        for(;;){
            IconMap retired; // Destroy extracted nodes after the publication lock.
            std::string path;Entry old;IconEntry cached_icon;bool have_icon=false,want_icon=false,demand_job=false,use_disk=false;
            RecentIcon warm{};
            bool write_job=false,clear_job=false;std::vector<std::string> pins;uint64_t generation=0,input_revision=0;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                if(stopping_){lock.unlock();persist();return;}
                if(!enabled_){wake_.wait(lock,[&]{return stopping_||enabled_;});continue;}
                // Visible missing icons run immediately. Background JAR/sidecar
                // /persist work waits for browse_idle_ms after the last input.
                if(!io_allowed_locked()){
                    if(menu_input_active_||menu_scrolling_)wake_.wait(lock);
                    else wake_.wait_until(lock,last_activity_+std::chrono::milliseconds(limits_.browse_idle_ms));
                    continue;
                }
                // Visible-page thumbnails first. R8 ran persist() (dirty>=64 or
                // save_delay) before icon_priority_, so after paging ~64 titles a
                // page's tenth icon waited on a growing SD write; that I/O also
                // sat on Switch core 1 at priority 0x30 and preempted the owner.
                while(!icon_priority_.empty()){
                    path=std::move(icon_priority_.front());icon_priority_.pop_front();auto item=entries_.find(path);
                    if(item==entries_.end()||icon_resolved_locked(path,item->second))continue;
                    if(item->second.failure_epoch==generation_)continue;
                    want_icon=demand_job=true;item->second.pending=false;break;
                }
                if(!want_icon&&!io_allowed_locked())continue;
                if(!want_icon&&!hash_priority_.empty()&&!menu_input_active_&&!menu_scrolling_){
                    std::string hpath=std::move(hash_priority_.front());
                    hash_priority_.pop_front();
                    const uint64_t hepoch=generation_;
                    lock.unlock();
                    struct stat st1{}, st2{};
                    bool ok=::stat(hpath.c_str(),&st1)==0&&S_ISREG(st1.st_mode)&&uint64_t(st1.st_size)<=max_file;
                    bool aborted_hash=false;
                    std::string digest;
                    if(ok){
                        FILE* f=std::fopen(hpath.c_str(),"rb");
                        if(f){
                            rms_suite_identity_detail::Sha256 sha;
                            uint8_t buf[32768];
                            uint64_t total=0;
                            while(true){
                                {
                                    std::lock_guard<std::mutex> guard(mutex_);
                                    if(stopping_||!enabled_||hepoch!=generation_||!icon_priority_.empty()||menu_input_active_||menu_scrolling_){
                                        aborted_hash=true;break;
                                    }
                                }
                                const size_t n=std::fread(buf,1,sizeof(buf),f);
                                if(n>0){sha.update(buf,n);total+=n;}
                                if(n<sizeof(buf))break;
                            }
                            const bool err=std::ferror(f)!=0;
                            std::fclose(f);
                            if(!aborted_hash&&!err&&total==uint64_t(st1.st_size)&&
                               ::stat(hpath.c_str(),&st2)==0&&st2.st_size==st1.st_size&&st2.st_mtime==st1.st_mtime){
                                digest=sha.finish();
                            }
                        }
                    }
                    lock.lock();
                    if(hepoch==generation_&&!stopping_){
                        if(aborted_hash){
                            hash_priority_.push_front(std::move(hpath));
                        } else if(!digest.empty()&&hash_results_.size()<128){
                            hash_results_.push_back({std::move(hpath),std::move(digest),uint64_t(st1.st_size),int64_t(st1.st_mtime)});
                        }
                    }
                    continue;
                }
                if(!want_icon&&!icon_clear_pending_&&!menu_input_active_&&!menu_scrolling_&&icon_store_.migration_pending()){
                    const auto epoch=generation_;
                    lock.unlock();
                    icon_store_.migrate_next([&]{
                        std::lock_guard<std::mutex> guard(mutex_);
                        return enabled_&&!stopping_&&epoch==generation_&&!icon_clear_pending_&&icon_priority_.empty()&&
                               !menu_input_active_&&!menu_scrolling_&&io_allowed_locked();
                    });
                    continue;
                }
                const bool fill=limits_.background_icon_fill&&!page_icons_only_&&icons_.size()<icon_ram_limit_;
                if(!want_icon&&fill&&next_unfilled_icon(path)){
                    want_icon=true;auto item=entries_.find(path);
                    if(item!=entries_.end())item->second.pending=false;
                }
                generation=generation_;
                if(!want_icon){
                    if(Clock::now()>=title_checkpoint_deadline()){
                        // persist() itself returns immediately while scrolling
                        // or a key is held; do not spin on core 2.
                        if(menu_input_active_||menu_scrolling_){wake_.wait(lock);continue;}
                        lock.unlock();persist();continue;
                    }
                    supplement_icon_writes();
                }
                const bool write_ready=icon_disk_enabled_&&!icon_writes_.empty()&&icon_write_ready();
                if(!want_icon&&icon_disk_enabled_&&icon_clear_pending_)clear_job=true;
                else if(!want_icon&&write_ready&&prefer_icon_write_)write_job=true;
                else if(!want_icon&&!next(path)){
                    if(write_ready)write_job=true;
                    else {
                        auto deadline=title_checkpoint_deadline();
                        if(icon_disk_enabled_&&!icon_writes_.empty()&&!menu_input_active_&&!menu_scrolling_)
                            deadline=std::min(deadline,icon_write_deadline());
                        // A batch may have skipped already-cached records. Give
                        // UI calls the lock before considering the next batch.
                        if(cursor_<order_.size()||(fill&&icon_fill_cursor_<order_.size())||
                           (rescan_icon_writes_&&icon_writes_.empty()))
                            deadline=std::min(deadline,Clock::now()+std::chrono::milliseconds(1));
                        if(deadline==Clock::time_point::max())wake_.wait(lock);
                        else wake_.wait_until(lock,deadline);
                        continue;
                    }
                }
                if(write_job){
                    path=std::move(icon_writes_.front());icon_writes_.pop_front();const auto item=icons_.find(path);
                    const auto record=entries_.find(path);
                    if(item==icons_.end()||record==entries_.end()||!icon_matches(path,record->second)||item->second.persisted)continue;
                    item->second.write_attempt_epoch=generation;
                    cached_icon=item->second;icon_write_inflight_=true;pins=icon_visible_;input_revision=menu_input_revision_;
                }else if(!clear_job){
                    old=entries_.find(path)->second;const auto icon=icons_.find(path);
                    if(icon!=icons_.end()){cached_icon=icon->second;have_icon=true;}
                    use_disk=icon_disk_enabled_&&icon_disk_read_allowed_&&!icon_clear_pending_;
                    if(page_icons_only_&&use_disk){
                        const auto recent=recent_position(recent_icons_,path);
                        if(recent!=recent_icons_.end())warm=*recent;
                        else {
                            const auto restored=recent_position(startup_icons_,path);
                            if(restored!=startup_icons_.end())warm=*restored;
                        }
                    }
                    if(want_icon){icon_inflight_=path;icon_inflight_generation_=generation;}
                }
            }
            if(clear_job||write_job){
                // A UI pause/pin change can be undone before save returns.
                // Only a false permission actually observed by Store proves
                // cancellation; a later snapshot cannot classify a save error.
                bool cancellation_seen=false;
                const auto proceed=[&]{
                    const bool allowed=clear_job?maintenance_allowed(generation):write_allowed(generation,pins,input_revision);
                    if(!allowed)cancellation_seen=true;
                    return allowed;
                };
                bool saved=false;icon_store_.pin(pins);
                if(clear_job)saved=icon_store_.clear(proceed);
                else saved=icon_store_.save(cached_icon.identity,{cached_icon.state,cached_icon.pixels,0},proceed);
                const bool clear_allowed=clear_job&&maintenance_allowed(generation);const auto stats=icon_store_.stats();
                std::unique_lock<std::mutex> lock(mutex_);icon_disk_stats_=stats;
                if(clear_job&&generation==generation_){
                    if(saved){icon_clear_pending_=false;icon_clear_failed_=false;icon_disk_read_allowed_=true;}
                    else if(clear_allowed){icon_clear_pending_=false;icon_clear_failed_=true;icon_disk_read_allowed_=false;}
                }
                if(write_job){
                    icon_write_inflight_=false;
                    if(limits_.interactive_icon_writes)icon_next_write_=Clock::now()+std::chrono::milliseconds(limits_.icon_spacing_ms);
                    const auto item=icons_.find(path);
                    if(saved&&generation==generation_&&item!=icons_.end()&&item->second.identity==cached_icon.identity){
                        item->second.persisted=true;
                        const auto recent=recent_position(recent_icons_,path);
                        if(recent!=recent_icons_.end()&&identity(recent->title)==cached_icon.identity&&!recent->sharded){
                            recent->sharded=true;recent_dirty_=true;++revision_;
                        }
                        const auto restored=recent_position(startup_icons_,path);
                        if(restored!=startup_icons_.end()&&identity(restored->title)==cached_icon.identity)restored->sharded=true;
                    }
                    else if(cancellation_seen&&!stopping_&&generation==generation_&&item!=icons_.end()&&
                            item->second.identity==cached_icon.identity){
                        item->second.write_attempt_epoch=0;queue_icon_write(path);
                    }
                    // A real write failure is not retried in an idle spin. New
                    // generation/source demand can schedule another attempt.
                    prefer_icon_write_=false;
                }
                if(limits_.delay_ms)wake_.wait_for(lock,std::chrono::milliseconds(limits_.delay_ms),[&]{return stopping_||!enabled_||generation!=generation_;});
                continue;
            }
            if(!cold_title_checks)cold_title_slice=Clock::now();
            int stat_error=0;Record result=read(path,hooks_,stat_error);ReadState title_state=ReadState::IoError;
            menu_metadata::IconResult icon_result;bool extracted=false,changed=false,icon_persisted=false,aborted=!phase_allowed(generation);
            if(!stat_error&&!aborted){
                const bool same=old.known&&identity(old.record)==identity(result);
                const bool warm_hit=!warm.title.path.empty()&&warm.title.size==result.size&&warm.title.mtime==result.mtime;
                if(same&&old.classified&&menu_metadata::terminal(old.title_state)){result=old.record;title_state=old.title_state;}
                else if(warm_hit){result=warm.title;title_state=warm.title_state;}
                else {title_state=describe(result,hooks_);extracted=true;}
                aborted=!phase_allowed(generation);
                if(want_icon&&!aborted){
                    if(!menu_metadata::terminal(title_state)){icon_result.state=title_state;}
                    else if(have_icon&&cached_icon.identity==identity(result)&&menu_metadata::terminal(cached_icon.state)){
                        icon_result={cached_icon.state,cached_icon.pixels,0};icon_persisted=cached_icon.persisted;
                    }else if(warm_hit){
                        // This snapshot was read at start. A single fresh source
                        // stat validates title and thumbnail without another open.
                        icon_result={warm.icon_state,warm.pixels,0};icon_persisted=warm.sharded;
                    }else {
                        if(use_disk){
                            const auto hit=icon_store_.load(identity(result),[&]{return phase_allowed(generation);});copy_disk_stats();
                            if(hit.hit){icon_result=hit.result;icon_persisted=true;extracted=true;}
                        }
                        if(!icon_persisted&&phase_allowed(generation)){MENU_DIAG_SCOPE(icon_read,IconRead);icon_result=hooks_.typed_icon(path);extracted=true;}
                    }
                }
                aborted=aborted||!phase_allowed(generation);
                if(extracted&&!aborted){int post_error=0;const auto post=read(path,hooks_,post_error);
                    if(post_error){stat_error=post_error;title_state=ReadState::IoError;icon_result={ReadState::IoError,{},post_error};}
                    else if(identity(post)!=identity(result)){changed=true;title_state=ReadState::Changed;icon_result={ReadState::Changed,{},0};}
                }
            }else {detail(result);if(stat_error&&want_icon)icon_result={ReadState::IoError,{},stat_error};}
            {
                std::unique_lock<std::mutex> lock(mutex_);
                if(want_icon&&icon_inflight_generation_==generation)icon_inflight_.clear();
                auto entry=entries_.find(path);
                if(generation==generation_&&entry!=entries_.end()){
                    auto& current=entry->second;
                    if(aborted||!enabled_||stopping_){
                        current.verified_epoch=0;current.pending=true;
                        if(!stopping_){
                            if(priority_.size()<128&&std::find(priority_.begin(),priority_.end(),path)==priority_.end())priority_.push_back(path);
                            if(want_icon&&requested_icon(path)&&
                               std::find(icon_priority_.begin(),icon_priority_.end(),path)==icon_priority_.end())icon_priority_.push_back(path);
                        }
                    }else if(changed){
                        current.verified_epoch=0;current.title_state=ReadState::Changed;current.icon_state=ReadState::Changed;
                        current.pending=true;retire_icon(path,retired);
                        // Retry only the current bounded demand; cancellation/reset changes generation.
                        if(priority_.size()<128&&std::find(priority_.begin(),priority_.end(),path)==priority_.end())priority_.push_back(path);
                        if(want_icon&&requested_icon(path)&&std::find(icon_priority_.begin(),icon_priority_.end(),path)==icon_priority_.end())icon_priority_.push_back(path);
                    }else {
                        const bool record_changed=!old.known||identity(old.record)!=identity(result)||old.record.name!=result.name||old.record.detail!=result.detail;
                        const bool state_changed=old.title_state!=title_state||old.classified!=menu_metadata::terminal(title_state);
                        if(old.known&&identity(old.record)!=identity(result))retire_icon(path,retired);
                        current.record=result;current.known=true;current.pending=false;current.title_state=title_state;
                        if(record_changed)known_title_ver_.fetch_add(1,std::memory_order_release);
                        current.classified=menu_metadata::terminal(title_state);current.verified_epoch=stat_error?0:generation;
                        if(want_icon){current.icon_state=icon_result.state;current.icon_error=icon_result.os_error;}
                        const bool failed=stat_error||!menu_metadata::terminal(title_state)||(want_icon&&!menu_metadata::terminal(icon_result.state));
                        current.failure_epoch=failed?generation:0;
                        if(want_icon&&menu_metadata::terminal(icon_result.state)&&!stat_error){
                            // A game transition may lower the limit while this job
                            // is in I/O. Use the current limit under the same lock.
                            if(!icons_.count(path))make_icon_room(retired);
                            replace_icon(path,{icon_result.pixels,0,identity(result),icon_result.state,icon_persisted});
                            remember_recent(result,title_state,icon_result,icon_persisted);
                            if(!icon_persisted)queue_icon_write(path);
                        }else if(!want_icon&&old.known&&identity(old.record)!=identity(result)&&
                            std::find(icon_visible_.begin(),icon_visible_.end(),path)!=icon_visible_.end())icon_priority_.push_back(path);
                        if(record_changed||state_changed){
                            if(!overflow_paths_.count(path)){++dirty_;++revision_;}
                            notify(path);
                        }
                    }
                }
                if(!want_icon)prefer_icon_write_=true;
                // At most one visible and one predicted page. Retries/errors
                // retain pacing so changing sources cannot busy-requeue.
                const bool foreground_complete=demand_job&&!aborted&&!changed&&!stat_error&&
                    menu_metadata::terminal(title_state)&&menu_metadata::terminal(icon_result.state);
                // Large catalogs still validate each cached identity in idle
                // time. Recheck input and current-page demand after *each*
                // stat, but charge the SD pacing delay once per 32 hits.
                const bool cached_title=page_icons_only_&&!want_icon&&!extracted&&!aborted&&!changed&&
                                        !stat_error&&menu_metadata::terminal(title_state);
                // A successful background-only manifest can share a bounded
                // I/O slice instead of sleeping after every file. Re-enter the
                // scheduler before EACH file so new page or input still wins.
                const bool cold_title=page_icons_only_&&order_.size()>=4096&&!want_icon&&extracted&&
                    !aborted&&!changed&&!stat_error&&menu_metadata::terminal(title_state);
                const bool pace=cached_title?(++cached_title_checks>=scan_batch):
                    cold_title?(++cold_title_checks>=16||Clock::now()-cold_title_slice>=std::chrono::milliseconds(2)):true;
                if(pace||foreground_complete)cached_title_checks=cold_title_checks=0;
                if(limits_.delay_ms&&pace&&!foreground_complete)
                    wake_.wait_for(lock,std::chrono::milliseconds(limits_.delay_ms),[&]{
                        return stopping_||!enabled_||generation!=generation_||(!want_icon&&!icon_priority_.empty());
                    });
            }
        }
    }

public:
    static constexpr size_t icon_capacity(){return max_icons;}
    static constexpr size_t icon_bytes(){return size_t(game_icons::side)*game_icons::side*4;}

    explicit Service(Hooks hooks={},Limits limits={}):hooks_(std::move(hooks)),limits_(limits) {
        limits_.records=std::max(size_t(1),std::min(limits_.records,max_records));
        limits_.results=std::max(size_t(1),std::min(limits_.results,size_t(128)));
        limits_.save_after=std::max(1u,limits_.save_after);limits_.save_delay_ms=std::max(10u,limits_.save_delay_ms);
        if(!hooks_.stat)hooks_.stat=[](const std::string& path,uint64_t& size,int64_t& time){struct stat s;if(::stat(path.c_str(),&s)!=0||!S_ISREG(s.st_mode))return false;size=uint64_t(s.st_size);time=int64_t(s.st_mtime);return true;};
        if(!hooks_.typed_manifest){
            if(hooks_.manifest){const auto legacy=hooks_.manifest;hooks_.typed_manifest=[legacy](const std::string& path){
                std::string text;errno=0;const bool ok=legacy(path,text);const int error=errno;
                return menu_metadata::ManifestResult{ok?ReadState::Ready:error?ReadState::IoError:ReadState::Invalid,std::move(text),ok?0:error};};}
            else hooks_.typed_manifest=[](const std::string& path){return game_names::read_manifest_typed(path);};
        }
        if(!hooks_.typed_icon){
            if(hooks_.icon){const auto legacy=hooks_.icon;hooks_.typed_icon=[legacy](const std::string& path){
                errno=0;auto pixels=legacy(path);const int error=errno;
                return menu_metadata::IconResult{pixels?ReadState::Ready:error?ReadState::IoError:ReadState::Absent,std::move(pixels),error};};}
            else hooks_.typed_icon=[](const std::string& path){return game_icons::read_typed(path);};
        }
        if(!hooks_.save)hooks_.save=[](const std::string& path,const std::string& data){return host_menu::save_record(path,data);};
    }
    ~Service(){stop();}
    Service(const Service&)=delete;
    Service& operator=(const Service&)=delete;
    // Switch opts into asynchronous snapshot hydration. The default retains
    // the synchronous startup API for existing standalone tools.
    bool start(const std::string& cache_path,bool async_cache=false) {
        std::lock_guard<std::mutex> lock(mutex_);if(running_)return false;
        if(cache_path.find('\0')!=std::string::npos)return false;
        icons_.clear();icon_recency_.clear();icon_ram_limit_=max_icons;icon_priority_.clear();icon_visible_.clear();icon_ahead_.clear();icon_inflight_.clear();icon_clock_=0;icons_changed_=visible_icons_changed_=false;
        cache_=cache_path;icon_writes_.clear();icon_write_inflight_=false;
        menu_input_active_=false;menu_scrolling_=false;menu_input_revision_=0;trim_count_=0;
        input_active_fast_.store(false,std::memory_order_relaxed);scrolling_fast_.store(false,std::memory_order_relaxed);
        last_activity_=Clock::now();icon_quiet_until_=Clock::now()+std::chrono::milliseconds(limits_.icon_quiet_ms);icon_next_write_=Clock::now();
        icon_disk_enabled_=limits_.persistent_icons&&!cache_path.empty();icon_disk_read_allowed_=true;icon_clear_pending_=icon_clear_failed_=false;prefer_icon_write_=true;
        const auto slash=cache_path.find_last_of("/\\");const std::string parent=slash==std::string::npos?".":cache_path.substr(0,slash);
        icon_store_.configure(icon_disk_enabled_?parent:std::string(),limits_.icon_disk);icon_disk_stats_={};
        startup_icons_.clear();recent_icons_.clear();startup_pins_.clear();recent_dirty_=false;
        entries_.clear();order_.clear();overflow_paths_.clear();priority_.clear();results_.clear();queued_.clear();cursor_=dirty_=0;revision_=0;
        hash_priority_.clear();hash_seen_.clear();hash_results_.clear();
        rescan_icon_writes_=false;icon_write_cursor_.clear();
        catalog_initialized_=false;startup_cache_cancelled_=false;
        startup_cache_pending_=async_cache&&!cache_.empty();
        if(!async_cache&&!cache_.empty()){
            StartupCache parsed;
            if(load_file(cache_,parsed)||load_file(cache_+".previous",parsed))publish_startup_cache(parsed);
        }
          // puff.c lazily builds mutable fixed-code tables. Initialize them on
          // the owner before metadata and game decoders can run concurrently.
          if(!j2me_image::initialize_puff())return false;
        enabled_=stopping_=save_failed_=false;last_save_=Clock::now();
#ifdef __SWITCH__
        // Core 2, priority 0x2C: below the render owner (0x2d, core 1). R8
        // pinned this worker at 0x30 on core 1, so after continuous paging
        // JAR/PNG/persist work preempted presents (completed 3–10/s).
        Result rc=threadCreate(&worker_,&Service::entry,this,nullptr,0x20000,0x2C,2);
        if(R_FAILED(rc)){startup_cache_pending_=false;return false;}
        rc=threadStart(&worker_);if(R_FAILED(rc)){threadClose(&worker_);startup_cache_pending_=false;return false;}
#else
        if(pthread_create(&worker_,nullptr,&Service::entry,this)!=0){startup_cache_pending_=false;return false;}
#endif
        running_=true;return true;
    }
    // All menu-time calls below perform memory work only.
    void reset(const std::vector<std::string>& paths,bool page_icons_only=false) {
        IconMap retired;
        std::lock_guard<std::mutex> lock(mutex_);
        catalog_initialized_=true;++generation_;EntryMap next_entries;order_.clear();
        overflow_paths_.clear();page_icons_only_=page_icons_only;
        hash_priority_.clear();hash_seen_.clear();hash_results_.clear();
        if(paths.size()>limits_.records)overflow_paths_.reserve(paths.size()-limits_.records);
        order_.reserve(std::min(paths.size(),limits_.records));
        for(const auto& path:paths){
            if(!path_ok(path))continue;
            if(next_entries.size()>=limits_.records){
                if(!next_entries.count(path))overflow_paths_.insert(path);
                continue;
            }
            // Reuse the existing map node and its strings. Directory order
            // normally matches the snapshot; filtered/unsorted callers also work.
            auto old=entries_.begin();
            if(old!=entries_.end()&&old->first!=path)old=entries_.find(path);
            auto row=next_entries.end();
            if(old!=entries_.end())row=next_entries.insert(next_entries.end(),entries_.extract(old));
            else {
                const auto before=next_entries.size();
                row=next_entries.try_emplace(next_entries.end(),path);
                if(before==next_entries.size())continue;
                row->second.record.path=path;
            }
            auto& e=row->second;e.pending=true;e.verified_epoch=e.failure_epoch=0;e.icon_state=ReadState::Pending;e.icon_error=0;
            order_.push_back(path);
        }
        for(const auto& e:entries_)if(e.second.known){++dirty_;++revision_;}
        entries_.swap(next_entries);
        startup_pins_.clear();
        const auto stale=[&](const RecentIcon& row){
            return !page_icons_only_||(!entries_.count(row.title.path)&&!overflow_paths_.count(row.title.path));
        };
        startup_icons_.erase(std::remove_if(startup_icons_.begin(),startup_icons_.end(),stale),startup_icons_.end());
        const auto keep=std::remove_if(recent_icons_.begin(),recent_icons_.end(),stale);
        if(keep!=recent_icons_.end()){recent_icons_.erase(keep,recent_icons_.end());recent_dirty_=true;++revision_;}
        for(auto i=icons_.begin();i!=icons_.end();)if(!entries_.count(i->first))retire_icon(i++,retired);else ++i;
        icon_priority_.clear();icon_visible_.clear();icon_ahead_.clear();icon_writes_.clear();icons_changed_=visible_icons_changed_=true;
        rescan_icon_writes_=false;icon_write_cursor_.clear();
        cursor_=0;icon_fill_cursor_=0;priority_.clear();results_.clear();queued_.clear();wake_.notify_one();
    }
    // Delete one launcher entry without invalidating every surviving icon.
    // In-flight reads publish only if entries_ still contains their path;
    // a later full reset/re-add also advances generation_ as before.
    void erase(const std::string& path) {
        IconMap retired;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // An erase before the first catalog exists is unusual (a tools
            // caller), but must never resurrect from a still pending load.
            if(!catalog_initialized_&&startup_cache_pending_)startup_cache_cancelled_=true;
            overflow_paths_.erase(path);
            const auto restored=recent_position(startup_icons_,path);
            if(restored!=startup_icons_.end())startup_icons_.erase(restored);
            const auto recent=recent_position(recent_icons_,path);
            if(recent!=recent_icons_.end()){recent_icons_.erase(recent);recent_dirty_=true;++revision_;}
            if(!entries_.erase(path))return;
            ++dirty_;++revision_;
            retire_icon(path,retired);mark_icon_changed(path);
            const auto at=std::find(order_.begin(),order_.end(),path);
            if(at!=order_.end()){
                const size_t index=size_t(at-order_.begin());
                if(cursor_>index)--cursor_;
                if(icon_fill_cursor_>index)--icon_fill_cursor_;
                order_.erase(at);
            }
            const auto drop=[&](auto& paths){paths.erase(std::remove(paths.begin(),paths.end(),path),paths.end());};
            drop(priority_);drop(results_);drop(icon_priority_);drop(icon_visible_);drop(icon_ahead_);drop(icon_writes_);
            queued_.erase(path);wake_.notify_one();
        }
    }
    // In production true is menu/prewarm/keyboard return. An ordinary pause
    // (focus or keyboard) must not evict the expanded menu cache.
    void enable(bool enabled) {std::lock_guard<std::mutex> lock(mutex_);if(enabled)icon_ram_limit_=max_icons;if(enabled_==enabled)return;
        if(enabled&&limits_.interactive_icon_writes)icon_quiet_until_=Clock::now()+std::chrono::milliseconds(limits_.icon_quiet_ms);
        enabled_=enabled;wake_.notify_one();}
    // Real input sampling, not a redraw or prioritize signal. Repeated false
    // samples do not postpone the deadline; held input parks until release.
    void note_menu_input(bool active) {
        if(!active&&!input_active_fast_.load(std::memory_order_relaxed))return;
        std::lock_guard<std::mutex> lock(mutex_);
        const bool changed=active!=menu_input_active_;
        if(active||changed)last_activity_=Clock::now();
        menu_input_active_=active;
        input_active_fast_.store(active,std::memory_order_relaxed);
        if(limits_.interactive_icon_writes&&(active||changed)){
            ++menu_input_revision_;icon_quiet_until_=Clock::now()+std::chrono::milliseconds(limits_.icon_quiet_ms);
        }
        if(changed)wake_.notify_one();
    }
    // Name-cycle scrolling is not button input, but the screen is still on
    // the 16 ms present path. R9 only deferred persist on held keys, so a
    // growing title-cache write ran mid-scroll and stalled nwindowDequeueBuffer.
    void note_menu_scroll(bool scrolling) {
        if(!scrolling&&!scrolling_fast_.load(std::memory_order_relaxed))return;
        std::lock_guard<std::mutex> lock(mutex_);
        const bool changed=scrolling!=menu_scrolling_;
        menu_scrolling_=scrolling;
        scrolling_fast_.store(scrolling,std::memory_order_relaxed);
        if(scrolling||changed){
            last_activity_=Clock::now();
            icon_quiet_until_=Clock::now()+std::chrono::milliseconds(std::max(1u,limits_.icon_quiet_ms));
        }
        if(changed)wake_.notify_one();
    }
    bool io_allowed()const {std::lock_guard<std::mutex> lock(mutex_);return io_allowed_locked();}
    size_t trim_count()const {std::lock_guard<std::mutex> lock(mutex_);return trim_count_;}
    IconTrimReport suspend_for_game() {
        IconMap retired;IconTrimReport report;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            enabled_=false;icon_ram_limit_=64;report.before=icons_.size();
            trim_icons_locked(icon_ram_limit_,retired,true,&report);report.after=icons_.size();
            // Queue identifiers may now reference a retired icon. The existing
            // worker skips them; no pixels are retained or claimed durable.
            wake_.notify_one();
        }
        return report; // retired destructs outside mutex_, before caller resumes.
    }
    IconRamState icon_ram_state()const {
        std::lock_guard<std::mutex> lock(mutex_);size_t unpersisted=0;
        for(const auto& icon:icons_)unpersisted+=!icon.second.persisted;
        return {icon_ram_limit_,icons_.size(),unpersisted,icon_writes_.size()+size_t(icon_write_inflight_)};
    }
    // Replace obsolete requests on every navigation. Current rows precede
    // one predicted page; only the visible page is pinned or dirties the UI.
    void prioritize(const std::vector<std::string>& paths,const std::vector<std::string>& ahead={}) {
        IconMap retired;
        std::lock_guard<std::mutex> lock(mutex_);priority_.clear();
        icon_priority_.clear();
        std::vector<std::string> previous;
        if(!overflow_paths_.empty()){
            previous=icon_visible_;previous.insert(previous.end(),icon_ahead_.begin(),icon_ahead_.end());
        }
        icon_visible_.clear();icon_ahead_.clear();
        const auto add_page=[&](const std::vector<std::string>& page,std::vector<std::string>& accepted){
          for(const auto& p:page){
            if(accepted.size()>=max_visible_icons)break;
            if(requested_icon(p))continue;
            auto entry=entries_.find(p);
            if(entry==entries_.end()){
                if(!overflow_paths_.count(p))continue;
                entry=entries_.try_emplace(p).first;entry->second.record.path=p;entry->second.pending=true;
            }
            accepted.push_back(p);auto i=icons_.find(p);
            const bool ram_ready=icon_matches(p,entry->second);
            const bool resolved=icon_resolved_locked(p,entry->second);
            if(i!=icons_.end()){
                touch_icon(i);
                // A dropped queue identifier must not strand a valid RAM icon
                // forever. Retrying a completed failure still requires a new
                // epoch/source incarnation; this is bounded visible demand only.
                if(generation_&&!i->second.persisted&&i->second.write_attempt_epoch!=generation_&&
                   ram_ready)queue_icon_write(p);
            }
            // A RAM hit is unavailable until this epoch verifies its file stamp.
            if(!resolved&&entry->second.failure_epoch!=generation_&&
                (p!=icon_inflight_||icon_inflight_generation_!=generation_))icon_priority_.push_back(p);
          }
        };
        add_page(paths,icon_visible_);
        if(page_icons_only_)add_page(ahead,icon_ahead_);
        for(const auto& path:previous)if(overflow_paths_.count(path)&&!requested_icon(path)){
            entries_.erase(path);retire_icon(path,retired);
            queued_.erase(path);
            results_.erase(std::remove(results_.begin(),results_.end(),path),results_.end());
            icon_writes_.erase(std::remove(icon_writes_.begin(),icon_writes_.end(),path),icon_writes_.end());
        }
        if(page_icons_only_&&startup_pins_.empty())startup_pins_=icon_visible_;
        for(const auto& p:paths){if(priority_.size()>=128)break;auto it=entries_.find(p);if(it!=entries_.end()&&it->second.pending&&std::find(priority_.begin(),priority_.end(),p)==priority_.end())priority_.push_back(p);}wake_.notify_one();
    }
    // All accesses are bounded memory-only. Shared ownership keeps an evicted
    // immutable thumbnail alive until a renderer finishes with it.
    // Install preloaded icons (from menu-pack). Sets record identity and
    // verified_epoch so find_icon succeeds without a JAR stat. RAM only.
    size_t install_icons(const std::vector<std::pair<menu_metadata::FileIdentity,game_icons::Ptr>>& items) {
        IconMap retired; // Retired pixels must be released after mutex_.
        std::lock_guard<std::mutex> lock(mutex_);
        size_t n=0;
        for(const auto& item:items){
            const auto& id=item.first;const auto& pixels=item.second;
            if(!path_ok(id.path)||!pixels||!entries_.count(id.path))continue;
            auto& entry=entries_[id.path];
            if(entry.known&&(entry.record.size!=id.size||entry.record.mtime!=id.mtime)){
                entry.known=entry.classified=false;entry.title_state=ReadState::Pending;entry.pending=true;
            }
            entry.record.path=id.path;entry.record.size=id.size;entry.record.mtime=id.mtime;
            entry.verified_epoch=generation_;entry.icon_state=menu_metadata::ReadState::Ready;entry.icon_error=0;
            replace_icon(id.path,{pixels,0,id,menu_metadata::ReadState::Ready,true});
            ++n;
        }
        if(icons_.size()>icon_ram_limit_)trim_icons_locked(icon_ram_limit_,retired,true);
        return n;
    }
    std::vector<std::pair<menu_metadata::FileIdentity,game_icons::Ptr>> export_icons()const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::pair<menu_metadata::FileIdentity,game_icons::Ptr>> out;
        out.reserve(icons_.size());
        for(const auto& kv:icons_){
            const auto e=entries_.find(kv.first);
            if(e==entries_.end()||!icon_matches(kv.first,e->second))continue;
            if(!kv.second.pixels)continue;
            out.push_back({kv.second.identity,kv.second.pixels});
        }
        return out;
    }
    std::vector<menu_metadata::FileIdentity> export_absents()const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<menu_metadata::FileIdentity> out;
        for(const auto& kv:entries_){
            const auto& e=kv.second;
            if(e.icon_state!=ReadState::Absent)continue;
            if(!e.known&&e.verified_epoch!=generation_)continue;
            out.push_back(identity(e.record));
        }
        for(const auto& kv:icons_){
            if(kv.second.state!=ReadState::Absent)continue;
            const auto entry=entries_.find(kv.first);
            if(entry==entries_.end()||entry->second.icon_state!=ReadState::Absent||
               (!entry->second.known&&entry->second.verified_epoch!=generation_))
                out.push_back(kv.second.identity);
        }
        return out;
    }
    size_t install_absents(const std::vector<menu_metadata::FileIdentity>& items) {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t n=0;
        for(const auto& id:items){
            if(!path_ok(id.path)||!entries_.count(id.path))continue;
            auto& entry=entries_[id.path];
            if(entry.known&&(entry.record.size!=id.size||entry.record.mtime!=id.mtime)){
                entry.known=entry.classified=false;entry.title_state=ReadState::Pending;entry.pending=true;
            }
            entry.record.path=id.path;entry.record.size=id.size;entry.record.mtime=id.mtime;
            entry.verified_epoch=generation_;entry.icon_state=ReadState::Absent;entry.icon_error=0;
            ++n;
        }
        return n;
    }
    struct PageRowSnapshot {
        bool known=false;
        bool icon_ready=false;
        Record record;
        game_icons::Ptr icon;
    };
    // Single-lock visible-page snapshot: replaces up to 20 per-row find()/find_icon()
    // lock acquisitions during menu refresh & compose.
    void snapshot_visible_page(const std::vector<std::string>& paths,size_t first,size_t count,
                               std::vector<PageRowSnapshot>& out) {
        out.clear();
        if(first>=paths.size()||!count)return;
        const size_t end=first+std::min(count,paths.size()-first);
        out.resize(end-first);
        std::lock_guard<std::mutex> lock(mutex_);
        for(size_t idx=first;idx<end;++idx){
            auto& dst=out[idx-first];
            const auto& path=paths[idx];
            const auto entry=entries_.find(path);
            if(entry==entries_.end())continue;
            if(entry->second.known){dst.known=true;dst.record=entry->second.record;}
            const auto icon=icons_.find(path);
            if(icon!=icons_.end()&&icon_matches(path,entry->second)){
                touch_icon(icon);
                dst.icon_ready=true;
                dst.icon=icon->second.pixels;
            }
        }
    }
    bool startup_cache_ready()const {
        std::lock_guard<std::mutex> lock(mutex_);return !startup_cache_pending_;
    }
    uint64_t known_title_version()const {return known_title_ver_.load(std::memory_order_acquire);}
    // Single-lock bulk read of already-known titles for full-catalog search/name sort.
    template<class Fn> void for_each_known_title(Fn&& fn) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for(const auto& kv:entries_){
            if(kv.second.known)fn(kv.first,kv.second.record.name);
        }
    }
    game_icons::Ptr find_icon(const std::string& path) {
        std::lock_guard<std::mutex> lock(mutex_);auto i=icons_.find(path);
        auto entry=entries_.find(path);if(i==icons_.end()||entry==entries_.end()||!icon_matches(path,entry->second))return {};touch_icon(i);return i->second.pixels;
    }
    bool icon_known(const std::string& path)const {std::lock_guard<std::mutex> lock(mutex_);auto entry=entries_.find(path);return entry!=entries_.end()&&icon_matches(path,entry->second);}
    size_t icon_count()const {std::lock_guard<std::mutex> lock(mutex_);return icons_.size();}
    bool poll_icons(bool* visible_changed=nullptr){
        std::lock_guard<std::mutex> lock(mutex_);const bool changed=icons_changed_;
        if(visible_changed)*visible_changed=visible_icons_changed_;
        icons_changed_=visible_icons_changed_=false;return changed;
    }
    bool contains(const std::string& path)const {
        std::lock_guard<std::mutex> lock(mutex_);return entries_.find(path)!=entries_.end()||overflow_paths_.count(path);
    }
#if J2ME_MENU_DIAGNOSTICS
    // Diagnostic observation shares the existing title find lock; no extra
    // per-row lock or JAR I/O is added to the caller's polling loop.
    bool find_with_icon_status(const std::string& path,Record& record,bool& icon_ready)const {
        std::lock_guard<std::mutex> lock(mutex_);auto entry=entries_.find(path);icon_ready=entry!=entries_.end()&&icon_matches(path,entry->second);
        auto it=entries_.find(path);if(it==entries_.end()||!it->second.known)return false;record=it->second.record;return true;
    }
#endif
    // Reports a successful prior cache commit/load for the current RAM identity;
    // later eviction or external tampering can still make a future load miss.
    bool icon_persisted(const std::string& path,uint64_t epoch)const {
        std::lock_guard<std::mutex> lock(mutex_);auto item=entries_.find(path);const auto icon=icons_.find(path);
        return epoch==generation_&&item!=entries_.end()&&icon!=icons_.end()&&icon_matches(path,item->second)&&icon->second.persisted;
    }
    IconCacheState icon_cache_state()const {
        std::lock_guard<std::mutex> lock(mutex_);return {icon_disk_enabled_,icon_clear_pending_,icon_clear_failed_,save_failed_,icon_writes_.size()+size_t(icon_write_inflight_),icon_disk_stats_};
    }
    // Memory-only explicit invalidation mechanism; a later UI node owns the menu
    // action. It never mutates a source JAR or waits for disk deletion.
    uint64_t force_refresh() {
        std::lock_guard<std::mutex> lock(mutex_);startup_cache_cancelled_=true;++generation_;++dirty_;++revision_;
        startup_icons_.clear();recent_icons_.clear();recent_dirty_=true;
        for(const auto& path:icon_visible_)if(overflow_paths_.count(path))entries_.erase(path);
        for(const auto& path:icon_ahead_)if(overflow_paths_.count(path))entries_.erase(path);
        for(auto& item:entries_){auto& e=item.second;e.pending=true;e.classified=false;e.title_state=e.icon_state=ReadState::Pending;e.verified_epoch=e.failure_epoch=0;e.icon_error=0;}
        icons_.clear();icon_recency_.clear();icon_priority_.clear();icon_visible_.clear();icon_ahead_.clear();icon_writes_.clear();priority_.clear();results_.clear();queued_.clear();cursor_=icon_fill_cursor_=0;icons_changed_=visible_icons_changed_=true;
        rescan_icon_writes_=false;icon_write_cursor_.clear();
        icon_clear_pending_=icon_disk_enabled_;icon_clear_failed_=false;icon_disk_read_allowed_=false;wake_.notify_one();return generation_;
    }
    uint64_t epoch()const {std::lock_guard<std::mutex> lock(mutex_);return generation_;}
    bool verified(const std::string& path,uint64_t epoch,uint8_t assets,VerifiedMetadata& out)const {
        std::lock_guard<std::mutex> lock(mutex_);out={};out.catalog_epoch=epoch;
        if(!path_ok(path))return false;out.identity.path=path;
        if(!assets||(assets&~uint8_t(menu_metadata::Title|menu_metadata::Icon)))return false;
        if(epoch!=generation_){out.title_state=ReadState::Cancelled;out.icon.state=ReadState::Cancelled;return false;}
        const auto entry=entries_.find(path);if(entry==entries_.end())return false;
        const auto& current=entry->second;out.identity=identity(current.record);out.title=current.record;
        if(current.verified_epoch!=epoch){
            // Historical cached names remain available through find(), but are
            // never exposed here as Ready before this epoch checks identity.
            if(current.failure_epoch==epoch||current.title_state==ReadState::Changed){out.title_state=current.title_state;out.icon={current.icon_state,{},current.icon_error};}
            return false;
        }
        out.title_state=current.title_state;out.icon={current.icon_state,{},current.icon_error};const auto icon=icons_.find(path);
        if(icon!=icons_.end()&&icon_matches(path,current))out.icon={icon->second.state,icon->second.pixels,0};
        else if(menu_metadata::terminal(out.icon.state))out.icon={ReadState::Pending,{},0}; // evicted is not Ready/Absent.
        if((assets&menu_metadata::Title)&&!menu_metadata::terminal(out.title_state))return false;
        if((assets&menu_metadata::Icon)&&!icon_matches(path,current))return false;return true;
    }
    bool find(const std::string& path,Record& record)const {
        std::lock_guard<std::mutex> lock(mutex_);auto it=entries_.find(path);if(it==entries_.end()||!it->second.known)return false;record=it->second.record;return true;
    }
    // A nonempty batch is a menu refresh signal: overflow coalesces notifications,
    // while find() retains every current record (including a negative name).
    std::vector<Record> poll(size_t limit=8) {
        std::lock_guard<std::mutex> lock(mutex_);std::vector<Record> out;limit=std::min(limit,limits_.results);
        while(!results_.empty()&&out.size()<limit){std::string path=std::move(results_.front());results_.pop_front();queued_.erase(path);auto it=entries_.find(path);if(it!=entries_.end()&&it->second.known)out.push_back(it->second.record);}return out;
    }
    void request_hashes(const std::vector<std::string>& paths) {
        if(paths.empty())return;
        std::lock_guard<std::mutex> lock(mutex_);
        bool added=false;
        for(auto it=paths.rbegin();it!=paths.rend();++it){
            if(!path_ok(*it)||hash_seen_.count(*it))continue;
            hash_seen_.insert(*it);
            hash_priority_.push_front(*it);
            if(hash_priority_.size()>64)hash_priority_.pop_back();
            added=true;
        }
        if(added)wake_.notify_one();
    }
    void clear_hash_seen() {
        std::lock_guard<std::mutex> lock(mutex_);
        hash_priority_.clear();hash_seen_.clear();
    }
    std::vector<HashRecord> poll_hashes(size_t limit=8) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<HashRecord> out;
        while(!hash_results_.empty()&&out.size()<limit){
            out.push_back(std::move(hash_results_.front()));
            hash_results_.pop_front();
        }
        return out;
    }
    // Shutdown waits for one in-flight I/O and one batched save, never all JARs.
    void stop() {
        {std::lock_guard<std::mutex> lock(mutex_);if(!running_)return;enabled_=false;stopping_=true;wake_.notify_one();}
#ifdef __SWITCH__
        threadWaitForExit(&worker_);threadClose(&worker_);
#else
        pthread_join(worker_,nullptr);
#endif
        std::lock_guard<std::mutex> lock(mutex_);running_=false;icon_writes_.clear();icon_write_inflight_=false;
    }
};
}
