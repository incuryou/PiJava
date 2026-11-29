#include "buffer_lead_sleep.h"

static bool buffer_lead_java_call(const Method& caller,int pc,const Method& callee) {
    const auto& cls=VMS_CL(g_classes)[caller.class_id];
    const auto& owner=VMS_CL(g_classes)[callee.class_id];
    return !callee.native&&caller.class_id==callee.class_id&&
        frame_wait_member(cls,frame_wait_operand(caller,pc,caller.code[pc]),
                          owner.name.c_str(),callee.name.c_str(),callee.desc.c_str())&&
        find_method(caller.class_id,callee.name,callee.desc,false)==&callee;
}

static bool buffer_lead_loop(const Frame& fr,int canvas) {
    constexpr const char* game_canvas="javax/microedition/lcdui/game/GameCanvas";
    const auto& m=*fr.method;
    const auto& heap=VMS_HEAP(g_heap);
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const int actual=heap[canvas].cls;
    return actual>=0&&m.name=="run"&&m.desc=="()V"&&m.flags==0x0011&&m.handlers.empty()&&
        recognize_buffer_lead_loop(m.code)&&!fr.locals.empty()&&fr.locals[0].ref==canvas&&
        find_method(actual,"run","()V",true)==&m&&
        frame_wait_canvas_native(actual,"flushGraphics","()V",game_canvas)&&
        frame_wait_canvas_native(actual,"isShown","()Z","javax/microedition/lcdui/Displayable")&&
        frame_wait_canvas_native(actual,"getGraphics","()Ljavax/microedition/lcdui/Graphics;",game_canvas)&&
        frame_wait_member(cls,frame_wait_operand(m,155,0xb6),"javax/microedition/lcdui/Displayable","isShown","()Z")&&
        frame_wait_member(cls,frame_wait_operand(m,176,0xb6),game_canvas,"getGraphics","()Ljavax/microedition/lcdui/Graphics;")&&
        frame_wait_member(cls,frame_wait_operand(m,183,0xb6),game_canvas,"flushGraphics","()V");
}

static bool buffer_lead_helper(const Frame& fr,int64_t requested) {
    const auto& m=*fr.method;
    if(fr.op_pc!=BufferLeadSleep::helper_sleep_pc||fr.pc!=fr.op_pc+3||fr.locals.empty()||
       fr.locals[0].is_long||fr.locals[0].ref||fr.locals[0].i!=requested||!fr.stack.empty()||
       m.desc!="(I)V"||m.flags!=0x0009||m.handlers.size()!=1||!recognize_buffer_lead_helper(m.code))return false;
    const auto& cls=VMS_CL(g_classes)[m.class_id];
    const auto& h=m.handlers.front();
    return h.start==13&&h.end==18&&h.pc==19&&
        (frame_wait_catch_is(cls,h.catch_cp,"java/lang/Exception")||
         frame_wait_catch_is(cls,h.catch_cp,"java/lang/InterruptedException"))&&
        frame_wait_member(cls,frame_wait_operand(m,10,0xb8),"java/lang/Thread","yield","()V")&&
        frame_wait_member(cls,frame_wait_operand(m,15,0xb8),"java/lang/Thread","sleep","(J)V");
}

static bool buffer_lead_active_phase(const Method& loop) {
    const auto& owner=VMS_CL(g_classes)[loop.class_id];
    const int cp=frame_wait_operand(loop,146,0xb2);
    std::string declaring,name,type;
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[cp].tag!=9||owner.init_state!=2||
       !pacing_resolve_member(owner,cp,declaring,name,type)||declaring!=owner.name||type!="B")return false;
    const auto* phase=find_field(loop.class_id,name,type);
    if(!phase||!phase->is_static||phase->owner!=loop.class_id||phase->slot<0||
       size_t(phase->slot)>=owner.statics.size())return false;
    const auto& slot=owner.statics[size_t(phase->slot)];
    // The VM owner observes the current byte. Java still executes its own
    // volatile read and exit branch after the shortened cooperative wait.
    return !slot.is_long&&!slot.ref&&slot.i==3;
}

// A child update may already spend the completed buffer's wait budget. Record
// that exact nested call so the next pre-submission wait can share its slot.
static void speed_buffer_lead_prepared(JavaThreadContext& t,const Frame* fr,int64_t requested) {
    auto& receipt=t.buffer_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!receipt.method||receipt.method->code.size()!=221||!fr||fr->method->code.size()!=21||
       stack!=&t.frames||stack->size()<3||requested<=50)return;
    const auto& update=(*stack)[stack->size()-2];
    const auto& loop=(*stack)[stack->size()-3];
    const int canvas=receipt.canvas;
    if(!loop.method||!update.method||loop.op_pc!=BufferLeadSleep::update_pc||loop.pc!=loop.op_pc+3||
       update.op_pc!=BufferLeadSleep::update_sleep_pc||update.pc!=update.op_pc+3||
       !speed_live_buffer_frame(t,loop,canvas,stack->size()-2,paint_clock_us())||
       update.locals.empty()||update.locals[0].ref!=canvas||update.method->flags!=0x0002||
       !update.method->handlers.empty()||!recognize_buffer_lead_update(update.method->code)||
       !buffer_lead_helper(*fr,requested)||!buffer_lead_loop(loop,canvas)||
       !buffer_lead_java_call(*loop.method,loop.op_pc,*update.method)||
       !buffer_lead_java_call(*update.method,update.op_pc,*fr->method)||
       !buffer_lead_java_call(*loop.method,BufferLeadSleep::lead_pc,*fr->method))return;
    receipt.prepared=true;
}

static int64_t speed_buffer_lead_wake(JavaThreadContext& t,int64_t requested) {
    auto& receipt=t.buffer_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(speed_period_us()!=16667||!receipt.prepared||!receipt.method||receipt.method->code.size()!=221||
       requested!=BufferLeadSleep::lead_ms||stack!=&t.frames||stack->size()<2||!t.ref||
       t.frame_due_us||!t.sleep_paced||t.interrupt_exception||thread_interrupted(t.ref))return 0;
    const auto& fr=stack->back();
    const auto& loop=(*stack)[stack->size()-2];
    const auto& prep=t.frame_prep;
    const int64_t now=paint_clock_us();
    if(!fr.method||!loop.method||loop.op_pc!=BufferLeadSleep::lead_pc||loop.pc!=loop.op_pc+3||
       prep.sleep_method!=fr.method||prep.sleep_pc!=fr.op_pc||prep.canvas!=receipt.canvas||
       prep.awaiting_wake||!prep.awaiting_draw||prep.period!=16667||prep.woke_us<receipt.draw_us||
       now<prep.woke_us||now-prep.woke_us>10000||
       !speed_live_buffer_frame(t,loop,receipt.canvas,stack->size()-1,now)||
       !buffer_lead_active_phase(*loop.method)||
       !buffer_lead_helper(fr,requested)||!buffer_lead_java_call(*loop.method,loop.op_pc,*fr.method))return 0;
    receipt={};
    if(wait_trace_on)log_line("BUFFER_LEAD_SLEEP wait_bci=143 helper_bci=15");
    return speed_owned_frame_deadline(now,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
