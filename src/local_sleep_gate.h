#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <string_view>
#include <vector>

enum class LocalSleepCall {Clock,Sleep,Repaint,Trace,Notify,Yield};
struct LocalSleepGatePattern {
    int kind=0,start_pc=-1,anchor_store_pc=-1,anchor_local=-1,repaint_pc=-1;
    int poll_pc=-1,poll_begin=-1,sleep_const_pc=-1,sleep_pc=-1,sleep_after=-1;
    int flag_sleep_const_pc=-1,flag_sleep_pc=-1,flag_sleep_after=-1,flag_test_pc=-1;
    int elapsed_local=-1,ready_pc=-1,tail_end=-1,flag_field=-1,skip_field=-1;
    int period_cp=0,stop_cp=0,yield_pc=-1;
    int published_anchor_slot=-1,published_run_slot=-1,published_draw_slot=-1,compare_pc=-1;
    int first_poll_pc=-1,published_ack_slot=-1;
    int64_t period_ms=0,sleep_ms=0,flag_sleep_ms=0;
    bool yield_60_only=false;
    bool acknowledged_repaint() const {return kind==4;}
    bool yield_deadline() const {return yield_pc>=0;}
    bool published_repaint() const {return compare_pc>=0;}
    bool valid() const {return kind!=0&&start_pc>=0&&(sleep_pc>=0||yield_deadline()||published_repaint());}
};

// Repaint acknowledgement and the subsequent 66 ms elapsed-time poll.
// The original sleep, check, yield and Java clock stores all execute.
template<class Call,class Field,class Constant,class Handlers,class Catch>
LocalSleepGatePattern recognize_acknowledged_repaint_gate(const std::vector<uint8_t>& code,int flags,
        Call call,Field field,Constant constant,const Handlers& handlers,Catch caught) {
    if(code.size()!=156||flags!=0x0011||handlers.size()!=1)return {};
    constexpr int16_t shape[]={
        0x2a,0x04,0xb6,-1,-1,0xa7,0x00,0x8b,0xb2,-1,-1,0x9a,0x00,0x85,0xb8,-1,
        -1,0xb3,-1,-1,0x03,0xb3,-1,-1,0x2a,0xb6,-1,-1,0xa7,0x00,0x0d,0x14,
        -1,-1,0xb8,-1,-1,0xa7,0x00,0x04,0x57,0xb2,-1,-1,0x99,0xff,0xf3,0xb8,
        -1,-1,0xb2,-1,-1,0x65,0xb3,-1,-1,0xa7,0x00,0x10,0xb8,-1,-1,0xb8,
        -1,-1,0xb2,-1,-1,0x65,0xb3,-1,-1,0xb2,-1,-1,0x09,0x94,0x9e,0x00,
        0x0d,0xb2,-1,-1,0x14,-1,-1,0x94,0x9b,0xff,0xe4,0xb8,-1,-1,0x40,0xb2,
        -1,-1,0x10,0x0a,0xa0,0x00,0x2c,0xb2,-1,-1,0x9a,0x00,0x26,0x1f,0xb2,-1,
        -1,0x94,0x9e,0x00,0x1e,0x1f,0xb2,-1,-1,0x65,0x14,-1,-1,0x94,0x9c,0x00,
        0x12,0xb2,-1,-1,0x05,0x5c,0x2e,0x85,0x1f,0xb2,-1,-1,0x65,0x61,0x88,0x4f,
        0xb2,-1,-1,0x10,0x0d,0xa0,0xff,0x73,0xb8,-1,-1,0xb1,
    };
    for(size_t i=0;i<code.size();++i)if(shape[i]>=0&&shape[i]!=code[i])return {};
    const auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto& h=handlers.front();
    if(h.start!=31||h.end!=37||h.pc!=40||!caught(h.catch_cp)||
       !call(cp(2),"javax/microedition/lcdui/Canvas","setFullScreenMode","(Z)V")||
       !call(cp(25),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(34),"java/lang/Thread","sleep","(J)V")||
       !call(cp(60),"java/lang/Thread","yield","()V")||
       constant(cp(31))!=60||constant(cp(84))!=66||constant(cp(122))!=1000)return {};
    for(int pc:{14,47,63,91})if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
    const int anchor=field(cp(17),"J"),elapsed=field(cp(54),"J"),ack=field(cp(21),"Z");
    const int hold=field(cp(8),"Z"),state=field(cp(95),"I");
    if(!anchor||!elapsed||anchor==elapsed||!ack||!hold||ack==hold||!state||
       field(cp(41),"Z")!=ack||!field(cp(103),"Z")||!field(cp(129),"[I")||field(cp(144),"I")!=state)return {};
    for(int pc:{50,66,110,118,137})if(field(cp(pc),"J")!=anchor)return {};
    for(int pc:{70,73,81})if(field(cp(pc),"J")!=elapsed)return {};
    LocalSleepGatePattern p;
    p.kind=4;p.start_pc=14;p.anchor_store_pc=17;p.repaint_pc=25;
    p.poll_begin=63;p.poll_pc=63;p.first_poll_pc=47;p.compare_pc=87;p.yield_pc=60;p.period_ms=66;
    p.flag_sleep_pc=34;p.flag_sleep_ms=60;
    p.published_anchor_slot=anchor-1;p.published_draw_slot=hold-1;p.published_run_slot=state-1;
    p.published_ack_slot=ack-1;
    return p;
}

// The sampled clock is consumed by lcmp; it has no other Java observer.
// Certify the preceding repaint and the entire loop including the handler.
template<class IsCall,class IsBooleanField,class Constant,class Handlers,class IsCatch>
LocalSleepGatePattern recognize_repaint_yield_gate(const std::vector<uint8_t>& code,
        IsCall call,IsBooleanField field,Constant constant,const Handlers& handlers,IsCatch caught) {
    static constexpr int operand=-1;
    static constexpr int16_t shape[]={
        0xb2,operand,operand,0x9a,0,32,0xb8,operand,operand,0x14,operand,operand,0x61,0x40,
        0x2a,0xb6,operand,operand,0x1f,0xb8,operand,operand,0x94,0x9e,0,9,
        0xb8,operand,operand,0xa7,0xff,0xf5,0xa7,0xff,0xe0,
        0xa7,0,4,0x57,0xb2,operand,operand,0xb6,operand,operand,0xb1,
    };
    static constexpr int16_t post_test_shape[]={
        0xa7,0,29,0xb8,operand,operand,0x14,operand,operand,0x61,0x40,0x2a,0xb6,operand,operand,0xa7,0,6,
        0xb8,operand,operand,0x1f,0xb8,operand,operand,0x94,0x9d,0xff,0xf8,0xb2,operand,operand,0x99,0xff,0xe3,
        0xa7,0,4,0x57,0xb2,operand,operand,0xb6,operand,operand,0xb1,
    };
    static_assert(sizeof(shape)==sizeof(post_test_shape));
    constexpr size_t full_size=sizeof(shape)/sizeof(*shape);
    const bool direct=code.size()==full_size-3;
    if((!direct&&code.size()!=full_size)||handlers.size()!=1)return {};
    const bool post_test=code[0]==0xa7;
    if(direct&&post_test)return {};
    const int leave=direct?32:35,handler=leave+3;
    const bool stores_exception=!post_test&&code[handler]==0x4c;
    const auto& bytes=post_test?post_test_shape:shape;
    for(size_t i=0;i<code.size();++i) {
        int expected=bytes[direct&&i>=32?i+3:i];
        if(direct&&i==5)expected=29; // stop flag branches to the shorter exit
        if(direct&&i==24)expected=0xff;
        if(direct&&i==25)expected=0xe9; // completed deadline branches back to the stop flag
        if(stores_exception&&i==size_t(handler))expected=0x4c;
        if(expected!=operand&&code[i]!=expected)return {};
    }
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto& h=handlers.front();
    LocalSleepGatePattern p;
    p.kind=1;p.start_pc=post_test?3:6;p.anchor_store_pc=post_test?10:13;p.anchor_local=1;
    p.repaint_pc=post_test?12:15;p.poll_begin=post_test?21:18;p.poll_pc=p.poll_begin+1;
    p.yield_pc=post_test?18:26;p.ready_pc=p.tail_end=post_test?29:direct?0:32;
    p.stop_cp=cp(post_test?29:0);p.period_ms=70;
    p.yield_60_only=direct||stores_exception;
    if(h.start!=0||h.end!=leave||h.pc!=handler||!caught(h.catch_cp)||!field(p.stop_cp)||
       !call(cp(p.start_pc),LocalSleepCall::Clock)||cp(p.poll_pc)!=cp(p.start_pc)||
       constant(cp(p.start_pc+3))!=p.period_ms||!call(cp(p.repaint_pc),LocalSleepCall::Repaint)||
       !call(cp(p.yield_pc),LocalSleepCall::Yield))return {};
    return p;
}

// A synchronized repaint loop uses a live static period and signals the Canvas
// between requesting a frame and polling its local deadline. Keep the native
// notify, both exception paths, the loop backedge, and all Java clock reads.
template<class IsCall,class IsField,class Constant,class Handlers,class IsCatch>
LocalSleepGatePattern recognize_notified_sleep_gate(const std::vector<uint8_t>& code,IsCall call,
        IsField field,Constant constant,const Handlers& handlers,IsCatch caught) {
    static constexpr int operand=-1;
    static constexpr int16_t shape[]={
        // Exit flag, then deadline = clock() + the current frame period.
        0xb2,operand,operand,0x9a,0,48,0xb8,operand,operand,0xb2,operand,operand,0x85,0x61,0x40,
        // this.repaint(); this.notifyAll();
        0x2a,0xb6,operand,operand,0x2a,0xb6,operand,operand,
        // while (deadline > clock()) sleep(short_delay), with its retry.
        0x1f,0xb8,operand,operand,0x94,0x9e,0,20,0x14,operand,operand,
        0xb8,operand,operand,0xa7,0xff,0xf2,0x4e,0x2d,0xb6,operand,operand,0xa7,0xff,0xea,
        // Return to the loop header, or take the original exit path.
        0xa7,0xff,0xd0,0xa7,0,4,0x4c,0xb2,operand,operand,0xb6,operand,operand,0xb1,
    };
    if(code.size()!=sizeof(shape)/sizeof(*shape)||handlers.size()!=2)return {};
    for(size_t i=0;i<code.size();++i)if(shape[i]!=operand&&code[i]!=shape[i])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto handler=[&](size_t i,int start,int end,int entry){
        const auto& h=handlers[i];return h.start==start&&h.end==end&&h.pc==entry&&caught(h.catch_cp);
    };
    if(!handler(0,31,37,40)||!handler(1,0,51,54)||!field(cp(0),"Z")||!field(cp(9),"I")||
       !call(cp(6),LocalSleepCall::Clock)||cp(24)!=cp(6)||!call(cp(16),LocalSleepCall::Repaint)||
       !call(cp(20),LocalSleepCall::Notify)||!call(cp(34),LocalSleepCall::Sleep)||
       !call(cp(42),LocalSleepCall::Trace))return {};
    const auto delay=constant(cp(31));if(delay<1||delay>20)return {};
    LocalSleepGatePattern p;
    p.kind=1;p.start_pc=6;p.anchor_store_pc=14;p.anchor_local=1;p.repaint_pc=16;
    p.poll_begin=23;p.poll_pc=24;p.sleep_const_pc=31;p.sleep_pc=34;p.sleep_after=37;
    p.ready_pc=p.tail_end=48;p.sleep_ms=delay;p.period_cp=cp(9);p.stop_cp=cp(0);
    return p;
}

// Structural certificate only. Runtime separately proves the local sample,
// exact frame/cycle identity, completed owned repaint, monitor state and clock
// receipt. Calls/fields/constants are resolved by the VM; handler entries use
// start/end/pc/catch_cp. No bytecode, branch or exception path is rewritten.
template<class Length,class IsCall,class IsBooleanField,class Constant,class Handlers,class IsCatch>
LocalSleepGatePattern recognize_local_sleep_gate(const std::vector<uint8_t>& c,int start_pc,
        Length length,IsCall is_call,IsBooleanField is_boolean_field,Constant constant,
        const Handlers& handlers,IsCatch is_catch) {
    if(c.empty()||c.size()>65535)return {};
    if((start_pc==3||start_pc==6)&&(c.size()==43||c.size()==46)){
        const auto yield=recognize_repaint_yield_gate(c,is_call,is_boolean_field,constant,handlers,is_catch);
        if(yield.valid()&&yield.start_pc==start_pc)return yield;
    }
    const int n=int(c.size());
    auto op=[&](int p,int b){return p>=0&&p<n&&c[size_t(p)]==b;};
    auto cp=[&](int p){return p>=0&&p+1<n?(int(c[size_t(p)])<<8)|c[size_t(p+1)]:-1;};
    auto jump=[&](int p){return p>=0&&p+2<n?p+int16_t(cp(p+1)):-1;};
    std::vector<int> boundary(size_t(n)+1,0);
    std::vector<std::pair<int,int>> edges,allowed;
    for(int p=0;p<n;) {
        const int b=c[size_t(p)],len=length(c,p);
        if(len<=0||len>n-p||b>=0xca||b==0xba)return {};
        boundary[size_t(p)]=len;
        if((b>=0x99&&b<=0xa7)||b==0xc6||b==0xc7){
            if(len!=3)return {};
            edges.emplace_back(p,jump(p));
        } else if(b==0xa8||b==0xa9||b==0xaa||b==0xab||b==0xc2||b==0xc3||b==0xc4||b==0xc8||b==0xc9)return {};
        p+=len;
    }
    boundary[size_t(n)]=1;
    auto instruction=[&](int p){return p>=0&&p<n&&boundary[size_t(p)]!=0;};
    for(const auto& e:edges)if(!instruction(e.second))return {};
    for(const auto& h:handlers)if(h.start<0||h.end<=h.start||h.end>n||!instruction(h.start)||
        !boundary[size_t(h.end)]||!instruction(h.pc))return {};
    if(!instruction(start_pc))return {};
    auto local=[&](int& p,int generic,int compact){
        if(!instruction(p))return -1;
        const int b=c[size_t(p++)];
        if(b>=compact&&b<compact+4)return b-compact;
        return b==generic&&p<n?int(c[size_t(p++)]):-1;
    };
    auto invoke=[&](int& p,int b,LocalSleepCall kind){
        if(!op(p,b)||!is_call(cp(p+1),kind))return false;
        p+=3;return true;
    };
    auto long_value=[&](int& p)->int64_t {
        if(op(p,0x09)||op(p,0x0a))return c[size_t(p++)]-0x09;
        if(op(p,0x14)&&p+2<n){const auto v=constant(cp(p+1));p+=3;return v;}
        return -1;
    };
    auto branch=[&](int& p,int b,int target){
        if(!op(p,b)||jump(p)!=target)return false;
        allowed.emplace_back(p,target);p+=3;return true;
    };
    auto field=[&](int& p,int b){
        if(!op(p,b)||!is_boolean_field(cp(p+1)))return -1;
        const int value=cp(p+1);p+=3;return value;
    };
    LocalSleepGatePattern r;r.start_pc=start_pc;
    int p=start_pc;if(!invoke(p,0xb8,LocalSleepCall::Clock))return {};
    int q=p;const int64_t possible_period=long_value(q);
    if(possible_period>=8&&possible_period<=120&&op(q,0x61)){
        r.kind=1;r.period_ms=possible_period;p=q+1;
    }else r.kind=2;
    r.anchor_store_pc=p;r.anchor_local=local(p,0x37,0x3f);
    if(r.anchor_local<=0)return {};
    auto safe_catch_local=[&](int v){return v>0&&v!=r.anchor_local&&v!=r.anchor_local+1;};
    struct Retry {int start,end,pc;};std::vector<Retry> retries;
    // The only admitted exceptional entries are the actual original sleep
    // catches. Their trace/store/pop and backedge still execute in Java.
    auto retry=[&](int begin,int after,int& at,int target)->bool {
        bool found=false;
        for(const auto& h:handlers)if(h.start==begin&&h.end==after&&h.pc==at){
            if(found||h.catch_cp<=0||!is_catch(h.catch_cp))return false;
            found=true;
        }
        if(!found)return true;
        const int entry=at;
        if(op(at,0x57))++at;
        else if(op(at,0x59)) {
            ++at;const int v=local(at,0x3a,0x4b);
            if(!safe_catch_local(v)||!invoke(at,0xb6,LocalSleepCall::Trace))return false;
        } else {
            const int v=local(at,0x3a,0x4b);if(!safe_catch_local(v))return false;
            int load=at;
            if(local(load,0x19,0x2a)==v){at=load;if(!invoke(at,0xb6,LocalSleepCall::Trace))return false;}
        }
        if(at!=target&&!branch(at,0xa7,target))return false;
        retries.push_back({begin,after,entry});return true;
    };
    if(r.kind==2) {
        // Optional skip flag is separate from the completion flag. Both
        // branches are preserved; only a real completed repaint earns credit.
        q=p;
        if(op(q++,0x2a)) {
            const int skip=field(q,0xb4);
            if(skip>=0&&op(q,0x9a)){r.skip_field=skip;allowed.emplace_back(q,jump(q));p=q+3;}
        }
        if(!op(p++,0x2a)||!op(p++,0x03))return {};
        r.flag_field=field(p,0xb5);if(r.flag_field<0||r.flag_field==r.skip_field)return {};
    }
    if(!op(p++,0x2a))return {};
    r.repaint_pc=p;if(!invoke(p,0xb6,LocalSleepCall::Repaint))return {};
    if(r.kind==2) {
        // Original obfuscator layout: goto test; sleep; catch; test; ifeq sleep.
        // javac layout: test; ifne poll; sleep; catch; goto test.
        bool first_test=!op(p,0xa7);int poll_target=-1;
        if(!first_test){r.flag_test_pc=jump(p);if(!branch(p,0xa7,r.flag_test_pc))return {};}
        else {
            r.flag_test_pc=p;
            if(!op(p++,0x2a)||field(p,0xb4)!=r.flag_field||!op(p,0x9a))return {};
            poll_target=jump(p);if(!branch(p,0x9a,poll_target))return {};
        }
        r.flag_sleep_const_pc=p;r.flag_sleep_ms=long_value(p);
        if(r.flag_sleep_ms<1||r.flag_sleep_ms>20)return {};
        r.flag_sleep_pc=p;if(!invoke(p,0xb8,LocalSleepCall::Sleep))return {};
        r.flag_sleep_after=p;if(!branch(p,0xa7,r.flag_test_pc))return {};
        if(!retry(r.flag_sleep_const_pc,r.flag_sleep_after,p,r.flag_test_pc))return {};
        if(!first_test) {
            if(p!=r.flag_test_pc||!op(p++,0x2a)||field(p,0xb4)!=r.flag_field||
                !branch(p,0x99,r.flag_sleep_const_pc))return {};
        }else if(p!=poll_target)return {};
        r.poll_begin=r.poll_pc=p;
        if(r.skip_field>=0){
            // Exactly the skip edge recorded before the flag reset.
            if(allowed.empty()||allowed.front().second!=r.poll_pc)return {};
        }
        if(!invoke(p,0xb8,LocalSleepCall::Clock)||local(p,0x16,0x1e)!=r.anchor_local||
            !op(p++,0x65)||!op(p++,0x5c))return {};
        r.elapsed_local=local(p,0x37,0x3f);
        if(r.elapsed_local<=0||(r.elapsed_local<=r.anchor_local+1&&r.anchor_local<=r.elapsed_local+1)||
            !op(p++,0x09)||!op(p++,0x94)||!op(p,0x9b))return {};
        r.ready_pc=jump(p);if(!branch(p,0x9b,r.ready_pc)||local(p,0x16,0x1e)!=r.elapsed_local)return {};
        r.period_ms=long_value(p);
        if(r.period_ms<8||r.period_ms>120||!op(p++,0x94)||!branch(p,0x9c,r.ready_pc))return {};
    }else {
        r.poll_begin=p;if(local(p,0x16,0x1e)!=r.anchor_local)return {};
        r.poll_pc=p;if(!invoke(p,0xb8,LocalSleepCall::Clock)||!op(p++,0x94)||!op(p,0x9e))return {};
        r.ready_pc=jump(p);if(!branch(p,0x9e,r.ready_pc))return {};
    }
    r.sleep_const_pc=p;r.sleep_ms=long_value(p);
    if(r.sleep_ms<1||r.sleep_ms>20)return {};
    r.sleep_pc=p;if(!invoke(p,0xb8,LocalSleepCall::Sleep))return {};
    r.sleep_after=p;if(!branch(p,0xa7,r.poll_begin)||!retry(r.sleep_const_pc,r.sleep_after,p,r.poll_begin))return {};
    r.tail_end=p;
    if(!instruction(r.ready_pc)||(r.kind==1&&r.ready_pc!=r.tail_end)||
        (r.ready_pc>r.start_pc&&r.ready_pc<r.tail_end))return {};
    // No ordinary jump can enter mid-certificate, even if its source is
    // unreachable today. A new cycle must re-execute the anchor clock/store.
    for(const auto& e:edges){
        const bool inside=e.first>=r.start_pc&&e.first<r.tail_end;
        bool known=false;for(const auto& a:allowed)if(a==e){known=true;break;}
        if(inside&&!known)return {};
        if(!inside&&e.second>r.start_pc&&e.second<r.tail_end)return {};
    }
    for(const auto& h:handlers)if(h.pc>=r.start_pc&&h.pc<r.tail_end){
        bool known=false;for(const auto& a:retries)if(h.start==a.start&&h.end==a.end&&h.pc==a.pc){known=true;break;}
        if(!known)return {};
    }
    return r;
}
