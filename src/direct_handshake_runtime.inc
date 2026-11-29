// Both workers retain the original Java loops. A completed, presented frame
// and the Java-written handoff flag allow the paired calculator to resume.
// No clock, field, or Java callback is replayed by the scheduler.
static bool direct_handshake_calc_ready(JavaThreadContext& calc) {
    if(speed_period_us()!=16667||!board_elapsed_presentation_supported()||!frame_wait_real_clock()||
       r4::state.active||startup_live()||g_timer_clock_owner||VMS_EXEC(g_run_depth)||VMS_EXEC(g_thrown)||
       !VMS_EXEC(g_main_thread).frames.empty()||VMS_RS(g_paint_depth)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_EXEC(g_lifecycle_busy)||VMS_EXEC(g_notify_paused)||
       VMS_EXEC(g_notify_destroyed)||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_RS(g_repaint)||
       VMS_RS(g_fb_dirty)||!VMS_EXEC(g_serial_calls).empty()||calc.state!=ThreadState::Sleeping||
       !calc.wake||calc.wake_us||calc.join_target||calc.monitor||calc.frames.size()!=1)return false;
    const auto& cr=calc.frames.back();
    const auto* cm=cr.method;
    if(!cm)return false;
    const bool graphics=cm->code.size()==130;
    const int calc_offset=graphics?12:0;
    const int paint_sleep=graphics?99:80;
    const int flags=graphics?0x0001:0x0011;
    if((!graphics&&cm->code.size()!=117)||cr.op_pc!=101+calc_offset||cr.pc!=cr.op_pc+3||
       cm->name!="run"||cm->desc!="()V"||cm->native||cm->flags!=flags||cr.sync_acquired||!cr.stack.empty())return false;
    const int canvas=VMS_RS(g_current);
    const auto& receipt=VMS_DIAG(g_p1);
    if(canvas<=0||canvas!=VMS_RS(g_shown)||!receipt.draw_id||receipt.draw_id!=receipt.present_draw_id||
       !(receipt.draw_canvas==resource_key_of(canvas))||
       (calc.direct_handshake_draw==receipt.draw_id&&calc.direct_handshake_canvas==receipt.draw_canvas))return false;
    const auto* owner=VMS_EXEC(g_speed_budget_owner);
    const JavaThreadContext* painter=nullptr;
    for(const auto& worker:VMS_EXEC(g_threads)) {
        if(&worker==&calc||worker.state==ThreadState::Terminated)continue;
        if(&worker!=owner)return false;
        painter=&worker;
    }
    if(!painter||painter->executing||calc.executing||painter->frames.size()!=1||
       !painter->sleep_paced||painter->frame_prep.canvas!=canvas||!painter->owned_draws||
       painter->frame_prep.sleep_draws!=painter->owned_draws||!painter->frame_prep.awaiting_draw||
       (painter->state!=ThreadState::Sleeping&&painter->state!=ThreadState::Runnable))return false;
    const auto& pr=painter->frames.back();
    const auto* pm=pr.method;
    if(!pm||pm==cm||pr.op_pc!=paint_sleep||pr.pc!=pr.op_pc+3||pm->code.size()!=(graphics?110:90)||pm->name!="run"||
       pm->desc!="()V"||pm->native||pm->flags!=flags||pr.sync_acquired||!pr.stack.empty()||
       painter->frame_prep.sleep_method!=pm||painter->frame_prep.sleep_pc!=paint_sleep)return false;

    const auto& heap=VMS_HEAP(g_heap);
    const auto& classes=VMS_CL(g_classes);
    if(size_t(canvas)>=heap.size()||calc.ref<=0||size_t(calc.ref)>=heap.size()||
       painter->ref<=0||size_t(painter->ref)>=heap.size()||heap[canvas].cls<0||
       heap[calc.ref].cls!=cm->class_id||heap[painter->ref].cls!=pm->class_id||
       cr.locals.size()<3||pr.locals.size()<3||cr.locals[0].ref!=calc.ref||pr.locals[0].ref!=painter->ref||
       !cr.locals[1].is_long||!pr.locals[1].is_long||calc.interrupt_exception||painter->interrupt_exception||
       thread_interrupted(calc.ref)||thread_interrupted(painter->ref))return false;
    for(const auto& lock:VMS_EXEC(g_monitors))
        if(lock.second.owner||lock.second.depth||!lock.second.waiters.empty())return false;
    constexpr int any=-1;
    const char* thread="java/lang/Thread";
    const char* system="java/lang/System";
    const char* base="javax/microedition/lcdui/game/GameCanvas";
    const int cls=heap[canvas].cls;
    const auto& cd=classes[cls];
    const auto raw_field=[&](const Method& m,int pc,int op,int owner,const char* desc) {
        return wrapped_wait_field(classes[m.class_id],owner,frame_wait_operand(m,pc,op),desc,false,true);
    };
    const auto method=[&](const Method& m,int pc,int op,const char* desc) {
        return wrapped_wait_method(classes[m.class_id],frame_wait_operand(m,pc,op),nullptr,desc,true);
    };
    const auto call=[&](const Method& m,int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(classes[m.class_id],frame_wait_operand(m,pc,0xb8),owner,name,desc);
    };
    const auto flag=[&](const Method& m,int pc,int op){return raw_field(m,pc,op,cls,"Z");};
    const auto inner=[&](const Method& m,int pc) {
        const std::string d="L"+cd.name+";";
        return raw_field(m,pc,0xb4,m.class_id,d.c_str());
    };
    const int paint_start=graphics?12:0;
    const auto* calc_owner=inner(*cm,1+calc_offset);
    const auto* paint_owner=inner(*pm,5+paint_start);
    const auto* handshake=flag(*cm,4+calc_offset,0xb4);
    const auto* redraw=flag(*pm,15+paint_start,0xb4);
    const auto* update=flag(*cm,18+calc_offset,0xb4);
    const auto* draw=method(*pm,graphics?54:35,0xb6,graphics?"(Ljavax/microedition/lcdui/Graphics;)V":"()V");
    const auto* input=method(*pm,8+paint_start,0xb6,"()V");
    const auto* logic=method(*cm,28+calc_offset,0xb6,"()V");
    if(!calc_owner||!paint_owner||!handshake||!redraw||!update||handshake==redraw||
       handshake==update||redraw==update||!draw||!input||!logic||draw->class_id!=cls||
       input->class_id!=cls||logic->class_id!=cls||cd.super_id<0||classes[cd.super_id].name!=base||
       classes[cm->class_id].super_id<0||classes[classes[cm->class_id].super_id].name!=thread||
       classes[pm->class_id].super_id<0||classes[classes[pm->class_id].super_id].name!=thread)return false;
    for(const int pc:{15,25,37,55,64,79,91})
        if(inner(*cm,pc+calc_offset)!=calc_owner)return false;
    for(const int pc:{12,22,32})
        if(inner(*pm,pc+paint_start)!=paint_owner)return false;
    for(const int pc:{43,58,70})
        if(inner(*pm,pc+(graphics?19:0))!=paint_owner)return false;
    if(flag(*pm,25+paint_start,0xb4)!=handshake||flag(*pm,graphics?66:47,0xb5)!=handshake||
       flag(*cm,68+calc_offset,0xb5)!=handshake||
       !frame_wait_bytes(*pm,paint_start,{0xb8,any,any,0x40,0x2a,0xb4,any,any,0xb6,any,any,0x2a,0xb4,any,any,0xb4,any,any,
         0x99,0,graphics?27:20,0x2a,0xb4,any,any,0xb4,any,any,0x9a,0,graphics?17:10,0x2a,0xb4,any,any})||
       !frame_wait_bytes(*cm,calc_offset,{0x2a,0xb4,any,any,0xb4,any,any,0x99,0,104,0xb8,any,any,0x40,0x2a,0xb4,any,any,
         0xb4,any,any,0x99,0,42,0x2a,0xb4,any,any,0xb6,any,any,0xa7,0,32})||
       !frame_wait_bytes(*cm,63+calc_offset,{0x2a,0xb4,any,any,3,0xb5,any,any})||
       !call(*pm,paint_start,system,"currentTimeMillis","()J")||
       !call(*cm,10+calc_offset,system,"currentTimeMillis","()J"))return false;
    if(graphics) {
        const auto* stop=flag(*cm,6,0xb4);
        const std::string access_desc="(L"+cd.name+";)Ljavax/microedition/lcdui/Graphics;";
        const auto* access=method(*pm,51,0xb8,access_desc.c_str());
        if(!stop||stop==handshake||stop==redraw||stop==update||flag(*pm,6,0xb4)!=stop||
           inner(*cm,3)!=calc_owner||inner(*pm,3)!=paint_owner||inner(*pm,48)!=paint_owner||
           !frame_wait_bytes(*cm,0,{9,0x40,0x2a,0xb4,any,any,0xb4,any,any,0x9a,0,120})||
           !frame_wait_bytes(*pm,0,{9,0x40,0x2a,0xb4,any,any,0xb4,any,any,0x9a,0,100})||
           !frame_wait_bytes(*pm,47,{0x2a,0xb4,any,any,0xb8,any,any,0xb6,any,any,0xa7,0,4,0x4e,0x2a,0xb4,any,any,4,0xb5,any,any})||
           !access||access->class_id!=cls||access->native||(access->flags&0x0028)!=0x0008||
           !access->handlers.empty()||access->code.size()!=5||!frame_wait_bytes(*access,0,{0x2a,0xb4,any,any,0xb0})||
           !raw_field(*access,1,0xb4,cls,"Ljavax/microedition/lcdui/Graphics;")||
           size_t(stop->slot)>=heap[canvas].fields.size()||heap[canvas].fields[stop->slot].i)return false;
    } else if(!frame_wait_bytes(*pm,35,{0xb6,any,any,0xa7,0,4,0x57,0x2a,0xb4,any,any,4,0xb5,any,any}))return false;
    const auto catches=[&](const Method& m,int from,int to,int target,size_t index,const char* caught) {
        if(m.handlers.size()!=2)return false;
        const auto& h=m.handlers[index];
        return h.start==from&&h.end==to&&h.pc==target&&frame_wait_catch_is(classes[m.class_id],h.catch_cp,caught);
    };
    if(!catches(*cm,24+calc_offset,31+calc_offset,34+calc_offset,0,"java/lang/Exception")||
       !catches(*cm,77+calc_offset,104+calc_offset,107+calc_offset,1,"java/lang/InterruptedException")||
       !catches(*pm,graphics?16:4,graphics?57:38,graphics?60:41,0,"java/lang/Exception")||
       !catches(*pm,graphics?75:56,graphics?102:83,graphics?105:86,1,"java/lang/InterruptedException"))return false;
    const auto period=[&](const Method& m,int at) -> const Field* {
        if(!frame_wait_bytes(m,at,{0xb8,any,any,0x1f,0x65,0x40,0x1f,0x2a,0xb4,any,any,0xb8,any,any,
             0x85,0x94,0x9c,0,17,0x2a,0xb4,any,any,0xb8,any,any,0x1f,0x88,0x64,0x85,0xb8,any,any})||
           !call(m,at,system,"currentTimeMillis","()J")||!call(m,at+30,thread,"sleep","(J)V"))return nullptr;
        const std::string desc="(L"+cd.name+";)I";
        const auto* read=method(m,at+11,0xb8,desc.c_str());
        if(!read||read!=method(m,at+23,0xb8,desc.c_str())||read->class_id!=cls||read->native||
           (read->flags&0x0028)!=0x0008||!read->handlers.empty()||read->code.size()!=5||
           !frame_wait_bytes(*read,0,{0x2a,0xb4,any,any,0xac}))return nullptr;
        return raw_field(*read,1,0xb4,cls,"I");
    };
    const auto* a=period(*cm,71+calc_offset);
    const auto* b=period(*pm,graphics?69:50);
    const auto* scene=raw_field(*draw,1,0xb4,cls,"I");
    const int flush_pc=graphics?1410:1912;
    const auto* flush=method(*draw,flush_pc,0xb6,"()V");
    if(!a||!b||a==b||!scene||!flush||!flush->native||
       !frame_wait_canvas_native(cls,"flushGraphics","()V",base)||
       flush!=find_method(cls,"flushGraphics","()V",true)||draw->code.size()!=size_t(flush_pc+4)||
       !frame_wait_bytes(*draw,0,{0x2a,0xb4,any,any,0xaa})||
       !frame_wait_bytes(*draw,flush_pc-1,{0x2a,0xb6,any,any,0xb1})||
       !frame_wait_bytes(*logic,0,{0x2a,0x59,0xb4,any,any,4,0x60,0xb5,any,any,0x2a,0xb4,any,any,0xaa})||
       raw_field(*logic,11,0xb4,cls,"I")!=scene)return false;
    const auto& f=heap[canvas].fields;
    const auto live=[&](const Field* field,int v){return size_t(field->slot)<f.size()&&f[field->slot].i==v;};
    const int authored_period=graphics?80:100;
    const bool ready=size_t(calc_owner->slot)<heap[calc.ref].fields.size()&&
        heap[calc.ref].fields[calc_owner->slot].ref==canvas&&size_t(paint_owner->slot)<heap[painter->ref].fields.size()&&
        heap[painter->ref].fields[paint_owner->slot].ref==canvas&&live(scene,8)&&live(handshake,1)&&
        live(redraw,1)&&live(update,1)&&live(a,authored_period)&&live(b,authored_period)&&
        cr.locals[1].l>=0&&cr.locals[1].l<authored_period&&pr.locals[1].l>=0&&pr.locals[1].l<authored_period;
    if(ready) {
        calc.direct_handshake_canvas=receipt.draw_canvas;
        calc.direct_handshake_draw=receipt.draw_id;
    }
    return ready;
}
