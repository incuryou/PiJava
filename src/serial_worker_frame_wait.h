#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

constexpr int serial_worker_enqueue_pc=11;
constexpr int serial_worker_sleep_pc=54;
constexpr int serial_worker_helper_call_pc=4;

enum class SerialWorkerLayout { EnqueueBeforeSleep, InlineSleep, SleepHelper, StaticInlineSleep, StaticSleepHelper };

constexpr bool serial_worker_static_period(SerialWorkerLayout layout) {
    return layout==SerialWorkerLayout::EnqueueBeforeSleep||layout==SerialWorkerLayout::StaticInlineSleep||
        layout==SerialWorkerLayout::StaticSleepHelper;
}

constexpr bool serial_worker_split(SerialWorkerLayout layout) {
    return layout==SerialWorkerLayout::SleepHelper||layout==SerialWorkerLayout::StaticSleepHelper;
}

constexpr int serial_worker_enqueue_site(SerialWorkerLayout layout) {
    switch(layout) {
    case SerialWorkerLayout::InlineSleep: return 69;
    case SerialWorkerLayout::StaticInlineSleep: return 65;
    case SerialWorkerLayout::SleepHelper:
    case SerialWorkerLayout::StaticSleepHelper: return 15;
    default: return serial_worker_enqueue_pc;
    }
}

constexpr int serial_worker_sleep_site(SerialWorkerLayout layout) {
    switch(layout) {
    case SerialWorkerLayout::InlineSleep: return 47;
    case SerialWorkerLayout::SleepHelper: return 42;
    case SerialWorkerLayout::StaticInlineSleep:
    case SerialWorkerLayout::StaticSleepHelper: return 43;
    default: return serial_worker_sleep_pc;
    }
}

struct SerialWorkerWaitPattern {
    int display=0,canvas=0,now=0,last=0,period=0,running=0;
    SerialWorkerLayout layout=SerialWorkerLayout::EnqueueBeforeSleep;
    int helper=0;
    explicit operator bool() const {return display>0;}
};

template<size_t N>
bool serial_worker_code_matches(const std::vector<uint8_t>& code,const int16_t (&shape)[N]) {
    if(code.size()!=N)return false;
    for(size_t pc=0;pc<N;++pc)if(shape[pc]>=0&&code[pc]!=shape[pc])return false;
    return true;
}

// Constant-pool roles are resolved by the runtime. Aliased clock fields and
// alternate control flow cannot certify the worker's authored remainder.
template<class Handlers,class IsCatch,class IsCall>
SerialWorkerWaitPattern recognize_serial_worker_wait(const std::vector<uint8_t>& code,
        const Handlers& handlers,IsCatch caught,IsCall call) {
    constexpr int cp_byte=-1;
    auto cp=[&](int pc){return int(code[pc+1])<<8|code[pc+2];};
    auto enqueue=[&](int pc){return call(cp(pc),"javax/microedition/lcdui/Display","callSerially","(Ljava/lang/Runnable;)V");};
    auto clock=[&](int pc){return call(cp(pc),"java/lang/System","currentTimeMillis","()J");};
    auto sleep=[&](int pc){return call(cp(pc),"java/lang/Thread","sleep","(J)V");};
    if(code.size()==28) {
        static constexpr int16_t loop[]={
            0xa7,0,0x13,0x2a,0xb7,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,
            0xb6,cp_byte,cp_byte,0,0x2a,0xb4,cp_byte,cp_byte,0x9a,0xff,0xec,0,0xb1,
        };
        if(!handlers.empty()||!serial_worker_code_matches(code,loop)||!enqueue(15))return {};
        return {cp(8),cp(12),0,0,0,cp(20),SerialWorkerLayout::SleepHelper,cp(serial_worker_helper_call_pc)};
    }
    if(code.size()==80) {
        static constexpr int16_t loop[]={
            0xa7,0,0x48,0x2a,0x59,0x4c,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,
            0x2b,0xb4,cp_byte,cp_byte,0x65,0x2b,0xb4,cp_byte,cp_byte,0x94,0x9c,0,0x1c,0x2b,0xb4,cp_byte,cp_byte,
            0xb4,cp_byte,cp_byte,0x85,0x2b,0xb4,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,0x65,0x65,0xb8,cp_byte,cp_byte,
            0xa7,0,4,0x57,0x2b,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x2a,
            0xb4,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x9a,0xff,0xb7,0xb1,
        };
        if(handlers.size()!=1||!serial_worker_code_matches(code,loop))return {};
        const auto& h=handlers.front();
        if(h.start!=29||h.end!=50||h.pc!=53||!caught(h.catch_cp))return {};
        const int now=cp(9),last=cp(17),canvas=cp(30);
        if(now==last||now!=cp(13)||now!=cp(22)||now!=cp(38)||last!=cp(42)||last!=cp(58)||canvas!=cp(66)||
           cp(6)!=cp(55)||!clock(6)||!sleep(47)||!enqueue(69))return {};
        return {cp(62),canvas,now,last,cp(33),cp(73),SerialWorkerLayout::InlineSleep};
    }
    if(code.size()==76&&code[3]==0x2a&&code[4]==0x59) {
        static constexpr int16_t loop[]={
            0xa7,0,0x44,0x2a,0x59,0x4c,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,
            0x2b,0xb4,cp_byte,cp_byte,0x65,0x2b,0xb4,cp_byte,cp_byte,0x94,0x9c,0,0x18,0xb2,cp_byte,cp_byte,
            0x85,0x2b,0xb4,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,0x65,0x65,0xb8,cp_byte,cp_byte,
            0xa7,0,4,0x57,0x2b,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x2a,
            0xb4,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x9a,0xff,0xbb,0xb1,
        };
        if(handlers.size()!=1||!serial_worker_code_matches(code,loop))return {};
        const auto& h=handlers.front();
        const int now=cp(9),last=cp(17);
        if(h.start!=29||h.end!=46||h.pc!=49||!caught(h.catch_cp)||now==last||now!=cp(13)||now!=cp(22)||
           now!=cp(34)||last!=cp(38)||last!=cp(54)||cp(6)!=cp(51)||!clock(6)||!sleep(43)||!enqueue(65))return {};
        return {cp(58),cp(62),now,last,cp(29),cp(69),SerialWorkerLayout::StaticInlineSleep};
    }
    static constexpr int16_t shape[]={
        0xa7,0,0x44,0x2a,0xb4,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0x2a,0x59,0x4c,
        0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,0x2b,0xb4,cp_byte,cp_byte,0x65,
        0x2b,0xb4,cp_byte,cp_byte,0x94,0x9c,0,0x18,0xb2,cp_byte,cp_byte,0x85,0x2b,0xb4,cp_byte,cp_byte,
        0x2b,0xb4,cp_byte,cp_byte,0x65,0x65,0xb8,cp_byte,cp_byte,0xa7,0,0x04,0x57,0x2b,0xb8,cp_byte,cp_byte,
        0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x9a,0xff,0xbb,0xb1,
    };
    if(handlers.size()!=1||!serial_worker_code_matches(code,shape))return {};
    static_assert(sizeof(shape)/sizeof(*shape)==76);
    const auto& h=handlers.front();
    if(h.start!=40||h.end!=57||h.pc!=60||!caught(h.catch_cp))return {};
    const int now=cp(20),last=cp(28);
    if(now==last||now!=cp(24)||now!=cp(33)||now!=cp(45)||last!=cp(49)||last!=cp(65)||
       cp(17)!=cp(62)||!clock(17)||!enqueue(serial_worker_enqueue_pc)||!sleep(serial_worker_sleep_pc))return {};
    return {cp(4),cp(8),now,last,cp(40),cp(69)};
}

template<class Handlers,class IsCatch,class IsCall>
bool recognize_serial_worker_sleep_helper(SerialWorkerWaitPattern& pattern,const std::vector<uint8_t>& code,
        const Handlers& handlers,IsCatch caught,IsCall call) {
    constexpr int cp=-1;
    static constexpr int16_t helper[]={
        0x2a,0xb8,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x65,0x2a,0xb4,cp,cp,0x94,0x9c,0,0x21,
        0x2a,0xb4,cp,cp,0xb4,cp,cp,0x85,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x65,0x65,0xb8,cp,cp,0,0xa7,0,7,
        0x4c,0xa7,0,3,0,0x2a,0xb8,cp,cp,0xb5,cp,cp,0,0xb1,
    };
    static constexpr int16_t static_helper[]={
        0x2a,0xb8,cp,cp,0xb5,cp,cp,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x65,0x2a,0xb4,cp,cp,0x94,0x9c,0,0x22,
        0x2a,0xb4,cp,cp,0x57,0xb2,cp,cp,0x85,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x65,0x65,0xb8,cp,cp,0,0xa7,0,7,
        0x4c,0xa7,0,3,0,0x2a,0xb8,cp,cp,0xb5,cp,cp,0,0xb1,
    };
    const bool is_static=serial_worker_code_matches(code,static_helper);
    if(handlers.size()!=1||(!is_static&&!serial_worker_code_matches(code,helper)))return false;
    const int shift=is_static?1:0;
    const auto& h=handlers.front();
    if(h.start!=24||h.end!=46+shift||h.pc!=49+shift||!caught(h.catch_cp))return false;
    auto operand=[&](int pc){return int(code[pc+1])<<8|code[pc+2];};
    const int now=operand(4),last=operand(12);
    if(now==last||now!=operand(8)||now!=operand(17)||now!=operand(33+shift)||last!=operand(37+shift)||
       last!=operand(58+shift)||operand(25)!=pattern.canvas||operand(1)!=operand(55+shift)||
       !call(operand(1),"java/lang/System","currentTimeMillis","()J")||
       !call(operand(42+shift),"java/lang/Thread","sleep","(J)V"))return false;
    pattern.now=now;
    pattern.last=last;
    pattern.period=operand(28+shift);
    if(is_static)pattern.layout=SerialWorkerLayout::StaticSleepHelper;
    return true;
}

// Both callbacks retain their input-repeat check, actor update and native repaint.
inline bool serial_worker_instance_callback_shape(const std::vector<uint8_t>& code,SerialWorkerLayout layout) {
    constexpr int cp=-1;
    static constexpr int16_t split[]={
        0xb2,cp,cp,0x9a,0,0x2e,0xb2,cp,cp,0x99,0,0x28,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x85,0x61,0xb8,cp,cp,
        0x94,0x9c,0,0x17,0x2a,0xb4,cp,cp,0xb2,cp,cp,0xb9,cp,cp,2,0,0x2a,0xb8,cp,cp,0xb5,cp,cp,0,
        0x2a,0xb4,cp,cp,0xc6,0,0x0c,0x2a,0xb4,cp,cp,0xb9,cp,cp,1,0,0x2a,0xb6,cp,cp,0x2a,4,0xb5,cp,cp,0,0xb1,
    };
    static constexpr int16_t inlined[]={
        0xb2,cp,cp,0x9a,0,0x2b,0xb2,cp,cp,0x99,0,0x25,0x2a,0xb4,cp,cp,0x2a,0xb4,cp,cp,0x85,0x61,0xb8,cp,cp,
        0x94,0x9c,0,0x14,0x2a,0xb4,cp,cp,0xb2,cp,cp,0xb6,cp,cp,0x2a,0xb8,cp,cp,0xb5,cp,cp,
        0x2a,0xb4,cp,cp,0xc6,0,0x0a,0x2a,0xb4,cp,cp,0xb6,cp,cp,0x2a,0xb6,cp,cp,0xb1,
    };
    return layout==SerialWorkerLayout::SleepHelper?serial_worker_code_matches(code,split):
        layout==SerialWorkerLayout::InlineSleep&&serial_worker_code_matches(code,inlined);
}

template<class Handlers,class Length>
int serial_worker_callback_tail(const std::vector<uint8_t>& code,const Handlers& handlers,Length length,
        bool padded=false) {
    if(padded?code.size()!=81:(code.size()!=59&&code.size()!=92&&code.size()!=215))return -1;
    const int start=int(code.size())-(padded?14:13);
    if(code[start]!=0xb2||code[start+3]!=0xb9||code[start+6]!=1||code[start+7]!=0||
       code[start+8]!=0x2a||code[start+9]!=0xb6||code.back()!=0xb1||(padded&&code[start+12]!=0))return -1;
    for(const auto& h:handlers)if(h.end>start||h.pc>=start)return -1;
    for(int pc=0;pc<start;) {
        const int op=code[pc],size=length(code,pc);
        if(size<=0||size>start-pc||op==0xa8||op==0xa9||op==0xaa||op==0xab||op==0xc4||op==0xc8||op==0xc9)
            return -1;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(size!=3)return -1;
            const int target=pc+int16_t(int(code[pc+1])<<8|code[pc+2]);
            if(target<0||target>start)return -1;
        }
        pc+=size;
    }
    return start;
}

struct Method;
struct SerialWorkerWait {
    enum Phase {None,Queued,Sleeping,Requested,Completed,Paced};
    Phase phase=None;
    const Method* method=nullptr;
    const Method* sleep_helper=nullptr;
    SerialWorkerLayout layout=SerialWorkerLayout::EnqueueBeforeSleep;
    int worker=0,canvas=0,cap=0;
    int canvas_slot=-1,now_slot=-1,last_slot=-1,period_slot=-1,running_slot=-1;
    uint32_t worker_generation=0,canvas_generation=0;
    uint64_t epoch=0,resource_epoch=0,enqueue=0,repaint=0,draws=0;
    int64_t queued_us=0,clock_epoch=0,original_ms=0,deadline_us=0,requested_ms=0,now_ms=0,last_ms=0;
};
