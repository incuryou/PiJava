// A worker's conditional serviceRepaints can precede game work in the
// same timed iteration. The frame receipt, rather than the Java gate,
// proves that this iteration actually painted.
static FrameWaitPattern frame_wait_bind_conditional_sync(const Method& method,int start) {
    if(method.native||method.name!="run"||method.desc!="()V"||(method.flags&0x0028))return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& code=method.code;
    const int size=int(code.size());
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto jump=[&](int pc){return pc+int16_t(cp(pc));};
    auto member=[&](int pc,const char* type,const char* name,const char* desc){
        return frame_wait_member(cls,cp(pc),type,name,desc);
    };
    auto own_field=[&](int pc,const char* desc) -> const Field* {
        const int ref=cp(pc);
        std::string owner,name,type;
        if(ref<=0||size_t(ref)>=cls.cp.size()||cls.cp[ref].tag!=9||
           !pacing_resolve_member(cls,ref,owner,name,type)||owner!=cls.name||
           (desc?type!=desc:(type.empty()||type.front()!='L')))return nullptr;
        const auto* field=find_field(cid,name,type);
        return field&&field->owner==cid&&!field->is_static&&field->slot>=0?field:nullptr;
    };
    const char* canvas="javax/microedition/lcdui/Canvas";
    auto canvas_call=[&](int pc,const char* name){
        return (member(pc,cls.name.c_str(),name,"()V")||member(pc,canvas,name,"()V"))&&
            frame_wait_canvas_native(cid,name,"()V",canvas);
    };
    if(start<13||!frame_wait_bytes(method,0,{0xb8,-1,-1,0x4c,0x2a,0xb4,-1,-1,0x2b,0xa6,-1,-1})||
       !member(0,"java/lang/Thread","currentThread","()Ljava/lang/Thread;")||
       !frame_wait_bytes(method,start-1,{0x2a,0xb8,-1,-1,0xb5,-1,-1,
          0x2a,0x59,0x4d,0xb4,-1,-1,0xc6,0,11,0x2c,0xb6,-1,-1,0x2c,0xb6,-1,-1})||
       !member(start,"java/lang/System","currentTimeMillis","()J")||
       !canvas_call(start+16,"repaint")||!canvas_call(start+20,"serviceRepaints")||
       !frame_wait_canvas_native(cid,"wait","(J)V","java/lang/Object"))return {};
    const auto* worker=own_field(5,"Ljava/lang/Thread;");
    const auto* time=own_field(start+3,"J");
    if(!worker||!time||(time->flags&0x0040)||!own_field(start+9,nullptr))return {};

    const int work=start+23;
    int tail=-1;
    std::vector<int> boundaries,targets;
    for(int pc=work,n=0;pc<size&&n<256;++n){
        const int op=code[pc],length=jvm_op_length(code,size_t(pc));
        if(length<=0||length>size-pc)return {};
        boundaries.push_back(pc);
        if(op==0xb8&&member(pc,"java/lang/System","currentTimeMillis","()J")){
            tail=pc-1;
            break;
        }
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7){
            if(length!=3||jump(pc)<=pc)return {};
            targets.push_back(jump(pc));
        } else if((op>=0xa8&&op<=0xb1)||op==0xbf||op==0xc2||op==0xc3||
                  op==0xc4||op==0xc8||op==0xc9)return {};
        if((op==0xb5&&cp(pc)==cp(start+3))||
           (op==0xb6&&member(pc,"java/lang/Object","wait","(J)V"))||
           (op==0xb8&&(member(pc,"java/lang/Thread","sleep","(J)V")||
                       member(pc,"java/lang/Thread","yield","()V"))))return {};
        pc+=length;
    }
    if(tail<work||!frame_wait_bytes(method,tail,{
        // elapsed = clock - start, then compare against the fixed period.
        0x2a,0xb8,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0xb4,-1,-1,
        0x14,-1,-1,0x94,0x9c,0,37,
        // synchronized (this) { try { wait(period - elapsed); } ... }
        0x2a,0x59,0x4d,0xc2,0x2a,0x14,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb6,-1,-1,
        0xa7,0,8,0x59,0x4e,0xb6,-1,-1,0x2c,0xc3,0xa7,-1,-1,
        0x4c,0x2c,0xc3,0x2b,0xbf,0xb8,-1,-1,0xa7,-1,-1,0xb1})||
       cp(tail+5)!=cp(start+3)||cp(tail+9)!=cp(start+3)||
       cp(tail+13)!=cp(start+3)||cp(tail+32)!=cp(start+3)||
       !member(tail+36,"java/lang/Object","wait","(J)V")||
       !member(tail+44,"java/lang/InterruptedException","printStackTrace","()V")||
       !member(tail+57,"java/lang/Thread","yield","()V")||
       jump(tail+49)!=4||jump(tail+60)!=4||jump(9)!=tail+63)return {};
    const int constant=cp(tail+16);
    if(constant<=0||size_t(constant)>=cls.cp.size()||cls.cp[constant].tag!=5||
       cp(tail+28)!=constant)return {};
    const int64_t period=cls.cp[constant].l;
    if(period<8||period>120)return {};
    for(int target:targets)
        if(target>tail||!std::binary_search(boundaries.begin(),boundaries.end(),target))return {};

    // Disallow other entrances to the measured iteration and monitor tail.
    // Its interrupt handler rejoins the original monitor cleanup.
    const int end=tail+63;
    bool interrupt=false,cleanup=false,self_cleanup=false;
    for(const auto& h:method.handlers){
        if(h.start>=end||h.end<=start-1){
            if(h.pc>start-1&&h.pc<end)return {};
            continue;
        }
        if(h.start<=start-1&&h.end>=end&&h.pc>=end&&cleanup&&self_cleanup)continue;
        if(!interrupt&&h.start==tail+27&&h.end==tail+39&&h.pc==tail+42&&
           frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException"))interrupt=true;
        else if(interrupt&&!cleanup&&!h.catch_cp&&h.start==tail+27&&h.end==tail+49&&h.pc==tail+52)cleanup=true;
        else if(cleanup&&!self_cleanup&&!h.catch_cp&&h.start==tail+52&&h.end==tail+55&&h.pc==tail+52)self_cleanup=true;
        else return {};
    }
    if(!interrupt||!cleanup||!self_cleanup)return {};
    for(int pc=0;pc<size;){
        const int op=code[pc],length=jvm_op_length(code,size_t(pc));
        if(length<=0||length>size-pc||(op>=0xa8&&op<=0xab)||op==0xc4||op==0xc8||op==0xc9)return {};
        if(((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)&&(pc<start-1||pc>=end)){
            if(length!=3||(jump(pc)>start-1&&jump(pc)<end))return {};
        }
        pc+=length;
    }

    FrameWaitPattern pattern;
    pattern.start_pc=start;pattern.end_pc=tail+1;pattern.wait_pc=tail+36;
    pattern.visible_service_pc=start+20;pattern.visible_thread_slot=worker->slot;
    pattern.start.field=pattern.elapsed.field=cp(start+3);pattern.period_ms=period;
    pattern.visible_branch=pattern.conditional_sync=true;
    return pattern;
}
