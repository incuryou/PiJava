// The verified loop reads unsigned bytes and writes palette entries by index.
// Leave the exiting condition, and any incomplete or fallible chunk, to Java.
static void prove_palette_lookup60(Method& method,int pc) {
    if(method.quick.size()<size_t(pc+42))return;
    for(int offset:{7,22,27})if(method.quick[size_t(pc+offset)].kind!=1)return;
    const auto& call=method.quick[size_t(pc+18)];
    if(call.kind!=3)return;
    auto& proof=method.palette_lookup;
    proof={};
    proof.pc=pc;
    const auto* code=method.code.data()+pc;
    const int column=code[0]-0x1a,index=code[11],scratch=code[21]-0x3b;
    const int limit=rs16(code+2);
    if(limit<=0||column>=method.max_locals||index>=method.max_locals||scratch<0||scratch>3||
       scratch>=method.max_locals||index==column||scratch==column||scratch==index||
       rs16(code+5)!=38||code[10]!=0x15||code[12]!=0x33||code[13]!=0x11||rs16(code+14)!=255||
       code[16]!=0x7e||code[17]!=0x03||code[22]!=0xb2||code[25]!=0x15||code[26]!=index||
       code[27]!=0xb2||code[30]!=0x1a+scratch||code[31]!=0x2e||code[32]!=0x4f||
       code[33]!=0x84||code[34]!=index||code[35]!=1||code[36]!=0x84||code[37]!=column||code[38]!=1||
       code[39]!=0xa7||rs16(code+40)!=-39)return;
    for(const auto& handler:method.handlers)
        if((handler.pc>=pc&&handler.pc<pc+42)||(handler.start<pc+42&&handler.end>pc))return;
    const auto& classes=VMS_CL(g_classes);
    const auto& current=classes[method.class_id];
    auto field=[&](int offset,const char* type,Method::PaletteLookup::Slot& slot) {
        const unsigned cp=ru16(code+offset+1);
        std::string c,n,d;
        if(cp>=current.cp.size()||current.cp[cp].tag!=9||!pacing_resolve_member(current,cp,c,n,d)||d!=type)return false;
        const auto loaded=VMS_CL(g_class_index).find(c);
        if(loaded==VMS_CL(g_class_index).end())return false;
        const auto* f=find_field(loaded->second,n,d);
        const auto& resolved=method.quick[size_t(pc+offset)];
        if(!f||!f->is_static||(f->flags&0x0040)||f->owner!=resolved.a||f->slot!=resolved.b)return false;
        slot={f->owner,f->slot};
        return true;
    };
    if(call.a<0||size_t(call.a)>=classes.size()||call.b<0||size_t(call.b)>=classes[call.a].methods.size()||
       classes[call.a].name!="java/lang/Math")return;
    const auto& max=classes[call.a].methods[call.b];
    static constexpr uint8_t max_code[]={0x1a,0x1b,0xa4,0,7,0x1a,0xa7,0,4,0x1b,0xac};
    if(max.name!="max"||max.desc!="(II)I"||max.native||(max.flags&0x0528)!=0x0008||
       !max.handlers.empty()||max.max_locals<2||max.max_stack<2||
       max.code.size()!=sizeof(max_code)||!std::equal(max.code.begin(),max.code.end(),max_code))return;
    if(!field(7,"[B",proof.source)||!field(22,"[I",proof.output)||!field(27,"[I",proof.table))return;
    proof.limit=limit;
    proof.column=column;
    proof.index=index;
    proof.scratch=scratch;
    proof.math_class=call.a;
}

static int palette_lookup60_batch(Frame& fr,int budget) {
    // max(x,0) uses six bytecodes when x>0 and five for zero.
    constexpr int max_cost=26;
    if(budget<max_cost||!fr.stack.empty())return 0;
    auto& proof=fr.method->palette_lookup;
    if(proof.pc!=fr.pc)prove_palette_lookup60(*fr.method,fr.pc);
    if(proof.pc!=fr.pc||!proof.limit||VMS_CL(g_classes)[proof.math_class].init_state!=2||
       size_t(std::max({proof.column,proof.index,proof.scratch}))>=fr.locals.size())return 0;
    auto& column=fr.locals[proof.column];
    auto& index=fr.locals[proof.index];
    if(column.is_long||index.is_long||column.ref||index.ref||column.i<0||column.i>=proof.limit||index.i<0)return 0;
    auto& heap=VMS_HEAP(g_heap);
    auto array=[&](const Method::PaletteLookup::Slot& slot,const char* desc) -> Obj* {
        const auto& owner=VMS_CL(g_classes)[slot.owner];
        if(owner.init_state!=2||size_t(slot.index)>=owner.statics.size())return nullptr;
        const int ref=owner.statics[slot.index].ref;
        return ref>0&&size_t(ref)<heap.size()&&heap[ref].is_array&&heap[ref].array_desc==desc?&heap[ref]:nullptr;
    };
    const auto* src=array(proof.source,"[B");
    auto* dst=array(proof.output,"[I");
    const auto* table=array(proof.table,"[I");
    if(!src||!dst||!table||dst==table||table->elems.size()<256)return 0;
    const size_t count=std::min(proof.limit-column.i,budget/max_cost), first=size_t(index.i);
    if(first+count>src->elems.size()||first+count>dst->elems.size())return 0;
    const auto* bytes=src->elems.read_bytes();
    if(!bytes)return 0;
    int cost=0, selected=0;
    for(size_t i=first;i<first+count;++i) {
        selected=bytes[i];
        dst->elems.set(i,table->elems.get(size_t(selected)));
        cost+=selected?max_cost:max_cost-1;
    }
    column.i+=int(count);
    index.i+=int(count);
    fr.locals[proof.scratch]=Value::of_i(selected);
    fr.op_pc=fr.pc+39;
#ifdef J2ME_PALETTE_LOOKUP_OBSERVER
    J2ME_PALETTE_LOOKUP_OBSERVER(count,cost);
#endif
    return cost;
}
