#pragma once
// Switch host only. Owns read-only data; never touches the VM, renderer or live index.
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <mutex>
#include "menu_saved_marks.h"
#include "legacy_save_index_cache.h"

namespace menu_save_probe {
struct Digest {
    uint64_t epoch=0;
    std::string path,sha;
    speed_keys::CacheEntry stamp;
    bool canonical=false; // Hint only; the owner revalidates identity and contents.
};
struct Batch {
    uint64_t epoch=0;
    bool scanned=false,success=false;
    int64_t scan_us=0;
    size_t cache_hits=0,cache_misses=0;
    menu_saved_marks::Index index;
    Digest digest;
};
class Worker {
    std::mutex mutex_;
    std::condition_variable wake_;
    Thread thread_{};
    bool running_=false;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> input_active_{false};
    std::atomic<uint64_t> epoch_{0};
    bool scan_=false;
    std::string jar_;
    Batch result_;
    // At most one scanned result can be published before a new scan begins.
    // Retire its predecessor outside the mailbox mutex on the worker.
    menu_saved_marks::Index retired_;
    bool reclaim_=false;
    std::atomic<bool> interactive_{false};
    void retire_locked(menu_saved_marks::Index& old){
        retired_=std::move(old);reclaim_=true;wake_.notify_one();
    }
    std::string directory_;
    legacy_save_cache::Store legacy_cache_;
    menu_saved_marks::Index::OldIdentity old_;
    std::function<void(Digest&)> hash_;
    static void entry(void* self){static_cast<Worker*>(self)->run();}
    void digest(uint64_t epoch,std::string jar){
        Digest next;next.epoch=epoch;next.path=std::move(jar);
        hash_(next);
        if(api_state_envelope::fingerprint(next.sha)){
            // A keyed positive can continue without waiting for thousands of
            // unrelated legacy headers. Absence never bypasses a full index.
            const auto path=directory_+"/sha256-"+next.sha+".sav";
            using S=instant_state_file::Status;
            const auto primary=instant_state_file::status(path);
            next.canonical=primary==S::readable||
                (primary==S::missing&&instant_state_file::status(path+".previous")==S::readable);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if(!stopping_&&epoch_==epoch){result_.epoch=epoch;result_.digest=std::move(next);}
    }
    bool scan_current(uint64_t epoch){
        if(stopping_||epoch_!=epoch)return false;
        // At a file boundary, service only the latest explicit X request.
        if(!interactive_.load(std::memory_order_acquire))return true;
        std::string jar;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_||epoch_!=epoch)return false;
            jar.swap(jar_);interactive_=false;
        }
        if(!jar.empty())digest(epoch,std::move(jar));
        return !stopping_&&epoch_==epoch;
    }
    void run(){
        for(;;){
            uint64_t epoch;bool scan;std::string jar;
            menu_saved_marks::Index old;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                // P0 jar_ check runs immediately even during menu input;
                // P2 directory scan_ waits until active browsing pauses.
                wake_.wait(lock,[&]{return stopping_.load()||reclaim_||!jar_.empty()||(scan_&&!input_active_.load(std::memory_order_acquire));});
                if(stopping_)return;
                epoch=epoch_;
                if(!jar_.empty()){scan=false;jar.swap(jar_);interactive_=false;}
                else if(reclaim_){
                    old=std::move(retired_);reclaim_=false;
                    continue; // lock is released before the old index is freed
                }
                else {scan=scan_;scan_=false;}
            }
            auto current=[&]{return !stopping_.load()&&epoch_.load()==epoch;};
            if(scan){
                const auto start=std::chrono::steady_clock::now();
                legacy_cache_.begin_scan();
                menu_saved_marks::Index::OldIdentity cached_old;
                if(old_){
                    cached_old=[this](const std::string& path)->std::optional<std::string>{
                        uint64_t sz=0;int64_t mt=0;std::string sha;
                        if(legacy_cache_.lookup(path,sz,mt,sha))return sha;
                        auto parsed=old_(path);
                        if(parsed)legacy_cache_.record(path,sz,mt,*parsed);
                        return parsed;
                    };
                }
                menu_saved_marks::Index next;
                const bool ok=next.refresh(directory_,cached_old,[&]{return scan_current(epoch);});
                if(current())legacy_cache_.finish_scan(ok);
                std::lock_guard<std::mutex> lock(mutex_);
                if(current()){
                    result_.epoch=epoch;result_.scanned=true;result_.success=ok;
                    result_.scan_us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
                    result_.cache_hits=legacy_cache_.hits();
                    result_.cache_misses=legacy_cache_.misses();
                    result_.index=std::move(next);
                }
            }
            if(!jar.empty()&&current())digest(epoch,std::move(jar));
        }
    }
public:
    bool start(std::string directory,menu_saved_marks::Index::OldIdentity old,std::function<void(Digest&)> hash,
               std::string cache_path={}) {
        directory_=std::move(directory);old_=std::move(old);hash_=std::move(hash);
        legacy_cache_.set_path(std::move(cache_path));
        Result rc=threadCreate(&thread_,entry,this,nullptr,0x20000,0x32,2);
        if(R_FAILED(rc))return false;
        rc=threadStart(&thread_);
        if(R_FAILED(rc)){threadClose(&thread_);return false;}
        running_=true;return true;
    }
    void set_input_active(bool active){
        const bool prev=input_active_.exchange(active,std::memory_order_acq_rel);
        if(prev&&!active){std::lock_guard<std::mutex> lock(mutex_);if(scan_)wake_.notify_one();}
    }
    void refresh(){
        std::lock_guard<std::mutex> lock(mutex_);
        if(result_.scanned)retire_locked(result_.index);
        ++epoch_;result_={};scan_=true;jar_.clear();interactive_=false;wake_.notify_one();
    }
    void check(std::string path){
        std::lock_guard<std::mutex> lock(mutex_);
        jar_=std::move(path);interactive_=!jar_.empty();wake_.notify_one();
    }
    Batch poll(menu_saved_marks::Index* publish=nullptr){
        std::lock_guard<std::mutex> lock(mutex_);
        if(publish&&result_.scanned&&result_.success){
            retire_locked(*publish);
            *publish=std::move(result_.index);
        }
        auto ready=std::move(result_);result_={};return ready;
    }
    void stop(){
        if(!running_)return;
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;wake_.notify_one();}
        threadWaitForExit(&thread_);threadClose(&thread_);running_=false;
    }
};
}
