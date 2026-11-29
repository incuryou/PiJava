#pragma once
#include "pure_wait_prover.h"
#include <cstdint>
#include <vector>

namespace private_int_scratch {
struct Plan {
    int site=-1, local=-1, size=0, store_pc=-1, end=-1;
    int extra_ops()const{return size*4+1;}
};
// The tracked reference is the bottom of this straight-line stack slice.
// An array access must consume it as its receiver. No copy, call, control
// transfer or publication can intervene while the reference is on the stack.
inline bool consumed(const std::vector<uint8_t>& c,int pc) {
    int above=0;
    for(int count=0;size_t(pc)<c.size()&&count<64;++count) {
        const int op=c[pc],len=pure_wait_detail::op_len(c,pc);
        if(len<=0||pc+len>int(c.size()))return false;
        if((op>=2&&op<=8)||op==16||op==17||op==21||op==25||
           (op>=26&&op<=29)||(op>=42&&op<=45)){++above;}
        else if(op==46){if(above==1)return true;if(above<2)return false;--above;}
        else if(op==190){if(!above)return true;}
        else if(op==79){if(above==2)return true;if(above<3)return false;above-=3;}
        else if(op==96||op==100||op==104||op==108||op==112||op==120||op==122||
                op==124||op==126||op==128||op==130){if(above<2)return false;--above;}
        else return false;
        pc+=len;
    }
    return false;
}
inline bool prove(const std::vector<uint8_t>& c,int site,unsigned max_locals,Plan& out) {
    if(c.size()>65535||site<0||size_t(site)+3>=c.size()||c[site]!=188||c[site+1]!=10)return false;
    int pc=site+2,size=0;
    while(size_t(pc)+3<c.size()&&c[pc]==89) {
        ++pc;
        int index=c[pc++];
        if(index==16)index=int8_t(c[pc++]);
        else if(index>=3&&index<=8)index-=3;
        else return false;
        if(size_t(pc)+1>=c.size()||index!=size||c[pc++]!=3||c[pc++]!=79||++size>32)return false;
    }
    if(!size||size_t(pc)>=c.size())return false;
    const int store=pc,op=c[pc++];
    int local=-1;
    if(op==58&&size_t(pc)<c.size())local=c[pc++];
    else if(op>=75&&op<=78)local=op-75;
    if(unsigned(local)>=max_locals)return false;
    const int end=pc;
    std::vector<uint8_t> boundary(c.size(),0);
    std::vector<int> targets;
    bool loop=false;
    for(pc=0;size_t(pc)<c.size();) {
        const int bc=c[pc], len=pure_wait_detail::op_len(c,pc);
        if(len<=0||pc+len>int(c.size())||bc>=200||bc==168||bc==169||bc==170||bc==171||bc==196)return false;
        boundary[pc]=1;
        if((bc>=153&&bc<=167)||bc==198||bc==199) {
            const int target=pc+int16_t((c[pc+1]<<8)|c[pc+2]);
            if(target<0||size_t(target)>=c.size()||(target>site&&target<end))return false;
            targets.push_back(target);
            if(target<=site&&pc>=end)loop=true;
        }
        int slot=-1;
        if((bc>=21&&bc<=25)||(bc>=54&&bc<=58)||bc==132)slot=c[pc+1];
        else if(bc>=26&&bc<=45)slot=(bc-26)%4;
        else if(bc>=59&&bc<=78)slot=(bc-59)%4;
        if(slot==local&&pc!=store) {
            if(!(bc==25||(bc>=42&&bc<=45))||!consumed(c,pc+len))return false;
        }
        // A two-slot store adjacent to the scratch local invalidates its lifetime.
        if(slot>=0&&slot+1==local&&(bc==55||bc==57||(bc>=63&&bc<=66)||(bc>=71&&bc<=74)))return false;
        pc+=len;
    }
    for(int target:targets)if(!boundary[target])return false;
    if(!loop||!boundary[site]||!boundary[store])return false;
    out={site,local,size,store,end};return true;
}
}
