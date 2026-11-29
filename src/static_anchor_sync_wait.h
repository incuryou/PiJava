#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

struct StaticAnchorSyncWaitProof {
    int finish=-1,service=-1,wait=-1,anchor_cp=0,thread_cp=0;
    bool valid() const {return wait>=0;}
};

// The two compiler cleanup layouts differ only in the exception spill and
// whether successful monitor release jumps through a second goto.
template<class Call,class Constant,class Length,class Handlers,class Catch>
StaticAnchorSyncWaitProof recognize_static_anchor_sync_wait(const std::vector<uint8_t>& code,
        Call call,Constant constant,Length length,const Handlers& handlers,Catch caught) {
    if(code.size()<80||code.size()>65535||handlers.size()<3)return {};
    const int size=int(code.size());
    auto matches=[&](int pc,std::initializer_list<int> bytes) {
        if(pc<0||pc>size||bytes.size()>size-std::size_t(pc))return false;
        for(int expected:bytes) {
            if(expected>=0&&code[pc]!=expected)return false;
            ++pc;
        }
        return true;
    };
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto target=[&](int pc){return pc+int16_t(cp(pc));};
    if(!matches(0,{0xb8,-1,-1,0x4c,0x2b,0x2a,0xb4,-1,-1,0xa6,-1,-1,0xb8,-1,-1,0xb3,-1,-1}))return {};

    const auto& unlock=handlers[0];
    const auto& rethrow=handlers[1];
    if(unlock.start<47||unlock.start>size-29)return {};
    const int draw=unlock.start-29,finish=draw+8,wait=draw+35,cleanup=wait+9;
    if(!matches(draw,{
        0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb8,-1,-1,0xb2,-1,-1,0x65,0x5c,0x41,0x14,-1,-1,0x94,0x9c,-1,-1,
        0x2a,0x59,0x3a,0x04,0xc2,0x2a,0x14,-1,-1,0x20,0x65,0xb6,-1,-1,0x19,0x04,0xc3,0xa7,-1,-1
       }))return {};
    const bool wide=matches(cleanup,{0x3a,0x05,0x19,0x04,0xc3,0x19,0x05,0xbf,0xa7,0,6});
    if(!wide&&!matches(cleanup,{0x4d,0x19,0x04,0xc3,0x2c,0xbf}))return {};
    const int yield=cleanup+(wide?11:6),back=yield+3,exception=back+3;
    if(!matches(yield,{0xb8,-1,-1,0xa7,-1,-1,0x57,0xa7,-1,-1})||
       target(draw+21)!=yield||target(wait+6)!=(wide?cleanup+8:back)||
       target(back)!=4||target(exception+1)!=4||target(9)<exception+4||target(9)>=size||
       unlock.end!=wait+6||unlock.pc!=cleanup||unlock.catch_cp||
       rethrow.start!=cleanup||rethrow.end!=cleanup+(wide?5:4)||rethrow.pc!=cleanup||rethrow.catch_cp)return {};
    bool protects_tail=false;
    for(std::size_t i=2;i<handlers.size();++i) {
        const auto& h=handlers[i];
        if(!caught(h.catch_cp)||h.pc!=exception||h.end>back||h.start<12||h.start>h.end)return {};
        protects_tail|=h.start<=draw&&h.end==back;
    }
    if(!protects_tail)return {};

    // Only the first draw instruction may be reached from another branch.
    // Check switch offsets as well as ordinary conditional jumps.
    auto interior=[&](int64_t to){return to>draw&&to<exception+4;};
    auto s4=[&](int p)->int64_t {
        const uint32_t v=(uint32_t(code[p])<<24)|(uint32_t(code[p+1])<<16)|(uint32_t(code[p+2])<<8)|code[p+3];
        return v&0x80000000u?int64_t(v)-0x100000000LL:v;
    };
    for(int pc=0;pc<size;) {
        const int n=length(code,std::size_t(pc)),op=code[pc];
        if(n<=0||n>size-pc)return {};
        if(pc<draw||pc>=exception+4) {
            if(((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)&&(n!=3||interior(target(pc))))return {};
            if(op==0xaa||op==0xab) {
                const int start=(pc+4)&~3, header=op==0xaa?12:8, stride=op==0xaa?4:8;
                if(start+header>pc+n||interior(pc+s4(start)))return {};
                const int slots=pc+n-start-header;
                if(slots%stride)return {};
                for(int q=start+header;q<pc+n;q+=stride)
                    if(interior(pc+s4(q+(op==0xab?4:0))))return {};
            }
            if(op==0xa8||op==0xa9||op==0xc8||op==0xc9)return {};
        }
        if(pc<draw&&pc+n>draw)return {};
        pc+=n;
    }
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cp(12)!=cp(finish)||cp(15)!=cp(finish+3)||constant(cp(draw+17))!=50||constant(cp(draw+30))!=50||
       !call(cp(0),"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !call(cp(12),"java/lang/System","currentTimeMillis","()J")||
       !call(cp(draw+1),canvas,"repaint","()V")||!call(cp(draw+5),canvas,"serviceRepaints","()V")||
       !call(cp(wait),"java/lang/Object","wait","(J)V")||!call(cp(yield),"java/lang/Thread","yield","()V"))return {};
    return {finish,draw+5,wait,cp(15),cp(6)};
}
