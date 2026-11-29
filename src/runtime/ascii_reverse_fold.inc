// Recognize a complete read-only reverse byte fold. The warm virtual call
// site supplies the actual resolved getBytes method independently of shape.
static Method::ByteFold prove_ascii_reverse_fold(const Method& method) {
    const Method::ByteFold reject{-2,0,0};
    const auto& c=method.code;
    if(method.native || (method.flags&0x28)!=0x08 || method.desc!="(Ljava/lang/String;)I" ||
       method.max_stack<3 || c.size()<24 || c.size()>96 || method.handlers.size()>1)return reject;
    int pc=0;
    auto byte=[&](){return pc<int(c.size())?int(c[pc++]):-1;};
    auto local=[&](int generic,int compact) {
        const int op=byte();
        if(op==generic)return byte();
        return op>=compact&&op<compact+4?op-compact:-1;
    };
    auto constant=[&](int16_t& value) {
        const int op=byte();
        if(op>=2&&op<=8){value=int16_t(op-3);return true;}
        if(op!=16&&op!=17)return false;
        const int hi=byte();
        if(hi<0)return false;
        if(op==16){value=int16_t(hi<128?hi:hi-256);return true;}
        const int lo=byte();
        if(lo<0)return false;
        value=int16_t((hi<128?hi:hi-256)*256+lo);return true;
    };
    auto branch=[&](int opcode) {
        const int at=pc;
        if(byte()!=opcode)return -1;
        const int hi=byte(),lo=byte();
        return hi<0||lo<0?-1:at+(hi<128?hi:hi-256)*256+lo;
    };
    if(local(25,42)!=0)return reject;
    Method::ByteFold plan;plan.invoke=int16_t(pc);
    if(byte()!=182 || byte()<0 || byte()<0)return reject;
    const int array=local(58,75);
    if(array<0 || !constant(plan.seed))return reject;
    const int hash=local(54,59);
    const int try_start=pc;
    if(hash<0 || local(25,42)!=array || byte()!=190)return reject;
    const int index=local(54,59), loop=pc;
    if(index<0 || array==index || hash==index || array==hash ||
       std::max({array,index,hash})>=method.max_locals || local(21,26)!=index || byte()!=3)return reject;
    const int exit=branch(164); // if_icmple: length <= 0
    if(exit<0 || local(21,26)!=hash || !constant(plan.multiplier) || byte()!=104 ||
       local(25,42)!=array || byte()!=132 || byte()!=index || byte()!=255 ||
       local(21,26)!=index || byte()!=51 || byte()!=130 || local(54,59)!=hash ||
       branch(167)!=loop || pc!=exit || local(21,26)!=hash || byte()!=172)return reject;
    if(!method.handlers.empty()) {
        const auto& h=method.handlers.front();
        if(h.start!=try_start || h.end!=pc || h.pc!=pc)return reject;
        const int exception=local(58,75);
        if(exception<0 || exception>=method.max_locals || exception==hash)return reject;
        const int resume=branch(167);
        if(resume!=pc || local(21,26)!=hash || byte()!=172)return reject;
    }
    return pc==int(c.size())?plan:reject;
}

static bool ascii_reverse_fold(Method& method,Value arg,unsigned budget,Value& result,unsigned& ops) {
    const auto& plan=method.byte_fold;
    if(plan.invoke<0 || size_t(plan.invoke)>=method.quick.size() || arg.ref<=0 || size_t(arg.ref)>=VMS_HEAP(g_heap).size() ||
       arg.i || arg.l || arg.is_long)return false;
    const auto& site=method.quick[plan.invoke];
    const auto& obj=VMS_HEAP(g_heap)[arg.ref];
    if(site.kind!=4 || site.library_intrinsic!=LibStringDefaultBytes ||
       site.vclass!=obj.cls || site.va!=obj.cls || obj.cls<0 ||
       size_t(obj.cls)>=VMS_CL(g_classes).size() || obj.is_array)return false;
    const auto& cls=VMS_CL(g_classes)[obj.cls];
    if(cls.init_state!=2 || cls.trusted_library!=LibString || site.vb<0 ||
       size_t(site.vb)>=cls.methods.size() || library_intrinsic_kind(&cls.methods[site.vb])!=LibStringDefaultBytes)return false;
    const auto& text=read_string(arg.ref);
    // Two start ops, six locals/length setup ops, three final condition ops
    // and two for return. Each taken iteration adds its condition and ten body ops.
    if(text.size()>64)return false;
    const unsigned cost=13+13*unsigned(text.size());
    if(cost>budget || utf8_ascii_span(text,0,text.size())!=text.size())return false;
    uint32_t value=uint32_t(plan.seed);
    for(auto it=text.rbegin();it!=text.rend();++it)value=value*uint32_t(plan.multiplier)^uint8_t(*it);
    result=Value::of_i(int_bits(value));ops=cost;return true;
}
