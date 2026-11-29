// This Canvas writes its timestamp after requesting a repaint, then sleeps
// before retrying its own frame check. Capture that write at the sleep site.
static bool board_post_request_gate_bind(BoardFrameGate& s,const Method& m,int canvas) {
    constexpr int cp=-1;
    const auto& cl=VMS_CL(g_classes)[m.class_id];
    const char* system="java/lang/System";
    const char* thread="java/lang/Thread";
    if(m.native||m.flags!=0x0011||m.name!="run"||m.desc!="()V"||m.code.size()!=1300||
       cl.super_id<0||VMS_CL(g_classes)[cl.super_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       !frame_wait_bytes(m,0,{0x2a,0xb4,cp,cp,0xb8,cp,cp,0xa6,5,12,0x14,cp,cp,0xb8,cp,cp,0xa7,0,4,0x57})||
       !frame_wait_bytes(m,45,{0xb8,cp,cp,0xb8,cp,cp,0x40,0xb2,cp,cp,0xb8,cp,cp,0xb6,cp,cp,0x2a,
           0xa6,255,194,0x1f,0xb2,cp,cp,0x65,0xb2,cp,cp,0x85,0x94,0x9b,255,181})||
       !frame_wait_bytes(m,1280,{0xb2,cp,cp,0x9a,0,7,0x2a,0xb6,cp,cp,0xb8,cp,cp,0xb3,cp,cp,0xa7,250,240,0xb1}))return false;
    const auto op=[&](int pc){return frame_wait_operand(m,pc,m.code[pc]);};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cl,op(pc),owner,name,desc);
    };
    const auto* last=wrapped_wait_field(cl,m.class_id,op(66),"J",true,true);
    const auto* exit=wrapped_wait_field(cl,m.class_id,op(1280),"Z",true,true);
    const auto* worker=long_frame_field(m,op(1));
    const int literal=op(10);
    if(!last||!exit||!worker||worker->owner!=m.class_id||worker->desc!="Ljava/lang/Thread;"||
       worker->slot<0||op(66)!=op(1293)||op(48)!=op(1290)||
       literal<=0||size_t(literal)>=cl.cp.size()||cl.cp[literal].tag!=5||cl.cp[literal].l!=50||
       !call(4,thread,"currentThread","()Ljava/lang/Thread;")||!call(13,thread,"sleep","(J)V")||
       !call(45,thread,"yield","()V")||!call(48,system,"currentTimeMillis","()J")||
       !call(55,"javax/microedition/lcdui/Display","getDisplay","(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;")||
       !call(58,"javax/microedition/lcdui/Display","getCurrent","()Ljavax/microedition/lcdui/Displayable;")||
       !call(1287,"javax/microedition/lcdui/Canvas","repaint","()V")||
       !frame_wait_canvas_native(m.class_id,"repaint","()V","javax/microedition/lcdui/Canvas"))return false;
    const bool catches=std::any_of(m.handlers.begin(),m.handlers.end(),[&](const auto& h){
        return h.start==10&&h.end==16&&h.pc==19&&
           (frame_wait_catch_is(cl,h.catch_cp,"java/lang/Exception")||
            frame_wait_catch_is(cl,h.catch_cp,"java/lang/InterruptedException"));
    });
    const auto* scene=wrapped_wait_field(cl,m.class_id,frame_wait_operand(m,361,0xb4),"I",false,true);
    if(!catches||!scene||!frame_wait_bytes(m,360,{0x2a,0xb4,cp,cp,0xaa})||cl.init_state!=2)return false;
    std::string owner,name,desc;
    if(!pacing_resolve_member(cl,op(70),owner,name,desc)||desc!="I")return false;
    const auto timer=VMS_CL(g_class_index).find(owner);
    if(timer==VMS_CL(g_class_index).end())return false;
    const auto* period=wrapped_wait_field(cl,timer->second,op(70),"I",true,true);
    const auto& timer_class=VMS_CL(g_classes)[timer->second];
    const auto& fields=VMS_HEAP(g_heap)[canvas].fields;
    if(!period||timer_class.init_state!=2||size_t(period->slot)>=timer_class.statics.size()||
       size_t(scene->slot)>=fields.size()||size_t(worker->slot)>=fields.size())return false;
    const int quantum=timer_class.statics[period->slot].i;
    if(quantum<=17||quantum>120||fields[scene->slot].is_long||fields[scene->slot].ref||
       fields[scene->slot].i!=2)return false;
    s.method=&m;s.repaint_pc=1287;s.compare_pc=75;s.last_slot=last->slot;s.exit_slot=exit->slot;
    s.scene_slot=scene->slot;s.scene_value=fields[scene->slot].i;s.worker_slot=worker->slot;
    s.period_owner=timer->second;s.period_slot=period->slot;s.period_ms=quantum;
    return true;
}
