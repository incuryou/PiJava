#pragma once
// Opt-in menu diagnostics only. Release builds contain no counters, clocks,
// thread queries, argument evaluation, or diagnostic output from these macros.
#ifndef J2ME_MENU_DIAGNOSTICS
#define J2ME_MENU_DIAGNOSTICS 0
#endif
#if J2ME_MENU_DIAGNOSTICS
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <pthread.h>
#include <cstring>
#endif
namespace menu_diag {
enum class Lane:size_t {Unknown,Main,Metadata,Count};
enum class Kind:size_t {DiscoveryStat,StateStat,SpeedStat,SpeedHash,CacheLoad,TitleStat,TitleRead,IconRead,Preferences,Scan,Filter,Draw,Compose,HostPresent,InputGap,InputToDraw,InputToHostPresent,InputSuperseded,TitleWait,IconWait,Count};
constexpr size_t lane_count=size_t(Lane::Count),kind_count=size_t(Kind::Count),histogram_bins=32;
inline const char* name(Lane lane){static const char* const s[]={"unknown","main","metadata"};return s[size_t(lane)];}
inline const char* name(Kind kind){static const char* const s[]={"discovery_stat","state_probe","speed_stat","speed_hash","cache_load","title_stat","title_read","icon_read","preferences","scan","filter","draw_menu_prepare","compose","host_present_return","input_gap","input_to_draw_menu_prepare","input_to_host_present_return","input_superseded","title_wait_observed","icon_wait_observed"};return s[size_t(kind)];}
inline uint64_t thread_id(){
#ifdef __SWITCH__
 return uint64_t(threadGetCurHandle());
#else
 const auto id=pthread_self();uint64_t value=0;static_assert(sizeof(id)<=sizeof(value),"pthread identity too large");std::memcpy(&value,&id,sizeof(id));return value;
#endif
}
inline int64_t now_us(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline thread_local Lane current_lane=Lane::Unknown;
struct Snapshot{uint64_t calls=0,bytes=0,total_us=0,max_us=0,invalid=0,thread_id=0;bool mixed_threads=false;std::array<uint64_t,histogram_bins> histogram{};};
struct ObservationState{uint64_t input_events=0,drawn_events=0,presented_events=0,abandoned_events=0;bool input_pending=false,title_pending=false,icon_pending=false;};
class Recorder {
 struct Cell{std::atomic<uint64_t> calls{0},bytes{0},total_us{0},max_us{0},invalid{0},thread_id{0};std::atomic<bool> mixed_threads{false};std::array<std::atomic<uint64_t>,histogram_bins> histogram{};};
 std::array<Cell,kind_count*lane_count> cells_{};
 // Input and page observations have exactly one writer: the menu owner.
 int64_t last_input_sample_=0,input_at_=0,title_wait_at_=0,icon_wait_at_=0;
 uint64_t input_seq_=0,drawn_seq_=0,presented_seq_=0,page_key_=0,abandoned_events_=0;
 bool sampled_=false,page_seen_=false,title_pending_=false,icon_pending_=false;
 static size_t bin(uint64_t us){size_t b=0;while(us>1&&b+1<histogram_bins){us>>=1;++b;}return b;}
public:
 void observe(Kind kind,Lane lane,uint64_t tid,int64_t begin,int64_t end,uint64_t bytes=0){
  auto& c=cells_[size_t(kind)*lane_count+size_t(lane)];c.calls.fetch_add(1,std::memory_order_relaxed);c.bytes.fetch_add(bytes,std::memory_order_relaxed);
  uint64_t unset=0;c.thread_id.compare_exchange_strong(unset,tid,std::memory_order_relaxed);if(c.thread_id.load(std::memory_order_relaxed)!=tid)c.mixed_threads.store(true,std::memory_order_relaxed);
  if(begin<0||end<begin){c.invalid.fetch_add(1,std::memory_order_relaxed);return;}
  const uint64_t us=uint64_t(end-begin);c.total_us.fetch_add(us,std::memory_order_relaxed);auto max=c.max_us.load(std::memory_order_relaxed);while(max<us&&!c.max_us.compare_exchange_weak(max,us,std::memory_order_relaxed)){}
  c.histogram[bin(us)].fetch_add(1,std::memory_order_relaxed);
 }
 Snapshot snapshot(Kind kind,Lane lane)const{const auto& c=cells_[size_t(kind)*lane_count+size_t(lane)];Snapshot s;s.calls=c.calls.load();s.bytes=c.bytes.load();s.total_us=c.total_us.load();s.max_us=c.max_us.load();s.invalid=c.invalid.load();s.thread_id=c.thread_id.load();s.mixed_threads=c.mixed_threads.load();for(size_t i=0;i<histogram_bins;++i)s.histogram[i]=c.histogram[i].load();return s;}
 void input_sample_at(int64_t now,bool event,uint64_t tid){
  if(sampled_)observe(Kind::InputGap,Lane::Main,tid,last_input_sample_,now);sampled_=true;last_input_sample_=now;
  if(event){if(input_seq_!=presented_seq_)observe(Kind::InputSuperseded,Lane::Main,tid,0,0);input_at_=now;++input_seq_;}
 }
 void drawn_at(int64_t now,uint64_t tid){if(input_seq_&&drawn_seq_!=input_seq_){observe(Kind::InputToDraw,Lane::Main,tid,input_at_,now);drawn_seq_=input_seq_;}}
 // This is a host function return, NOT GPU fence completion or screen visibility.
 void host_present_returned_at(int64_t now,uint64_t tid){if(input_seq_&&presented_seq_!=input_seq_){observe(Kind::InputToHostPresent,Lane::Main,tid,input_at_,now);presented_seq_=input_seq_;}}
 void page_at(uint64_t key,size_t title_missing,size_t icon_missing,int64_t now,uint64_t tid){
  if(!page_seen_||key!=page_key_){page_seen_=true;page_key_=key;title_pending_=icon_pending_=false;}
  if(title_missing&&!title_pending_){title_pending_=true;title_wait_at_=now;}
  if(icon_missing&&!icon_pending_){icon_pending_=true;icon_wait_at_=now;}
  if(!title_missing&&title_pending_){observe(Kind::TitleWait,Lane::Main,tid,title_wait_at_,now);title_pending_=false;}
  if(!icon_missing&&icon_pending_){observe(Kind::IconWait,Lane::Main,tid,icon_wait_at_,now);icon_pending_=false;}
 }
 void page_left(){title_pending_=icon_pending_=page_seen_=false;}
 void pause_observation(){if(input_seq_!=presented_seq_)++abandoned_events_;sampled_=false;presented_seq_=drawn_seq_=input_seq_;title_pending_=icon_pending_=page_seen_=false;}
 ObservationState state()const{return {input_seq_,snapshot(Kind::InputToDraw,Lane::Main).calls,snapshot(Kind::InputToHostPresent,Lane::Main).calls,abandoned_events_,input_seq_!=presented_seq_,title_pending_,icon_pending_};}
 template<class Sink>void report(Sink&& sink)const{
  const auto status=state();char status_line[448];std::snprintf(status_line,sizeof(status_line),"MENU_DIAG_STATE schema=1 input_events=%llu model_prepared_events=%llu host_present_events=%llu abandoned_events=%llu input_pending=%u title_pending=%u icon_pending=%u physical_visibility=unmeasured input_scope=raw_pad_down_or_new_touch repeat_latency=unmeasured wait_scope=resource_availability_observed",(unsigned long long)status.input_events,(unsigned long long)status.drawn_events,(unsigned long long)status.presented_events,(unsigned long long)status.abandoned_events,unsigned(status.input_pending),unsigned(status.title_pending),unsigned(status.icon_pending));sink(status_line);
  // Call only at an explicit quiescent report point. Histograms use log2 buckets,
  // not exact percentile samples; incomplete waits are intentionally omitted.
  for(size_t k=0;k<kind_count;++k)for(size_t l=0;l<lane_count;++l){auto s=snapshot(Kind(k),Lane(l));if(!s.calls)continue;char line[1280];int n=std::snprintf(line,sizeof(line),"MENU_DIAG schema=1 kind=%s lane=%s tid=%llu mixed_tid=%u calls=%llu bytes=%llu total_us=%llu max_us=%llu invalid=%llu hist_log2=",name(Kind(k)),name(Lane(l)),(unsigned long long)s.thread_id,unsigned(s.mixed_threads),(unsigned long long)s.calls,(unsigned long long)s.bytes,(unsigned long long)s.total_us,(unsigned long long)s.max_us,(unsigned long long)s.invalid);for(size_t b=0;b<histogram_bins&&n>0&&size_t(n)<sizeof(line);++b){const int wrote=std::snprintf(line+n,sizeof(line)-size_t(n),"%s%llu",b?",":"",(unsigned long long)s.histogram[b]);if(wrote<0||size_t(wrote)>=sizeof(line)-size_t(n))break;n+=wrote;}sink(line);}
 }
};
inline Recorder recorder;
class Scope {
 Kind kind_;Lane lane_;uint64_t tid_;int64_t begin_;uint64_t bytes_=0;bool active_;
public:
 explicit Scope(Kind kind,bool active=true):kind_(kind),lane_(current_lane),tid_(active?thread_id():0),begin_(active?now_us():0),active_(active){}
 ~Scope(){if(active_)recorder.observe(kind_,lane_,tid_,begin_,now_us(),bytes_);}
 void bytes(uint64_t n){bytes_+=n;}
};
}
#define MENU_DIAG_SCOPE(id,kind) ::menu_diag::Scope id(::menu_diag::Kind::kind)
#define MENU_DIAG_SCOPE_IF(id,kind,active) ::menu_diag::Scope id(::menu_diag::Kind::kind,(active))
#define MENU_DIAG_BYTES(id,n) id.bytes(n)
#define MENU_DIAG_MAIN() (::menu_diag::current_lane=::menu_diag::Lane::Main)
#define MENU_DIAG_PAUSE() ::menu_diag::recorder.pause_observation()
#define MENU_DIAG_PAGE_LEFT() ::menu_diag::recorder.page_left()
#define MENU_DIAG_WORKER() (::menu_diag::current_lane=::menu_diag::Lane::Metadata)
#define MENU_DIAG_INPUT(event) ::menu_diag::recorder.input_sample_at(::menu_diag::now_us(),(event),::menu_diag::thread_id())
#define MENU_DIAG_DRAWN() ::menu_diag::recorder.drawn_at(::menu_diag::now_us(),::menu_diag::thread_id())
#define MENU_DIAG_PRESENTED() ::menu_diag::recorder.host_present_returned_at(::menu_diag::now_us(),::menu_diag::thread_id())
#else
#define MENU_DIAG_SCOPE(id,kind) ((void)0)
#define MENU_DIAG_SCOPE_IF(id,kind,active) ((void)0)
#define MENU_DIAG_BYTES(id,n) ((void)0)
#define MENU_DIAG_MAIN() ((void)0)
#define MENU_DIAG_WORKER() ((void)0)
#define MENU_DIAG_PAUSE() ((void)0)
#define MENU_DIAG_PAGE_LEFT() ((void)0)
#define MENU_DIAG_INPUT(event) ((void)0)
#define MENU_DIAG_DRAWN() ((void)0)
#define MENU_DIAG_PRESENTED() ((void)0)
#endif
