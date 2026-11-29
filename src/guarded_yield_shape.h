#pragma once
#include <cstdint>
#include <vector>

// Bytecode proof for a guarded static clock getter and a fixed elapsed-time
// comparison. Both methods continue to execute normally, including their yield.
namespace guarded_yield {
inline int u2(const std::vector<uint8_t>& code,int i) {
    return (int(code[i])<<8)|code[i+1];
}
inline bool getter(const std::vector<uint8_t>& c,int pc) {
    return pc==7 && c.size()==13 && c[0]==0xb2 && c[3]==0x04 && c[4]==0xa1 &&
        u2(c,5)==7 && c[7]==0xb8 && c[10]==0xad && c[11]==0x09 && c[12]==0xad;
}
inline int slot(const std::vector<uint8_t>& code,int& p,int end,int general,int compact) {
    if(p>=end)return -1;
    const int op=code[p];
    if(op>=compact && op<compact+4){++p;return op-compact;}
    if(op!=general || p+1>=end)return -1;
    p+=2;return code[p-1];
}
struct Loop { int begin=-1,exit=-1,anchor=-1,period=-1,yield=-1; };
inline Loop caller(const std::vector<uint8_t>& c,int call,int locals) {
    if(call<0 || call>=int(c.size()) || c[call]!=0xb8 || int(c.size())-call<19)return {};
    int p=call+3;
    const int saved=slot(c,p,c.size(),0x37,0x3f);
    if(saved>=0 && (saved+1>=locals || slot(c,p,c.size(),0x16,0x1e)!=saved))return {};
    if(int(c.size())-p<18 || c[p]!=0xb2 || c[p+3]!=0x65 || c[p+4]!=0x14 ||
       c[p+7]!=0x94 || c[p+8]!=0x9c || u2(c,p+9)!=9 || c[p+11]!=0xb8 ||
       c[p+14]!=0xa7)return {};
    const int begin=p+14+static_cast<int16_t>(u2(c,p+15));
    if(begin<0 || begin>call || call-begin>32)return {};
    // A compiler may initialize scratch locals before the clock. Permit only
    // these nonthrowing local instructions. Every store/load still executes.
    for(int i=begin;i<call;){
        int op=c[i++],s=-1;
        if(op==0x01)s=slot(c,i,call,0x3a,0x4b);
        else if(op==0x09){s=slot(c,i,call,0x37,0x3f);if(s+1>=locals)return {};}
        else {
            --i;s=slot(c,i,call,0x19,0x2a);
            if(s<0 || i>=call || c[i++]!=0x57)return {};
        }
        if(s<0 || s>=locals)return {};
    }
    return {begin,p+17,u2(c,p+1),u2(c,p+5),u2(c,p+12)};
}
}
