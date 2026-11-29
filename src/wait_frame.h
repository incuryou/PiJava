#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "async_canvas_frame_wait.h"
#include "async_helper_frame_wait.h"
#include "async_worker_frame_wait.h"
#include "visible_local_frame_wait.h"

// A deliberately narrow source certificate: start=clock; work;
// elapsed=clock-start; if(elapsed<P) synchronized(this){wait(P-elapsed);}.
// Conditional waits, arbitrary timeouts and repeated waits do not qualify.
struct FrameWaitValue {
    int local=-1, field=0, static_field=0;
    bool same(const FrameWaitValue& x) const {return local==x.local&&field==x.field&&static_field==x.static_field;}
};
struct FrameWaitMovement {
    const void* update_method=nullptr;
    int update_pc=-1,step_pc=-1,draw_pc=-1;
    int screen=-1,transition=-1,flags=-1,alternate=-1,queue=-1,effects=-1,overlay=-1,interaction=-1;
    int actor=-1,actor_class=-1,x=-1,y=-1,scripted=-1;
    bool valid() const {return update_method!=nullptr;}
};
struct FrameWaitWrapped {
    const void* clock_method=nullptr;
    const void* paint_helper=nullptr;
    int thread_slot=-1,period_cp=0,phase_cp=0,lifecycle_cp=0;
    bool valid() const {return clock_method!=nullptr;}
    bool async() const {return period_cp!=0;}
};
struct FrameWaitAsyncHelper {
    const void* loop=nullptr;
    const void* draw=nullptr;
    const void* monitor=nullptr;
    AsyncHelperFrameWaitProof proof;
    bool valid() const {return proof.valid();}
};
struct FrameWaitGuardedFlush {
    const void* wrapper=nullptr;
    int start_slot=-1,gate_slot=-1,period_cp=0;
    int owner_thread_slot=-1,loop_call_pc=-1,inline_flush_pc=-1;
    bool valid() const {return wrapper!=nullptr;}
    bool local_elapsed() const {return loop_call_pc>=0;}
    bool inline_elapsed() const {return inline_flush_pc>=0;}
};
struct FrameWaitForwardedFlush {
    const void* loop=nullptr;
    int wait_call_pc=-1,start_slot=-1;
    bool valid() const {return loop!=nullptr;}
};
struct FrameWaitStagedSync {
    const void* clock=nullptr;
    const void* helper=nullptr;
    int paint_call=-1;
    bool end_receiver=false;
    bool valid() const {return paint_call>=0;}
};
struct FrameWaitPattern {
    int start_pc=-1,end_pc=-1,wait_pc=-1,repaint_pc=-1,flush_pc=-1,visible_service_pc=-1;
    int64_t period_ms=0;
    int period_local=-1,yield_pc=-1,flush_work_cp=0;
    int static_period_cp=0,visible_thread_slot=-1,visible_resume_prompt_slot=-1,visible_scene_slot=-1;
    int static_period_required_ms=0,terminal_stop_slot=-1;
    int rts_repaint_pc=-1,rts_elapsed_slot=-1,rts_midlet_class=-1,rts_stop_slot=-1;
    int worker_canvas_slot=-1,worker_floor_start=-1,worker_floor_end=-1,worker_running_cp=0;
    int self_monitor_thread_slot=-1,self_monitor_running_slot=-1,self_monitor_mode_slot=-1;
    int delegated_thread_slot=-1,delegated_lock_local=-1,delegated_stop_slot=-1;
    int delegated_runner_pc=-1,delegated_controller_slot=-1,delegated_canvas_slot=-1;
    bool delegated_static_thread=false,delegated_remaining=false;
    const void* delegated_runner=nullptr;
    bool branched=false,prefix=false,sync_prefix=false,local_sync=false,visible_branch=false,prior_sync=false;
    bool split_monitor=false,nested_sync=false,instance_period=false,conditional_sync=false;
    bool static_anchor_sync=false,async_elapsed=false,terminal_sync=false,terminal_self_monitor=false;
    int async_elapsed_scene_cp=0;
    FrameWaitValue start,elapsed,period,delegated_after;
    FrameWaitMovement movement;
    FrameWaitWrapped wrapped;
    FrameWaitGuardedFlush guarded_flush;
    FrameWaitForwardedFlush forwarded_flush;
    FrameWaitStagedSync staged;
    AsyncCanvasFrameWaitProof async_canvas;
    FrameWaitAsyncHelper async_helper;
    bool valid() const {return wait_pc>=0;}
    bool sync_paint() const {return sync_prefix||visible_service_pc>=0;}
    bool owned_submission() const {return flush_pc>=0||visible_service_pc>=0;}
    bool worker_floor() const {return worker_floor_start>=0;}
    bool worker_receiver() const {return worker_canvas_slot>=0;}
    bool self_thread_monitor() const {return self_monitor_thread_slot>=0;}
    bool delegated_sync() const {return delegated_lock_local>=0;}
    bool restore_original_wait() const {
        return visible_service_pc>=0||movement.valid()||wrapped.valid()||async_canvas.valid()||
            async_helper.valid()||async_elapsed||self_thread_monitor()||worker_receiver()||guarded_flush.valid()||forwarded_flush.valid()||nested_sync||delegated_sync();
    }
};

// A GameCanvas loop submits its buffer, measures work using instance longs,
// and waits on itself for the sampled period minus elapsed work. The idle
// sleep and the original monitor cleanup both lie outside the paced wait.
template<class Call,class Field,class Work,class Constant,class Handlers,class Catch>
FrameWaitPattern recognize_flush_frame_wait(const std::vector<uint8_t>& code,int pc,Call call,Field field,
    Work work,Constant constant,const Handlers& handlers,Catch caught) {
    if(pc!=45&&pc!=68)return {};
    static constexpr int operand=-1;
    static constexpr int16_t shape[]={
        // Select full screen and obtain the backing Graphics.
        0x2a,0x04,0xb6,operand,operand,0x2a,0xb6,operand,operand,0x4c,0xa7,0,124,
        // Separate idle sleep and its exception path.
        0x2a,0xb4,operand,operand,0x99,0,20,0x14,operand,operand,0xb8,operand,operand,
        0xa7,0,108,0x59,0x4d,0xb6,operand,operand,0xa7,0,100,
        // Visible frame: take a timestamp, update, conditionally submit.
        0x2a,0xb6,operand,operand,0x99,0,93,0x2a,0xb8,operand,operand,0xb5,operand,operand,
        0x2a,0x2b,0xb6,operand,operand,0x2a,0xb4,operand,operand,0x99,0,7,0x2a,0xb6,operand,operand,
        // elapsed = clock - start; compare elapsed with the same period used by wait.
        0x2a,0xb8,operand,operand,0x2a,0xb4,operand,operand,0x65,0xb5,operand,operand,
        0x2a,0xb4,operand,operand,0x2a,0xb4,operand,operand,0x94,0x9c,0,46,
        // synchronized(this) { wait(period - elapsed); } and monitor cleanup.
        0x2a,0x59,0x4d,0xc2,0x2a,0x2a,0xb4,operand,operand,0x2a,0xb4,operand,operand,
        0x65,0xb6,operand,operand,0x2c,0xc3,0xa7,0,8,0x4e,0x2c,0xc3,0x2d,0xbf,
        // Keep the Java measurement after waking and its original backedge.
        0x2a,0xb8,operand,operand,0x2a,0xb4,operand,operand,0x65,0xb5,operand,operand,
        0xa7,0,4,0x57,0x2a,0xb4,operand,operand,0x9a,0xff,0x83,0xb1,
    };
    if(code.size()!=sizeof(shape)/sizeof(*shape)||handlers.size()!=3)return {};
    for(size_t i=0;i<code.size();++i)if(shape[i]!=operand&&code[i]!=shape[i])return {};
    auto cp=[&](int at){return (int(code[at+1])<<8)|code[at+2];};
    auto handler=[&](size_t index,int start,int end,int destination,bool cleanup){
        const auto& h=handlers[index];
        return h.start==start&&h.end==end&&h.pc==destination&&(cleanup?h.catch_cp==0:caught(h.catch_cp));
    };
    const int start=cp(48),elapsed=cp(76),period=cp(84);
    const int start_key=field(start,"J"),elapsed_key=field(elapsed,"J"),period_key=field(period,"J");
    if(!start_key||!elapsed_key||!period_key||start_key==elapsed_key||start_key==period_key||elapsed_key==period_key||
       cp(72)!=start||cp(123)!=start||cp(80)!=elapsed||cp(101)!=elapsed||cp(127)!=elapsed||cp(97)!=period||
       !field(cp(14),"Z")||!field(cp(57),"Z")||!field(cp(135),"B")||!work(cp(53))||constant(cp(20))!=100||
       !handler(0,20,26,29,false)||!handler(1,95,113,113,true)||!handler(2,91,130,133,false))return {};
    const char* gc="javax/microedition/lcdui/game/GameCanvas";
    if(!call(cp(2),"javax/microedition/lcdui/Canvas","setFullScreenMode","(Z)V")||
       !call(cp(6),gc,"getGraphics","()Ljavax/microedition/lcdui/Graphics;")||
       !call(cp(23),"java/lang/Thread","sleep","(J)V")||
       !call(cp(31),"java/lang/Throwable","printStackTrace","()V")||
       !call(cp(38),"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(cp(45),"java/lang/System","currentTimeMillis","()J")||cp(68)!=cp(45)||cp(119)!=cp(45)||
       !call(cp(64),gc,"flushGraphics","()V")||!call(cp(105),"java/lang/Object","wait","(J)V"))return {};
    FrameWaitPattern result;
    result.start_pc=45;result.end_pc=68;result.flush_pc=64;result.wait_pc=105;
    result.flush_work_cp=cp(53);
    result.start.field=start;result.elapsed.field=elapsed;result.period.field=period;
    return result;
}

// A single synchronous remainder wait with a static anchor and a local
// elapsed value left on the stack by dup2. This certificate stops at the
// normal monitor exit; the overtime arm and subsequent loop remain opaque.
// Work may branch forward, but every normal path must execute the final
// this.repaint(); this.serviceRepaints() pair before measuring elapsed time.
template<class OpLength,class IsClock,class IsWait,class IsCanvasCall,class IsBlocking,
         class FieldKey,class LongConstant,class SafeHandlers>
FrameWaitPattern recognize_sync_prefix_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,IsCanvasCall canvas_call,IsBlocking blocking,
    FieldKey field_key,LongConstant constant,SafeHandlers safe_handlers) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto jump=[&](int p){return p+int16_t(cp(p+1));};
    auto i32=[&](int p){return int32_t((uint32_t(cp(p))<<16)|uint32_t(cp(p+2)));};
    auto local=[&](int& p,int generic,int compact){
        if(p<0||p>=size)return -1;
        if(byte(p,generic)&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=compact&&code[size_t(p)]<compact+4)return int(code[size_t(p++)])-compact;
        return -1;
    };
    if(!byte(clock_pc,0xb8)||!is_clock(cp(clock_pc+1))||!byte(clock_pc+3,0xb3))return {};
    const int anchor=cp(clock_pc+4);const auto key=field_key(anchor);
    if(key<=0)return {};
    const int begin=clock_pc+6;
    std::vector<int> boundaries(size_t(size),0);
    std::vector<std::pair<int,int>> edges;
    for(int p=0;p<size;){
        const int op=code[size_t(p)],len=length(code,size_t(p));
        if(len<=0||len>size-p)return {};
        boundaries[size_t(p)]=len;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)edges.emplace_back(p,jump(p));
        else if(op==0xaa||op==0xab){
            int q=(p+4)&~3;
            if(q+7>=size||(op==0xaa&&q+11>=size))return {};
            auto edge=[&](int at){
                if(at<0||at+3>=size)return false;
                const int64_t to=int64_t(p)+i32(at);
                if(to<0||to>=size)return false;
                edges.emplace_back(p,int(to));return true;
            };
            if(!edge(q))return {};
            const int64_t count=op==0xaa?int64_t(i32(q+8))-i32(q+4)+1:i32(q+4);
            if(count<0||count>size)return {};
            q+=op==0xaa?12:8;
            for(int n=0;n<count;++n)if(!edge(q+n*(op==0xaa?4:8)+(op==0xaa?0:4)))return {};
        }else if(op==0xa8||op==0xa9||op==0xc8||op==0xc9)return {};
        p+=len;
    }
    if(clock_pc<0||clock_pc>=size||!boundaries[size_t(clock_pc)])return {};
    for(const auto& e:edges)if(e.second<0||e.second>=size||!boundaries[size_t(e.second)])return {};
    for(int p=begin,n=0;p<size&&n<256;++n){
        const int at=p,op=code[size_t(p)];p+=boundaries[size_t(p)];
        if(op==0xb8&&is_clock(cp(at+1))){
            const int draw=at-8;
            if(draw<begin||!boundaries[size_t(draw)]||!byte(draw,0x2a)||!byte(draw+1,0xb6)||
               !canvas_call(cp(draw+2),false)||!byte(draw+4,0x2a)||!byte(draw+5,0xb6)||
               !canvas_call(cp(draw+6),true))return {};
            FrameWaitPattern result;result.start_pc=clock_pc;result.end_pc=at;result.sync_prefix=true;
            result.start.static_field=anchor;
            int q=p;
            if(!byte(q,0xb2)||field_key(cp(q+1))!=key)return {};
            q+=3;
            if(!byte(q++,0x65)||!byte(q++,0x5c))return {};
            result.elapsed.local=local(q,0x37,0x3f);
            if(result.elapsed.local<=0||!byte(q,0x14))return {};
            result.period_ms=constant(cp(q+1));q+=3;
            if(result.period_ms<8||result.period_ms>120||!byte(q++,0x94)||!byte(q,0x9c))return {};
            const int condition=q,ready=jump(q);q+=3;
            if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
            const int lock=local(q,0x3a,0x4b),enter=q;
            if(lock<=0||lock==result.elapsed.local||lock==result.elapsed.local+1||
               !byte(q++,0xc2)||!byte(q++,0x2a)||!byte(q,0x14)||constant(cp(q+1))!=result.period_ms)return {};
            q+=3;
            if(local(q,0x16,0x1e)!=result.elapsed.local||!byte(q++,0x65)||!byte(q,0xb6)||!is_wait(cp(q+1)))return {};
            result.wait_pc=q;q+=3;
            if(local(q,0x19,0x2a)!=lock)return {};
            const int leave=q;if(!byte(q++,0xc3))return {};
            if(ready<q||ready>=size||!boundaries[size_t(ready)]||!byte(q,0xa7)||
               !safe_handlers(clock_pc,q,enter,leave,lock))return {};
            for(const auto& e:edges){
                if(e.first>=begin&&e.first<draw){
                    if(e.second<=e.first||e.second>draw)return {};
                }else if(e.first>=draw&&e.first<q){
                    if(e.first!=condition)return {};
                }else if(e.second>clock_pc&&e.second<q)return {};
            }
            return result;
        }
        if((op==0xb3&&field_key(cp(at+1))==key)||
           op==0xc4||op==0xa8||op==0xa9||(op>=0xac&&op<=0xb1)||op==0xbf||op==0xc2||op==0xc3||
           ((op>=0xb6&&op<=0xb9)&&blocking(cp(at+1))))return {};
    }
    return {};
}

// One-shot synchronous prefix, not a claim that the rest of a loop is idle:
// local start=clock; conditional work; static elapsed=clock-start;
// if(elapsed<P) synchronized(this){wait(P-elapsed);} JOIN; opaque tail.
// The certificate ends at the common join. Runtime consumption at the first
// wait is mandatory; later callbacks/waits cannot inherit this frame evidence.
template<class OpLength,class IsClock,class IsWait,class FieldKey,class LongConstant,class SafeHandlers>
FrameWaitPattern recognize_mixed_frame_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,FieldKey field_key,LongConstant constant,SafeHandlers safe_handlers) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto jump=[&](int p){return p+int16_t(cp(p+1));};
    auto i32=[&](int p){return int32_t((uint32_t(cp(p))<<16)|uint32_t(cp(p+2)));};
    auto local=[&](int& p,int generic,int compact){
        if(p<0||p>=size)return -1;
        if(byte(p,generic)&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=compact&&code[size_t(p)]<compact+4)return int(code[size_t(p++)])-compact;
        return -1;
    };
    if(!byte(clock_pc,0xb8)||clock_pc+2>=size||!is_clock(cp(clock_pc+1)))return {};
    FrameWaitPattern result;result.start_pc=clock_pc;result.prefix=true;
    int begin=clock_pc+3;result.start.local=local(begin,0x37,0x3f);
    if(result.start.local<0)return {};
    std::vector<int> boundaries(size_t(size),0);
    std::vector<std::pair<int,int>> edges;
    for(int p=0;p<size;){
        const int op=code[size_t(p)],len=length(code,size_t(p));
        if(len<=0||len>size-p)return {};
        boundaries[size_t(p)]=len;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)edges.emplace_back(p,jump(p));
        else if(op==0xaa||op==0xab){
            int q=(p+4)&~3;
            if(q+7>=size||(op==0xaa&&q+11>=size))return {};
            auto edge=[&](int at){
                if(at<0||at+3>=size)return false;
                const int64_t to=int64_t(p)+i32(at);
                if(to<0||to>=size)return false;
                edges.emplace_back(p,int(to));return true;
            };
            if(!edge(q))return {};
            const int64_t count=op==0xaa?int64_t(i32(q+8))-i32(q+4)+1:i32(q+4);
            if(count<0||count>size)return {};
            q+=op==0xaa?12:8;
            for(int n=0;n<count;++n)if(!edge(q+n*(op==0xaa?4:8)+(op==0xaa?0:4)))return {};
        }else if(op==0xa8||op==0xa9||op==0xc8||op==0xc9)return {};
        p+=len;
    }
    if(!boundaries[size_t(clock_pc)])return {};
    for(const auto& e:edges)if(e.second<0||e.second>=size||!boundaries[size_t(e.second)])return {};
    for(int p=begin,n=0;p<size&&n<256;++n){
        const int at=p,op=code[size_t(p)],len=boundaries[size_t(p)];p+=len;
        if(op==0xb8&&is_clock(cp(at+1))){
            int q=p;
            if(local(q,0x16,0x1e)!=result.start.local||!byte(q++,0x65)||!byte(q,0xb3))return {};
            result.elapsed.static_field=cp(q+1);q+=3;
            const auto elapsed_key=field_key(result.elapsed.static_field);
            if(elapsed_key<=0)return {};
            auto load_elapsed=[&](int& pos){
                if(!byte(pos,0xb2)||field_key(cp(pos+1))!=elapsed_key)return false;
                pos+=3;return true;
            };
            if(!load_elapsed(q)||!byte(q,0x14)||q+2>=size)return {};
            result.period_ms=constant(cp(q+1));q+=3;
            if(result.period_ms<8||result.period_ms>120||!byte(q++,0x94)||!byte(q,0x9c)||q+2>=size)return {};
            const int condition=q,ready=jump(q);q+=3;
            if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
            const int lock=local(q,0x3a,0x4b),enter=q;
            if(lock<0||!byte(q++,0xc2)||!byte(q++,0x2a)||!byte(q,0x14)||q+2>=size||constant(cp(q+1))!=result.period_ms)return {};
            q+=3;
            if(!load_elapsed(q)||!byte(q++,0x65)||!byte(q,0xb6)||q+2>=size||!is_wait(cp(q+1)))return {};
            result.wait_pc=q;q+=3;
            if(local(q,0x19,0x2a)!=lock)return {};
            const int leave=q;if(!byte(q++,0xc3))return {};
            const int prefix_end=q;
            for(int hops=0;hops<5&&q!=ready;++hops){
                if(!byte(q,0xa7)||q+2>=size)return {};
                const int to=jump(q);
                if(to<=q||to>ready||to>=size||!boundaries[size_t(to)])return {};
                q=to;
            }
            if(q!=ready||ready<prefix_end||ready>=size||!boundaries[size_t(ready)]||
               !safe_handlers(clock_pc,prefix_end,enter,leave,lock))return {};
            for(const auto& e:edges){
                if(e.first>=begin&&e.first<at){
                    if(e.second<=e.first||e.second>at)return {};
                }else if(e.first>=at&&e.first<prefix_end){
                    if(e.first!=condition)return {};
                }else if(e.second>clock_pc&&e.second<prefix_end)return {};
            }
            result.end_pc=at;return result;
        }
        int stored=-1,width=1;
        for(int kind=0;kind<5;++kind){int q=at;const int slot=local(q,0x36+kind,0x3b+kind*4);
            if(slot>=0){stored=slot;width=(kind==1||kind==3)?2:1;break;}}
        if(op==0x84&&at+1<size)stored=code[size_t(at+1)];
        if(stored>=0&&stored<=result.start.local+1&&stored+width>result.start.local)return {};
        if(op==0xc4||(op>=0xa8&&op<=0xb1)||op==0xbf||op==0xc2||op==0xc3||
           (op==0xb6&&is_wait(cp(at+1))))return {};
    }
    return {};
}
struct FrameWaitState {
    const void* method=nullptr;
    FrameWaitPattern pattern;
    size_t depth=0;
    uint64_t draws=0,delegated_paint_id=0,delegated_draw_id=0;
    int64_t started_ms=0,started_us=0,elapsed_ms=0,submission_clock_epoch=0,original_wake=0;
    bool active=false,complete=false,paced=false,timed_out=false;
    uint64_t request=0;
    int canvas=0,cap_period=0,worker_ref=0,delegated_monitor=0;
    uint32_t worker_generation=0,delegated_monitor_generation=0;
    uint32_t wrapped_canvas_generation=0,rts_canvas_generation=0;
    int32_t movement_x=0,movement_y=0,movement_end_x=0,movement_end_y=0;
    int movement_actor=0,movement_keys=0;
    int64_t observed_period=0,stable_period=0,worker_draw_due_us=0;
    int64_t guarded_flush_due_us=0,forwarded_flush_due_us=0;
    int64_t async_canvas_phase=0;
    int self_monitor_mode=-1;
    unsigned stable_samples=0;
    bool worker_painted=false,staged_painted=false;
    bool requested=false,awaiting_paint=false,flushed=false,movement_input=false,moved=false,wrapped_painted=false,rts_painted=false;
    void cancel() {
        active=complete=paced=timed_out=requested=awaiting_paint=flushed=movement_input=moved=wrapped_painted=rts_painted=false;
        original_wake=0;worker_painted=staged_painted=false;worker_draw_due_us=0;
    }
    // A reentrant paint can span a mode/Canvas reset. Never reuse its request
    // identity if that owner begins another candidate before it completes.
    void reset() {const auto serial=request;*this={};request=serial;}
};

template<class OpLength,class IsClock,class IsWait,class IsYield,class IsLongField,class LongConstant,
         class CanvasCall,class VisibleWaitSafe>
FrameWaitPattern recognize_frame_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,IsYield is_yield,
    IsLongField is_long_field,LongConstant constant,CanvasCall canvas_call,VisibleWaitSafe visible_wait_safe) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto local=[&](int& p,int generic,int short_base) {
        if(p<0||p>=size)return -1;
        if(code[size_t(p)]==generic&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=short_base&&code[size_t(p)]<short_base+4)return int(code[size_t(p++)])-short_base;
        return -1;
    };
    auto store=[&](int& p) {
        FrameWaitValue v;v.local=local(p,0x37,0x3f);
        if(v.local>=0)return v;
        if(byte(p,0xb5)&&p+2<size&&is_long_field(cp(p+1))){v.field=cp(p+1);p+=3;}
        return v;
    };
    auto load=[&](int& p) {
        FrameWaitValue v;v.local=local(p,0x16,0x1e);
        if(v.local>=0)return v;
        if(byte(p,0x2a)&&byte(p+1,0xb4)&&p+3<size&&is_long_field(cp(p+2))){v.field=cp(p+2);p+=4;}
        return v;
    };
    FrameWaitPattern result;
    if(!byte(clock_pc,0xb8)||clock_pc+2>=size||!is_clock(cp(clock_pc+1)))return {};
    int p=clock_pc+3;result.start=store(p);
    if(result.start.local<0&&!result.start.field)return {};
    if(result.start.field&&!byte(clock_pc-1,0x2a))return {};
    result.start_pc=clock_pc;
    // The sole permitted branch here skips the exact synchronous paint pair
    // when the Canvas is hidden. The runtime requires the actual paint receipt.
    if(result.start.field&&byte(p,0x2a)&&byte(p+1,0xb6)&&byte(p+4,0x99)&&cp(p+5)==11&&
       byte(p+7,0x2a)&&byte(p+8,0xb6)&&byte(p+11,0x2a)&&byte(p+12,0xb6)&&byte(p+15,0x2a)&&
       canvas_call(cp(p+2),"isShown","()Z","javax/microedition/lcdui/Displayable")&&
       canvas_call(cp(p+9),"repaint","()V","javax/microedition/lcdui/Canvas")&&
       canvas_call(cp(p+13),"serviceRepaints","()V","javax/microedition/lcdui/Canvas")){
        result.visible_service_pc=p+12;
        p+=16;
        if(!byte(p,0xb8)||p+2>=size||!is_clock(cp(p+1)))return {};
    }
    // Decode instruction boundaries; operands must never become clock sites.
    for(int n=0;n<256&&p<size;++n) {
        const int end=p,len=length(code,size_t(p));
        if(len<=0||p+len>size)return {};
        const int op=code[size_t(p)];
        if((op>=0x99&&op<=0xb1)||op==0xbf||op==0xc6||op==0xc7||op==0xc8||op==0xc9)return {};
        p+=len;
        if(!byte(end,0xb8)||len!=3||!is_clock(cp(end+1)))continue;
        int q=p;
        if(!load(q).same(result.start)||!byte(q++,0x65))return {};
        const bool elapsed_receiver=byte(end-1,0x2a);
        result.elapsed=store(q);
        if(result.elapsed.local<0&&!result.elapsed.field)return {};
        if(result.elapsed.field&&!elapsed_receiver)return {};
        if(!load(q).same(result.elapsed)||!byte(q,0x14)||q+2>=size)return {};
        result.period_ms=constant(cp(q+1));q+=3;
        if(result.period_ms<8||result.period_ms>120||!byte(q++,0x94)||!byte(q,0x9c)||q+2>=size)return {};
        const int ready=q+int16_t(cp(q+1));q+=3;
        // Exact entry lock, no producer flag/queue/IO check before this wait.
        if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
        const int lock=local(q,0x3a,0x4b),enter=q;
        if(lock<0||!byte(q++,0xc2)||!byte(q++,0x2a)||!byte(q,0x14)||q+2>=size)return {};
        if(constant(cp(q+1))!=result.period_ms)return {};
        q+=3;
        if(!load(q).same(result.elapsed)||!byte(q++,0x65)||!byte(q,0xb6)||q+2>=size||!is_wait(cp(q+1)))return {};
        result.wait_pc=q;q+=3;
        if(local(q,0x19,0x2a)!=lock)return {};
        const int leave=q;
        if(!byte(q++,0xc3))return {};
        // Accept a direct backedge or an exact thread-identity tail.
        bool loops=false;
        for(int jumps=0;jumps<5;++jumps) {
            if(!byte(q,0xa7)||q+2>=size)break;
            const int target=q+int16_t(cp(q+1));
            if(target>=0&&target<=clock_pc){loops=true;break;}
            q=target;
        }
        if(result.visible_service_pc>=0){
            if(!loops&&q<=leave)return {};
            const int identity_tail=loops?-1:q;
            if(!result.start.same(result.elapsed)||lock<=0||ready<=leave||
               !visible_wait_safe(result.start.field,clock_pc-1,enter,leave,lock,identity_tail))return {};
            loops=true;
        }
        if(!loops||!byte(ready,0xb8)||ready+2>=size||!is_yield(cp(ready+1)))return {};
        result.end_pc=end;return result;
    }
    return {};
}

// Static timestamps with the comparison inside the drawing Canvas's monitor:
// start=clock; work; elapsed=clock-start;
// synchronized(this){if(elapsed<P)wait(P-elapsed);else wait(short_overtime);}.
// Only the remainder arm earns frame pacing. Work may contain loops/switches;
// every edge is decoded and none may enter the timestamp/wait tail midway.
template<class OpLength,class IsClock,class IsWait,class FieldKey,class LongConstant,class SafeHandlers>
FrameWaitPattern recognize_static_frame_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,FieldKey field_key,LongConstant constant,SafeHandlers safe_handlers) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto i32=[&](int p){return int32_t((uint32_t(cp(p))<<16)|uint32_t(cp(p+2)));};
    auto jump=[&](int p){return p+int16_t(cp(p+1));};
    auto local=[&](int& p,int generic,int compact) {
        if(p<0||p>=size)return -1;
        if(byte(p,generic)&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=compact&&code[size_t(p)]<compact+4)return int(code[size_t(p++)])-compact;
        return -1;
    };
    auto number=[&](int& p)->int64_t {
        if(byte(p,0x09)||byte(p,0x0a))return code[size_t(p++)]-0x09;
        if(byte(p,0x14)&&p+2<size){const auto value=constant(cp(p+1));p+=3;return value;}
        return -1;
    };
    if(!byte(clock_pc,0xb8)||!is_clock(cp(clock_pc+1))||!byte(clock_pc+3,0xb3))return {};
    const int anchor_cp=cp(clock_pc+4);const int64_t anchor_key=field_key(anchor_cp);
    if(anchor_key<=0)return {};
    const int work_begin=clock_pc+6;
    std::vector<int> boundaries(size_t(size),0);
    std::vector<std::pair<int,int>> edges;
    for(int p=0;p<size;) {
        const int len=length(code,size_t(p)),op=code[size_t(p)];
        if(len<=0||len>size-p)return {};
        boundaries[size_t(p)]=len;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)edges.emplace_back(p,jump(p));
        else if(op==0xaa||op==0xab) {
            int q=(p+4)&~3;
            if(q+7>=size||(op==0xaa&&q+11>=size))return {};
            auto edge=[&](int at) {
                if(at<0||at+3>=size)return false;
                const int64_t target=int64_t(p)+i32(at);
                if(target<0||target>=size)return false;
                edges.emplace_back(p,int(target));return true;
            };
            if(!edge(q))return {};
            const int64_t count=op==0xaa?int64_t(i32(q+8))-i32(q+4)+1:i32(q+4);
            if(count<0||count>size)return {};
            q+=op==0xaa?12:8;
            for(int n=0;n<count;++n)if(!edge(q+n*(op==0xaa?4:8)+(op==0xaa?0:4)))return {};
        } else if(op==0xa8||op==0xa9||op==0xc8||op==0xc9)return {};
        p+=len;
    }
    if(clock_pc<0||clock_pc>=size||!boundaries[size_t(clock_pc)])return {};
    for(const auto& edge:edges)if(edge.second<0||edge.second>=size||!boundaries[size_t(edge.second)])return {};
    for(int end=work_begin;end<size;end+=boundaries[size_t(end)]) {
        const int op=code[size_t(end)];
        if(byte(end,0xb8)&&is_clock(cp(end+1))&&byte(end+3,0xb2)&&field_key(cp(end+4))==anchor_key&&
           byte(end+6,0x65)&&byte(end+7,0xb3)) {
            FrameWaitPattern result;result.start_pc=clock_pc;result.end_pc=end;
            result.start.static_field=anchor_cp;result.elapsed.static_field=cp(end+8);
            const int64_t elapsed_key=field_key(result.elapsed.static_field);
            if(elapsed_key<=0||elapsed_key==anchor_key)return {};
            auto load_elapsed=[&](int& q) {
                if(!byte(q,0xb2)||field_key(cp(q+1))!=elapsed_key)return false;
                q+=3;return true;
            };
            int q=end+10;
            if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
            const int lock=local(q,0x3a,0x4b),enter=q;
            if(lock<0||!byte(q++,0xc2)||!load_elapsed(q))return {};
            result.period_ms=number(q);
            if(result.period_ms<8||result.period_ms>120||!byte(q++,0x94)||!byte(q,0x9c))return {};
            const int condition=q,overtime=jump(q);q+=3;
            if(!byte(q++,0x2a)||number(q)!=result.period_ms||!load_elapsed(q)||!byte(q++,0x65)||
               !byte(q,0xb6)||!is_wait(cp(q+1)))return {};
            result.wait_pc=q;q+=3;
            if(!byte(q,0xa7))return {};
            const int remainder_exit=q,join=jump(q);q+=3;
            if(q!=overtime||!byte(q++,0x2a))return {};
            const int64_t floor=number(q);
            if(floor<1||floor>7||!byte(q,0xb6)||!is_wait(cp(q+1)))return {};
            q+=3;
            if(q!=join||local(q,0x19,0x2a)!=lock)return {};
            const int leave=q;if(!byte(q++,0xc3))return {};
            std::vector<int> tail_branches{condition,remainder_exit};
            int tail_end=-1;
            for(int n=0;n<5;++n) {
                if(!byte(q,0xa7)||q+2>=size)return {};
                tail_branches.push_back(q);const int target=jump(q);
                if(target>=0&&target<=clock_pc){tail_end=q+3;break;}
                if(target<=q||target>=size||!boundaries[size_t(target)])return {};
                q=target;
            }
            if(tail_end<0||!safe_handlers(clock_pc,tail_end,enter,leave,lock))return {};
            for(const auto& edge:edges) {
                const int from=edge.first,to=edge.second;
                if(from>=work_begin&&from<end) {
                    if(to<work_begin||to>end)return {};
                } else if(from>=end&&from<tail_end) {
                    if(std::find(tail_branches.begin(),tail_branches.end(),from)==tail_branches.end())return {};
                } else if(to>clock_pc&&to<tail_end)return {};
            }
            return result;
        }
        // Explicit timestamp rewrites, monitor/condition waits and abnormal
        // work exits cannot silently become frame timing evidence.
        if(op==0xb3) {const auto key=field_key(cp(end+1));if(key<0||key==anchor_key)return {};}
        if((op>=0xac&&op<=0xb1)||op==0xbf||op==0xc2||op==0xc3||op==0xc4||
           (op==0xb6&&is_wait(cp(end+1))))return {};
    }
    return {};
}

// Asynchronous form has a separate source certificate. Only forward work
// branches are allowed, every target must be a decoded work boundary, and the
// final operation before elapsed is this.repaint(). The runtime still needs
// this exact request to finish painting while the original timed wait exists.
template<class OpLength,class IsClock,class IsWait,class IsYield,class IsIntField,class IsRepaint>
FrameWaitPattern recognize_async_frame_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,IsYield is_yield,
    IsIntField is_int_field,IsRepaint is_repaint) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto i32=[&](int p){return int32_t((uint32_t(cp(p))<<16)|uint32_t(cp(p+2)));};
    auto local=[&](int& p,int generic,int base) {
        if(p<0||p>=size)return -1;
        if(byte(p,generic)&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=base&&code[size_t(p)]<base+4)return int(code[size_t(p++)])-base;
        return -1;
    };
    auto period=[&](int& p) {
        FrameWaitValue v;
        if(byte(p,0x2a)&&byte(p+1,0xb4)&&p+4<size&&is_int_field(cp(p+2))&&byte(p+4,0x85)) {
            v.field=cp(p+2);p+=5;
        }
        return v;
    };
    if(!byte(clock_pc,0xb8)||clock_pc+2>=size||!is_clock(cp(clock_pc+1)))return {};
    FrameWaitPattern result;result.start_pc=clock_pc;
    int p=clock_pc+3;result.start.local=local(p,0x37,0x3f);
    if(result.start.local<0)return {};
    std::vector<int> boundaries,targets;
    int previous=-1,before_previous=-1;
    for(int n=0;n<256&&p<size;++n) {
        const int at=p,len=length(code,size_t(p)),op=code[size_t(p)];
        if(len<=0||len>size-p)return {};
        boundaries.push_back(at);p+=len;
        if(byte(at,0xb8)&&len==3&&is_clock(cp(at+1))) {
            if(before_previous<0||!byte(before_previous,0x2a)||previous!=at-3||!byte(previous,0xb6)||
               !is_repaint(cp(previous+1)))return {};
            for(int target:targets)if(target<=clock_pc||target>at||
                std::find(boundaries.begin(),boundaries.end(),target)==boundaries.end())return {};
            int q=p;
            if(local(q,0x16,0x1e)!=result.start.local||!byte(q++,0x65))return {};
            const bool duplicate=byte(q,0x5c);if(duplicate)++q;
            result.elapsed.local=local(q,0x37,0x3f);
            if(result.elapsed.local<0)return {};
            if(!duplicate&&local(q,0x16,0x1e)!=result.elapsed.local)return {};
            result.period=period(q);
            if(!result.period.field||!byte(q++,0x94)||!byte(q,0x9c)||q+2>=size)return {};
            const int ready=q+int16_t(cp(q+1));q+=3;
            if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
            const int lock=local(q,0x3a,0x4b);
            if(lock<0||!byte(q++,0xc2)||!byte(q++,0x2a)||!period(q).same(result.period)||
               local(q,0x16,0x1e)!=result.elapsed.local||!byte(q++,0x65)||!byte(q,0xb6)||q+2>=size||!is_wait(cp(q+1)))return {};
            result.wait_pc=q;q+=3;
            if(local(q,0x19,0x2a)!=lock||!byte(q++,0xc3))return {};
            bool loops=false;
            for(int jumps=0;jumps<5;++jumps) {
                if(!byte(q,0xa7)||q+2>=size)break;
                const int target=q+int16_t(cp(q+1));
                if(target>=0&&target<=clock_pc){loops=true;break;}
                q=target;
            }
            if(!loops||!byte(ready,0xb8)||ready+2>=size||!is_yield(cp(ready+1)))return {};
            result.end_pc=at;result.repaint_pc=previous;return result;
        }
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            const int target=at+int16_t(cp(at+1));if(target<=at)return {};targets.push_back(target);
        } else if(op==0xaa||op==0xab) {
            int q=(at+4)&~3;
            auto target=[&](int offset) {
                const int64_t to=int64_t(at)+i32(offset);
                if(to<=at||to>=size)return false;
                targets.push_back(int(to));return true;
            };
            if(!target(q))return {};
            const int64_t count=op==0xaa?int64_t(i32(q+8))-i32(q+4)+1:i32(q+4);
            if(count<0||count>size)return {};
            q+=op==0xaa?12:8;
            for(int i=0;i<count;++i)if(!target(q+i*(op==0xaa?4:8)+(op==0xaa?0:4)))return {};
        } else if((op>=0xa8&&op<=0xb1)||op==0xbf||op==0xc8||op==0xc9)return {};
        before_previous=previous;previous=at;
    }
    return {};
}

// Synchronous conditional-paint work with a local constant frame period.
// Work branches may only join decoded work instructions; they cannot bypass
// the elapsed/remainder wait. The timestamp local is immutable throughout work.
template<class OpLength,class IsClock,class IsWait,class IsYield>
FrameWaitPattern recognize_branched_frame_wait(const std::vector<uint8_t>& code,int clock_pc,
    OpLength length,IsClock is_clock,IsWait is_wait,IsYield is_yield) {
    const int size=int(code.size());
    auto byte=[&](int p,int op){return p>=0&&p<size&&code[size_t(p)]==op;};
    auto cp=[&](int p){return p>=0&&p+1<size?(int(code[size_t(p)])<<8)|code[size_t(p+1)]:0;};
    auto i32=[&](int p){return int32_t((uint32_t(cp(p))<<16)|uint32_t(cp(p+2)));};
    auto local=[&](int& p,int generic,int base) {
        if(p<0||p>=size)return -1;
        if(byte(p,generic)&&p+1<size){p+=2;return int(code[size_t(p-1)]);}
        if(code[size_t(p)]>=base&&code[size_t(p)]<base+4)return int(code[size_t(p++)])-base;
        return -1;
    };
    auto jump=[&](int p){return p+int16_t(cp(p+1));};
    if(!byte(clock_pc,0xb8)||clock_pc+2>=size||!is_clock(cp(clock_pc+1)))return {};
    FrameWaitPattern base;base.start_pc=clock_pc;base.branched=true;
    int begin=clock_pc+3;base.start.local=local(begin,0x37,0x3f);
    if(base.start.local<0)return {};
    std::vector<int> boundaries,targets;
    for(int p=begin,n=0;p<size&&n<256;++n) {
        const int at=p,len=length(code,size_t(p)),op=code[size_t(p)];
        if(len<=0||len>size-p)return {};
        boundaries.push_back(at);p+=len;
        if(byte(at,0xb8)&&len==3&&is_clock(cp(at+1))) {
            // Statistics clocks are not elapsed clocks unless their immediate
            // value flow subtracts this exact immutable start timestamp.
            int q=p;
            if(local(q,0x16,0x1e)==base.start.local&&byte(q++,0x65)) {
                auto result=base;result.end_pc=at;
                result.elapsed.local=local(q,0x37,0x3f);
                if(result.elapsed.local<0||result.elapsed.local==base.start.local||
                   result.elapsed.local==base.start.local+1)return {};
                int period=0;
                if(byte(q,0x10)&&q+1<size){period=int8_t(code[size_t(q+1)]);q+=2;}
                else if(byte(q,0x11)&&q+2<size){period=int16_t(cp(q+1));q+=3;}
                else return {};
                result.period_ms=period;result.period_local=local(q,0x36,0x3b);
                if(period<8||period>120||result.period_local<0||
                   result.period_local==base.start.local||result.period_local==base.start.local+1||
                   result.period_local==result.elapsed.local||result.period_local==result.elapsed.local+1)return {};
                if(local(q,0x16,0x1e)!=result.elapsed.local||local(q,0x15,0x1a)!=result.period_local||
                   !byte(q++,0x85)||!byte(q++,0x94)||!byte(q,0x9c)||q+2>=size)return {};
                const int ready=jump(q);q+=3;
                if(!byte(q++,0x2a)||!byte(q++,0x59))return {};
                const int lock=local(q,0x3a,0x4b);
                if(lock<0||!byte(q++,0xc2)||!byte(q++,0x2a)||local(q,0x15,0x1a)!=result.period_local||
                   !byte(q++,0x85)||local(q,0x16,0x1e)!=result.elapsed.local||!byte(q++,0x65)||
                   !byte(q,0xb6)||q+2>=size||!is_wait(cp(q+1)))return {};
                result.wait_pc=q;q+=3;
                if(local(q,0x19,0x2a)!=lock||!byte(q++,0xc3))return {};
                for(int n=0;n<5&&q!=ready;++n) {
                    if(!byte(q,0xa7)||q+2>=size)return {};
                    const int next=jump(q);if(next<=q||next>ready)return {};q=next;
                }
                if(q!=ready)return {};
                // Some compilers retain a dead Thread receiver before yield.
                int dead=q;
                if(local(dead,0x19,0x2a)>=0&&byte(dead,0x57))q=dead+1;
                if(!byte(q,0xb8)||q+2>=size||!is_yield(cp(q+1)))return {};
                result.yield_pc=q;q+=3;
                if(!byte(q,0xa7)||q+2>=size||jump(q)<0||jump(q)>clock_pc)return {};
                for(int target:targets)if(target>at||
                    std::find(boundaries.begin(),boundaries.end(),target)==boundaries.end())return {};
                return result;
            }
        }
        // All stores to either slot of the long start local invalidate the
        // source proof, including narrower stores, iinc and wide operations.
        int stored=-1,width=1;
        for(int kind=0;kind<5;++kind) {
            int q=at;const int slot=local(q,0x36+kind,0x3b+kind*4);
            if(slot>=0){stored=slot;width=(kind==1||kind==3)?2:1;break;}
        }
        if(op==0x84&&at+1<size)stored=code[size_t(at+1)];
        if(op==0xc4)return {};
        if(stored>=0&&stored<=base.start.local+1&&stored+width>base.start.local)return {};
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(len!=3)return {};
            const int target=jump(at);
            if(op==0xa7&&target>=0&&target<=clock_pc)continue;
            if(target<=at||target>=size)return {};
            targets.push_back(target);
        } else if(op==0xaa||op==0xab) {
            int q=(at+4)&~3;
            auto target=[&](int offset) {
                if(offset<0||offset+3>=size)return false;
                const int64_t to=int64_t(at)+i32(offset);
                if(to<=at||to>=size)return false;targets.push_back(int(to));return true;
            };
            if(!target(q)||q+11>=size)return {};
            const int64_t count=op==0xaa?int64_t(i32(q+8))-i32(q+4)+1:i32(q+4);
            if(count<0||count>size)return {};
            q+=op==0xaa?12:8;
            for(int n=0;n<count;++n)if(!target(q+n*(op==0xaa?4:8)+(op==0xaa?0:4)))return {};
        } else if((op>=0xa8&&op<=0xb1)||op==0xbf||op==0xc8||op==0xc9||op==0xc2||op==0xc3)return {};
        if((op==0xb6||op==0xb8)&&len==3&&(is_wait(cp(at+1))||is_yield(cp(at+1))))return {};
    }
    return {};
}
