#pragma once
// Per-state idle-nap eligibility, never a rewrite or
// frame/clock-rate certificate. Arithmetic and selected branch execution are
// performed by the existing pure_wait evaluator; this observes provenance.
#include "pure_wait_prover.h"
#include <array>
#include <bitset>
#include <limits>

struct PureCfgResult {
    bool safe=false;
    const char* reject="";
    unsigned evaluated_ticks=0,covered_integer_ticks=0,max_path=0,max_clock_sites=0;
};
// Immutable instruction boundaries. Runtime owns this with the method epoch;
// no Java value or successful dynamic proof is cached here.
struct PureCfgPlan {
    const uint8_t* data=nullptr;
    size_t size=0;
    std::vector<char> boundaries;
    const char* reject="";
    explicit PureCfgPlan(const std::vector<uint8_t>& code):data(code.data()),size(code.size()) {
        if(code.empty()||code.size()>65535){reject="method_or_stack_limit";return;}
        boundaries.assign(code.size(),0);
        for(int pc=0;pc<int(code.size());){
            const int len=pure_wait_detail::op_len(code,pc);
            if(len<=0||size_t(pc)+len>code.size()){reject="malformed_method";return;}
            boundaries[size_t(pc)]=1;pc+=len;
        }
    }
    bool matches(const std::vector<uint8_t>& code)const{return data==code.data()&&size==code.size();}
};
namespace pure_cfg_detail {
constexpr size_t local_limit=256,stack_limit=32,path_limit=128,window_limit=256,method_limit=65535;
enum Type {Bad=0,Int,Long,Ref};
struct Meta {
    Type type=Bad;bool clock=false;int local_ref=-1;
    bool range_known=false;int64_t lo=0,hi=0;
    std::bitset<local_limit> deps;
};
template<class Field,class Invoke>
struct Observer {
    const std::vector<uint8_t>& code;
    const std::vector<char>& boundaries;
    const std::vector<PureWaitHandler>& handlers;
    const std::vector<PureWaitVal>& original;
    int clock_pc;Field field;Invoke invoke;
    std::vector<Meta> stack;
    std::array<Meta,local_limit> shadow{};
    std::bitset<local_limit> shadow_set,invalid,reads,writes;
    std::vector<int> visited;
    const char* reject="";bool clock_branch=false,clock_seen=false;
    bool intervals=false;int64_t clock_lo=0,clock_hi=0;unsigned clock_sites=0;
    Observer(const std::vector<uint8_t>& c,const std::vector<char>& at,const std::vector<PureWaitHandler>& h,
             const std::vector<PureWaitVal>& initial,int pc,Field f,Invoke i,
             bool ranged=false,int64_t low=0,int64_t high=0)
        :code(c),boundaries(at),handlers(h),original(initial),clock_pc(pc),field(f),invoke(i),
         intervals(ranged),clock_lo(low),clock_hi(high){
        for(const auto& v:initial){Meta m;m.type=v.is_long?Long:Int;m.lo=m.hi=v.v;m.range_known=true;stack.push_back(m);}
    }
    bool fail(const char* reason){reject=reason;return false;}
    bool pop(Meta& value){if(stack.empty())return fail("stack_underflow");value=stack.back();stack.pop_back();return true;}
    bool numeric(Meta& value,Type type){return pop(value)&&(value.type==type||fail("numeric_type"));}
    void push(Type type,bool clock=false){Meta m;m.type=type;m.clock=clock;
        if(intervals&&clock){m.lo=clock_lo;m.hi=clock_hi;m.range_known=true;}stack.push_back(m);}
    bool load(int slot,Type type){
        if(slot<0||size_t(slot)>=local_limit||(type==Long&&size_t(slot)+1>=local_limit))return fail("local_limit");
        if(invalid[size_t(slot)])return fail("overlapping_local_type");
        Meta m;
        if(shadow_set[size_t(slot)]){m=shadow[size_t(slot)];if(m.type!=type)return fail("local_type");}
        else{m.type=type;m.deps.set(size_t(slot));if(type==Long)m.deps.set(size_t(slot)+1);if(type==Ref)m.local_ref=slot;reads|=m.deps;}
        stack.push_back(m);return true;
    }
    bool store(int slot,Type type){
        if(slot<0||size_t(slot)>=local_limit||(type==Long&&size_t(slot)+1>=local_limit))return fail("local_limit");
        Meta m;if(!numeric(m,type))return false;
        if(!m.clock)return fail("local_store_not_current_clock");
        writes.set(size_t(slot));if(type==Long)writes.set(size_t(slot)+1);
        if(slot>0&&shadow_set[size_t(slot)-1]&&shadow[size_t(slot)-1].type==Long)invalid.set(size_t(slot)-1);
        shadow[size_t(slot)]=m;shadow_set.set(size_t(slot));invalid.reset(size_t(slot));
        if(type==Long){shadow_set.reset(size_t(slot)+1);invalid.set(size_t(slot)+1);}
        return true;
    }
    static bool add(int64_t x,int64_t y,int64_t low,int64_t high,int64_t& out){
        if((y>0&&x>high-y)||(y<0&&x<low-y))return false;out=x+y;return out>=low&&out<=high;
    }
    static bool sub(int64_t x,int64_t y,int64_t low,int64_t high,int64_t& out){
        if((y>0&&x<low+y)||(y<0&&x>high+y))return false;out=x-y;return out>=low&&out<=high;
    }
    static int compare(int64_t a,int64_t b){return a<b?-1:a>b?1:0;}
    bool binary(Type first,Type second,Type out,int opcode){
        Meta a,b;if(!numeric(b,second)||!numeric(a,first))return false;
        Meta m;m.type=out;m.clock=a.clock||b.clock;m.deps=a.deps|b.deps;
        if(intervals&&m.clock){
            if(!a.range_known||!b.range_known)return fail("unknown_clock_range");
            if(a.clock&&b.clock)return fail("independent_clock_combination");
            if(opcode==148){m.lo=compare(a.lo,b.hi);m.hi=compare(a.hi,b.lo);}
            else {
                const int64_t low=out==Long?INT64_MIN:INT32_MIN,high=out==Long?INT64_MAX:INT32_MAX;
                if(opcode==96||opcode==97){if(!add(a.lo,b.lo,low,high,m.lo)||!add(a.hi,b.hi,low,high,m.hi))return fail("clock_arithmetic_overflow");}
                else if(opcode==100||opcode==101){if(!sub(a.lo,b.hi,low,high,m.lo)||!sub(a.hi,b.lo,low,high,m.hi))return fail("clock_arithmetic_overflow");}
                else return fail("clock_non_affine_arithmetic");
            }
            m.range_known=true;
        }
        stack.push_back(m);return true;
    }
    bool unary(Type first,Type out,int opcode){
        Meta m;if(!numeric(m,first))return false;
        if(intervals&&m.clock){
            if(!m.range_known)return fail("unknown_clock_range");
            if(opcode==116||opcode==117){const int64_t low=out==Long?INT64_MIN:INT32_MIN,high=out==Long?INT64_MAX:INT32_MAX;
                int64_t a,b;if(!sub(0,m.hi,low,high,a)||!sub(0,m.lo,low,high,b))return fail("clock_arithmetic_overflow");m.lo=a;m.hi=b;}
            else {const int64_t low=opcode==145?INT8_MIN:opcode==146?0:opcode==147?INT16_MIN:opcode==136?INT32_MIN:INT64_MIN;
                const int64_t high=opcode==145?INT8_MAX:opcode==146?UINT16_MAX:opcode==147?INT16_MAX:opcode==136?INT32_MAX:INT64_MAX;
                if(m.lo<low||m.hi>high)return fail("clock_narrowing_wrap");}
        }
        m.type=out;m.local_ref=-1;stack.push_back(m);return true;
    }
    static int relation(int opcode,const Meta& a,const Meta& b){
        if(opcode==153||opcode==159||opcode==165||opcode==198){
            if(a.lo==a.hi&&b.lo==b.hi&&a.lo==b.lo)return 1;
            if(a.hi<b.lo||a.lo>b.hi)return 0;return -1;
        }
        if(opcode==154||opcode==160||opcode==166||opcode==199){const int same=relation(153,a,b);return same<0?-1:1-same;}
        if(opcode==155||opcode==161){if(a.hi<b.lo)return 1;if(a.lo>=b.hi)return 0;return -1;}
        if(opcode==156||opcode==162){const int less=relation(155,a,b);return less<0?-1:1-less;}
        if(opcode==157||opcode==163){if(a.lo>b.hi)return 1;if(a.hi<=b.lo)return 0;return -1;}
        if(opcode==158||opcode==164){const int more=relation(157,a,b);return more<0?-1:1-more;}
        return -1;
    }
    bool condition(int opcode,const Meta& a,const Meta& b){
        if(intervals&&(!a.range_known||!b.range_known||relation(opcode,a,b)<0))return fail("nonuniform_clock_branch");
        clock_branch=clock_branch||a.clock||b.clock;return true;
    }
    bool step(int pc,int op,const std::vector<PureWaitVal>& actual){
        using namespace pure_wait_detail;
        if(pc<0||size_t(pc)>=code.size()||!boundaries[size_t(pc)])return fail("not_instruction_boundary");
        if(visited.size()>=path_limit||std::find(visited.begin(),visited.end(),pc)!=visited.end())return fail("non_clock_cycle_or_budget");
        for(const auto& h:handlers)if(pc==h.pc||(!intervals&&pc>=h.start&&pc<h.end))return fail("handler_or_protected_path");
        visited.push_back(pc);
        if(actual.size()!=stack.size()||stack.size()>stack_limit)return fail("stack_shape");
        for(size_t i=0;i<actual.size();++i)if(actual[i].is_long!=(stack[i].type==Long))return fail("stack_category");
        Meta a,b;
        if(op==0)return true;
        if(op==1){push(Ref);return true;}
        if((op>=2&&op<=8)||op==16||op==17||op==18||op==19){push(Int);return true;}
        if(op==9||op==10||op==20){push(Long);return true;}
        if(op==21||(op>=26&&op<=29))return load(op==21?code[size_t(pc)+1]:op-26,Int);
        if(op==22||(op>=30&&op<=33))return load(op==22?code[size_t(pc)+1]:op-30,Long);
        if(op==25||(op>=42&&op<=45))return load(op==25?code[size_t(pc)+1]:op-42,Ref);
        if(op==54||(op>=59&&op<=62))return store(op==54?code[size_t(pc)+1]:op-59,Int);
        if(op==55||(op>=63&&op<=66))return store(op==55?code[size_t(pc)+1]:op-63,Long);
        if(op==87)return pop(a)&&(a.type!=Long||fail("pop_category"));
        if(op==88){if(!pop(a))return false;return a.type==Long||(pop(b)&&(b.type!=Long||fail("pop2_category")));}
        if(op==89){if(stack.empty()||stack.back().type==Long)return fail("dup_category");stack.push_back(stack.back());return true;}
        if(op==92){if(stack.empty())return fail("dup2_category");if(stack.back().type==Long)stack.push_back(stack.back());else{if(stack.size()<2||stack[stack.size()-2].type==Long)return fail("dup2_category");a=stack[stack.size()-2];b=stack.back();stack.push_back(a);stack.push_back(b);}return true;}
        if(op>=96&&op<=115&&(op%4==0||op%4==1)){const Type t=op%4==1?Long:Int;return binary(t,t,t,op);}
        if(op==116||op==117){const Type t=op==117?Long:Int;return unary(t,t,op);}
        if(op>=120&&op<=125){const Type t=op%2?Long:Int;return binary(t,Int,t,op);}
        if(op>=126&&op<=131){const Type t=op%2?Long:Int;return binary(t,t,t,op);}
        if(op==133)return unary(Int,Long,op);
        if(op==136)return unary(Long,Int,op);
        if(op>=145&&op<=147)return unary(Int,Int,op);
        if(op==148)return binary(Long,Long,Int,op);
        if((op>=153&&op<=158)||op==198||op==199){if(!numeric(a,op>=198?Ref:Int))return false;b.type=Int;b.range_known=true;return condition(op,a,b);}
        if(op>=159&&op<=166){const Type t=op>=165?Ref:Int;if(!numeric(b,t)||!numeric(a,t))return false;return condition(op,a,b);}
        if(op==167)return true;
        if(op==178||op==180){
            const auto f=field(u2(code,pc),op==178);
            if(f.kind!=PureWaitField::Ok||f.is_static!=(op==178)||f.volatile_)return fail("field_not_readonly_ready");
            if(op==180){if(!numeric(a,Ref))return false;if(a.local_ref<0)return fail("field_receiver_not_local");}
            const Type t=f.type=='J'?Long:f.type=='I'?Int:f.type=='L'?Ref:Bad;
            if(t==Bad)return fail("field_type");push(t);return true;
        }
        if(op==184){
            const auto m=invoke(u2(code,pc));
            if(m.kind==PureWaitInvoke::Clock){if((!intervals&&(pc!=clock_pc||clock_seen))||clock_sites>=2)return fail("additional_clock");clock_seen=true;++clock_sites;push(Long,true);return true;}
            if(m.kind==PureWaitInvoke::Yield)return true;
            return fail("unknown_invoke");
        }
        return fail("effect_or_unsupported_opcode");
    }
    bool after(int,int,const std::vector<PureWaitVal>& actual){
        if(actual.size()!=stack.size())return fail("after_stack_shape");
        for(size_t i=0;i<actual.size();++i){
            Meta& m=stack[i];if(actual[i].is_long!=(m.type==Long))return fail("after_stack_category");
            if(m.type==Int&&(actual[i].v<INT32_MIN||actual[i].v>INT32_MAX))return fail("invalid_integer_snapshot");
            if(m.type==Ref&&(actual[i].v<0||actual[i].v>INT32_MAX))return fail("invalid_reference_snapshot");
            if(intervals&&m.clock){if(!m.range_known||actual[i].v<m.lo||actual[i].v>m.hi)return fail("representative_outside_range");}
            else {m.lo=m.hi=actual[i].v;m.range_known=true;}
        }
        return true;
    }
    bool finish(const std::vector<PureWaitVal>& actual){
        if(!clock_seen||!clock_branch)return fail("no_current_clock_guard");
        if(actual.size()!=original.size()||stack.size()!=original.size())return fail("return_stack_shape");
        for(size_t i=0;i<actual.size();++i){
            if(actual[i].v!=original[i].v||actual[i].is_long!=original[i].is_long||stack[i].clock||
               stack[i].type!=(original[i].is_long?Long:Int))return fail("return_stack_not_invariant");
        }
        return true;
    }
};
}
template<class Local,class Field,class GetStatic,class GetField,class Invoke,class Ldc>
PureCfgResult prove_pure_cfg_window(const std::vector<uint8_t>& code,int clock,const std::vector<PureWaitVal>& initial,
        int64_t now,int64_t window,const std::vector<PureWaitHandler>& handlers,
        Local local,Field field,GetStatic gets,GetField getf,Invoke invoke,Ldc ldc,bool interval_mode=false,const PureCfgPlan* cached=nullptr){
    using namespace pure_cfg_detail;using namespace pure_wait_detail;
    PureCfgResult result;auto fail=[&](const char* why){result.reject=why;return result;};
    if(code.empty()||code.size()>method_limit||initial.size()>stack_limit)return fail("method_or_stack_limit");
    // PureWaitVal intentionally conflates int/ref category-1 values. Until a
    // typed VM adapter is supplied, only empty or explicit category-2 entry
    // stacks are certified; a numeric match must not launder int into ref.
    for(const auto& value:initial)if(!value.is_long)return fail("untyped_category1_entry");
    if(window<0||uint64_t(window)>window_limit||now>INT64_MAX-window)return fail("window_range");
    std::vector<char> rebuilt;
    if(cached){if(!cached->matches(code))return fail("plan_identity");if(*cached->reject)return fail(cached->reject);}
    else {PureCfgPlan plan(code);if(*plan.reject)return fail(plan.reject);rebuilt=std::move(plan.boundaries);}
    const auto& at=cached?cached->boundaries:rebuilt;
    if(clock<0||size_t(clock)+3>code.size()||!at[size_t(clock)]||code[size_t(clock)]!=184||invoke(u2(code,clock)).kind!=PureWaitInvoke::Clock)return fail("not_exact_clock_site");
    std::bitset<local_limit> all_reads,all_writes;
    const int64_t evaluations=interval_mode?1:window+1;
    for(int64_t delta=0;delta<evaluations;++delta){
        Observer<Field,Invoke> observer(code,at,handlers,initial,clock,field,invoke,interval_mode,now,now+window);
        const int decision=pure_wait_eval_observed(code,0,int(code.size()),clock,initial,now+delta,local,gets,getf,invoke,ldc,observer);
        ++result.evaluated_ticks;result.max_path=std::max(result.max_path,unsigned(observer.visited.size()));result.max_clock_sites=std::max(result.max_clock_sites,observer.clock_sites);
        if(decision!=0)return fail(*observer.reject?observer.reject:"exit_or_undecidable");
        all_reads|=observer.reads;all_writes|=observer.writes;
    }
    // A different future clock path may skip a store. No path may consult
    // an entry-local value that another admitted pass could have overwritten.
    if((all_reads&all_writes).any())return fail("mutable_entry_local_dependency");
    result.covered_integer_ticks=unsigned(window+1);result.safe=true;return result;
}
