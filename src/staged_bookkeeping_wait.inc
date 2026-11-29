// Remainder waits that share the staged receipt but place a bookkeeping
// write, a recovery monitor, or a separate fallback branch around the wait.
static FrameWaitPattern bind_staged_bookkeeping_wait(const Method& m,int start) {
    constexpr int cp=-1;
    const auto& owner=VMS_CL(g_classes)[m.class_id];
    if(m.native||m.name!="run"||m.desc!="()V"||(m.flags&0x0028))return {};
    const auto operand=[&](int pc){return int(ru16(m.code.data()+pc+1));};
    const auto same=[&](int a,int b){return operand(a)==operand(b);};
    const auto match=[&](int pc,std::initializer_list<int> b){return frame_wait_bytes(m,pc,b);};
    const auto call=[&](int pc,const char* type,const char* name,const char* desc){
        return frame_wait_member(owner,operand(pc),type,name,desc);
    };
    const auto constant=[&](int pc,int64_t value) {
        const int k=operand(pc);
        return k>0&&size_t(k)<owner.cp.size()&&owner.cp[k].tag==5&&owner.cp[k].l==value;
    };
    const auto handler=[&](int at,int first,int last,int target,const char* type) {
        const auto& h=m.handlers[at];
        return h.start==first&&h.end==last&&h.pc==target&&
            (type?frame_wait_catch_is(owner,h.catch_cp,type):h.catch_cp==0);
    };
    const auto static_time=[&](int pc) {
        const auto* value=wrapped_wait_field(owner,m.class_id,operand(pc),"J",true,true);
        return value&&!(value->flags&0x0040);
    };
    FrameWaitPattern p;
    if(m.code.size()==173&&start==6&&m.handlers.size()==4&&m.flags==1) {
        if(!match(0,{0xb2,cp,cp,0x99,0,113,0xb8,cp,cp,0x5c,0xb3,cp,cp,0xb3,cp,cp,
           0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0xb8,cp,cp,0xb2,cp,cp,0x65,0xb3,cp,cp,
           0x2a,0x59,0x4c,0xc2,0xb2,cp,cp,0x14,cp,cp,0x94,0x9c,0,17,
           0x2a,0x14,cp,cp,0xb2,cp,cp,0x65,0xb6,cp,cp,0xa7,0,10,0x2a,0x14,cp,cp,0xb6,cp,cp,
           0x2b,0xc3,0xa7,0,8,0x4d,0x2b,0xc3,0x2c,0xbf})||
           !same(10,27)||!same(31,38)||!same(31,52)||same(10,31)||same(13,31)||
           !static_time(10)||!static_time(13)||!static_time(31)||!constant(41,87)||!same(41,49)||
           !constant(63,5)||!same(56,66)||!handler(0,38,71,74,nullptr)||!handler(1,74,77,74,nullptr)||
           !handler(2,34,79,82,"java/lang/Exception"))return {};
        p.start.static_field=operand(10);p.elapsed.static_field=operand(31);
        p.end_pc=24;p.wait_pc=56;p.period_ms=87;p.visible_service_pc=21;
    } else if(m.code.size()==143&&start==52&&m.handlers.size()==8&&m.flags==0x11) {
        if(!match(52,{0xb8,cp,cp,0x41,0x2a,0x59,0x3a,4,0xc2,0xb8,cp,cp,0x19,4,0xc3,0xa7,0,11,
          0x3a,5,0x19,4,0xc3,0x19,5,0xbf,0x2b,0xb2,cp,cp,0xa6,0,60,0x2a,0xb6,cp,cp,
          0x2a,0xb6,cp,cp,0xb8,cp,cp,0x20,0x65,0x5c,0x37,4,0x14,cp,cp,0x94,0x9c,0,31,
          0x2a,0x59,0x4d,0xc2,0x2a,0x14,cp,cp,0x16,4,0x65,0xb6,cp,cp,0x2c,0xc3,0xa7,255,136,
          0x4e,0x2c,0xc3,0x2d,0xbf,0x57,0xa7,255,127,0xb8,cp,cp,0xa7,255,121,0xb1})||
          !constant(101,83)||!same(101,113)||!handler(3,61,67,70,nullptr)||!handler(4,70,75,70,nullptr)||
          !handler(5,112,124,127,nullptr)||!handler(6,127,130,127,nullptr)||
          !handler(7,108,132,132,"java/lang/Exception")||
          !call(136,"java/lang/Thread","yield","()V"))return {};
        p.start.local=2;p.elapsed.local=4;p.end_pc=93;p.wait_pc=119;p.period_ms=83;p.visible_service_pc=90;
    } else if(m.code.size()==132&&start==7&&m.handlers.size()==5&&m.flags==0x11) {
        if(!match(7,{0xb8,cp,cp,0x5c,0x40,0x2a,0xb4,cp,cp,0x65,0x88,0x3e,0x2a,0x1f,0xb5,cp,cp})||
          !same(13,21)||!match(62,{0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0x2a,3,0xb5,cp,cp,0xa7,0,4,0x57,
            0xb8,cp,cp,0x5c,0x37,4,0x1f,0x65,0x5c,0x37,6,0x14,cp,cp,0x94,0x9c,0,31,
            0x2a,0x59,0x4c,0xc2,0x2a,0x14,cp,cp,0x16,6,0x65,0xb6,cp,cp,0xa7,0,4,0x57,
            0x2b,0xc3,0xa7,0,11,0x4d,0x2b,0xc3,0x2c,0xbf,0xb8,cp,cp,0xa7,255,128,0xb1})||
          !constant(90,66)||!same(90,102)||!handler(0,24,42,78,"java/lang/Exception")||
          !handler(1,45,75,78,"java/lang/Exception")||!handler(2,101,111,114,"java/lang/InterruptedException")||
          !handler(3,101,117,120,nullptr)||!handler(4,120,123,120,nullptr)||
          !call(125,"java/lang/Thread","yield","()V"))return {};
        p.start.local=1;p.elapsed.local=6;p.end_pc=79;p.wait_pc=108;p.period_ms=66;p.visible_service_pc=67;
    } else return {};
    if(!call(start,"java/lang/System","currentTimeMillis","()J")||!same(start,p.end_pc)||
       !wrapped_wait_canvas_call(owner,operand(p.visible_service_pc-4),"repaint","()V")||
       !wrapped_wait_canvas_call(owner,operand(p.visible_service_pc),"serviceRepaints","()V")||
       !call(p.wait_pc,"java/lang/Object","wait","(J)V")||
       !frame_wait_canvas_native(m.class_id,"wait","(J)V","java/lang/Object"))return {};
    p.start_pc=start;p.staged.paint_call=p.visible_service_pc;p.conditional_sync=true;
    return p;
}
