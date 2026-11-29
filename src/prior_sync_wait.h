#pragma once
#include <cstdint>
#include <cstddef>
#include <initializer_list>
#include <vector>

// A local elapsed wait precedes the next update/draw. Its credit therefore
// comes from the previous completed synchronous draw, never the next repaint.
struct PriorSyncWaitProof {
    int start=-1,end=-1,wait=-1,service=-1,period=0;
    bool valid() const {return wait>=0;}
};
template<class Length,class Call,class Field,class Constant,class Safe>
PriorSyncWaitProof recognize_prior_sync_wait(const std::vector<uint8_t>& c,int clock,
        Length length,Call call,Field field,Constant constant,Safe safe) {
    const bool short_prefix=c.size()==1224&&clock==12;
    if(!short_prefix&&(c.size()!=637||clock!=414))return {};
    constexpr int any=-1;
    constexpr int16_t tail[]={
        0xb8,any,any,0x41,0xb8,any,any,0x20,0x65,0x5c,0x37,4,
        0x14,any,any,0x94,0x9c,any,any,0x2a,0x59,0x4d,0xc2,0x2a,
        0x14,any,any,0x16,4,0x65,0xb6,any,any,
        // Original post-wait scrolling work remains inside the monitor.
        0xb2,any,any,0x04,0x60,0x59,0xb3,any,any,0x2a,0xb6,any,any,
        0xa4,0,7,0x03,0xb3,any,any,0x2c,0xc3,0xa7,0,8,0x4b,0x2c,0xc3,0x2a,0xbf,
    };
    for(size_t i=0;i<sizeof(tail)/sizeof(*tail);++i)
        if(tail[i]!=any&&c[clock+i]!=tail[i])return {};
    auto cp=[&](int pc){return (int(c[pc+1])<<8)|c[pc+2];};
    auto bytes=[&](int pc,std::initializer_list<int> expected){
        for(int b:expected){if(b!=any&&c[pc]!=b)return false;++pc;}return true;
    };
    const int repaint=short_prefix?1205:618;
    const int restart=short_prefix?4:19;
    if(int16_t(cp(clock+16))!=repaint+10-(clock+16)||
       !bytes(repaint-1,{0x2a,0xb6,any,any,0x2a,0xb6,any,any,0xa7,any,any,
                        0xb8,any,any,0xa7,any,any,0xb1,0x57,0xb1})||
       repaint+7+int16_t(cp(repaint+7))!=restart||
       repaint+13+int16_t(cp(repaint+13))!=restart||
       !call(cp(clock),"java/lang/System","currentTimeMillis","()J")||cp(clock+4)!=cp(clock)||
       !call(cp(clock+30),"java/lang/Object","wait","(J)V")||
       !call(cp(clock+43),"javax/microedition/lcdui/Displayable","getWidth","()I")||
       !call(cp(repaint),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(repaint+4),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       !call(cp(repaint+10),"java/lang/Thread","yield","()V")||
       cp(clock+12)!=cp(clock+24)||constant(cp(clock+12))!=100||!field(cp(clock+33))||
       field(cp(clock+33))!=field(cp(clock+39))||field(cp(clock+33))!=field(cp(clock+50))||
       !safe(clock,clock+63,clock+22,clock+54,2))return {};
    if(short_prefix&&(!bytes(0,{0xb8,any,any,0x4c,0x2b,0x2a,0xb4,any,any,0xa6,0x04,0xbc})||
       !call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")))return {};
    std::vector<bool> boundary(c.size(),false);
    std::vector<int> targets;
    auto i4=[&](int p){return int32_t(uint32_t(c[p])<<24|uint32_t(c[p+1])<<16|uint32_t(c[p+2])<<8|c[p+3]);};
    auto edge=[&](int from,int to){
        if(to<0||to>=int(c.size()))return false;
        // Only the proven comparison/scroll/cleanup edges may enter the prefix.
        if(to>clock&&to<clock+63&&from!=clock+16&&from!=clock+46&&from!=clock+55)return false;
        if(short_prefix && to>=repaint&&to<=repaint+7)return false;
        targets.push_back(to);return true;
    };
    for(int p=0;p<int(c.size());){
        const int op=c[p],len=length(c,p);
        if(len<=0||len>int(c.size())-p||op>=0xca||op==0xba||op==0xa8||op==0xa9||op==0xc4||op==0xc8||op==0xc9)return {};
        boundary[p]=true;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7){if(!edge(p,p+int16_t(cp(p))))return {};}
        else if(op==0xaa||op==0xab){
            int q=(p+4)&~3;
            if(q+8>int(c.size())||(op==0xaa&&q+12>int(c.size()))||!edge(p,p+i4(q)))return {};
            const int64_t count=op==0xaa?int64_t(i4(q+8))-i4(q+4)+1:i4(q+4);
            if(count<0||count>int(c.size()))return {};
            q+=op==0xaa?12:8;
            for(int j=0;j<count;++j){const int at=q+j*(op==0xaa?4:8)+(op==0xaa?0:4);
                if(at+4>int(c.size())||!edge(p,p+i4(at)))return {};}
        }
        p+=len;
    }
    for(int t:targets)if(!boundary[t])return {};
    return {clock,clock+4,clock+30,repaint+4,100};
}
