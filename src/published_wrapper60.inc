// A zero-argument static clock wrapper can be called from unrelated sites.
// Accept the caller's live wait region, never the wrapper by itself.
static bool published_wrapped_prove(const Frame& wrapper,const Frame& caller,PublishedClock60Proof& proof) {
    const auto& leaf=*wrapper.method;
    const auto& m=*caller.method;
    const auto& code=m.code;
    if(leaf.native||leaf.desc!="()J"||(leaf.flags&0x0028)!=0x0008||
       leaf.code.size()!=4||leaf.code[0]!=0xb8||leaf.code[3]!=0xad||!leaf.handlers.empty()||
       m.name!="run"||m.desc!="()V"||(m.flags&0x0028)||caller.op_pc!=10||wrapper.op_pc!=0||
       leaf.class_id!=m.class_id||code.size()<=36)return false;
    const auto& owner=VMS_CL(g_classes)[m.class_id];
    auto cp=[&](int pc){return pure_wait_detail::u2(code,pc);};
    auto target=[&](int pc){return pc+pure_wait_detail::s2(code,pc);};
    auto member=[&](int index,std::string& cls,std::string& name,std::string& desc){
        return index>0&&size_t(index)<owner.cp.size()&&owner.cp[index].tag==10&&
            pacing_resolve_member(owner,index,cls,name,desc);
    };
    if(code[0]!=0xb8||code[3]!=0x2a||code[4]!=0xb4||code[7]!=0xa6||
       code[10]!=0xb8||code[13]!=0xb3||code[16]!=0xb2||cp(16)!=cp(13)||
       code[19]!=0xb2||code[22]!=0x65||code[23]!=0x14||code[26]!=0x94||
       code[27]!=0x9c||target(27)!=33||code[30]!=0xa7||target(30)!=0||code[33]!=0xb8)return false;
    const int stop=target(7);
    if(stop<36||size_t(stop)>=code.size()||code[size_t(stop)]!=0xb1)return false;
    for(const auto& h:m.handlers)
        if((h.pc>=0&&h.pc<33)||(h.start<33&&h.end>0))return false;
    std::string cls,name,desc;
    if(!member(cp(0),cls,name,desc)||cls!="java/lang/Thread"||name!="currentThread"||
       desc!="()Ljava/lang/Thread;"||!pure_wait_native_static(cls.c_str(),name.c_str(),desc.c_str(),nullptr)||
       !member(cp(10),cls,name,desc)||cls!=owner.name||name!=leaf.name||desc!=leaf.desc||
       find_method(m.class_id,name,desc,false)!=&leaf)return false;
    if(!member(pure_wait_detail::u2(leaf.code,0),cls,name,desc)||cls!="java/lang/System"||
       name!="currentTimeMillis"||desc!="()J")return false;
    bool wrapped=false;
    if(!pure_wait_yield_identity(owner,cp(33),nullptr,&wrapped)||wrapped)return false;
    const int period=cp(23);
    if(period<=0||size_t(period)>=owner.cp.size()||owner.cp[period].tag!=5)return false;
    const int64_t interval=owner.cp[period].l;
    if(interval<=6||interval>160||
       !published_clock_slot(owner,cp(4),"Ljava/lang/Thread;",false,m.class_id,proof.thread)||
       !published_clock_slot(owner,cp(13),"J",true,m.class_id,proof.written,true)||
       !published_clock_slot(owner,cp(19),"J",true,m.class_id,proof.anchor)||
       proof.written.index==proof.anchor.index)return false;
    proof.interval=interval;
    proof.kind=PublishedClock60Proof::Wrapped;
    return true;
}

static bool published_wrapped_deadline(const Frame& wrapper,const Frame& caller,const PublishedClock60Proof& proof,
                                     const Obj& canvas,const JavaThreadContext& ctx,int64_t now,int64_t& deadline) {
    if(!wrapper.stack.empty()||!caller.stack.empty()||!class_assignable(canvas.cls,proof.thread.owner)||
       size_t(proof.thread.index)>=canvas.fields.size())return false;
    const auto& thread=canvas.fields[size_t(proof.thread.index)];
    const auto* anchor=published_clock_static(proof.anchor);
    const auto* written=published_clock_static(proof.written);
    if(thread.ref!=ctx.ref||thread.is_long||!anchor||!anchor->is_long||anchor->ref||
       !written||!written->is_long||written->ref||anchor->l<0||now<anchor->l||
       anchor->l>INT64_MAX-proof.interval||now-anchor->l>=proof.interval)return false;
    deadline=anchor->l+proof.interval;
    return true;
}
