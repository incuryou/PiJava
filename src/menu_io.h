#pragma once
#include <array>
#include <cstdint>
#include <mutex>
#include <string>

// Menu-path SD I/O accounting. MENU_IO every 5 s; MENU_ACQUIRE appends whether
// any SD I/O happened in the last 500 ms and from which source. The R10 log
// had 31/32 swapchain stalls with DISPLAY in the previous three lines — this
// makes that correlation explicit in the next hardware log.
namespace menu_io {
enum class Source : uint8_t {
    None=0, Pack, IconJar, Sidecar, SpeedKey, Persist, Log, TitleCache, TitleStat, Scan, Other
};
constexpr int kSourceCount = 11;
constexpr int64_t recent_ms = 500;

inline const char* name(Source s) {
    switch (s) {
    case Source::Pack: return "pack";
    case Source::IconJar: return "icon_jar";
    case Source::Sidecar: return "sidecar";
    case Source::SpeedKey: return "speed_key";
    case Source::Persist: return "persist";
    case Source::Log: return "log";
    case Source::TitleCache: return "title_cache";
    case Source::TitleStat: return "title_stat";
    case Source::Scan: return "scan";
    case Source::Other: return "other";
    default: return "-";
    }
}

struct Totals {
    uint64_t opens=0, reads=0, writes=0, stats=0, read_bytes=0, write_bytes=0;
    std::array<uint64_t, kSourceCount> source_ops{};
    std::array<uint64_t, kSourceCount> source_bytes{};
};

struct Last {
    int64_t ms = -1;
    Source source = Source::None;
    char op = 0;
    uint64_t bytes = 0;
};

struct Window {
    Totals totals;
    Last last;
};

class Sink {
    mutable std::mutex mu_;
    Totals all_, window_;
    Last last_, window_last_;
public:
    void reset() {
        std::lock_guard<std::mutex> lock(mu_);
        all_={}; window_={}; last_={}; window_last_={};
    }
    void note(Source source, char op, uint64_t bytes=0, int64_t now_ms=-1) {
        std::lock_guard<std::mutex> lock(mu_);
        auto apply=[&](Totals& t){
            if(op=='o')++t.opens;
            else if(op=='r'){++t.reads;t.read_bytes+=bytes;}
            else if(op=='w'){++t.writes;t.write_bytes+=bytes;}
            else if(op=='s')++t.stats;
            const int i=int(source);
            if(i>0&&i<kSourceCount){++t.source_ops[size_t(i)];t.source_bytes[size_t(i)]+=bytes;}
        };
        apply(all_);apply(window_);
        last_={now_ms,source,op,bytes};
        window_last_=last_;
    }
    Last last()const{std::lock_guard<std::mutex> lock(mu_);return last_;}
    Totals all()const{std::lock_guard<std::mutex> lock(mu_);return all_;}
    bool recent(int64_t now_ms, int64_t window=recent_ms, Last* out=nullptr)const {
        std::lock_guard<std::mutex> lock(mu_);
        if(last_.ms<0||last_.source==Source::None)return false;
        if(now_ms<last_.ms)return false;
        if(now_ms-last_.ms>window)return false;
        if(out)*out=last_;
        return true;
    }
    Window take() {
        std::lock_guard<std::mutex> lock(mu_);
        Window w{window_,window_last_};
        window_={};window_last_={};
        return w;
    }
};

inline Sink& sink(){static Sink s;return s;}
inline void reset(){sink().reset();}
inline void note(Source source, char op, uint64_t bytes=0, int64_t now_ms=-1){
    sink().note(source,op,bytes,now_ms);
}
inline bool recent(int64_t now_ms, int64_t window=recent_ms, Last* out=nullptr){
    return sink().recent(now_ms,window,out);
}

inline std::string sources_text(const Totals& t) {
    std::string out;
    for(int i=1;i<kSourceCount;++i){
        if(!t.source_ops[size_t(i)])continue;
        if(!out.empty())out+=',';
        out+=name(Source(i));
        out+='=';
        out+=std::to_string(t.source_ops[size_t(i)]);
        out+='+';
        out+=std::to_string(t.source_bytes[size_t(i)]);
    }
    if(out.empty())out="-";
    return out;
}

inline std::string line(const Window& w) {
    const auto& t=w.totals;
    return "MENU_IO opens="+std::to_string(t.opens)+
        " reads="+std::to_string(t.reads)+
        " writes="+std::to_string(t.writes)+
        " stats="+std::to_string(t.stats)+
        " read_bytes="+std::to_string(t.read_bytes)+
        " write_bytes="+std::to_string(t.write_bytes)+
        " sources="+sources_text(t);
}

inline std::string acquire_suffix(int64_t now_ms) {
    Last last;
    if(!recent(now_ms,recent_ms,&last))
        return " io_recent=0 io_source=- io_ago_ms=-1";
    const int64_t ago=now_ms>=last.ms?now_ms-last.ms:0;
    return " io_recent=1 io_source="+std::string(name(last.source))+
        " io_ago_ms="+std::to_string(ago);
}
}
