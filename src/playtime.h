#pragma once
// Host-owned history. No VM globals, Java time, paint counters or save-state data.
#include "host_menu_settings.h"
#include "playtime_display.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#ifdef __SWITCH__
#include <switch.h>
#endif
namespace playtime {
constexpr uint64_t max_elapsed_ms=3155760000000ULL; // Bounded persisted input: 100 years.
struct Record { bool played=false;int64_t last_utc=0;uint64_t elapsed_ms=0;bool available=true,retry=false; };
struct Fingerprint { uint64_t size=0;int64_t mtime=0; };
enum class Refresh { Cached, IfChanged, Always };
struct Activity {
 bool foreground=false,game_surface=false,runnable=false,paused=false,overlay=false,exiting=false;
 bool active()const{return foreground&&game_surface&&runnable&&!paused&&!overlay&&!exiting;}
};
inline bool identity_ok(const std::string& s){if(s.size()!=64)return false;for(char c:s)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;return true;}
inline bool number(const std::string& s,uint64_t limit,uint64_t& n){n=0;if(s.empty())return false;for(char c:s){if(c<'0'||c>'9'||uint64_t(c-'0')>limit||n>(limit-uint64_t(c-'0'))/10)return false;n=n*10+uint64_t(c-'0');}return true;}
inline std::string duration(uint64_t ms,bool played){if(!played)return "0m";if(ms<60000)return "<1m";const uint64_t m=ms/60000;return m<60?std::to_string(m)+"m":std::to_string(m/60)+"h"+std::to_string(m%60)+"m";}
inline int64_t real_ms(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline int64_t utc_seconds(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
namespace detail {
enum class Read { Missing,Ready,Error };
#ifdef __SWITCH__
using RecordStamp=std::array<uint64_t,2>;
inline std::optional<RecordStamp> record_stamp(const std::string& path){
 // fsdev stat() opens ordinary files. Use the filesystem timestamp command
 // directly so checking another alias needs no .time file open.
 if(!hosversionAtLeast(3,0,0))return {};
 FsFileSystem* fs=nullptr;
 char translated[FS_MAX_PATH];FsTimeStampRaw time{};
 if(fsdevTranslatePath(path.c_str(),&fs,translated)<0||!fs||
    R_FAILED(fsFsGetFileTimeStampRaw(fs,translated,&time))||!time.is_valid)return {};
 return RecordStamp{time.created,time.modified};
}
#else
using RecordStamp=std::array<uint64_t,7>;
inline std::optional<RecordStamp> record_stamp(const std::string& path){
 struct stat st{};
 if(::stat(path.c_str(),&st)!=0||!S_ISREG(st.st_mode))return {};
 RecordStamp stamp{uint64_t(st.st_dev),uint64_t(st.st_ino),uint64_t(st.st_size),
                   uint64_t(st.st_mtime),uint64_t(st.st_ctime),0,0};
#if defined(__APPLE__)
 stamp[5]=st.st_mtimespec.tv_nsec;stamp[6]=st.st_ctimespec.tv_nsec;
#elif defined(__linux__)
 stamp[5]=st.st_mtim.tv_nsec;stamp[6]=st.st_ctim.tv_nsec;
#endif
 return stamp;
}
#endif
inline Read read_one(const std::string& path,size_t limit,std::string& out){
 errno=0;std::FILE* f=std::fopen(path.c_str(),"rb");if(!f)return errno==ENOENT?Read::Missing:Read::Error;
 std::vector<char> bytes(limit+1);const size_t n=std::fread(bytes.data(),1,bytes.size(),f);const bool failed=std::ferror(f)!=0;const bool closed=std::fclose(f)==0;
 if(failed||!closed||n>limit)return Read::Error;out.assign(bytes.data(),n);return Read::Ready;
}
inline Read read(const std::string& path,size_t limit,std::string& out,bool* primary=nullptr){
 const auto result=read_one(path,limit,out);
 if(primary)*primary=result==Read::Ready;
 return result==Read::Missing?read_one(path+".previous",limit,out):result;
}
inline std::string hex(const std::string& s){const char* digits="0123456789abcdef";std::string out;for(unsigned char c:s){out+=digits[c>>4];out+=digits[c&15];}return out;}
inline bool unhex(const std::string& s,std::string& out){if(s.empty()||s.size()>8192||s.size()%2)return false;out.clear();for(size_t i=0;i<s.size();i+=2){auto digit=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};int a=digit(s[i]),b=digit(s[i+1]);if(a<0||b<0||!(a||b))return false;out+=char(a*16+b);}return true;}
}
class Store {
 struct Binding { std::string id;Fingerprint fingerprint; };
 struct Cached {Record value;bool dirty=false;std::optional<detail::RecordStamp> stamp;};
 std::string directory_;std::map<std::string,Binding> paths_;std::map<std::string,Cached> records_;
 bool mapping_ok_=true,mapping_dirty_=false;
 Cached& cached(const std::string& id,Refresh refresh=Refresh::Cached){
  auto found=records_.find(id);
  if(found!=records_.end()&&(refresh==Refresh::Cached||found->second.dirty))return found->second;
  const auto path=directory_+"/"+id+".time";
  const auto stamp=refresh==Refresh::IfChanged?detail::record_stamp(path):std::nullopt;
  if(stamp&&found!=records_.end()&&found->second.stamp==stamp)return found->second;
  Cached c;std::string text;bool primary=false;const auto state=detail::read(path,256,text,&primary);
  c.value.retry=state!=detail::Read::Ready;
  if(state==detail::Read::Error)c.value.available=false;
  else if(state==detail::Read::Ready){
   std::istringstream in(text);std::string header,played,last,elapsed,extra;uint64_t p=0,l=0,e=0;
   const bool ok=bool(in>>header>>played>>last>>elapsed)&&header=="PJT1"&&!(in>>extra)&&
    number(played,1,p)&&number(last,253402300799ULL,l)&&number(elapsed,max_elapsed_ms,e)&&(!p?(!l&&!e):true);
   if(ok){
    c.value={bool(p),int64_t(l),e,true};
    // Cache only a verified primary, never a journal or uncertain read.
    if(primary&&stamp&&detail::record_stamp(path)==stamp)c.stamp=stamp;
   }else {c.value.available=false;c.value.retry=true;}
  }
  return records_.insert_or_assign(id,c).first->second;
 }
 bool save_mapping(){
  if(!mapping_ok_)return false;if(!mapping_dirty_)return true;
  std::string text="PJTP1\n";for(const auto& p:paths_)text+=p.second.id+" "+std::to_string(p.second.fingerprint.size)+" "+std::to_string(p.second.fingerprint.mtime)+" "+detail::hex(p.first)+"\n";
  if(!host_menu::save_record(directory_+"/paths.cfg",text))return false;mapping_dirty_=false;return true;
 }
 bool read_mapping(std::map<std::string,Binding>& paths) const {
  std::string text;
  const auto state=detail::read(directory_+"/paths.cfg",8*1024*1024,text);if(state==detail::Read::Missing)return true;
  if(state==detail::Read::Error)return false;
  std::istringstream in(text);std::string line;if(!std::getline(in,line)||line!="PJTP1")return false;
  while(std::getline(in,line)){
   std::istringstream row(line);std::string id,size,mtime,encoded,path,extra;uint64_t n=0,t=0;
   if(!(row>>id>>size>>mtime>>encoded)||(row>>extra)||!identity_ok(id)||!number(size,UINT64_MAX,n)||
      !number(mtime,INT64_MAX,t)||!detail::unhex(encoded,path)||paths.size()>=16384||
      !paths.emplace(path,Binding{id,{n,int64_t(t)}}).second)return false;
  }
  return true;
 }
 friend class Session;
public:
 explicit Store(std::string directory):directory_(std::move(directory)){}
 bool load(){
  paths_.clear();records_.clear();mapping_dirty_=false;mapping_ok_=false;
  return recover_mapping();
 }
 bool recover_mapping(){
  if(mapping_ok_)return true;
  std::map<std::string,Binding> recovered;
  if(!read_mapping(recovered))return false;
  for(const auto& path:paths_)recovered.insert_or_assign(path.first,path.second);
  if(recovered.size()>16384)return false;
  paths_.swap(recovered);mapping_ok_=true;
  if(mapping_dirty_)save_mapping();
  return true;
 }
 bool bind(const std::string& path,const std::string& id,Fingerprint fingerprint){
  if(path.empty()||path.size()>4096||path.find('\0')!=std::string::npos||!identity_ok(id)||fingerprint.mtime<0)return false;
  auto it=paths_.find(path);if(it==paths_.end()&&paths_.size()>=16384)return false;
  if(it==paths_.end()||it->second.id!=id||it->second.fingerprint.size!=fingerprint.size||it->second.fingerprint.mtime!=fingerprint.mtime){paths_[path]={id,fingerprint};mapping_dirty_=true;}
  return save_mapping();
 }
 bool mapping_available()const{return mapping_ok_;}
 bool known_path(const std::string& path)const{return paths_.find(path)!=paths_.end();}
 void invalidate_record_stamps(){for(auto& item:records_)item.second.stamp.reset();}
 Record lookup(const std::string& path,Fingerprint fingerprint,Refresh refresh=Refresh::Cached){
  const auto it=paths_.find(path);if(it==paths_.end())return Record{false,0,0,mapping_ok_};
  const auto& p=it->second;if(p.fingerprint.size!=fingerprint.size||p.fingerprint.mtime!=fingerprint.mtime)return {};
  return cached(p.id,refresh).value;
 }
 // RAM (or a one-time .time read on first touch); never stats the JAR.
 Record lookup_stored(const std::string& path){
  const auto it=paths_.find(path);if(it==paths_.end())return Record{false,0,0,mapping_ok_};
  return cached(it->second.id).value;
 }
 bool flush(const std::string& id){
  if(!identity_ok(id))return false;auto& c=cached(id);if(!c.value.available)return false;
  bool ok=save_mapping();if(!c.dirty)return ok;
  const auto& r=c.value;const std::string text="PJT1\n"+std::to_string(r.played?1:0)+" "+std::to_string(r.last_utc)+" "+std::to_string(r.elapsed_ms)+"\n";
  if(!host_menu::save_record(directory_+"/"+id+".time",text))return false;
  c.dirty=false;c.value.retry=false;c.stamp.reset();return ok;
 }
 // Build an immutable atomic-write snapshot for Core 2 async persistence without
 // blocking the Main thread on SD I/O (e.g. pressing L3). Leaves dirty=true if
 // mapping itself still needs sync or caller will confirm on lifecycle finish.
 bool snapshot_record_for_async(const std::string& id,std::string& out_path,std::string& out_text){
  if(!mapping_ok_||mapping_dirty_||!identity_ok(id))return false;
  auto found=records_.find(id);if(found==records_.end()||!found->second.value.available)return false;
  const auto& r=found->second.value;
  out_path=directory_+"/"+id+".time";
  out_text="PJT1\n"+std::to_string(r.played?1:0)+" "+std::to_string(r.last_utc)+" "+std::to_string(r.elapsed_ms)+"\n";
  return true;
 }
};
class Session {
 Store& store_;std::string id_;bool running_=false;int64_t last_=0,last_save_=0;
 void wall(Record& r,int64_t utc){if(utc>0&&uint64_t(utc)<=253402300799ULL)r.last_utc=utc;}
public:
 explicit Session(Store& store):store_(store){}
 bool prepare(const std::string& id){if(running_||!identity_ok(id)||!store_.cached(id,Refresh::Always).value.available)return false;id_=id;last_=last_save_=0;return true;}
 bool update(bool active,int64_t now,int64_t utc){
  if(id_.empty())return true;auto& c=store_.cached(id_);auto& r=c.value;
  if(running_){
   if(now>=last_){const uint64_t delta=uint64_t(now)-uint64_t(last_);r.elapsed_ms+=std::min(delta,max_elapsed_ms-r.elapsed_ms);if(delta)c.dirty=true;}
   last_=now;
  }
  if(active){
   if(!running_){r.played=true;r.retry=false;wall(r,utc);c.dirty=true;running_=true;last_=last_save_=now;}
   if(now>=last_save_&&uint64_t(now)-uint64_t(last_save_)>=30000){wall(r,utc);last_save_=now;return store_.flush(id_);}
  }else if(running_){running_=false;wall(r,utc);c.dirty=true;return store_.flush(id_);}
  return true;
 }
 // Memory-only suspend for zero-stall L3 entry: pauses timer in RAM and builds
 // an immutable .time snapshot for async P1 persistence. Returns false if the
 // caller should fall back to synchronous update(false, ...).
 bool suspend_async(int64_t now,int64_t utc,std::string& out_path,std::string& out_text){
  if(id_.empty())return true;
  auto found=store_.records_.find(id_);
  if(found==store_.records_.end())return false;
  auto& c=found->second;auto& r=c.value;
  if(running_){
   if(now>=last_){const uint64_t delta=uint64_t(now)-uint64_t(last_);r.elapsed_ms+=std::min(delta,max_elapsed_ms-r.elapsed_ms);if(delta)c.dirty=true;}
   last_=now;running_=false;wall(r,utc);c.dirty=true;
  }
  return store_.snapshot_record_for_async(id_,out_path,out_text);
 }
 bool finish(int64_t now,int64_t utc){if(id_.empty())return true;bool ok=update(false,now,utc);ok=store_.flush(id_)&&ok;id_.clear();running_=false;return ok;}
 bool pending()const{return !id_.empty();}
};
}
