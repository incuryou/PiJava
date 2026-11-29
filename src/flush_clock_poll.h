#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace flush_clock_poll {
constexpr int operand_byte = -1;
constexpr int sleep_pc = 11;
constexpr int compare_pc = 20;
constexpr int long_period_ms = 30;
constexpr int delay_ms = 10;

inline int operand(const std::vector<uint8_t>& code,int pc) {
    return int(code[pc+1])*256+code[pc+2];
}

template<std::size_t N>
bool matches(const std::vector<uint8_t>& code,int pc,const int16_t (&shape)[N]) {
    if(pc<0||std::size_t(pc)>code.size()||code.size()-std::size_t(pc)<N)return false;
    for(std::size_t i=0;i<N;++i)
        if(shape[i]!=operand_byte&&shape[i]!=code[pc+i])return false;
    return true;
}

template<class Constant>
int call_after_flush(const std::vector<uint8_t>& code,int flush,Constant millis) {
    constexpr int16_t prefix[]={0x2a,0xb6,operand_byte,operand_byte};
    if(!matches(code,flush-1,prefix))return -1;
    const int next=flush+3;
    constexpr int16_t tail[]={0x14,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,
                               0xa7,operand_byte,operand_byte};
    auto back=[&](int pc){return pc+int16_t(operand(code,pc));};
    auto valid_tail=[&](int pc,int period) {
        return matches(code,pc,tail)&&millis(operand(code,pc))==period&&
               back(pc+6)>=0&&back(pc+6)<flush;
    };
    if(valid_tail(next,long_period_ms))return next+3;

    // Both modes invoke the same helper and return to the same loop.
    // Only the longer mode earns this pacing proof.
    constexpr int16_t choice[]={0x2a,0xb4,operand_byte,operand_byte,
                                 0x10,operand_byte,0x9f,0,12};
    const int long_mode=next+9,short_mode=long_mode+9;
    if(!matches(code,next,choice)||!valid_tail(long_mode,long_period_ms)||!valid_tail(short_mode,delay_ms)||
       operand(code,long_mode+3)!=operand(code,short_mode+3)||back(long_mode+6)!=back(short_mode+6))return -1;
    return long_mode+3;
}

template<class Handlers,class Clock,class StaticInt,class Sleep,class Catch>
bool matches_helper(const std::vector<uint8_t>& code,int flags,const Handlers& handlers,
                    Clock clock,StaticInt static_int,Sleep sleep,Catch caught) {
    constexpr int16_t shape[]={
        0xb8,operand_byte,operand_byte,0x41,0xa7,0,10,
        0xb2,operand_byte,operand_byte,0x85,0xb8,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0x20,0x65,0x1e,0x94,0x9b,0xff,0xf2,0xb1,0x57,0xb1,
    };
    if(code.size()!=std::size(shape)||flags!=0x0009||handlers.size()!=1||!matches(code,0,shape))return false;
    const auto& handler=handlers.front();
    return handler.start==0&&handler.end==24&&handler.pc==25&&caught(handler.catch_cp)&&
           clock(operand(code,0))&&operand(code,0)==operand(code,14)&&
           static_int(operand(code,7))&&sleep(operand(code,sleep_pc));
}

struct InlineSite {
    int flush=-1, compare=-1, period=0;
    bool wrapped=false, virtual_period=false;
    bool valid() const { return flush>=0; }
    bool dynamic() const { return period==0; }
    int sleep() const { return flush+6; }
    int state() const { return flush+(wrapped?19:13); }
    int clock() const { return flush+(wrapped?13:19); }
    int anchor() const { return flush+(wrapped?28:22); }
    int period_call() const { return compare-(virtual_period?4:6); }
    int setter() const { return compare+7; }
};

inline InlineSite inline_after_flush(const std::vector<uint8_t>& code,int flush) {
    constexpr int16_t prefix[]={
        0xb2,operand_byte,operand_byte,0xb6,operand_byte,operand_byte,
        0x14,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,0xa7,0,4,0x57,
        0xb8,operand_byte,operand_byte,0xc6,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,0x65,
    };
    if(!matches(code,flush-3,prefix))return {};
    constexpr int16_t constant[]={0x10,100};
    constexpr int16_t variable[]={0xb8,operand_byte,operand_byte,0xb9,operand_byte,operand_byte,1,0};
    const int term=flush+26;
    const bool fixed=matches(code,term,constant);
    if(!fixed&&(!matches(code,term,variable)||operand(code,term)!=operand(code,flush+13)))return {};
    const int compare=term+(fixed?3:9);
    constexpr int16_t suffix[]={
        0x85,0x94,0x9b,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,
    };
    if(!matches(code,compare-1,suffix)||compare+1+int16_t(operand(code,compare+1))!=flush+3||
       flush+16+int16_t(operand(code,flush+16))!=compare+4||
       operand(code,compare+4)!=operand(code,flush+19))return {};
    return {flush,compare,fixed?100:0};
}

inline bool flush_wrapper(const std::vector<uint8_t>& code) {
    constexpr int16_t shape[]={0xb2,operand_byte,operand_byte,0xc0,operand_byte,operand_byte,
                                0xb6,operand_byte,operand_byte,0xb1};
    return code.size()==std::size(shape)&&matches(code,0,shape);
}

inline InlineSite wrapped_after_flush(const std::vector<uint8_t>& code,int flush) {
    constexpr int16_t prefix[]={
        0xb8,operand_byte,operand_byte,0x14,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xa7,0,4,0x57,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xc6,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,0x65,0x09,0x94,0x9e,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,0x65,0xb8,operand_byte,operand_byte,
    };
    if(!matches(code,flush,prefix))return {};
    constexpr int16_t virtual_call[]={0xb6,operand_byte,operand_byte};
    constexpr int16_t interface_call[]={0xb9,operand_byte,operand_byte,1,0};
    const int call=flush+47;
    const bool virtual_period=matches(code,call,virtual_call);
    if(!virtual_period&&!matches(code,call,interface_call))return {};
    const int compare=call+(virtual_period?4:6);
    constexpr int16_t suffix[]={
        0x85,0x94,0x9b,operand_byte,operand_byte,
        0xb8,operand_byte,operand_byte,0xb8,operand_byte,operand_byte,
    };
    if(!matches(code,compare-1,suffix)||compare+1+int16_t(operand(code,compare+1))!=flush+3||
       flush+22+int16_t(operand(code,flush+22))!=compare+4||
       flush+34+int16_t(operand(code,flush+34))!=compare+4||
       operand(code,flush+19)!=operand(code,flush+44)||
       operand(code,flush+25)!=operand(code,flush+37)||operand(code,flush+28)!=operand(code,flush+40)||
       operand(code,compare+4)!=operand(code,flush+13))return {};
    return {flush,compare,0,true,virtual_period};
}
}
