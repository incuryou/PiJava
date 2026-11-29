#pragma once
// 0.2.125 C2/C3: generic pure-wait loop prover. Shared by the runtime
// (cooperative_poll_runtime.inc) and the offline static scanner
// (tools/p125_wait_scan.cpp). It only CLASSIFIES bytecode; it never changes
// Java state. A proven loop may only take the existing idle-nap path: the
// caller assigns kinds 12..18, which are outside the frame_mode admission
// (kind 10/11/instance kind1), so a new shape can never pace frames or change
// game speed. Thread.sleep/Object.wait are NOT whitelisted: a loop that calls
// them is never a pure wait (they keep their own interruptible sleep path).
#include <cstdint>
#include <vector>
#include <algorithm>

struct PureWaitInvoke {
    enum Kind { Other=0, Clock, Yield, CurrentThread, Callee, Retry } kind=Other;
    const std::vector<uint8_t>* code=nullptr;   // Callee bytecode (static, non-native, non-sync, no handlers)
    int arg_slots=0;                             // argument entries (a long counts as ONE entry in this VM's stack model)
    bool returns_value=false;
};
struct PureWaitField {
    enum Kind { Bad=0, Ok, Retry } kind=Bad;
    bool is_static=false;     // must match the opcode
    bool volatile_=false;     // volatile reads are rejected
    char type='I';            // 'J' long, 'I' int-like, 'L' reference
};
struct PureWaitHandler { int start=0,end=0,pc=0; };
struct PureWaitResult {
    int kind=0,begin=-1,end=-1;
    bool nothrow=false,yield_first=false,yield_any=false,stores=false,pops=false,calls=false;
    // 0.2.125 review items 3/4: runtime must re-check before every nap that
    // local receivers are non-null and field divisors are non-zero (the
    // concrete evaluator below does both; a null/zero means: do not nap).
    bool local_receiver=false,field_divisor=false;
    int tainted_exits=0;
    const char* reject="";
    bool retry=false;
    bool valid() const { return kind!=0; }
};

namespace pure_wait_detail {
inline int u2(const std::vector<uint8_t>& c,int p){return p>=0&&p+2<int(c.size())?(int(c[p+1])<<8)|c[p+2]:-1;}
inline int s2(const std::vector<uint8_t>& c,int p){return int16_t(u2(c,p));}
// Instruction length for the subset we may meet; 0 = unknown/unsupported here.
inline int op_len(const std::vector<uint8_t>& c,int p){
    const int n=int(c.size());if(p<0||p>=n)return 0;const int op=c[p];
    if(op==196){ if(p+1>=n)return 0; return c[p+1]==132?6:4; }           // wide
    if(op==170||op==171){                                                   // switches
        int q=(p+4)&~3;if(op==170){if(q+12>n)return 0;const int32_t lo=int32_t(uint32_t(c[q+4])<<24|uint32_t(c[q+5])<<16|uint32_t(c[q+6])<<8|c[q+7]);
            const int32_t hi=int32_t(uint32_t(c[q+8])<<24|uint32_t(c[q+9])<<16|uint32_t(c[q+10])<<8|c[q+11]);if(hi<lo||int64_t(hi)-lo>65536)return 0;return q+12+int((int64_t(hi)-lo+1)*4)-p;}
        if(q+8>n)return 0;const int32_t np=int32_t(uint32_t(c[q+4])<<24|uint32_t(c[q+5])<<16|uint32_t(c[q+6])<<8|c[q+7]);if(np<0||np>65536)return 0;return q+8+np*8-p;}
    static const uint8_t L[256]={
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 2,3,2,3,3,2,2,2,2,2,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,2,2,2,2,2,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,3,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,3,3,3,3,3,3,3, 3,3,3,3,3,3,3,3,3,2,0,0,1,1,1,1, 1,1,3,3,3,3,3,3,3,5,5,3,2,3,1,1,
    3,3,1,1,0,4,3,3,5,5,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    const int len=L[op];return len&&p+len<=n?len:0;
}
inline bool is_cond(int op){return (op>=153&&op<=166)||op==198||op==199;}
}

// Abstract stack entry for the linear proof.
struct PureWaitSlot { bool taint=false,is_long=false,is_ref=false,is_this=false,is_const=false,from_field=false; int local=-1; int64_t cval=0; };

// Prove the innermost backward loop around the clock call at `clock`.
// fld(cp,is_static)->PureWaitField; inv(cp)->PureWaitInvoke; ldc(cp,wide,int64_t& v)->bool (int/long constant only).
template<class Field,class Invoke,class Ldc>
PureWaitResult prove_pure_wait_region(const std::vector<uint8_t>& code,int clock,bool static_method,
        const std::vector<PureWaitHandler>& handlers,Field fld,Invoke inv,Ldc ldc,int depth,bool inner_prefix){
    using namespace pure_wait_detail;
    PureWaitResult r;const int n=int(code.size());
    auto fail=[&](const char* why){PureWaitResult x;x.reject=why;x.retry=r.retry;return x;};
    if(clock<0||clock+3>n||code[clock]!=184)return fail("no_clock");
    // Instruction boundaries of the whole method.
    std::vector<char> at(size_t(n)+1,0);
    for(int p=0;p<n;){const int l=op_len(code,p);if(!l)return fail("unknown_op");at[size_t(p)]=1;p+=l;}
    if(!at[size_t(clock)])return fail("clock_not_boundary");
    // Innermost backward branch enclosing the clock.
    int begin=-1,end=-1;
    for(int p=clock;p<n;p+=op_len(code,p)){
        const int op=code[p];
        if(op==167||is_cond(op)){const int t=p+s2(code,p);
            // Preserve the existing complete-loop certificate first. On a
            // failed proof, the caller can try the first edge to this head:
            // an outer update loop may share the wait's head. Outside entries
            // are still checked and any prefix exit refuses a runtime nap.
            if(t<=clock&&t>=0&&(begin<0||t>begin||(!inner_prefix&&t==begin&&p+3>end))){begin=t;end=p+3;}}
        if(p-clock>512)break;
    }
    if(begin<0)return fail("no_back_edge");
    if(end-begin>256)return fail("loop_too_long");
    if(!at[size_t(begin)])return fail("bad_head");
    // Entries into the middle of the region from outside (javac's rotated
    // `goto cond` entry, or a branch that skips a leading yield) are allowed
    // only at an instruction boundary and with an EMPTY operand stack; the
    // linear proof below seeds those points with an empty stack and rejects
    // any stack-depth disagreement. Switch/jsr entries stay rejected.
    std::vector<int> entries;
    for(int p=0;p<n;p+=op_len(code,p)){
        const int op=code[p];if(p>=begin&&p<end)continue;
        if(op==167||is_cond(op)){const int t=p+s2(code,p);if(t>begin&&t<end){if(!at[size_t(t)])return fail("side_entry");entries.push_back(t);}}
        if(op==168||op==200||op==201)return fail("opaque_flow");
        if(op==170||op==171){ // switch outside the loop: no target may land inside it
            const int q=(p+4)&~3;auto i4=[&](int k){return int32_t(uint32_t(code[size_t(k)])<<24|uint32_t(code[size_t(k)+1])<<16|uint32_t(code[size_t(k)+2])<<8|code[size_t(k)+3]);};
            std::vector<int> ts;ts.push_back(p+i4(q));
            if(op==170){const int lo=i4(q+4),hi=i4(q+8);for(int k=0;k<=hi-lo;++k)ts.push_back(p+i4(q+12+4*k));}
            else{const int np=i4(q+4);for(int k=0;k<np;++k)ts.push_back(p+i4(q+8+8*k+4));}
            for(int t:ts)if(t>begin&&t<end)return fail("side_entry_switch");
        }
    }
    for(const auto& h:handlers){
        if(h.pc>=begin&&h.pc<end)return fail("handler_entry_inside");
    }
    // Linear abstract interpretation over the region with merge states.
    std::vector<std::vector<PureWaitSlot>> state(size_t(end-begin)+1);std::vector<char> seen(size_t(end-begin)+1,0);
    // Locals written inside the region can only hold clock-derived values
    // (untainted stores are rejected below), so loads of them are tainted.
    std::vector<char> ltaint(256,0);
    for(int p=begin;p<end;p+=op_len(code,p)){const int op=code[p];int idx=-1;
        if(op==54||op==55)idx=code[p+1];else if(op>=59&&op<=66)idx=(op-59)&3;
        else if(op==196&&(code[p+1]==54||code[p+1]==55))idx=u2(code,p+1);
        if(idx>=0){if(idx>=255)return fail("wide_local");ltaint[size_t(idx)]=1;if(op==55||(op>=63&&op<=66)||(op==196&&code[p+1]==55))ltaint[size_t(idx)+1]=1;}}
    for(int t:entries){const size_t ti=size_t(t-begin);if(seen[ti]&&!state[ti].empty())return fail("side_entry_stack");seen[ti]=1;state[ti].clear();}
    std::vector<PureWaitSlot> st;bool live=true,nothrow=true;int exits=0;bool after_clock=false;std::vector<int> texit;
    auto pushk=[&](int64_t v,bool lng){PureWaitSlot s;s.is_const=true;s.cval=v;s.is_long=lng;st.push_back(s);};
    auto pop=[&](PureWaitSlot& s){if(st.empty())return false;s=st.back();st.pop_back();return true;};
    for(int p=begin;p<end;){
        const size_t idx=size_t(p-begin);
        if(seen[idx]){ if(!live){st=state[idx];live=true;} else if(state[idx].size()!=st.size())return fail("stack_merge"); else for(size_t i=0;i<st.size();++i)st[i].taint=st[i].taint||state[idx][i].taint; }
        if(!live){ if(p==begin)live=true; else { /* unreachable code inside loop */ p+=op_len(code,p); continue; } }
        const int op=code[p];const int len=op_len(code,p);
        PureWaitSlot a,b;
        auto bin=[&](bool lng){ if(!pop(b)||!pop(a))return false; PureWaitSlot c;c.taint=a.taint||b.taint;c.is_long=lng;st.push_back(c);return true; };
        auto jump_to=[&](int t){ if(t>=begin&&t<=p){ if(t==begin&&!st.empty())return false; const size_t ti=size_t(t-begin); if(seen[ti]&&state[ti].size()!=st.size())return false; return true; }
            if(t>=begin&&t<end){ if(t>p){const size_t ti=size_t(t-begin);if(!seen[ti]){state[ti]=st;seen[ti]=1;}else if(state[ti].size()!=st.size())return false;} return true;} return true; };
        if(op==1){PureWaitSlot s;s.is_ref=true;s.is_const=true;st.push_back(s);}
        else if(op>=2&&op<=8)pushk(op-3,false);
        else if(op==9||op==10)pushk(op-9,true);
        else if(op==16)pushk(int8_t(code[p+1]),false);
        else if(op==17)pushk(s2(code,p),false);
        else if(op==18||op==19||op==20){int64_t v=0;const int cp=op==18?code[p+1]:u2(code,p);if(!ldc(cp,op==20,v))return fail("ldc_non_numeric");pushk(v,op==20);}
        else if(op==21||(op>=26&&op<=29)){PureWaitSlot s;s.taint=ltaint[size_t(op==21?code[p+1]:op-26)]!=0;st.push_back(s);}
        else if(op==22||(op>=30&&op<=33)){PureWaitSlot s;s.is_long=true;s.taint=ltaint[size_t(op==22?code[p+1]:op-30)]!=0;st.push_back(s);}
        else if(op==25||(op>=42&&op<=45)){PureWaitSlot s;s.is_ref=true;s.local=op==25?code[p+1]:op-42;s.is_this=!static_method&&s.local==0;st.push_back(s);}
        else if(op==54||op==55||(op>=59&&op<=66)){ if(!pop(a))return fail("stack"); if(!a.taint)return fail("store_untainted"); r.stores=true; }
        else if(op==58||(op>=75&&op<=78))return fail("ref_store");
        else if(op==87){ if(!pop(a))return fail("stack"); r.pops=true; }
        else if(op==88){ if(!pop(a))return fail("stack"); if(!a.is_long&&!pop(b))return fail("stack"); r.pops=true; }
        else if(op==89){ if(st.empty())return fail("stack"); st.push_back(st.back()); }
        else if(op==92){ if(st.empty())return fail("stack"); if(st.back().is_long)st.push_back(st.back()); else { if(st.size()<2)return fail("stack"); auto x=st[st.size()-2],y=st.back(); st.push_back(x);st.push_back(y);} }
        else if(op==96||op==100||op==104||(op>=120&&op<=131&&(op%2==0)))  { if(!bin(false))return fail("stack"); }
        else if(op==97||op==101||op==105||(op>=121&&op<=131&&(op%2==1))) { if(op>=121&&op<=125&&op%2==1){ /* long shift: int count */ if(!pop(b)||!pop(a))return fail("stack");PureWaitSlot c;c.taint=a.taint||b.taint;c.is_long=true;st.push_back(c);} else if(!bin(true))return fail("stack"); }
        else if(op==108||op==109||op==112||op==113){ if(st.empty())return fail("stack"); const auto d=st.back(); if(!(d.is_const&&d.cval!=0)){ if(!d.from_field)return fail("div_nonconst"); r.field_divisor=true; } if(!bin(op==109||op==113))return fail("stack"); }
        else if(op==116||op==117){ if(st.empty())return fail("stack"); }
        else if(op==133){ if(!pop(a))return fail("stack"); a.is_long=true;a.is_const=false;st.push_back(a); }
        else if(op==136||op==145||op==146||op==147){ if(!pop(a))return fail("stack"); a.is_long=false;a.is_const=false;st.push_back(a); }
        else if(op==148){ if(!pop(b)||!pop(a))return fail("stack"); PureWaitSlot c;c.taint=a.taint||b.taint;st.push_back(c); }
        else if(op==132)return fail("iinc_counter");
        else if((op>=153&&op<=158)||op==198||op==199){ if(!pop(a))return fail("stack"); const int t=p+s2(code,p); if((t<begin||t>=end||p+3>=end)&&a.taint)++exits; if(a.taint){texit.push_back(t);texit.push_back(p+3);} if(!jump_to(t))return fail("stack_merge"); }
        else if(op>=159&&op<=166){ if(!pop(b)||!pop(a))return fail("stack"); const int t=p+s2(code,p); if((t<begin||t>=end||p+3>=end)&&(a.taint||b.taint))++exits; if(a.taint||b.taint){texit.push_back(t);texit.push_back(p+3);} if(!jump_to(t))return fail("stack_merge"); }
        else if(op==167){ const int t=p+s2(code,p); if(t<begin||t>=end){ // `iflt body; goto exit` (javac 1.5+ break): exit edge
                if(!st.empty())return fail("goto_exit_stack");
                if(std::find(texit.begin(),texit.end(),p)!=texit.end())++exits; live=false; p+=len; continue; } if(!jump_to(t))return fail("stack_merge"); live=false; }
        else if(op==178||op==180){
            const auto f=fld(u2(code,p),op==178);
            if(f.kind==PureWaitField::Retry){r.retry=true;return fail("field_retry");}
            if(f.kind!=PureWaitField::Ok||f.is_static!=(op==178))return fail("field_unresolved");
            if(f.volatile_)return fail("volatile_read");
            if(op==180){ if(!pop(a)||!a.is_ref)return fail("stack");
                // Receiver must be a local variable (never written in the loop:
                // reference stores are rejected); `this` or not, the runtime
                // evaluator re-checks non-null before each nap.
                if(a.local<0)return fail("getfield_non_local"); if(!a.is_this)r.local_receiver=true; }
            PureWaitSlot s;s.is_long=f.type=='J';s.is_ref=f.type=='L';s.from_field=f.type!='L';st.push_back(s);
        }
        else if(op==184){
            const auto m=inv(u2(code,p));
            if(m.kind==PureWaitInvoke::Retry){r.retry=true;return fail("invoke_retry");}
            if(m.kind==PureWaitInvoke::Clock){PureWaitSlot s;s.taint=true;s.is_long=true;st.push_back(s);if(p<clock&&!after_clock){} }
            else if(m.kind==PureWaitInvoke::Yield){ r.yield_any=true; if(p<clock)r.yield_first=true; }
            else if(m.kind==PureWaitInvoke::CurrentThread){PureWaitSlot s;s.is_ref=true;st.push_back(s);}
            else if(m.kind==PureWaitInvoke::Callee&&m.code&&depth==0){
                bool t=false;for(int i=0;i<m.arg_slots;++i){if(!pop(a))return fail("stack");t=t||a.taint;}
                // Callee: no loops, no invokes, no writes; read-only leaf.
                const auto& cc=*m.code;const int cn=int(cc.size());
                for(int q=0;q<cn;){const int l=op_len(cc,q);if(!l)return fail("callee_op");const int o=cc[q];
                    const bool ok=(o<=20)||(o>=21&&o<=53)||(o>=87&&o<=95)||(o>=96&&o<=131&&o!=108&&o!=109&&o!=112&&o!=113)||o==133||o==136||(o>=145&&o<=148)||
                        (o>=153&&o<=166&&q+s2(cc,q)>q)||(o==167&&q+s2(cc,q)>q)||(o>=172&&o<=177)||o==178||o==180||o==198||o==199;
                    if(!ok)return fail("callee_not_readonly");
                    if(o==178||o==180){const auto f=fld(u2(cc,q),o==178);if(f.kind!=PureWaitField::Ok||f.volatile_)return fail("callee_field");if(o==180)nothrow=false;}
                    if(o==18||o==19||o==20){int64_t v=0;if(!ldc(o==18?cc[q+1]:u2(cc,q),o==20,v))return fail("callee_ldc");}
                    q+=l;}
                r.calls=true; if(m.returns_value){PureWaitSlot s;s.taint=t;st.push_back(s);}
            }
            else return fail("invoke_other");
        }
        else if(op==165||op==166){ /* handled above (159..166) */ }
        else return fail("op_not_whitelisted");
        if(op==184&&p==clock)after_clock=true;
        p+=len;
    }
    if(!exits)return fail("no_clock_exit");
    // C3: try coverage is admitted only for a fully enclosing handler range and
    // a body proven not to throw; partial overlap stays unproved.
    for(const auto& h:handlers){
        if(std::max(begin,h.start)<std::min(end,h.end)){
            if(h.start>begin||h.end<end)return fail("try_partial");
            if(!nothrow)return fail("try_body_may_throw");
            if(r.field_divisor)return fail("try_field_divisor");
        }
    }
    r.begin=begin;r.end=end;r.nothrow=nothrow;r.tainted_exits=exits;
    r.kind=r.calls?17:r.stores?15:exits>=2?16:!r.yield_any?12:r.pops?18:r.yield_first?13:14;
    return r;
}

template<class Field,class Invoke,class Ldc>
PureWaitResult prove_pure_wait(const std::vector<uint8_t>& code,int clock,bool static_method,
        const std::vector<PureWaitHandler>& handlers,Field fld,Invoke inv,Ldc ldc,int depth=0){
    const auto original=prove_pure_wait_region(code,clock,static_method,handlers,fld,inv,ldc,depth,false);
    if(original.valid()||original.retry)return original;
    const auto inner=prove_pure_wait_region(code,clock,static_method,handlers,fld,inv,ldc,depth,true);
    return inner.valid()||inner.retry?inner:original;
}

// ---------------------------------------------------------------------------
// Concrete, side-effect-free evaluation of a PROVEN loop (runtime only).
// Starting AT the clock call `clock` with the frame's current operand stack,
// pretend currentTimeMillis returned `t` (every clock call in this pass gets
// the same t), and walk the original bytecode on private copies of locals and
// stack until either an exit branch is taken (1), control returns to `clock`
// for the next iteration without leaving (0), or anything cannot be decided
// exactly (-1: null receiver, zero divisor, unresolved/uninitialized field,
// unknown op...). It never writes Java state, never initializes a class and
// never calls Java. The caller naps only if EVERY integer t in its window
// yields 0, i.e. the original loop provably would not exit during the nap.
struct PureWaitVal { int64_t v=0; bool is_long=false; };
struct PureWaitNoObserver {bool step(int,int,const std::vector<PureWaitVal>&){return true;} bool finish(const std::vector<PureWaitVal>&){return true;} bool after(int,int,const std::vector<PureWaitVal>&){return true;}};
template<class Local,class GetStatic,class GetField,class Invoke,class Ldc,class Observer>
int pure_wait_eval_observed(const std::vector<uint8_t>& code,int begin,int end,int clock,std::vector<PureWaitVal> st,int64_t t,
        Local local,GetStatic gets,GetField getf,Invoke inv,Ldc ldc,Observer& observer){
    using namespace pure_wait_detail;
    std::vector<std::pair<int,PureWaitVal>> written;
    auto ld=[&](int idx,char type,PureWaitVal& out){for(auto it=written.rbegin();it!=written.rend();++it)if(it->first==idx){out=it->second;return true;}return local(idx,type,out);};
    auto pop=[&](PureWaitVal& x){if(st.empty())return false;x=st.back();st.pop_back();return true;};
    auto I=[](int64_t v){return int64_t(int32_t(uint32_t(uint64_t(v))));};
    int p=clock;bool first=true;
    for(int steps=0;steps<2048;++steps){
        if(p<begin||p>=end)return 1;
        if(p==clock&&!first)return observer.finish(st)?0:-1;
        first=false;
        const int op=code[size_t(p)];const int len=op_len(code,p);if(!len)return -1;
        if(!observer.step(p,op,st))return -1;
        PureWaitVal a,b;int next=p+len;
        auto push=[&](int64_t v,bool lng){PureWaitVal x;x.v=lng?v:I(v);x.is_long=lng;st.push_back(x);};
        if(op==0){}
        else if(op==1)push(0,false);
        else if(op>=2&&op<=8)push(op-3,false);
        else if(op==9||op==10)push(op-9,true);
        else if(op==16)push(int8_t(code[size_t(p+1)]),false);
        else if(op==17)push(s2(code,p),false);
        else if(op==18||op==19||op==20){int64_t v=0;if(!ldc(op==18?code[size_t(p+1)]:u2(code,p),op==20,v))return -1;push(v,op==20);}
        else if(op==21||op==22||op==25||(op>=26&&op<=45)){
            const int idx=op<=25?code[size_t(p+1)]:(op-26)&3;const char ty=op==21||(op>=26&&op<=29)?'I':op==22||(op>=30&&op<=33)?'J':op==25||(op>=42&&op<=45)?'L':'?';
            if(ty=='?')return -1;PureWaitVal x;if(!ld(idx,ty,x))return -1;st.push_back(x);}
        else if(op==54||op==55||(op>=59&&op<=66)){const int idx=op<=55?code[size_t(p+1)]:(op-59)&3;if(!pop(a))return -1;written.emplace_back(idx,a);}
        else if(op==87){if(!pop(a))return -1;}
        else if(op==88){if(!pop(a))return -1;if(!a.is_long&&!pop(b))return -1;}
        else if(op==89){if(st.empty())return -1;st.push_back(st.back());}
        else if(op==92){if(st.empty())return -1;if(st.back().is_long)st.push_back(st.back());else{if(st.size()<2)return -1;auto x=st[st.size()-2],y=st.back();st.push_back(x);st.push_back(y);}}
        else if(op>=96&&op<=115&&(op%4==0||op%4==1)){ // i/l add sub mul div rem
            if(!pop(b)||!pop(a))return -1;const bool lng=op%4==1;const int k=(op-96)/4;int64_t r=0;
            if(lng){const uint64_t x=uint64_t(a.v),y=uint64_t(b.v);
                if(k==0)r=int64_t(x+y);else if(k==1)r=int64_t(x-y);else if(k==2)r=int64_t(x*y);
                else{if(b.v==0)return -1;if(a.v==INT64_MIN&&b.v==-1)r=k==3?INT64_MIN:0;else r=k==3?a.v/b.v:a.v%b.v;}}
            else{const int32_t x=int32_t(a.v),y=int32_t(b.v);
                if(k==0)r=I(int64_t(uint32_t(x)+uint32_t(y)));else if(k==1)r=I(int64_t(uint32_t(x)-uint32_t(y)));else if(k==2)r=I(int64_t(uint32_t(x)*uint32_t(y)));
                else{if(y==0)return -1;if(x==INT32_MIN&&y==-1)r=k==3?INT32_MIN:0;else r=k==3?x/y:x%y;}}
            push(r,lng);}
        else if(op==116){if(!pop(a))return -1;push(-int64_t(int32_t(a.v)),false);}
        else if(op==117){if(!pop(a))return -1;push(int64_t(0-uint64_t(a.v)),true);}
        else if(op>=120&&op<=125){if(!pop(b)||!pop(a))return -1;const bool lng=op%2==1;const int sh=int(b.v)&(lng?63:31);int64_t r;
            if(lng)r=op==121?int64_t(uint64_t(a.v)<<sh):op==123?(a.v>>sh):int64_t(uint64_t(a.v)>>sh);
            else{const int32_t x=int32_t(a.v);r=op==120?I(int64_t(uint32_t(x)<<sh)):op==122?(x>>sh):int64_t(uint32_t(x)>>sh);}
            push(r,lng);}
        else if(op>=126&&op<=131){if(!pop(b)||!pop(a))return -1;const bool lng=op%2==1;const int k=(op-126)/2;
            const int64_t r=k==0?(a.v&b.v):k==1?(a.v|b.v):(a.v^b.v);push(r,lng);}
        else if(op==133){if(!pop(a))return -1;push(int64_t(int32_t(a.v)),true);}
        else if(op==136){if(!pop(a))return -1;push(I(a.v),false);}
        else if(op==145){if(!pop(a))return -1;push(int8_t(a.v),false);}
        else if(op==146){if(!pop(a))return -1;push(uint16_t(a.v),false);}
        else if(op==147){if(!pop(a))return -1;push(int16_t(a.v),false);}
        else if(op==148){if(!pop(b)||!pop(a))return -1;push(a.v<b.v?-1:a.v>b.v?1:0,false);}
        else if((op>=153&&op<=158)||op==198||op==199){if(!pop(a))return -1;const int64_t x=a.v;
            const bool take=op==153||op==198?x==0:op==154||op==199?x!=0:op==155?x<0:op==156?x>=0:op==157?x>0:x<=0;
            if(take)next=p+s2(code,p);}
        else if(op>=159&&op<=166){if(!pop(b)||!pop(a))return -1;const int64_t x=a.v,y=b.v;
            const bool take=op==159||op==165?x==y:op==160||op==166?x!=y:op==161?x<y:op==162?x>=y:op==163?x>y:x<=y;
            if(take)next=p+s2(code,p);}
        else if(op==167)next=p+s2(code,p);
        else if(op==178){PureWaitVal x;if(!gets(u2(code,p),x))return -1;st.push_back(x);}
        else if(op==180){if(!pop(a))return -1;if(a.v==0)return -1;PureWaitVal x;if(!getf(int32_t(a.v),u2(code,p),x))return -1;st.push_back(x);}
        else if(op==184){const auto m=inv(u2(code,p));
            if(m.kind==PureWaitInvoke::Clock)push(t,true);
            else if(m.kind==PureWaitInvoke::Yield){}
            else return -1;}
        else return -1;
        if(!observer.after(p,op,st))return -1;
        p=next;
    }
    return -1;
}

template<class Local,class GetStatic,class GetField,class Invoke,class Ldc>
int pure_wait_eval(const std::vector<uint8_t>& code,int begin,int end,int clock,std::vector<PureWaitVal> st,int64_t t,
        Local local,GetStatic gets,GetField getf,Invoke inv,Ldc ldc){
    PureWaitNoObserver observer;return pure_wait_eval_observed(code,begin,end,clock,std::move(st),t,local,gets,getf,inv,ldc,observer);
}

// ---------------------------------------------------------------------------
// 0.2.125 C4/C5: read-only spin proof by concrete evaluation (runtime only).
// Walk the ORIGINAL bytecode from `start` with the frame's current values,
// following the branches those values select, until control reaches `target`
// again. Proven (returns kind 19..22) only if the whole path:
//  - contains no write of any kind (local, field, array, monitor, new, throw,
//    return), no clock read (that is C2), no sleep/wait, no other call except
//    Thread.yield and the host read-only queries isShown()/getCurrent();
//  - reads only non-volatile fields of initialized classes / non-null objects;
//  - has at least one conditional branch, and every conditional branch
//    compares at least one value read from a field or a host query.
// Then, with nothing changed, the thread provably repeats this exact path
// forever: only another thread or a host callback can make it leave.
// call(op,cp,stack) returns 0 = not allowed, 1 = yield (no value),
// 2 = isShown (pushed 0/1), 3 = getCurrent (pushed ref); it pops the receiver.
enum { kSpinFlag=19, kSpinFlagYield=20, kSpinQuery=21, kSpinShown=22 };
template<class Local,class GetStatic,class GetField,class Call>
int pure_spin_eval(const std::vector<uint8_t>& code,int start,int target,std::vector<PureWaitVal> st,
        Local local,GetStatic gets,GetField getf,Call call){
    using namespace pure_wait_detail;
    std::vector<char> ext(st.size(),0);
    auto push=[&](int64_t v,bool lng,bool e){PureWaitVal x;x.v=lng?v:int64_t(int32_t(uint32_t(uint64_t(v))));x.is_long=lng;st.push_back(x);ext.push_back(e);};
    auto pop=[&](PureWaitVal& x,bool& e){if(st.empty())return false;x=st.back();e=ext.back()!=0;st.pop_back();ext.pop_back();return true;};
    bool yield=false,shown=false,query=false;int branches=0;
    int p=start;
    for(int steps=0;steps<64;++steps){
        if(p==target&&steps>0){
            // The site itself (e.g. the yield whose hook asked) counts too.
            if(code[size_t(p)]==184){auto c=st;const int k=call(184,u2(code,p),c);if(k!=1)return 0;yield=true;}
            break;}
        if(p<0||p>=int(code.size()))return 0;
        const int op=code[size_t(p)];const int len=op_len(code,p);if(!len)return 0;
        int next=p+len;PureWaitVal a,b;bool ea=false,eb=false;
        if(op==0){}
        else if(op==1)push(0,false,false);
        else if(op>=2&&op<=8)push(op-3,false,false);
        else if(op==9||op==10)push(op-9,true,false);
        else if(op==16)push(int8_t(code[size_t(p+1)]),false,false);
        else if(op==17)push(s2(code,p),false,false);
        else if(op==21||op==22||op==25||(op>=26&&op<=45)){
            const int idx=op<=25?code[size_t(p+1)]:(op-26)&3;
            const char ty=op==21||(op>=26&&op<=29)?'I':op==22||(op>=30&&op<=33)?'J':op==25||(op>=42&&op<=45)?'L':'?';
            if(ty=='?')return 0;PureWaitVal x;if(!local(idx,ty,x))return 0;push(x.v,x.is_long,false);}
        else if(op==87){if(!pop(a,ea))return 0;}
        else if(op==89){if(st.empty())return 0;st.push_back(st.back());ext.push_back(ext.back());}
        else if(op==96||op==100||op==126||op==128||op==130){if(!pop(b,eb)||!pop(a,ea))return 0;
            const int32_t x=int32_t(a.v),y=int32_t(b.v);
            const int64_t r=op==96?int64_t(uint32_t(x)+uint32_t(y)):op==100?int64_t(uint32_t(x)-uint32_t(y)):op==126?(x&y):op==128?(x|y):(x^y);
            push(r,false,ea||eb);}
        else if(op==148){if(!pop(b,eb)||!pop(a,ea))return 0;push(a.v<b.v?-1:a.v>b.v?1:0,false,ea||eb);}
        else if((op>=153&&op<=158)||op==198||op==199){if(!pop(a,ea))return 0;if(!ea)return 0;++branches;const int64_t x=a.v;
            const bool take=op==153||op==198?x==0:op==154||op==199?x!=0:op==155?x<0:op==156?x>=0:op==157?x>0:x<=0;
            if(take)next=p+s2(code,p);}
        else if(op>=159&&op<=166){if(!pop(b,eb)||!pop(a,ea))return 0;if(!ea&&!eb)return 0;++branches;const int64_t x=a.v,y=b.v;
            const bool take=op==159||op==165?x==y:op==160||op==166?x!=y:op==161?x<y:op==162?x>=y:op==163?x>y:x<=y;
            if(take)next=p+s2(code,p);}
        else if(op==167)next=p+s2(code,p);
        else if(op==178){PureWaitVal x;if(!gets(u2(code,p),x))return 0;push(x.v,x.is_long,true);}
        else if(op==180){if(!pop(a,ea))return 0;if(a.v==0)return 0;PureWaitVal x;if(!getf(int32_t(a.v),u2(code,p),x))return 0;push(x.v,x.is_long,true);}
        else if(op==182||op==184){
            const size_t before=st.size();const int k=call(op,u2(code,p),st);if(!k)return 0;
            ext.resize(st.size(),1);if(st.size()>before||k==2||k==3){if(!ext.empty())ext.back()=1;}
            if(k==1)yield=true;else if(k==2)shown=true;else if(k==3)query=true;}
        else return 0;
        p=next;
        if(steps==63&&p!=target)return 0;
    }
    if(p!=target||!branches)return 0;
    return shown?kSpinShown:query?kSpinQuery:yield?kSpinFlagYield:kSpinFlag;
}
