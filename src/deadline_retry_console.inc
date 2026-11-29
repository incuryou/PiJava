// The retry prefix is limited to built-in console lines, field reads, and
// an optional idempotent counter clamp. Every original call still runs.
static bool prove_deadline_console_retry(const Frame& caller,int start,DeadlineYield60Proof& proof) {
    const auto& method=*caller.method;
    const auto& owner=VMS_CL(g_classes)[method.class_id];
    const auto& code=method.code;
    const int end=caller.op_pc;
    if(start<0||end-start>256||end-start<4||(method.flags&0x0028)||caller.sync_acquired)return false;
    for(const auto& handler:method.handlers)
        if((handler.pc>=start&&handler.pc<end)||(handler.start<end&&handler.end>start))return false;
    auto op=[&](int pc,int byte){return pc>=start&&pc<end&&code[size_t(pc)]==byte;};
    auto cp=[&](int pc){return pc+2<end?pure_wait_detail::u2(code,pc):-1;};
    auto member=[&](int pc,int tag,const char* cls,const char* name,const char* desc) {
        const int id=cp(pc);
        std::string c,n,d;
        return id>0&&size_t(id)<owner.cp.size()&&owner.cp[id].tag==tag&&
            pacing_resolve_member(owner,id,c,n,d)&&c==cls&&n==name&&d==desc;
    };
    auto read_field=[&](int pc,const char* type,bool ref=false) -> const Field* {
        const int id=cp(pc);
        std::string c,n,d;
        if(!op(pc,0xb4)||id<=0||size_t(id)>=owner.cp.size()||owner.cp[id].tag!=9||
           !pacing_resolve_member(owner,id,c,n,d)||
           (ref?(d.size()<3||d.front()!='L'||d.back()!=';'):d!=type))return nullptr;
        const auto found=VMS_CL(g_class_index).find(c);
        if(found==VMS_CL(g_class_index).end())return nullptr;
        const auto* f=find_field(found->second,n,d);
        return f&&!f->is_static&&!(f->flags&0x0040)&&f->owner>=0&&f->slot>=0?f:nullptr;
    };
    auto slot=[](const Field* f){return DeadlineYield60Proof::Slot{f->owner,f->slot};};
    proof.retry_reads.clear();
    int pc=start,lines=0;
    while(op(pc,0xb2)&&lines<16) {
        if(!member(pc,9,"java/lang/System","out","Ljava/io/PrintStream;")||!op(pc+3,0xbb)||
           cp(pc+3)<=0||size_t(cp(pc+3))>=owner.cp.size()||owner.cp[cp(pc+3)].tag!=7||
           cp_class(owner,cp(pc+3))!="java/lang/StringBuffer"||!op(pc+6,0x59)||!op(pc+7,0xb7)||
           !member(pc+7,10,"java/lang/StringBuffer","<init>","()V")||!op(pc+10,0x12)||pc+11>=end)return false;
        const auto literal=code[size_t(pc+11)];
        if(literal>=owner.cp.size()||owner.cp[literal].tag!=8||!op(pc+12,0xb6)||
           !member(pc+12,10,"java/lang/StringBuffer","append","(Ljava/lang/String;)Ljava/lang/StringBuffer;"))return false;
        pc+=15;
        if(!op(pc++,0x2a))return false;
        if(const auto* scalar=read_field(pc,"I")) {
            proof.retry_reads.push_back({slot(scalar),{},-1});
            pc+=3;
        } else {
            const auto* object=read_field(pc,nullptr,true);
            const auto* array=read_field(pc+3,"[I");
            if(!object||!array||pc+7>=end||
               code[size_t(pc+6)]<0x03||code[size_t(pc+6)]>0x08||!op(pc+7,0x2e))return false;
            proof.retry_reads.push_back({slot(object),slot(array),code[size_t(pc+6)]-0x03});
            pc+=8;
        }
        if(!op(pc,0xb6)||!member(pc,10,"java/lang/StringBuffer","append","(I)Ljava/lang/StringBuffer;")||
           !op(pc+3,0xb6)||!member(pc+3,10,"java/lang/StringBuffer","toString","()Ljava/lang/String;")||
           !op(pc+6,0xb6)||!member(pc+6,10,"java/io/PrintStream","println","(Ljava/lang/String;)V"))return false;
        pc+=9;
        ++lines;
    }
    if(!lines)return false;
    if(end-pc>4) {
        const auto* counter=read_field(pc+1,"I");
        if(!op(pc,0x2a)||!counter||(counter->flags&0x0010)||!op(pc+4,0x11)||!op(pc+7,0xa4)||
           pc+10>=end||pure_wait_detail::s2(code,pc+7)!=8||!op(pc+10,0x2a)||!op(pc+11,0x03)||
           !op(pc+12,0xb5)||cp(pc+12)!=cp(pc+1))return false;
        proof.retry_reads.push_back({slot(counter),{},-1});
        pc+=15;
    }
    const auto* receiver=read_field(pc+1,nullptr,true);
    if(end-pc!=4||!op(pc,0x2a)||!receiver)return false;
    proof.retry_receiver=slot(receiver);

    auto trusted=[&](const char* name) {
        const auto it=VMS_CL(g_class_index).find(name);
        return it!=VMS_CL(g_class_index).end()&&VMS_CL(g_classes)[it->second].deadline_console_api?it->second:-1;
    };
    const char* dependencies[]={"java/lang/StringBuffer","java/lang/StringBuilder","java/lang/String",
                                "java/lang/Object","java/io/Writer","java/io/OutputStream"};
    for(const char* name:dependencies)if(trusted(name)<0)return false;
    const int system=trusted("java/lang/System");
    proof.console_class=trusted("java/io/PrintStream");
    proof.writer_class=trusted("java/io/OutputStreamWriter");
    proof.sink_class=trusted("java/io/ConsoleOutputStream");
    if(system<0||proof.console_class<0||proof.writer_class<0||proof.sink_class<0)return false;
    const auto* stream=find_field(system,"out","Ljava/io/PrintStream;");
    const auto* writer=find_field(proof.console_class,"writer","Ljava/io/OutputStreamWriter;");
    const auto* direct_out=find_field(proof.console_class,"out","Ljava/io/OutputStream;");
    const auto* sink=find_field(proof.writer_class,"out","Ljava/io/OutputStream;");
    if(!stream||!writer||!direct_out||!sink||!stream->is_static||writer->is_static||direct_out->is_static||sink->is_static||
       stream->slot<0||writer->slot<0||direct_out->slot<0||sink->slot<0)return false;
    proof.console_stream={stream->owner,stream->slot};
    proof.console_writer={writer->owner,writer->slot};
    proof.console_sink={direct_out->owner,direct_out->slot};
    proof.writer_sink={sink->owner,sink->slot};
    return true;
}

static bool deadline_console_retry_live(const DeadlineYield60Proof& proof,const Frame& caller,int receiver) {
    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    const auto field=[&](int ref,DeadlineYield60Proof::Slot slot) -> const Value* {
        if(ref<=0||size_t(ref)>=heap.size())return nullptr;
        const auto& object=heap[ref];
        return !object.is_array&&object.cls>=0&&size_t(object.cls)<classes.size()&&
               class_assignable(object.cls,slot.owner)&&size_t(slot.index)<object.fields.size()?
               &object.fields[size_t(slot.index)]:nullptr;
    };
    if(caller.locals.empty()||caller.locals[0].is_long)return false;
    const int caller_ref=caller.locals[0].ref;
    const auto* target=field(caller_ref,proof.retry_receiver);
    if(!target||target->is_long||target->ref!=receiver)return false;
    for(const auto& read:proof.retry_reads) {
        const auto* first=field(caller_ref,read.first);
        if(!first||first->is_long)return false;
        if(read.index<0) {
            if(first->ref)return false;
            continue;
        }
        const auto* array=field(first->ref,read.array);
        if(!array||array->is_long||array->ref<=0||size_t(array->ref)>=heap.size())return false;
        const auto& value=heap[array->ref];
        if(!value.is_array||value.array_desc!="[I"||size_t(read.index)>=value.elems.size())return false;
    }
    const auto object=[&](int ref,int type) -> const Obj* {
        return ref>0&&size_t(ref)<heap.size()&&heap[ref].cls==type&&!heap[ref].is_array&&
               classes[size_t(type)].init_state==2?&heap[ref]:nullptr;
    };
    const auto& system=classes[proof.console_stream.owner];
    if(system.init_state!=2||size_t(proof.console_stream.index)>=system.statics.size())return false;
    const auto* stream=object(system.statics[proof.console_stream.index].ref,proof.console_class);
    if(!stream||size_t(std::max(proof.console_writer.index,proof.console_sink.index))>=stream->fields.size())return false;
    const auto* writer=object(stream->fields[proof.console_writer.index].ref,proof.writer_class);
    const int sink=stream->fields[proof.console_sink.index].ref;
    return writer&&size_t(proof.writer_sink.index)<writer->fields.size()&&
           writer->fields[proof.writer_sink.index].ref==sink&&object(sink,proof.sink_class);
}
