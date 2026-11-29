#pragma once
#include <cstdint>
#include <memory>
#include <vector>
// Structural certification only: the interpreter still executes every opcode.
struct CounterGatePattern {
 int anchor_clock=-1,initial_clock=-1,loop_clock=-1,sleep=-1,branch=-1;
 int anchor=-1,now=-1,counter=-1,period_cp=-1,handler=-1,handler_end=-1;
 int64_t request_ms=0;int mask=0;
 bool valid()const{return anchor_clock>=0&&sleep>loop_clock&&branch>sleep;}
};
template<class Length,class Call,class Constant,class Period,class Handlers>
CounterGatePattern recognize_counter_gate(const std::vector<uint8_t>& c,Length length,Call call,Constant constant,Period period,Handlers handlers){
 const int n=int(c.size());auto op=[&](int p,int v){return p>=0&&p<n&&c[p]==v;};
 auto cp=[&](int p){return p>=0&&p+2<n?(int(c[p+1])<<8)|c[p+2]:-1;};
 auto jump=[&](int p){return p+int16_t(cp(p));};
 auto local=[&](int& p,int generic,int first){if(p<0||p>=n)return -1;int b=c[p++];if(b>=first&&b<first+4)return b-first;if(b==generic&&p<n)return int(c[p++]);return -1;};
 auto invoke=[&](int& p,int kind){if(!op(p,0xb8)||!call(cp(p),kind))return false;p+=3;return true;};
 std::vector<bool> boundary(size_t(n),false);std::vector<std::pair<int,int>> edges;
 for(int p=0;p<n;){int len=length(c,p);if(len<=0||len>n-p)return {};boundary[size_t(p)]=true;
  int b=c[p];if(b==0xa8||b==0xa9||b==0xaa||b==0xab||b==0xc4||b==0xc8||b==0xc9)return {};
  if((b>=0x99&&b<=0xa7)||b==0xc6||b==0xc7)edges.push_back({p,jump(p)});p+=len;}
 for(auto e:edges)if(e.second<0||e.second>=n||!boundary[size_t(e.second)])return {};
 const int clock=op(0,0xa7)?3:0;int p=clock;
 if(!invoke(p,0))return {};const int anchor=local(p,0x37,0x3f);if(anchor<1)return {};
 const int prefix=p;
 for(int begin=prefix;begin<n;){const int len=length(c,begin);if(len<=0)return {};
  if(!op(begin,0x03)){begin+=len;continue;}
  p=begin+1;const int counter=local(p,0x36,0x3b);if(counter<1||counter==anchor||counter==anchor+1){begin+=len;continue;}
  const int initial=p;if(!invoke(p,0)){begin+=len;continue;}const int now=local(p,0x37,0x3f);
  if(now<1||now==anchor||now==anchor+1||now+1==anchor||counter==now||counter==now+1||!op(p,0xa7)){begin+=len;continue;}
  const int initial_jump=p,guard=jump(p);p+=3;const int loop=p;
  if(!invoke(p,0)||local(p,0x37,0x3f)!=now||local(p,0x15,0x1a)!=counter)return {};
  int mask=-1;if(op(p,0x10)&&p+1<n){mask=int8_t(c[p+1]);p+=2;}else if(p<n&&c[p]>=3&&c[p]<=8)mask=c[p++]-3;
  if(mask<1||mask>127||(mask&(mask+1))||!op(p++,0x7e)||!op(p,0x9a))return {};
  const int counter_jump=p,inc=jump(p);p+=3;if(!op(p,0x14))return {};int64_t request=constant(cp(p));p+=3;
  const int sleep=p;if(request<1||request>120||!invoke(p,1))return {};
  int handler=-1,handler_end=-1,skip=-1;
  if(op(p,0xa7)){skip=p;if(jump(p)!=inc)return {};p+=3;handler=p;
   if(!op(p++,0x59)||local(p,0x3a,0x4b)<1||!op(p,0xb6)||!call(cp(p),3))return {};
   p+=3;handler_end=p;}
  if(p!=inc||!op(p,0x84)||p+2>=n||c[p+1]!=counter||c[p+2]!=1)return {};p+=3;
  if(p!=guard||local(p,0x16,0x1e)!=now||local(p,0x16,0x1e)!=anchor||!op(p++,0x65)||!op(p,0xb2)||!period(cp(p)))return {};
  int period_cp=cp(p);p+=3;if(!op(p++,0x85)||!op(p++,0x94)||!op(p,0x9b)||jump(p)!=loop)return {};
  const int branch=p;p+=3;const int ready=p;if(!invoke(p,2)||!op(p,0xb2))return {};p+=3;
  const int outer=p;if(!op(p,0x9a)||jump(p)!=clock)return {};p+=3;if(!op(p++,0xb1)||p!=n)return {};
  if(!handlers(sleep,handler,handler_end))return {};
  for(auto e:edges){bool allowed=(e.first==initial_jump&&e.second==guard)||(e.first==counter_jump&&e.second==inc)||
    (e.first==skip&&e.second==inc)||(e.first==branch&&e.second==loop)||(e.first==outer&&e.second==clock)||
    (e.first==0&&c[0]==0xa7&&e.second==ready+3);
   if(!allowed)return {};}
  // Prefix work executes normally, but cannot expose/overwrite timing locals.
  for(int q=prefix;q<begin;q+=length(c,q)){int b=c[q],k=-1;
   if(b==0x84)return {};
   if((b>=0x15&&b<=0x19)||(b>=0x36&&b<=0x3a))k=c[q+1];
   else if(b>=0x1a&&b<=0x2d)k=(b-0x1a)%4;else if(b>=0x3b&&b<=0x4e)k=(b-0x3b)%4;
   if(k>0)return {};}
  return {clock,initial,loop,sleep,branch,anchor,now,counter,period_cp,handler,handler_end,request,mask};
 }
 return {};
}
struct CounterGateCycle {
 const void* method=nullptr;uint64_t activation=0,draws=0;size_t depth=0;
 uint32_t epoch=0,canvas_generation=0;int canvas=0,period_owner=-1,period_slot=-1,period_value=0,cap=0;
 int64_t anchor_ms=0,last_now=0,started_us=0;unsigned waits=0;bool active=false,entered=false,ready=false;
 void reset(){*this={};}
};
struct CounterGateStats{uint64_t recognized=0,anchors=0,ready=0,rejected=0,rejected_static=0,scaled_sleeps=0,restored_sleeps=0;};
inline CounterGateStats g_counter_gate_stats;

#define COUNTER_GATE_SLEEP_AVAILABLE 1
struct CounterGateSleep {
 const void* method=nullptr;uint64_t activation=0;
 int64_t anchor_ms=0,original_us=0,original_ms=0,deadline_us=0;
 double scale=1;bool pending=false;
 void reset(){*this={};}
};
