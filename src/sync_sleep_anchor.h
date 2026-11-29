#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct SyncSleepAnchor {
    int anchor=0,elapsed=0;
    static constexpr int paint_pc=101,sleep_pc=153,publish_operand_pc=164,period_ms=100;
};

// The normal sleep branch adds its timeout to the timestamp captured just
// after serviceRepaints. The other two waits and the handler skip that addend.
template<class Call,class Constant,class Length,class Handlers,class Catch>
SyncSleepAnchor recognize_sync_sleep_anchor(const std::vector<uint8_t>& code,int flags,
        Call call,Constant constant,Length length,const Handlers& handlers,Catch caught) {
    constexpr int start=96,end=185;
    constexpr int16_t shape[]={
        0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb8,-1,-1,0x41,0xb2,-1,-1,0x99,
        0,13,0xb2,-1,-1,0x85,0xb8,-1,-1,0xa7,0,59,0x2a,0x20,0x2a,0xb4,
        -1,-1,0x65,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x14,-1,-1,0x94,0x9c,0,
        28,0x14,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb8,-1,-1,0x20,0x14,-1,-1,
        0x2a,0xb4,-1,-1,0x65,0x61,0x41,0xa7,0,13,0x14,-1,-1,0xb8,-1,-1,
        0xa7,0,4,0x57,0x2a,0x20,0xb5,-1,-1,
    };
    static_assert(sizeof(shape)/sizeof(shape[0])==end-start);
    if(code.size()!=276||(flags&0x0028))return {};
    for(int pc=start;pc<end;++pc)if(shape[pc-start]>=0&&shape[pc-start]!=code[pc])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    if(!call(cp(97),"repaint")||!call(cp(101),"serviceRepaints")||!call(cp(104),"currentTimeMillis")||
       !call(cp(153),"sleep")||cp(118)!=cp(153)||cp(173)!=cp(153)||
       cp(138)!=cp(145)||cp(138)!=cp(157)||constant(cp(138))!=SyncSleepAnchor::period_ms||constant(cp(170))!=5)return {};
    const SyncSleepAnchor p{cp(127),cp(131)};
    if(!p.anchor||!p.elapsed||p.anchor==p.elapsed||cp(182)!=p.anchor||
       cp(135)!=p.elapsed||cp(149)!=p.elapsed||cp(161)!=p.elapsed)return {};

    bool inner_handler=false;
    for(const auto& h:handlers) {
        if(!inner_handler&&h.start==108&&h.end==176&&h.pc==179&&caught(h.catch_cp))inner_handler=true;
        else if((h.start<end&&h.end>start)||(h.pc>start&&h.pc<end))return {};
    }
    if(!inner_handler)return {};
    bool start_boundary=false,end_boundary=false;
    int receiver_store=-1;
    for(int pc=0;pc<int(code.size());){
        const int op=code[pc],len=length(code,size_t(pc));
        if(len<=0||len>int(code.size())-pc||(op>=0xa8&&op<=0xab)||op==0xc4||op==0xc8||op==0xc9)return {};
        if(receiver_store<0&&pc+3<=start&&op==0x2a&&code[pc+1]==0x59&&code[pc+2]==0x4d)
            receiver_store=pc+2; // aload_0, dup, astore_2
        start_boundary|=pc==start;
        end_boundary|=pc==end;
        if(((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)&&(pc<start||pc>=end)){
            if(len!=3)return {};
            const int target=pc+int16_t(cp(pc));
            if(target>start&&target<end)return {};
        }
        pc+=len;
    }
    if(!start_boundary||!end_boundary)return {};

    // At the end of the timing block, slots 2/3 still hold the adjusted
    // timestamp. The prefix may reuse slot 2 for the receiver if every
    // entry to those reference loads goes through the overwriting astore.
    auto receiver_region=[&](int pc){return receiver_store>=0&&pc>receiver_store&&pc<start;};
    for(const auto& h:handlers)if(receiver_region(h.pc))return {};
    for(int pc=0;pc<int(code.size());pc+=length(code,size_t(pc))){
        const int op=code[pc];
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7){
            if(!receiver_region(pc)&&receiver_region(pc+int16_t(cp(pc))))return {};
        }
        if(pc>=start&&pc<end)continue;
        int slot=-1,width=1;
        if((op>=0x15&&op<=0x19)||op==0x84){
            slot=code[pc+1];
            if(op==0x16||op==0x18)width=2;
        }else if(op>=0x1a&&op<=0x2d){
            slot=(op-0x1a)%4;
            if((op>=0x1e&&op<=0x21)||(op>=0x26&&op<=0x29))width=2;
        }
        if(slot>=0&&slot<4&&slot+width>2&&
           !(slot==2&&(op==0x19||op==0x2c)&&receiver_region(pc)))return {};
    }
    return p;
}
