// Execute bounded, acyclic, read-only instance methods with the SAME fast
// interpreter. No Java allocation/call/write/monitor/clock read can occur.
// The scratch frame is not published. On any unresolved member, null/bounds
// check or insufficient budget, discard it and perform the ordinary invocation;
// the real Java frame then owns exceptions and their original stack trace.
static bool classify_switch_field_leaf(const Method& m) {
#ifdef J2ME_P61_PROF
    return false;
#else
    const auto& b=m.code;
    if(m.native || (m.flags&(0x0008|0x0020|0x0100|0x0400)) || !m.handlers.empty() ||
       m.desc!="(I)I" || m.max_locals<2 || m.max_stack<1 || city_method_traced_name(&m) ||
       b.size()<25 || b.size()>512 || b[0]!=27 || b[1]!=170)return false;
    const int64_t count=int64_t(jitr::s32(b.data()+12))-jitr::s32(b.data()+8)+1;
    if(count<=0||count>64||16+4*count>int64_t(b.size()))return false;
    const int64_t end=16+4*count;
    for(int64_t i=0;i<count;++i){
        const int64_t pc=1+int64_t(jitr::s32(b.data()+16+4*i));
        if(pc>=end&&pc+4<int64_t(b.size())&&b[pc]==42&&b[pc+1]==180&&b[pc+4]==172)return true;
    }
    return false;
#endif
}

static bool read_switch_field(Method& m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
    if(count!=2||budget<5||!args||args[0].i||args[0].l||args[0].is_long||
       args[1].ref||args[1].l||args[1].is_long)return false;
    auto& heap=VMS_HEAP(g_heap);
    const int self=args[0].ref;
    if(self<=0||size_t(self)>=heap.size())return false;
    const auto& object=heap[self];
    if(object.is_array||object.cls!=m.class_id||m.class_id<0||size_t(m.class_id)>=VMS_CL(g_classes).size())return false;

    const auto& b=m.code;
    const int32_t key=args[1].i,low=jitr::s32(b.data()+8),high=jitr::s32(b.data()+12);
    if(key<low||key>high)return false;
    const int64_t pc=1+int64_t(jitr::s32(b.data()+16+4*(int64_t(key)-low)));
    const int64_t end=16+4*(int64_t(high)-low+1);
    if(pc<end||pc+4>=int64_t(b.size())||b[pc]!=42||b[pc+1]!=180||b[pc+4]!=172||
       size_t(pc+1)>=m.quick.size())return false;
    const auto& q=m.quick[size_t(pc+1)];
    if(q.kind!=1||q.b<0||size_t(q.b)>=object.fields.size())return false;

    // Only the resolved exact field arm has five bytecodes on every success.
    // A default, different arm, or unresolved field returns to the invoke.
    const auto& cp=VMS_CL(g_classes)[m.class_id].cp;
    const unsigned field=(unsigned(b[pc+2])<<8)|b[pc+3];
    const auto tagged=[&](int i,int tag){return i>0&&size_t(i)<cp.size()&&cp[size_t(i)].tag==tag;};
    if(!tagged(field,9)||!tagged(cp[field].b,12))return false;
    const int descriptor=cp[size_t(cp[field].b)].b;
    if(!tagged(descriptor,1)||cp[size_t(descriptor)].utf!="I")return false;
    const auto& value=object.fields[size_t(q.b)];
    if(value.is_long||value.ref||value.l)return false;
    result=value;executed=5;
    return true;
}

static bool classify_read_leaf(const Method& m) {
#ifdef J2ME_P61_PROF
    return false; // retain per-op diagnostic hook accounting
#else
    if(m.native || (m.flags&(0x0008|0x0020|0x0100|0x0400)) || !m.handlers.empty() ||
       m.code.empty() || m.code.size()>96 || m.max_locals>8 || m.max_stack>8 ||
       m.name=="<init>" || m.name=="<clinit>" || city_method_traced_name(&m))return false;
    // Wide arguments need JVM two-local-slot layout, which this path excludes.
    const size_t close=m.desc.find(')');
    if(close==std::string::npos || close+1>=m.desc.size() || m.desc.find('J')!=std::string::npos || m.desc.find('D')!=std::string::npos)return false;
    const char ret=m.desc[close+1];if(ret!='I' && ret!='B' && ret!='C' && ret!='S' && ret!='Z' && ret!='L' && ret!='[')return false;
    bool start[96]={};
    for(size_t pc=0;pc<m.code.size();) {
        start[pc]=true;const int op=m.code[pc],len=jvm_op_length(m.code,int(pc));
        if(len<=0 || pc+size_t(len)>m.code.size())return false;
        const bool allowed=op<=8 || op==16 || op==17 || op==18 || op==19 || op==21 || op==25 ||
            (op>=26&&op<=29)||(op>=42&&op<=45)||op==46||(op>=50&&op<=54)||op==58||
            (op>=59&&op<=62)||(op>=75&&op<=78)||op==87||op==89||op==95||op==96||op==100||op==104||op==116||
            op==120||op==122||op==124||op==126||op==128||op==130||op==132||(op>=145&&op<=147)||
            (op>=153&&op<=167)||op==172||op==176||op==180||op==190||op==198||op==199;
        if(!allowed)return false;
        pc+=size_t(len);
    }
    for(size_t pc=0;pc<m.code.size();) {
        const int op=m.code[pc],len=jvm_op_length(m.code,int(pc));
        if((op>=153&&op<=167)||op==198||op==199) {
            const int target=int(pc)+rs16(m.code.data()+pc+1);
            if(target<=int(pc) || target>=int(m.code.size()) || !start[target])return false;
        }
        pc+=size_t(len);
    }
    return true;
#endif
}
static bool is_reference_test_leaf(const Method& m) {
    const auto& b=m.code;
    return m.desc=="()Z"&&b.size()==11&&b[0]==42&&b[1]==180&&
           (b[4]==198||b[4]==199)&&b[5]==0&&b[6]==5&&
           (b[7]==3||b[7]==4)&&b[8]==172&&(b[9]==3||b[9]==4)&&b[10]==172;
}
#if defined(__aarch64__)
static bool read_leaf_ref_result(uint8_t results,const Value& value,Value& out,unsigned& executed) {
    if(value.is_long||value.i||value.l)return false;
    out=Value::of_i((results >> (value.ref!=0)) & 1);
    executed=5;
    return true;
}
#endif
// Exact read-only bodies avoid scratch-vector/frame setup. All declines
// retain the generic interpreter below; neither arguments nor output change.
static bool execute_read_leaf_fused(Method* m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
#ifdef J2ME_P61_PROF
    return false;
#else
    if(!m||!args||m->class_id<0||size_t(m->class_id)>=VMS_CL(g_classes).size())return false;
    const auto& b=m->code;
#if defined(__aarch64__)
    const uint8_t ref_results=m->read_leaf_ref_results;
    bool field=false, ref_test=false;
    unsigned cost=5;
    if(ref_results) {
        if(count!=1)return false;
    } else {
        field=b.size()==5&&b[0]==42&&b[1]==180&&(b[4]==172||b[4]==176)&&count==1&&m->desc.size()>=3&&m->desc[0]=='('&&m->desc[1]==')';
        ref_test=count==1&&is_reference_test_leaf(*m);
        const bool short_mask=(b.size()==10||b.size()==11)&&b[0]==42&&b[1]==180&&b[4]==27&&b[5]==53&&
            ((b.size()==10&&b[6]==18&&b[8]==126&&b[9]==172)||(b.size()==11&&b[6]==19&&b[9]==126&&b[10]==172))&&count==2&&m->desc=="(I)I";
        if(!field&&!ref_test&&!short_mask)return false;
        cost=field?3:(ref_test?5:7);
    }
    if(budget<cost||m->quick.size()<2)return false;
#else
    const bool field=b.size()==5&&b[0]==42&&b[1]==180&&(b[4]==172||b[4]==176)&&count==1&&m->desc.size()>=3&&m->desc[0]=='('&&m->desc[1]==')';
    const bool ref_test=count==1&&is_reference_test_leaf(*m);
    const bool short_mask=(b.size()==10||b.size()==11)&&b[0]==42&&b[1]==180&&b[4]==27&&b[5]==53&&
        ((b.size()==10&&b[6]==18&&b[8]==126&&b[9]==172)||(b.size()==11&&b[6]==19&&b[9]==126&&b[10]==172))&&count==2&&m->desc=="(I)I";
    unsigned cost=7;
    if(field)cost=3;
    if(ref_test)cost=5;
    if((!field&&!short_mask&&!ref_test)||budget<cost||m->quick.size()<2)return false;
#endif
    const auto& q=m->quick[1];
    if(q.kind!=1||q.a<0||size_t(q.a)>=VMS_CL(g_classes).size()||q.b<0)return false;
    const int self=args[0].ref;
    if(self<=0||size_t(self)>=VMS_HEAP(g_heap).size())return false;
    const auto& object=VMS_HEAP(g_heap)[self];
    // Inherited receivers retain the general path; dispatch has already chosen
    // the actual method, and no speculative call-site/JIT receiver is cached.
    if(object.is_array||object.cls!=m->class_id||size_t(q.b)>=object.fields.size())return false;
#if defined(__aarch64__)
    const Value& value=object.fields[size_t(q.b)];
    if(ref_results)return read_leaf_ref_result(ref_results,value,result,executed);
#endif
    const auto& cp=VMS_CL(g_classes)[m->class_id].cp;
    const unsigned index=(unsigned(b[2])<<8)|b[3];
    auto tagged=[&](int i,int tag){return i>0&&size_t(i)<cp.size()&&cp[size_t(i)].tag==tag;};
    if(!tagged(int(index),9))return false;
    const auto& ref=cp[index];
    if(!tagged(ref.a,7)||!tagged(ref.b,12))return false;
    const auto& nt=cp[size_t(ref.b)];
    if(!tagged(cp[size_t(ref.a)].a,1)||!tagged(nt.a,1)||!tagged(nt.b,1))return false;
    const auto& type=cp[size_t(nt.b)].utf;
#if !defined(__aarch64__)
    const Value value=object.fields[size_t(q.b)];
#endif
    if(ref_test){
#if defined(__aarch64__)
        if(type.empty()||(type[0]!='L'&&type[0]!='['))return false;
        const uint8_t on_null=b[b[4]==198?9:7]-3, on_nonnull=b[b[4]==198?7:9]-3;
        m->read_leaf_ref_results=uint8_t(4u | on_null | (on_nonnull << 1));
        return read_leaf_ref_result(m->read_leaf_ref_results,value,result,executed);
#else
        if(type.empty()||(type[0]!='L'&&type[0]!='[')||value.is_long||value.i||value.l)return false;
        const bool taken=(b[4]==199)==(value.ref!=0);
        result=Value::of_i(b[taken?9:7]-3);
#endif
    } else if(field) {
        auto integral=[](char c){return c=='I'||c=='B'||c=='C'||c=='S'||c=='Z';};
        const bool integer=type.size()==1&&integral(type[0]);
        const bool reference=!type.empty()&&(type[0]=='L'||type[0]=='[');
        const char returned=m->desc[2];
        if(value.is_long||(b[4]==172?(!integer||!integral(returned)):(!reference||(returned!='L'&&returned!='['))))return false;
        result=value;
    } else {
        if(type!="[S"||value.i||value.l||value.is_long||args[1].ref||args[1].l||args[1].is_long)return false;
        const unsigned mask=b[6]==18?b[7]:(unsigned(b[7])<<8)|b[8];
        if(!tagged(int(mask),3)||cp[mask].a!=65535)return false;
        const int array=value.ref,at=args[1].i;
        if(array<=0||size_t(array)>=VMS_HEAP(g_heap).size()||at<0)return false;
        const auto& source=VMS_HEAP(g_heap)[array];
        if(!source.is_array||source.array_desc!="[S"||size_t(at)>=source.elems.size()||source.elems.payload_bytes()!=source.elems.size()*2)return false;
        result=Value::of_i(source.elems.get(size_t(at)).i&65535);
    }
    executed=cost;return true;
#endif
}
static bool execute_read_leaf(Method* m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
    constexpr uint8_t Eligible=1,Rejected=2,SwitchField=3;
    executed=0;
    if(!m || count<1 || count>8 || !budget)return false;
    if(!m->read_leaf_kind) {
        if(classify_switch_field_leaf(*m))m->read_leaf_kind=SwitchField;
        else m->read_leaf_kind=classify_read_leaf(*m)?Eligible:Rejected;
    }
    if(m->read_leaf_kind==SwitchField){
        if(!read_switch_field(*m,args,count,budget,result,executed))return false;
        ++m->read_leaf_calls;return true;
    }
    if(m->read_leaf_kind!=Eligible)return false;
    if(execute_read_leaf_fused(m,args,count,budget,result,executed)){++m->read_leaf_calls;return true;}
    struct Scratch {std::vector<Value> locals,stack;};
    static thread_local Scratch scratch;
    Frame frame;frame.method=m;frame.locals.swap(scratch.locals);frame.stack.swap(scratch.stack);
    struct ReturnBuffers {
        Frame& f;Scratch& s;
        ~ReturnBuffers(){f.locals.clear();f.stack.clear();f.locals.swap(s.locals);f.stack.swap(s.stack);}
    } release{frame,scratch};
    frame.locals.assign(std::max<int>(m->max_locals,count),Value{});frame.stack.clear();frame.stack.reserve(m->max_stack);
    for(int i=0;i<count;++i)frame.locals[size_t(i)]=args[i];
    const int done=execute_fast_batch(frame,int(std::min<unsigned>(budget,96)));
    if(done>=int(budget) || frame.pc<0 || size_t(frame.pc)>=m->code.size() ||
       (m->code[frame.pc]!=172 && m->code[frame.pc]!=176) || frame.stack.size()!=1 || frame.stack.back().is_long) {
        ++m->read_leaf_fallbacks;return false;
    }
    result=frame.stack.back();executed=unsigned(done)+1;++m->read_leaf_calls;return true;
}
