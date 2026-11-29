// P8.7 (0.2.77-p8.11-r2): async durable log. Main thread only enqueues; a low-priority writer
// thread (not core 0, not gated by p7) writes to the card. No per-line flush; batch/~1s.
// Finite queues can lose data: fault lines have priority and every loss is counted.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include "menu_io.h"
namespace j2melog {
static std::string g_path;
static std::atomic<uint64_t> g_bytes{0},g_failures{0};
static std::atomic<bool> g_io_uncertain{false};
static std::atomic<uint64_t> g_key_drops{0},g_hf_drops{0},g_fault_drops{0};
// Optional observer runs on the writer, outside g_mu. It may read only its
// own immutable/atomic diagnostic state; it must never inspect the VM.
static void (*g_tick)()=nullptr;
static uint64_t g_shed=0,g_shed_reported=0,g_fault_at=0;
static constexpr uint64_t kSoftBudget=24ull<<20;
static bool key(const std::string& m){
    static const char* const k[]={"BOOT","==== BOOT","LAUNCH","JAR ","SPEED ","P1END","P1STAT","P1FRAME","P1LASTEND","P7COUNT","P7GC_STATS","P7PRESENT",
        "P7AUDIO_STATS","P7WORKER","P8CAUGHT","P8ENABLE","P8FRAME","P86GFX","P86WAKE","LIFECYCLE","SHEET","EX ","JAVA ","exit","LOG","RENDER","SAVE","LOAD","J2S","CITYEND","P1EVENT schema=1","LOGCOST","LOGRECOVER","LOGASYNC","LOGDROP","DIAG","P1CAUGHT","THREAD ","GCWARN","INPUTDROP","FIELDRESOLVE","CALLBACK_FAULT"};
    for(const char* p:k)if(m.rfind(p,0)==0){
        if(p[0]=='P'&&p[1]=='1'&&p[2]=='E'&&p[3]=='V')return m.find(" launch begin ")!=std::string::npos||m.find(" worker finish ")!=std::string::npos||m.find(" first_live_to_zero")!=std::string::npos;
        return true;}
    return false;
}
// Main-thread time spent inside log_line (format + enqueue, or sync write when J2ME_LOG_SYNC=1).
static std::atomic<uint64_t> g_main_us{0};
static uint64_t main_us_snapshot(){return g_main_us.load(std::memory_order_relaxed);}

struct Item{std::string line; bool key;uint64_t seq;bool fault=false;};
static bool fault_line(const std::string& line){
    size_t at=0;if(!line.empty()&&line[0]=='['){at=line.find("] ");if(at==std::string::npos)return false;at+=2;}
    for(const char* p:{"DIAGFAULT ","DIAGBEGIN ","DIAGCTX ","DIAGSTACK ","DIAGHISTORY ","DIAGEND "})
        if(line.compare(at,std::strlen(p),p)==0)return true;
    return false;
}
static constexpr size_t kQueueCap=1024;
static std::mutex g_mu;
static std::condition_variable g_cv,g_drained;
static std::deque<Item> g_q;
static std::atomic<uint64_t> g_drops{0};
static uint64_t g_drops_reported=0;
static bool g_stop=false,g_started=false,g_sync=false;
static std::atomic<bool> g_hold_disk{false};
// Protected by g_mu. "Processed" does not assert successful writes. Failed
// flushes still complete requests (so shutdown cannot spin), but drain fails.
static uint64_t g_enqueued=0,g_processed=0,g_flush_request=0,g_flush_target=0,g_flush_ack=0;
#ifdef __SWITCH__
static Thread g_thr{};
static bool g_thr_ok=false;
#else
static std::thread g_thr;
#endif

static bool write_raw(const std::string& line,bool flush){
    auto& o=VMS_PLAT(g_log);
    if(!o.is_open()&&g_path.empty())return false;
    if(o){ o<<line<<"\n"; if(flush)o.flush(); menu_io::note(menu_io::Source::Log,'w',line.size()+1); }
    if(g_fault_at&&g_bytes>=g_fault_at){g_fault_at=0;o.setstate(std::ios::badbit);}
    if(o){ g_bytes+=line.size()+1; return true; }
    const int e=errno; ++g_failures;g_io_uncertain.store(true,std::memory_order_relaxed);
    o.clear(); if(o.is_open())o.close();
    if(g_path.empty())return false;
    o.open(g_path,std::ios::out|std::ios::app);
    if(!o)return false;
    o<<"LOGRECOVER failures="<<g_failures<<" errno="<<e<<" bytes="<<g_bytes<<"\n"<<line<<"\n"; o.flush();
    if(!o)return false;
    g_bytes+=line.size()+1; return true;
}

static bool flush_raw(){
    auto& stream=VMS_PLAT(g_log);
    if(stream.is_open()){stream.flush();if(stream){menu_io::note(menu_io::Source::Log,'w',0);return true;}}
    ++g_failures;g_io_uncertain.store(true,std::memory_order_relaxed);return false;
}
static bool enabled(){return !g_path.empty()||((!g_started||g_sync)&&VMS_PLAT(g_log).is_open());}
static bool sync_requested(){
#ifdef __SWITCH__
    return false;
#else
    const char* s=std::getenv("J2ME_LOG_SYNC");return s&&std::strcmp(s,"1")==0;
#endif
}
static void writer_body(){
    std::vector<Item> batch; batch.reserve(64);
    auto last_flush=std::chrono::steady_clock::now();
    for(;;){
        bool stopping=false;
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv.wait_for(lk,std::chrono::milliseconds(200),[]{return g_stop||(!g_hold_disk.load(std::memory_order_relaxed)&&(!g_q.empty()||g_flush_request>g_flush_ack));});
            stopping=g_stop;
            // Browse hold: keep lines in memory (queue), flush when idle or stopping.
            if(!stopping&&g_hold_disk.load(std::memory_order_relaxed))continue;
            while(!g_q.empty()&&batch.size()<64){ batch.push_back(std::move(g_q.front())); g_q.pop_front(); }
        }
        bool has_key=false;
        for(auto& it:batch){ if(it.key)has_key=true; write_raw(it.line,false); }
        uint64_t acknowledge=0;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if(!batch.empty())g_processed=batch.back().seq;
            if(g_processed>=g_flush_target)acknowledge=g_flush_request;
        }
        auto now=std::chrono::steady_clock::now();
        bool requested=false;
        {std::lock_guard<std::mutex> lk(g_mu);requested=acknowledge>g_flush_ack;}
        if(has_key||requested||stopping||now-last_flush>=std::chrono::seconds(1)||batch.size()>=32){
            flush_raw(); // Never hold the queue mutex during SD I/O.
            last_flush=now;
            std::lock_guard<std::mutex> lk(g_mu);
            g_flush_ack=std::max(g_flush_ack,acknowledge);g_drained.notify_all();
        }
        batch.clear();
        if(g_tick)g_tick();
        {
            std::unique_lock<std::mutex> lk(g_mu);
            if(stopping&&g_q.empty()&&g_flush_ack>=g_flush_request)return;
        }
    }
}

#ifdef __SWITCH__
static void writer_entry(void*){ writer_body(); }
#endif

static void register_atexit();
static void start_writer(){
    if(g_started)return;
    g_started=true;register_atexit();g_sync=sync_requested();
    {std::lock_guard<std::mutex> lk(g_mu);g_stop=false;g_enqueued=g_processed=g_flush_request=g_flush_target=g_flush_ack=0;}
#ifdef __SWITCH__
    g_sync=false; // Switch always async; sync path is a desktop A/B hook only
    // Core 2, priority below the game/p7 workers (0x2C). Not core 0.
    Result rc=threadCreate(&g_thr,&writer_entry,nullptr,nullptr,0x8000,0x30,2);
    if(R_SUCCEEDED(rc)){ rc=threadStart(&g_thr); if(R_SUCCEEDED(rc)) g_thr_ok=true; else threadClose(&g_thr); }
    if(!g_thr_ok){ g_sync=true; g_started=true; } // fall back to sync if threadCreate fails
#else
    if(!g_sync) g_thr=std::thread(&writer_body);
#endif
}

static void hold_disk(bool hold){
    g_hold_disk.store(hold,std::memory_order_relaxed);
    if(!hold)g_cv.notify_one();
}
static bool disk_held(){return g_hold_disk.load(std::memory_order_relaxed);}
static size_t queued(){std::lock_guard<std::mutex> lk(g_mu);return g_q.size();}

static void enqueue(std::string line,bool is_key){
    if(g_sync||!g_started){ write_raw(line,is_key); return; }
    const bool is_fault=fault_line(line);
    std::unique_lock<std::mutex> lk(g_mu);
    auto count_drop=[](const Item& item){++g_drops;if(item.key)++g_key_drops;else ++g_hf_drops;if(item.fault)++g_fault_drops;};
    auto drop_one_hf=[&]()->bool{
        for(auto it=g_q.begin();it!=g_q.end();++it)if(!it->key&&!it->fault){count_drop(*it);g_q.erase(it);return true;}
        return false;
    };
    const size_t cap=g_hold_disk.load(std::memory_order_relaxed)?size_t(16384):kQueueCap;
    while(g_q.size()>=cap){
        if(is_key){ if(!drop_one_hf()) break; }
        else { if(!drop_one_hf()){count_drop(Item{line,false,0,false});return;} }
    }
    if(g_q.size()>=cap){ // queue is all keys
        if(!is_key){count_drop(Item{line,false,0,false});return;}
        auto victim=std::find_if(g_q.begin(),g_q.end(),[](const Item& item){return !item.fault;});
        if(victim==g_q.end()){
            if(!is_fault){count_drop(Item{line,is_key,0,false});return;}
            victim=g_q.begin(); // Fault-only overflow is explicit, never silent.
        }
        count_drop(*victim);g_q.erase(victim);
    }
    g_q.push_back(Item{std::move(line),is_key,++g_enqueued,is_fault});
    lk.unlock(); g_cv.notify_one();
}

static void request_flush(){
    if(g_sync||!g_started){flush_raw();return;}
    { std::lock_guard<std::mutex> lk(g_mu); ++g_flush_request; g_flush_target=g_enqueued; }
    g_cv.notify_one();
}
static bool drain(std::chrono::milliseconds timeout=std::chrono::milliseconds(2000)){
    if(g_sync||!g_started){const bool ok=flush_raw();return ok&&!g_io_uncertain.load()&&!g_key_drops.load();}
    std::unique_lock<std::mutex> lk(g_mu);
    const uint64_t request=++g_flush_request;g_flush_target=g_enqueued;g_cv.notify_one();
    const bool completed=g_drained.wait_for(lk,timeout,[&]{return g_flush_ack>=request;});
    return completed&&!g_io_uncertain.load(std::memory_order_relaxed)&&!g_key_drops.load(std::memory_order_relaxed);
}

static void shutdown(){
    if(!g_started)return;
    if(g_sync){flush_raw();g_started=false;g_stop=false;return;}
    {
        std::unique_lock<std::mutex> lk(g_mu);
        g_hold_disk.store(false,std::memory_order_relaxed);
        g_stop=true; g_cv.notify_one();
    }
#ifdef __SWITCH__
    if(g_thr_ok){ threadWaitForExit(&g_thr); threadClose(&g_thr); g_thr_ok=false; }
#else
    if(g_thr.joinable()) g_thr.join();
#endif
    g_started=false; g_stop=false;
    // The writer flushed its final batch before exiting; only now may the
    // lifecycle owner close or reopen the stream.
}
static void atexit_shutdown(){ shutdown(); }
static void register_atexit(){ static bool reg=false; if(!reg){reg=true; std::atexit(&atexit_shutdown);} }
} // namespace j2melog
