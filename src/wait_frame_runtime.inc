// Separate from both the Timer proof and the existing clock-polling learner.
#include "counter88_frame_wait.h"
#include "miremi_frame_wait.h"
#include "movement_frame_wait.h"
#include "guarded_yield_shape.h"
#include "static_period_frame_wait.h"
#include "instance_period_frame_wait.h"
#include "static_anchor_sync_wait.h"
#include "wrapped_frame_wait.h"
#include "prior_sync_wait.h"
#include "split_monitor_frame_wait.h"
#include "floor_worker_wait.h"
#include "guarded_flush_wait.h"

static void speed_frame_wait_cancel_request(JavaThreadContext& t) {
    if(VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref)VMS_EXEC(g_exec_ctx).frame_wait_request_owner=0;
    t.wait_frame.cancel();
}
static void speed_sync_prefix_disrupt() {
    auto& t=current_context();
    if(t.wait_frame.pattern.sync_paint()||t.wait_frame.pattern.movement.valid()||t.wait_frame.pattern.delegated_sync())speed_frame_wait_cancel_request(t);
    auto& serial=VMS_EXEC(g_exec_ctx).sync_wait_paint_disruptions;
    if(VMS_RS(g_paint_depth)) {
        if(serial!=UINT64_MAX)++serial;
        auto* receipt=VMS_EXEC(g_exec_ctx).paint_bracket_sleep;
        if(receipt)receipt->disrupt(&t);
    }
}
static bool frame_wait_member(const Class& owner,int cp,const char* cls,const char* name,const char* desc) {
    if(cp<=0||size_t(cp)>=owner.cp.size()||owner.cp[size_t(cp)].tag!=10)return false;
    std::string c,n,d;return pacing_resolve_member(owner,cp,c,n,d)&&c==cls&&n==name&&d==desc;
}
static bool frame_wait_real_clock() {
    const auto& clock=VMS_EXEC(g_game_clock);
    return clock.initialized&&!clock.paused&&clock.scale==1;
}
static bool frame_wait_canvas_native(int cls,const char* name,const char* desc,const char* owner) {
    const auto* method=find_method(cls,name,desc,true);
    return method&&method->native&&!(method->flags&0x0028)&&VMS_CL(g_classes)[method->class_id].name==owner;
}
static bool frame_wait_visible_receiver(const Frame& fr,int canvas) {
    const auto& heap=VMS_HEAP(g_heap);
    if(canvas<=0||size_t(canvas)>=heap.size()||heap[canvas].cls<0)return false;
    const int cls=heap[canvas].cls;
    return find_method(cls,"run","()V",true)==fr.method&&
        frame_wait_canvas_native(cls,"isShown","()Z","javax/microedition/lcdui/Displayable")&&
        frame_wait_canvas_native(cls,"repaint","()V","javax/microedition/lcdui/Canvas")&&
        frame_wait_canvas_native(cls,"serviceRepaints","()V","javax/microedition/lcdui/Canvas");
}
static bool frame_wait_flush_receiver(const Frame& fr,const FrameWaitPattern& pattern,int ref) {
    if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;
    const int cls=VMS_HEAP(g_heap)[ref].cls,declared=fr.method->class_id;
    if(cls==declared)return true;
    // An inherited run keeps the same wait shape only if its virtual work
    // resolves to the same Java method. The actual native flush is checked separately.
    if(cls<0||!class_assignable(cls,declared)||find_method(cls,"run","()V",true)!=fr.method)return false;
    std::string owner,name,desc;
    if(!pacing_resolve_member(VMS_CL(g_classes)[declared],pattern.flush_work_cp,owner,name,desc))return false;
    const auto* work=find_method(declared,name,desc,false);
    return work&&find_method(cls,name,desc,true)==work;
}
static bool frame_wait_value(const Frame& fr,const FrameWaitValue& source,int64_t& value,bool integer=false) {
    if(source.local>=0) {
        if(size_t(source.local)>=fr.locals.size()||!fr.locals[size_t(source.local)].is_long)return false;
        value=fr.locals[size_t(source.local)].l;return true;
    }
    if(source.static_field) {
        const auto* field=pacing_loaded_static_long(VMS_CL(g_classes)[fr.method->class_id],source.static_field);
        if(!field||(field->flags&0x0040))return false;
        const auto stored=VMS_CL(g_classes)[field->owner].statics[size_t(field->slot)];
        if(!stored.is_long)return false;
        value=stored.l;return true;
    }
    if(!source.field||fr.locals.empty())return false;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    std::string c,n,d;if(!pacing_resolve_member(cls,source.field,c,n,d))return false;
    const int ref=fr.locals[0].ref;
    if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size())return false;
    const auto declared=VMS_CL(g_class_index).find(c);
    if(declared==VMS_CL(g_class_index).end()||!type_compatible(ref,c))return false;
    const auto& obj=VMS_HEAP(g_heap)[ref];const auto* field=find_field(declared->second,n,d);
    if(!field||field->is_static||field->slot<0||size_t(field->slot)>=obj.fields.size())return false;
    const auto& stored=obj.fields[size_t(field->slot)];
    if(integer) {
        if((field->desc!="I"&&field->desc!="S")||stored.is_long||stored.ref)return false;
        value=stored.i;return true;
    }
    value=as_long(stored);return true;
}
// Only compiler-shaped monitor cleanup may enter a certified prefix.
static bool frame_wait_safe_handlers(const Method& method,int begin,int end,int enter,int leave,int lock,bool stack_cleanup=false) {
    const auto& code=method.code;bool cleanup=false;
    auto local=[&](int& at,int generic,int compact) {
        if(at<0||size_t(at)>=code.size())return -1;
        const int op=code[size_t(at++)];
        if(op>=compact&&op<compact+4)return op-compact;
        return op==generic&&size_t(at)<code.size()?int(code[size_t(at++)]):-1;
    };
    for(const auto& h:method.handlers) {
        const bool releases=h.start==enter+1&&h.end==leave+1;
        if(!releases&&!(h.pc>begin&&h.pc<end))continue;
        int at=h.pc;
        if(stack_cleanup&&!h.catch_cp&&local(at,0x19,0x2a)==lock&&size_t(at+1)<code.size()&&
           code[size_t(at)]==0xc3&&code[size_t(at+1)]==0xbf) {
            if(releases)cleanup=true;
            else if(h.start!=h.pc||h.end!=at+1)return false;
            continue;
        }
        at=h.pc;const int exception=local(at,0x3a,0x4b);
        if(h.catch_cp||exception<0||exception==lock||local(at,0x19,0x2a)!=lock||
           size_t(at)>=code.size()||code[size_t(at++)]!=0xc3)return false;
        const int released=at;
        if(local(at,0x19,0x2a)!=exception||size_t(at)>=code.size()||code[size_t(at)]!=0xbf)return false;
        if(releases)cleanup=true;
        else if(h.start!=h.pc||h.end!=released)return false;
    }
    return cleanup;
}
static bool frame_wait_visible_wait_safe(const Method& method,int cp,int begin,int enter,int leave,int lock,int identity_tail,int& visible_owner_slot) {
    if(method.name!="run"||method.desc!="()V"||(method.flags&0x0028))return false;
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    std::string owner,name,desc;
    if(!pacing_resolve_member(cls,cp,owner,name,desc)||owner!=cls.name||desc!="J")return false;
    const auto* field=find_field(method.class_id,name,desc);
    if(!field||field->owner!=method.class_id||field->is_static||(field->flags&0x0040))return false;
    const auto cleanup=std::find_if(method.handlers.begin(),method.handlers.end(),[&](const Handler& h){
        return h.start<=leave&&h.end>enter+1;
    });
    if(cleanup==method.handlers.end()||cleanup->start!=enter+1||cleanup->end!=leave+1||
       !frame_wait_safe_handlers(method,begin,leave+1,enter,leave,lock,true))return false;
    const auto& bytes=method.code;
    const int size=int(bytes.size());
    auto operand=[&](int at){return (int(bytes[size_t(at+1)])<<8)|bytes[size_t(at+2)];};
    auto jump=[&](int at){return at+int16_t(operand(at));};
    // An alternate compiler tail only checks the running thread's identity.
    if(identity_tail>=0){
        const int tail=identity_tail;
        if(tail<=leave||tail!=size-9||bytes[tail]!=0x2b||bytes[tail+1]!=0x2a||
           bytes[tail+2]!=0xb4||bytes[tail+5]!=0xa5||bytes[tail+8]!=0xb1||
           jump(tail+5)<0||jump(tail+5)>begin||
           !pacing_resolve_member(cls,operand(tail+2),owner,name,desc)||owner!=cls.name||
           desc!="Ljava/lang/Thread;")return false;
        const auto* thread=find_field(method.class_id,name,desc);
        if(!thread||thread->owner!=method.class_id||thread->is_static)return false;
        if(thread->flags&0x0040) {
            const bool fixed_layout=(size==110&&begin==25&&enter==73&&leave==87)||
                (size==115&&begin==26&&enter==74&&leave==88);
            const int worker_cp=operand(tail+2);
            if(!fixed_layout||thread->flags!=0x0042||thread->slot<0||worker_cp<=0||
               size_t(worker_cp)>=cls.cp.size()||cls.cp[worker_cp].tag!=9)return false;
            visible_owner_slot=thread->slot;
        }
    }
    bool thread_local_initialized=false;
    // A branch from outside the certified sequence may only enter at its start.
    for(int pc=0,previous=-1;pc<size;){
        const int len=jvm_op_length(bytes,size_t(pc)),op=bytes[size_t(pc)];
        if(len<=0||len>size-pc||(op>=0xa8&&op<=0xab)||op==0xc4||op==0xc8||op==0xc9)return false;
        if(((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)&&(pc<begin||pc>leave)){
            const int dest=jump(pc);
            if(dest>begin&&dest<=leave)return false;
        }
        if(identity_tail>=0&&(op==0x4c||(op==0x3a&&bytes[size_t(pc+1)]==1))){
            if(thread_local_initialized||op!=0x4c||pc<3||previous!=pc-3||pc>=begin||
               pc+3>=size||bytes[size_t(previous)]!=0xb8||bytes[size_t(pc+1)]!=0xa7||
               jump(pc+1)!=identity_tail||
               !frame_wait_member(cls,operand(pc-3),"java/lang/Thread","currentThread","()Ljava/lang/Thread;"))return false;
            thread_local_initialized=true;
        }
        previous=pc;pc+=len;
    }
    return identity_tail<0||thread_local_initialized;
}
static const Method* frame_wait_private_method(int cid,int cp,const char* desc,bool is_static) {
    const auto& cls=VMS_CL(g_classes)[cid];
    std::string owner,name,signature;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
       !pacing_resolve_member(cls,cp,owner,name,signature)||owner!=cls.name||signature!=desc)return nullptr;
    const auto* method=find_method(cid,name,desc,false);
    return method&&method->class_id==cid&&!method->native&&method->handlers.empty()&&
        (method->flags&0x042a)==(is_static?0x000a:0x0002)?method:nullptr;
}
static int frame_wait_operand(const Method& m,int pc,int op) {
    return pc>=0&&size_t(pc+2)<m.code.size()&&m.code[pc]==op
        ? (int(m.code[pc+1])<<8)|m.code[pc+2] : 0;
}
static bool frame_wait_bytes(const Method& m,int pc,std::initializer_list<int> expected) {
    if(pc<0||size_t(pc)>m.code.size()||expected.size()>m.code.size()-size_t(pc))return false;
    for(int op:expected) {
        if(op>=0&&m.code[pc]!=op)return false;
        ++pc;
    }
    return true;
}
template<class Edge>
static bool frame_wait_control_flow(const Method& method,Edge allowed,bool allow_wide=false) {
    const auto& code=method.code;
    const int size=int(code.size());
    std::vector<bool> boundary(code.size());
    std::vector<int> targets;
    auto edge=[&](int source,int64_t offset) {
        const int64_t target=source+offset;
        if(target<0||target>=size||!allowed(source,int(target)))return false;
        targets.push_back(int(target));return true;
    };
    auto word=[&](int pc) {
        return int32_t((uint32_t(code[pc])<<24)|(uint32_t(code[pc+1])<<16)|
                       (uint32_t(code[pc+2])<<8)|code[pc+3]);
    };
    for(int pc=0;pc<size;) {
        const int op=code[pc],length=jvm_op_length(code,size_t(pc));
        if(length<=0||length>size-pc||op==0xa8||op==0xa9||op==0xc8||op==0xc9)return false;
        if(op==0xc4&&(!allow_wide||length<4||code[pc+1]==0xa9))return false;
        boundary[pc]=true;
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(!edge(pc,int16_t((int(code[pc+1])<<8)|code[pc+2])))return false;
        } else if(op==0xaa||op==0xab) {
            const int aligned=(pc+4)&~3,step=op==0xaa?4:8;
            const int header=op==0xaa?12:8,end=pc+length;
            if(aligned+header>end)return false;
            const int64_t count=op==0xaa?int64_t(word(aligned+8))-word(aligned+4)+1:word(aligned+4);
            if(count<0||aligned+header+count*step!=end||!edge(pc,word(aligned)))return false;
            for(int at=aligned+12;at+4<=end;at+=step)if(!edge(pc,word(at)))return false;
        }
        pc+=length;
    }
    return std::all_of(targets.begin(),targets.end(),[&](int target){return boundary[target];});
}
template<class FieldSlot>
static FrameWaitMovement frame_wait_bind_movement(const Method& run,const MovementFrameWaitProof& proof,
                                                   FieldSlot field,bool& dependency_pending) {
    const int cid=run.class_id;
    const auto* update=frame_wait_private_method(cid,proof.update_work_cp,"()V",false);
    const auto* draw=frame_wait_private_method(cid,proof.draw_work_cp,"()V",false);
    if(!update||!draw||update->code.size()!=177||draw->code.size()!=1739||
       !frame_wait_bytes(*update,47,{0xb2,-1,-1,0xb4,-1,-1,0x99,0,10,0xb2,-1,-1,0xb6,-1,-1,0xb1,
                                     0xb2,-1,-1,0x9a,0,110,0xb2,-1,-1,0xb6,-1,-1,0x99,0,101})||
       !frame_wait_bytes(*update,169,{0x2a,0xb2,-1,-1,0xb7,-1,-1,0xb1}))return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    const int actor_cp=frame_wait_operand(*update,47,0xb2);
    std::string owner,name,actor_desc;
    if(!actor_cp||size_t(actor_cp)>=cls.cp.size()||
       !pacing_resolve_member(cls,actor_cp,owner,name,actor_desc)||owner!=cls.name||
       actor_desc.size()<3||actor_desc.front()!='L'||actor_desc.back()!=';')return {};
    const auto actor_type=VMS_CL(g_class_index).find(actor_desc.substr(1,actor_desc.size()-2));
    if(actor_type==VMS_CL(g_class_index).end()) {
        dependency_pending=true;
        return {};
    }
    const int actor_cid=actor_type->second;
    const auto& actor_class=VMS_CL(g_classes)[actor_cid];
    const auto* walk=frame_wait_private_method(cid,frame_wait_operand(*update,173,0xb7),("("+actor_desc+")V").c_str(),false);
    if(!walk||walk->code.size()!=315||
       !frame_wait_bytes(*walk,0,{0x2b,0xb4,-1,-1,0x10,15,0x7e,0x9a,0,134,
                                 0x2b,0xb4,-1,-1,0x10,15,0x7e,0x9a,0,124,0x2a,0xb6,-1,-1})||
       !frame_wait_member(cls,frame_wait_operand(*walk,21,0xb6),"javax/microedition/lcdui/game/GameCanvas","getKeyStates","()I")||
       !frame_wait_member(cls,frame_wait_operand(*update,72,0xb6),"java/util/Vector","isEmpty","()Z"))return {};
    auto actor_slot=[&](const Method& method,int pc,const char* desc) {
        const int cp=frame_wait_operand(method,pc,0xb4);
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
           !pacing_resolve_member(cls,cp,owner,name,actor_desc)||owner!=actor_class.name||actor_desc!=desc)return -1;
        const auto* f=find_field(actor_cid,name,actor_desc);
        return f&&f->owner==actor_cid&&!f->is_static&&!(f->flags&0x0040)?f->slot:-1;
    };
    auto slot=[&](const Method& method,int pc,const char* desc) {
        return field(frame_wait_operand(method,pc,0xb2),desc,true)-1;
    };
    FrameWaitMovement bound;
    bound.actor=field(actor_cp,nullptr,true)-1;
    bound.actor_class=actor_cid;
    bound.x=actor_slot(*walk,1,"I");
    bound.y=actor_slot(*walk,11,"I");
    bound.scripted=actor_slot(*update,50,"Z");
    bound.effects=slot(*update,69,"Ljava/util/Vector;");
    bound.interaction=slot(*draw,0,nullptr);
    bound.flags=field(proof.flag_cp,"B",true)-1;
    if(bound.actor<0||bound.x<0||bound.y<0||bound.x==bound.y||bound.scripted<0||
       bound.effects<0||bound.interaction<0||bound.flags<0||slot(*update,63,"B")!=bound.flags||
       slot(*update,56,nullptr)!=bound.actor||slot(*update,170,nullptr)!=bound.actor||
       slot(*draw,151,nullptr)!=bound.actor||slot(*draw,157,nullptr)!=bound.actor||
       actor_slot(*draw,154,"I")!=bound.x||actor_slot(*draw,160,"I")!=bound.y)return {};
    bound.update_method=update;
    bound.update_pc=proof.update_pc;
    bound.step_pc=173;
    bound.draw_pc=proof.draw_pc;
    bound.screen=field(proof.screen_cp,"S",true)-1;
    bound.transition=field(proof.transition_cp,"I",true)-1;
    bound.queue=field(proof.queue_cp,"Ljava/util/Vector;",true)-1;
    bound.overlay=field(proof.overlay_cp,"Z",true)-1;
    bound.alternate=field(proof.alternate_cp,"Z",true)-1;
    return bound;
}
static bool frame_wait_empty_effects(const Value* value,const JavaThreadContext& t) {
    const auto& heap=VMS_HEAP(g_heap);
    if(!value||value->is_long||value->ref<=0||size_t(value->ref)>=heap.size())return false;
    const auto& vector=heap[value->ref];
    const auto& classes=VMS_CL(g_classes);
    if(vector.is_array||vector.cls<0||size_t(vector.cls)>=classes.size())return false;
    const auto& cls=classes[vector.cls];
    const auto& monitors=VMS_EXEC(g_monitors);
    const auto monitor=monitors.find(value->ref);
    if(cls.trusted_library!=LibVector||cls.init_state!=2||cls.library_count_slot<0||
       size_t(cls.library_count_slot)>=vector.fields.size()||
       (monitor!=monitors.end()&&monitor->second.owner&&monitor->second.owner!=&t))return false;
    const auto& count=vector.fields[cls.library_count_slot];
    return !count.is_long&&!count.ref&&count.i==0;
}
static bool frame_wait_movement_state(const Frame& fr,const JavaThreadContext& t,int& actor_ref,int32_t& x,int32_t& y) {
    const auto& s=t.wait_frame;
    const auto& movement=s.pattern.movement;
    if(!s.active||!movement.valid()||fr.method!=s.method||fr.locals.empty()||
       fr.locals[0].ref!=s.canvas||s.canvas!=VMS_RS(g_current)||s.canvas!=VMS_RS(g_shown)||
       s.cap_period!=speed_period_us()||!frame_wait_real_clock()||
       s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       !VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_EXEC(g_lifecycle_busy)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_midlet_resume)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed))return false;
    const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
    if(cls.init_state!=2)return false;
    auto get=[&](int slot)->const Value* {
        return slot>=0&&size_t(slot)<cls.statics.size()?&cls.statics[slot]:nullptr;
    };
    auto is=[&](int slot,int value){
        const auto* v=get(slot);
        return v&&!v->is_long&&!v->ref&&v->i==value;
    };
    const auto* interaction=get(movement.interaction);
    const auto* actor=get(movement.actor);
    if(!is(movement.screen,4)||!is(movement.transition,0)||!is(movement.flags,0)||
       !is(movement.alternate,0)||!is(movement.overlay,0)||!interaction||interaction->is_long||interaction->ref||
       !actor||actor->is_long||actor->ref<=0||!frame_wait_empty_effects(get(movement.queue),t)||
       !frame_wait_empty_effects(get(movement.effects),t))return false;
    const auto& heap=VMS_HEAP(g_heap);
    if(size_t(actor->ref)>=heap.size())return false;
    const auto& object=heap[actor->ref];
    if(object.is_array||object.cls!=movement.actor_class||size_t(movement.scripted)>=object.fields.size()||
       size_t(movement.x)>=object.fields.size()||size_t(movement.y)>=object.fields.size())return false;
    const auto& scripted=object.fields[movement.scripted];
    const auto& px=object.fields[movement.x];
    const auto& py=object.fields[movement.y];
    if(scripted.is_long||scripted.ref||scripted.i||px.is_long||px.ref||py.is_long||py.ref)return false;
    actor_ref=actor->ref;x=px.i;y=py.i;
    return true;
}

static void speed_frame_wait_movement_sample(const Frame& fr) {
    auto& t=current_context();
    auto& s=t.wait_frame;
    const auto& movement=s.pattern.movement;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(s.movement_input||fr.method!=movement.update_method||stack!=&t.frames||!s.depth||
       stack->size()!=s.depth+1||&stack->back()!=&fr||fr.stack.size()!=2||fr.stack[0].ref!=s.canvas)return;
    const auto& run=(*stack)[s.depth-1];
    if(run.op_pc!=movement.update_pc||!frame_wait_movement_state(run,t,s.movement_actor,s.movement_x,s.movement_y)||
       fr.stack[1].ref!=s.movement_actor)return;
    if(s.movement_x%16==0&&s.movement_y%16==0) {
        const auto* held=game_canvas_state(s.canvas,"keyHeld");
        const auto* latched=game_canvas_state(s.canvas,"keyLatched");
        if(!held||!latched||held->is_long||held->ref||latched->is_long||latched->ref)return;
        s.movement_keys=held->i|latched->i;
        if(s.movement_keys!=2&&s.movement_keys!=4&&s.movement_keys!=32&&s.movement_keys!=64)return;
    } else {
        s.movement_keys=0; // The Java method finishes a step that already started.
    }
    s.movement_input=true;
}
static void speed_frame_wait_movement_draw(const Frame& fr) {
    auto& t=current_context();
    auto& s=t.wait_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    int actor=0;
    int32_t x=0,y=0;
    if(!s.movement_input||stack!=&t.frames||stack->size()!=s.depth||
       !frame_wait_movement_state(fr,t,actor,x,y)||actor!=s.movement_actor)return;
    const int64_t dx=int64_t(x)-s.movement_x,dy=int64_t(y)-s.movement_y;
    s.moved=(dx==0&&(dy==4||dy==-4))||(dy==0&&(dx==4||dx==-4));
    if(s.moved&&s.movement_keys) {
        const int direction=dx<0?4:dx>0?32:dy<0?2:64;
        s.moved=s.movement_keys==direction;
    }
    s.movement_end_x=x;s.movement_end_y=y;
}
static bool frame_wait_movement_matches(const Frame& fr,const JavaThreadContext& t) {
    const auto& s=t.wait_frame;
    int actor=0;
    int32_t x=0,y=0;
    return s.moved&&frame_wait_movement_state(fr,t,actor,x,y)&&actor==s.movement_actor&&
           x==s.movement_end_x&&y==s.movement_end_y;
}

static const Field* wrapped_wait_field(const Class& cls,int owner_id,int cp,const char* desc,bool is_static,bool own_class) {
    std::string owner,name,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
       !pacing_resolve_member(cls,cp,owner,name,type)||type!=desc)return nullptr;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    if(loaded==VMS_CL(g_class_index).end()||(own_class&&loaded->second!=owner_id))return nullptr;
    const auto* field=find_field(loaded->second,name,type);
    if(!field||field->owner!=loaded->second||field->is_static!=is_static||field->slot<0)return nullptr;
    const bool thread=type=="Ljava/lang/Thread;";
    return bool(field->flags&0x0040)==thread?field:nullptr;
}
static const Method* wrapped_wait_method(const Class& cls,int cp,const char* name,const char* desc,bool walk) {
    std::string owner,member,type;
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
       !pacing_resolve_member(cls,cp,owner,member,type)||(name&&member!=name)||type!=desc)return nullptr;
    const auto loaded=VMS_CL(g_class_index).find(owner);
    return loaded==VMS_CL(g_class_index).end()?nullptr:find_method(loaded->second,member,type,walk);
}
static bool wrapped_wait_canvas_call(const Class& cls,int cp,const char* name,const char* desc) {
    const auto* method=wrapped_wait_method(cls,cp,name,desc,true);
    return method&&method->native&&!(method->flags&0x0028)&&
        VMS_CL(g_classes)[method->class_id].name=="javax/microedition/lcdui/Canvas";
}
static bool frame_wait_static_int(const Frame& fr,int cp,int64_t& value,const char* type="I") {
    const auto* f=pacing_loaded_static_integral(VMS_CL(g_classes)[fr.method->class_id],cp);
    if(!f||f->desc!=type)return false;
    const auto& cls=VMS_CL(g_classes)[f->owner];
    const auto& v=cls.statics[size_t(f->slot)];
    if(cls.init_state!=2||v.is_long||v.ref)return false;
    value=v.i;
    return true;
}
static bool frame_wait_period_value(const Frame& fr,const FrameWaitPattern& p,int64_t& value) {
    if(p.worker_receiver()||(p.terminal_sync&&p.prior_sync)){value=p.period_ms;return true;}
    if(p.async_helper.valid()||p.self_thread_monitor()) {
        value=p.self_thread_monitor()?p.period_ms:AsyncHelperFrameWaitProof::period_ms;
        return true;
    }
    const int cp=p.static_period_cp?p.static_period_cp:p.wrapped.period_cp;
    const bool loaded=cp?frame_wait_static_int(fr,cp,value,p.terminal_sync?"B":"I"):
        frame_wait_value(fr,p.period,value,p.instance_period||p.staged.valid());
    return loaded&&
        (!p.static_period_required_ms||value==p.static_period_required_ms);
}
static bool frame_wait_dynamic_period(const FrameWaitPattern& p) {
    return p.period.field||p.period.static_field||p.static_period_cp||p.wrapped.async();
}
static bool frame_wait_catch_is(const Class& cls,int cp,std::string_view name) {
    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
    const int name_cp=cls.cp[cp].a;
    return name_cp>0&&size_t(name_cp)<cls.cp.size()&&cls.cp[name_cp].tag==1&&cls.cp[name_cp].utf==name;
}

static FrameWaitPattern frame_wait_bind_async_canvas(const Method& method) {
    if(method.native||method.name!="run"||method.desc!="()V")return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_canvas_native(cid,"repaint","()V","javax/microedition/lcdui/Canvas"))return {};
    const auto proof=recognize_async_canvas_frame_wait(method.code,method.flags,jvm_op_length,
        [&](int cp,const char* owner,const char* name,const char* desc){
            return frame_wait_member(cls,cp,owner,name,desc);
        },[&](int cp,const char* desc,uint16_t flags){
            const auto* f=wrapped_wait_field(cls,cid,cp,desc,(flags&8)!=0,true);
            return f&&f->flags==flags?f->slot+1:0;
        },method.handlers,[&](int cp,const char* name){return frame_wait_catch_is(cls,cp,name);});
    if(!proof.valid())return {};
    FrameWaitPattern pattern;
    pattern.start_pc=18;pattern.end_pc=proof.end_pc;pattern.repaint_pc=proof.repaint_pc;
    pattern.wait_pc=proof.wait_pc;pattern.start.field=proof.start_field_cp;pattern.elapsed.field=proof.elapsed_field_cp;
    pattern.static_period_cp=proof.period_cp;pattern.static_period_required_ms=50;
    pattern.async_canvas=proof;
    return pattern;
}

static bool async_canvas_wait_live(const Frame& fr,const JavaThreadContext& t,int canvas,
                                  bool receipt=true,int64_t* capture_phase=nullptr) {
    const auto& s=t.wait_frame;
    const auto& proof=s.pattern.async_canvas;
    if(!proof.valid())return true;
    const auto& heap=VMS_HEAP(g_heap);
    if(!t.ref||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||fr.method!=s.method||
       fr.locals.empty()||fr.locals[0].ref!=canvas)return false;
    const auto& object=heap[canvas];
    if(object.cls!=fr.method->class_id||
       (receipt&&(s.canvas!=canvas||s.wrapped_canvas_generation!=object.generation||
                  s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us)))return false;
    auto read=[&](int slot,int64_t& value) {
        if(slot<0||size_t(slot)>=object.fields.size())return false;
        const auto& field=object.fields[size_t(slot)];
        if(field.is_long||field.ref)return false;
        value=field.i;return true;
    };
    int64_t running=0,screen=0,game=0;
    if(!read(proof.running_slot,running)||!running||!read(proof.screen_slot,screen)||
       !frame_wait_static_int(fr,proof.game_cp,game)||screen!=game)return false;
    if(!receipt)return true;
    int64_t phase=0;
    if(!read(proof.phase_slot,phase))return false;
    if(!capture_phase&&phase!=s.async_canvas_phase)return false;
    for(int cp:proof.phase_cp) {
        int64_t admitted=0;
        if(frame_wait_static_int(fr,cp,admitted)&&phase==admitted) {
            if(capture_phase)*capture_phase=phase;
            return true;
        }
    }
    return false;
}

static bool async_canvas_wait_samples(const Frame& fr,const FrameWaitState& s) {
    if(!s.pattern.async_canvas.valid())return true;
    int64_t start=0,elapsed=0;
    return frame_wait_value(fr,s.pattern.start,start)&&start==s.started_ms&&
        frame_wait_value(fr,s.pattern.elapsed,elapsed)&&elapsed==s.elapsed_ms;
}

// Bind only native MIDP repaint targets and fields owned by this GameCanvas.
#include "conditional_sync_wait.inc"
#include "staged_sync_wait.inc"
#include "staged_bookkeeping_wait.inc"

static FrameWaitPattern frame_wait_bind_visible_branch(const Method& method) {
    if(method.native||method.name!="run"||method.desc!="()V"||method.code.size()!=144)return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/lcdui/Canvas")return {};
    auto own=[&](int cp,std::string_view type,bool is_static) {
        const auto* f=wrapped_wait_field(cls,cid,cp,type.data(),is_static,true);
        return f&&f->slot>=0?f->slot+1:0;
    };
    const auto proof=recognize_visible_branch_frame_wait(method.code,method.flags,
        [&](int cp,std::string_view o,std::string_view n,std::string_view d){
            return frame_wait_member(cls,cp,o.data(),n.data(),d.data());
        },own,[&](int cp)->int64_t {
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:0;
        },method.handlers,[&](int cp){
            return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException")||
                frame_wait_catch_is(cls,cp,"java/lang/Exception")||frame_wait_catch_is(cls,cp,"java/lang/Throwable");
        });
    if(!proof.valid())return {};
    FrameWaitPattern pattern;
    pattern.start_pc=38;pattern.end_pc=60;pattern.wait_pc=120;pattern.visible_service_pc=56;
    pattern.start.field=proof.anchor_cp;pattern.elapsed.field=proof.anchor_cp;
    pattern.period_ms=100;pattern.visible_thread_slot=own(proof.thread_cp,"Ljava/lang/Thread;",false)-1;
    pattern.visible_branch=true;
    return pattern;
}

static FrameWaitPattern frame_wait_bind_split_monitor(const Method& method) {
    if(method.native||method.flags!=0x0011||method.name!="run"||method.desc!="()V"||
       method.code.size()!=103||method.max_locals!=7||method.max_stack!=5)return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas)||
       !frame_wait_canvas_native(cid,"serviceRepaints","()V",canvas)||
       !frame_wait_canvas_native(cid,"wait","(J)V","java/lang/Object"))return {};
    auto field=[&](int cp,const char* type) {
        const auto* f=wrapped_wait_field(cls,cid,cp,type,false,true);
        return f&&f->slot>=0&&!(f->flags&0x0040);
    };
    auto work=[&](int cp) {
        const auto* m=wrapped_wait_method(cls,cp,nullptr,"()V",false);
        return m&&m->class_id==cid&&!m->native&&(m->flags&0x000a)==0x0002;
    };
    if(!recognize_split_monitor_frame_wait(method.code,
        [&](int cp,const char* owner,const char* name,const char* type) {
            return frame_wait_member(cls,cp,owner,name,type);
        },field,work,
        [&](int cp) {return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
        method.handlers,[&](int cp,const char* type){return frame_wait_catch_is(cls,cp,type);}))return {};
    FrameWaitPattern p;
    p.start_pc=3;p.end_pc=50;p.wait_pc=75;p.visible_service_pc=47;
    p.start.local=1;p.elapsed.local=3;p.period_ms=50;p.local_sync=true;p.split_monitor=true;
    return p;
}

static FrameWaitPattern frame_wait_bind_visible_local(const Method& method) {
    if(method.native||method.name!="run"||method.desc!="()V"||method.code.size()!=152)return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    const auto* region=find_method(cid,"repaint","(IIII)V",true);
    // MIDP's region overload validates the rectangle in Java before calling
    // repaint(). The runtime still requires its actual synchronous draw.
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/lcdui/game/GameCanvas"||
       !region||region->native||(region->flags&0x0028)||VMS_CL(g_classes)[region->class_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas)||
       !frame_wait_canvas_native(cid,"serviceRepaints","()V",canvas))return {};
    auto own=[&](int cp,std::string_view desc,int flags)->const Field* {
        std::string c,n,d;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,c,n,d)||
           c!=cls.name||(desc=="object"?(d.empty()||d.front()!='L'):d!=desc))return nullptr;
        const auto* f=find_field(cid,n,d);
        return f&&f->owner==cid&&f->flags==flags&&f->slot>=0?f:nullptr;
    };
    const auto proof=recognize_visible_local_frame_wait(method.code,method.flags,
        [&](int cp,std::string_view owner,std::string_view name,std::string_view desc) {
            if(!owner.empty())return frame_wait_member(cls,cp,owner.data(),name.data(),desc.data());
            std::string c,n,d;
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==10&&
                pacing_resolve_member(cls,cp,c,n,d)&&c==cls.name&&n==name&&d==desc;
        },[&](int cp,std::string_view desc,int flags)->uint64_t {
            const auto* f=own(cp,desc,flags);
            return f?(uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1):0;
        },[&](int cp,int64_t value){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==value;},
        method.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");});
    if(!proof.valid())return {};
    const auto* worker=own(proof.thread_cp,"Ljava/lang/Thread;",2);
    if(!worker)return {};
    FrameWaitPattern p;
    p.start_pc=7;p.end_pc=101;p.wait_pc=127;p.visible_service_pc=36;
    p.start.local=2;p.elapsed.local=4;p.period_ms=100;p.visible_thread_slot=worker->slot;
    p.local_sync=true;
    return p;
}

static FrameWaitPattern frame_wait_bind_miremi(const Method& method) {
    const size_t size=method.code.size();
    if((size!=107&&size!=143&&size!=147&&size!=258&&size!=264)||method.native||
       method.name!="run"||method.desc!="()V")return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    auto own_field=[&](int cp,const char* desc,uint16_t flags) -> const Field* {
        std::string owner,name,type;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
           !pacing_resolve_member(cls,cp,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
        const auto* f=find_field(cid,name,type);
        return f&&f->owner==cid&&f->slot>=0&&f->is_static==bool(flags&0x0008)&&f->flags==flags?f:nullptr;
    };
    auto member=[&](int cp) {
        MiremiFrameWaitMember ref;
        if(pacing_resolve_member(cls,cp,ref.owner,ref.name,ref.desc,true))
            ref.tag=cls.cp[cp].tag;
        return ref;
    };
    const auto proof=recognize_miremi_frame_wait(method.code,method.flags,cls.name,member,
        [&](int cp,const char* desc,uint16_t flags) -> uint64_t {
            const auto* f=own_field(cp,desc,flags);
            return f?(uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1):0;
        },
        [&](int cp,int tag,int64_t value) {
            if(cp<=0||size_t(cp)>=cls.cp.size())return false;
            const auto& entry=cls.cp[cp];
            return entry.tag==tag&&(tag==5?entry.l:int64_t(entry.a))==value;
        },method.handlers,[&](int cp,std::string_view name) {
            return frame_wait_catch_is(cls,cp,name);
        });
    if(!proof.valid())return {};
    const auto* worker=own_field(proof.owner_thread_cp,"Ljava/lang/Thread;",proof.owner_thread_flags);
    if(!worker)return {};
    FrameWaitPattern pattern;
    if(proof.resume_prompt_field_cp) {
        const auto* prompt=own_field(proof.resume_prompt_field_cp,"Z",0x0002);
        if(!prompt)return {};
        pattern.visible_resume_prompt_slot=prompt->slot;
    }
    if(proof.active_scene_field_cp) {
        const auto scene=member(proof.active_scene_field_cp);
        const auto* field=own_field(proof.active_scene_field_cp,scene.desc.c_str(),0x0009);
        if(!field)return {};
        pattern.visible_scene_slot=field->slot;
    }
    pattern.start_pc=proof.start_clock_pc;pattern.end_pc=proof.end_clock_pc;
    pattern.wait_pc=proof.wait_pc;pattern.visible_service_pc=proof.service_pc;
    pattern.start.field=proof.start_field_cp;pattern.elapsed.field=proof.elapsed_field_cp;
    pattern.period_ms=proof.period_ms;pattern.visible_thread_slot=worker->slot;
    return pattern;
}

static FrameWaitPattern frame_wait_bind_instance_period(const Method& method) {
    if(method.code.size()!=114||method.flags!=0x0011||method.native||
       method.name!="run"||method.desc!="()V")return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto field=[&](int cp,const char* descriptor)->int {
        std::string owner,name,type;
        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
           !pacing_resolve_member(cls,cp,owner,name,type)||owner!=cls.name||type!=descriptor)return 0;
        const auto* resolved=find_field(method.class_id,name,type);
        if(!resolved||resolved->owner!=method.class_id||resolved->is_static||resolved->slot<0)return 0;
        if(type!="Ljava/lang/Thread;"&&(resolved->flags&0x0040))return 0;
        return resolved->slot+1;
    };
    const auto proof=recognize_instance_period_wait(method.code,
        [&](int cp,const char* owner,const char* name,const char* type){
            return frame_wait_member(cls,cp,owner,name,type);
        },field,method.handlers,[&](int cp){
            return frame_wait_catch_is(cls,cp,"java/lang/Exception")||
                frame_wait_catch_is(cls,cp,"java/lang/InterruptedException");
        });
    if(!proof.valid())return {};
    FrameWaitPattern pattern;
    pattern.start_pc=proof.start;pattern.end_pc=proof.finish;pattern.wait_pc=proof.wait;
    pattern.visible_service_pc=proof.service;
    pattern.visible_thread_slot=field(proof.thread_cp,"Ljava/lang/Thread;")-1;
    pattern.start.field=pattern.elapsed.field=proof.elapsed_cp;
    pattern.period.field=proof.period_cp;pattern.instance_period=true;
    return pattern;
}

static FrameWaitPattern frame_wait_bind_static_period(const Method& method) {
    const size_t size=method.code.size();
    const bool counter=size==112;
    if((!counter&&size!=101&&size!=104&&size!=109)||(counter&&method.flags!=0x0011)||
       method.native||method.name!="run"||
       method.desc!="()V"||(method.flags&0x0028))return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    auto call=[&](int cp,const char* owner,const char* name,const char* desc) {
        if(owner)return frame_wait_member(cls,cp,owner,name,desc);
        const auto* work=wrapped_wait_method(cls,cp,nullptr,desc,false);
        return work&&work->class_id==cid&&!work->native&&!(work->flags&0x0008);
    };
    auto caught=[&](int cp,const char* name) {return frame_wait_catch_is(cls,cp,name);};
    auto bind=[&](const auto& proof,FrameWaitValue start,int required_ms) {
        FrameWaitPattern pattern;
        if(!proof.valid())return pattern;
        const auto* worker=wrapped_wait_field(cls,cid,proof.owner_thread_cp,"Ljava/lang/Thread;",false,true);
        if(!worker)return pattern;
        pattern.start_pc=proof.start_clock_pc;pattern.end_pc=proof.end_clock_pc;
        pattern.wait_pc=proof.wait_pc;pattern.visible_service_pc=proof.service_pc;
        pattern.start=start;pattern.elapsed.field=proof.elapsed_field_cp;
        pattern.static_period_cp=proof.period_field_cp;pattern.visible_thread_slot=worker->slot;
        pattern.static_period_required_ms=required_ms;
        return pattern;
    };
    if(counter){
        const auto proof=recognize_counter88_frame_wait(method.code,call,
            [&](int cp,const char* desc,uint16_t flags,bool own) -> uint64_t {
                const auto* f=wrapped_wait_field(cls,cid,cp,desc,(flags&0x0008)!=0,own);
                if(!f||f->flags!=flags||(!own&&f->owner==cid))return 0;
                return (uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1);
            },method.handlers,caught);
        return bind(proof,{-1,proof.start_field_cp,0},50);
    }
    const auto proof=recognize_static_period_frame_wait(method.code,call,
        [&](int cp,const char* desc,bool stat,bool own) -> uint64_t {
            const auto* f=wrapped_wait_field(cls,cid,cp,desc,stat,own);
            if(!f)return 0;
            const uint16_t flags=stat?0x0009:(f->desc=="Ljava/lang/Thread;"?0x0044:0x0004);
            return f->flags==flags?(uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1):0;
        },method.handlers,caught);
    return bind(proof,{proof.start_local,0,0},0);
}

// This Canvas runner stores its start time and period as static longs.
// Only the normal, synchronous repaint branch supplies the wait receipt.
static FrameWaitPattern frame_wait_bind_static_long_period(const Method& method) {
    const auto& code=method.code;
    if((code.size()!=384&&code.size()!=392)||method.native||method.flags!=0x0011||
       method.name!="run"||method.desc!="()V"||method.max_stack!=5||method.max_locals!=6||
       method.handlers.size()!=3)return {};
    const int tail=int(code.size())-64;
    constexpr int operand=-1;
    constexpr int16_t prefix[]={
        0xb8,operand,operand,0x4c,0x2b,0x2a,0xb4,operand,operand,0xa6,operand,operand,
        0xb8,operand,operand,0xb3,operand,operand,
    };
    constexpr int16_t suffix[]={
        0x2a,0xb6,operand,operand,0x2a,0xb6,operand,operand,0xb8,operand,operand,
        0xb2,operand,operand,0x65,0x5c,0x41,0xb2,operand,operand,0x94,0x9c,0,29,
        0x2a,0x59,0x3a,0x04,0xc2,0x2a,0xb2,operand,operand,0x20,0x65,0xb6,operand,operand,
        0x19,0x04,0xc3,0xa7,0,15,0x4d,0x19,0x04,0xc3,0x2c,0xbf,
        0x14,operand,operand,0xb8,operand,operand,0xa7,operand,operand,0x57,0xa7,operand,operand,0xb1,
    };
    static_assert(sizeof(suffix)/sizeof(*suffix)==64);
    const auto same=[](int16_t shape,uint8_t actual){return shape==operand||shape==actual;};
    if(!std::equal(std::begin(prefix),std::end(prefix),code.begin(),same)||
       !std::equal(std::begin(suffix),std::end(suffix),code.begin()+tail,same))return {};
    const auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto target=[&](int pc){return pc+int16_t(cp(pc));};
    if(target(9)!=tail+63||target(tail+56)!=4||target(tail+60)!=4)return {};
    // An update branch may enter before repaint, never at serviceRepaints
    // or the clock sample following it.
    const auto word=[&](int at){return (uint32_t(code[at])<<24)|(uint32_t(code[at+1])<<16)|
                                      (uint32_t(code[at+2])<<8)|code[at+3];};
    if(code[18]!=0xb2||code[21]!=0xab||word(24)!=uint32_t(tail-21)||
       word(28)!=1||word(32)!=15||word(36)!=19)return {};
    for(int pc=18;pc<tail;) {
        const int length=jvm_op_length(code,size_t(pc));
        if(length<=0||pc+length>tail)return {};
        const int op=code[pc];
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(target(pc)>tail)return {};
        } else if(op==0xa8||op==0xa9||op==0xaa||(op==0xab&&pc!=21)||op==0xc4||op==0xc8||op==0xc9) {
            return {};
        }
        pc+=length;
    }

    const int cid=method.class_id;
    const auto& classes=VMS_CL(g_classes);
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas)||
       !frame_wait_canvas_native(cid,"serviceRepaints","()V",canvas)||
       !frame_wait_canvas_native(cid,"wait","(J)V","java/lang/Object"))return {};
    const auto call=[&](int pc,const char* owner,const char* name,const char* desc) {
        return frame_wait_member(cls,cp(pc),owner,name,desc);
    };
    const char* clock="java/lang/System";
    const char* thread="java/lang/Thread";
    if(!call(0,thread,"currentThread","()Ljava/lang/Thread;")||
       !call(12,clock,"currentTimeMillis","()J")||!call(tail+8,clock,"currentTimeMillis","()J")||
       !call(tail+1,canvas,"repaint","()V")||!call(tail+5,canvas,"serviceRepaints","()V")||
       !call(tail+35,"java/lang/Object","wait","(J)V")||!call(tail+53,thread,"sleep","(J)V"))return {};
    const int worker_cp=cp(6);
    std::string worker_owner,worker_name,worker_desc;
    if(worker_cp<=0||size_t(worker_cp)>=cls.cp.size()||cls.cp[worker_cp].tag!=9||
       !pacing_resolve_member(cls,worker_cp,worker_owner,worker_name,worker_desc)||
       worker_owner!=cls.name||worker_desc!="Ljava/lang/Thread;")return {};
    const auto* worker=find_field(cid,worker_name,worker_desc);
    const auto* start=wrapped_wait_field(cls,cid,cp(15),"J",true,true);
    const auto* period=wrapped_wait_field(cls,cid,cp(tail+17),"J",true,true);
    const int overtime=cp(tail+50);
    if(!worker||worker->owner!=cid||worker->slot<0||worker->flags!=0x0002||
       !start||start->flags!=0x000a||!period||period->flags!=0x000a||
       start==period||wrapped_wait_field(cls,cid,cp(tail+11),"J",true,true)!=start||
       wrapped_wait_field(cls,cid,cp(tail+30),"J",true,true)!=period||
       overtime<=0||size_t(overtime)>=cls.cp.size()||
       cls.cp[overtime].tag!=5||cls.cp[overtime].l!=20)return {};
    const auto& cleanup=method.handlers[0];
    const auto& rethrow=method.handlers[1];
    const auto& retry=method.handlers[2];
    if(cleanup.start!=tail+29||cleanup.end!=tail+41||cleanup.pc!=tail+44||cleanup.catch_cp||
       rethrow.start!=tail+44||rethrow.end!=tail+48||rethrow.pc!=tail+44||rethrow.catch_cp||
       retry.start!=12||retry.end!=tail+56||retry.pc!=tail+59||
       !frame_wait_catch_is(cls,retry.catch_cp,"java/lang/Exception"))return {};

    FrameWaitPattern proof;
    proof.start_pc=12;
    proof.end_pc=tail+8;
    proof.wait_pc=tail+35;
    proof.visible_service_pc=tail+5;
    proof.visible_thread_slot=worker->slot;
    proof.start.static_field=cp(15);
    proof.elapsed.local=2;
    proof.period.static_field=cp(tail+17);
    proof.static_period_required_ms=50;
    return proof;
}

static FrameWaitPattern frame_wait_bind_static_anchor_sync(const Method& method) {
    if(method.native||method.flags!=0x0011||method.name!="run"||method.desc!="()V")return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    const auto proof=recognize_static_anchor_sync_wait(method.code,
        [&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);},
        [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
        jvm_op_length,method.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception");});
    if(!proof.valid())return {};
    const auto* stamp=pacing_loaded_static_long(cls,proof.anchor_cp);
    std::string owner,name,desc;
    if(!stamp||stamp->owner!=method.class_id||(stamp->flags&0x0040)||
       proof.thread_cp<=0||size_t(proof.thread_cp)>=cls.cp.size()||cls.cp[proof.thread_cp].tag!=9||
       !pacing_resolve_member(cls,proof.thread_cp,owner,name,desc)||owner!=cls.name||desc!="Ljava/lang/Thread;")return {};
    const auto* worker=find_field(method.class_id,name,desc);
    if(!worker||worker->owner!=method.class_id||worker->is_static||worker->slot<0)return {};
    FrameWaitPattern pattern;
    pattern.start_pc=12;pattern.end_pc=proof.finish;pattern.wait_pc=proof.wait;pattern.period_ms=50;
    pattern.start.static_field=proof.anchor_cp;pattern.elapsed.local=2;
    pattern.visible_service_pc=proof.service;pattern.visible_thread_slot=worker->slot;
    pattern.local_sync=pattern.static_anchor_sync=true;
    return pattern;
}

// A long update body joins a single synchronous repaint and remainder wait.
// The body runs as authored. The clock, paint receipt and monitor are checked
// at their original sites on each trip through the loop.
static FrameWaitPattern frame_wait_bind_terminal_sync(const Method& method,int pc) {
    constexpr int cp=-1, repaint=8735, service=8739, finish=8743, wait=8780;
    if(pc!=8||method.code.size()!=8829||method.native||method.flags!=0x0011||
       method.name!="run"||method.desc!="()V"||method.handlers.size()!=3)return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    if(!frame_wait_bytes(method,0,{0x2a,0xb4,cp,cp,0x9a,0x22,0x57,0x2a,0xb8,cp,cp,0xb5,cp,cp})||
       !frame_wait_bytes(method,repaint-1,{
           0x2a,0xb6,cp,cp,0x2a,0xb6,cp,cp,0x2a,0xb8,cp,cp,0x2a,0xb4,cp,cp,0x65,0xb5,cp,cp,
           0x2a,0x59,0x4c,0xc2,0x2a,0xb4,cp,cp,0xb2,cp,cp,0x85,0x94,0x9c,0,16,
           0x2a,0xb2,cp,cp,0x85,0x2a,0xb4,cp,cp,0x65,0xb6,cp,cp,0x2b,0xc3,0xa7,0xdd,0xaf,
           0x3a,6,0x2b,0xc3,0x19,6,0xbf})||
       !frame_wait_control_flow(method,[](int from,int to){
           return !(to>0&&to<14)&&
               (!(to>=repaint&&to<=8794)||(from==8767&&to==8783));
       }))return {};
    const int start_cp=frame_wait_operand(method,11,0xb5);
    const int elapsed_cp=frame_wait_operand(method,8751,0xb5);
    const int period_cp=frame_wait_operand(method,8762,0xb2);
    auto field=[&](int index,const char* desc,bool is_static){
        return wrapped_wait_field(cls,method.class_id,index,desc,is_static,true);
    };
    const auto* stop=field(frame_wait_operand(method,1,0xb4),"Z",false);
    const auto* start=field(start_cp,"J",false);
    const auto* elapsed=field(elapsed_cp,"J",false);
    if(!stop||!start||!elapsed||elapsed==start||!field(period_cp,"B",true)||
       frame_wait_operand(method,8747,0xb4)!=start_cp||
       frame_wait_operand(method,8759,0xb4)!=elapsed_cp||frame_wait_operand(method,8776,0xb4)!=elapsed_cp||
       frame_wait_operand(method,8771,0xb2)!=period_cp||
       !frame_wait_member(cls,frame_wait_operand(method,8,0xb8),"java/lang/System","currentTimeMillis","()J")||
       frame_wait_operand(method,8,0xb8)!=frame_wait_operand(method,finish,0xb8)||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(method,repaint,0xb6),"repaint","()V")||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(method,service,0xb6),"serviceRepaints","()V")||
       !frame_wait_member(cls,frame_wait_operand(method,wait,0xb6),"java/lang/Object","wait","(J)V"))return {};
    const auto& cleanup=method.handlers[0];
    const auto& rethrow=method.handlers[1];
    const auto& catch_all=method.handlers[2];
    if(cleanup.start!=8758||cleanup.end!=8785||cleanup.pc!=8788||cleanup.catch_cp||
       rethrow.start!=8788||rethrow.end!=8792||rethrow.pc!=8788||rethrow.catch_cp||
       catch_all.start!=0||catch_all.end!=8799||catch_all.pc!=8802||
       !frame_wait_catch_is(cls,catch_all.catch_cp,"java/lang/Exception"))return {};
    FrameWaitPattern pattern;
    pattern.start_pc=8;pattern.end_pc=finish;pattern.wait_pc=wait;pattern.visible_service_pc=service;
    pattern.start.field=start_cp;pattern.elapsed.field=elapsed_cp;pattern.static_period_cp=period_cp;
    pattern.terminal_sync=true;pattern.terminal_stop_slot=stop->slot;
    return pattern;
}

static bool frame_wait_terminal_owner(const Frame& fr,const JavaThreadContext& t,int canvas) {
    const auto& p=t.wait_frame.pattern;
    if(!p.terminal_sync)return true;
    const auto& heap=VMS_HEAP(g_heap);
    if(VMS_EXEC(g_speed_cap)!=60||!t.ref||canvas<=0||size_t(canvas)>=heap.size()||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||fr.locals.empty()||fr.locals[0].ref!=canvas||
       heap[canvas].cls!=fr.method->class_id||!frame_wait_visible_receiver(fr,canvas)||
       !frame_wait_real_clock()||thread_interrupted(t.ref)||t.interrupt_exception||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live())return false;
    const auto& fields=heap[canvas].fields;
    const int slot=p.prior_sync?p.visible_thread_slot:p.terminal_stop_slot;
    if(slot<0||size_t(slot)>=fields.size())return false;
    const auto& field=fields[slot];
    return !field.is_long&&(p.prior_sync?(fr.locals.size()>1&&fr.locals[1].ref==t.ref&&field.ref==t.ref):
        (!field.ref&&field.i==0));
}

static bool frame_wait_owner_live(const Frame& fr,const JavaThreadContext& t,int canvas) {
    const auto& s=t.wait_frame;
    const int slot=s.pattern.visible_thread_slot;
    const auto& heap=VMS_HEAP(g_heap);
    if(s.pattern.staged.valid())return t.ref>0&&canvas>0&&size_t(canvas)<heap.size()&&
        canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&fr.method==s.method&&
        !fr.locals.empty()&&fr.locals[0].ref==canvas&&heap[canvas].cls==fr.method->class_id&&
        frame_wait_real_clock()&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&!startup_live()&&
        VMS_EXEC(g_midlet_state)==MidletState::Active&&!t.interrupt_exception&&!thread_interrupted(t.ref)&&
        (!(s.active||s.paced)||heap[canvas].generation==s.wrapped_canvas_generation);
    if(s.pattern.prior_sync||s.pattern.split_monitor||s.pattern.terminal_sync)return
        frame_wait_terminal_owner(fr,t,canvas)&&t.ref>0&&canvas>0&&size_t(canvas)<heap.size()&&
        canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&fr.method==s.method&&
        !fr.locals.empty()&&fr.locals[0].ref==canvas&&frame_wait_visible_receiver(fr,canvas)&&
        heap[canvas].generation==s.wrapped_canvas_generation&&
        t.owned_draws==s.draws+uint64_t(!s.pattern.prior_sync)&&
        (!s.pattern.terminal_sync||t.fixed_step_paint.clean)&&
        t.fixed_step_paint.method==fr.method&&t.fixed_step_paint.service_pc==s.pattern.visible_service_pc&&
        t.fixed_step_paint.draw==t.owned_draws&&&t==VMS_EXEC(g_speed_budget_owner)&&
        s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us&&frame_wait_real_clock()&&
        !t.interrupt_exception&&!thread_interrupted(t.ref)&&!VMS_PLAT(g_host_paused)&&!VMS_PLAT(g_host_frozen236)&&
        !VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&!startup_live()&&
        VMS_EXEC(g_midlet_state)==MidletState::Active;
    if(!t.ref||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||fr.method!=s.method||
       fr.locals.size()<2||fr.locals[0].ref!=canvas||fr.locals[1].ref!=t.ref||slot<0)return false;
    const auto& object=heap[canvas];
    if(object.cls<0||!class_assignable(object.cls,fr.method->class_id)||size_t(slot)>=object.fields.size()||
       object.fields[size_t(slot)].is_long||object.fields[size_t(slot)].ref!=t.ref)return false;
    if((s.pattern.instance_period||s.pattern.static_anchor_sync)&&
       (((s.active||s.paced)&&s.wrapped_canvas_generation!=object.generation)||
        t.interrupt_exception||thread_interrupted(t.ref)||VMS_PLAT(g_host_frozen236)))return false;
    const int scene_slot=s.pattern.visible_scene_slot;
    if(scene_slot>=0) {
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        if(cls.init_state!=2||size_t(scene_slot)>=cls.statics.size())return false;
        const auto& scene=cls.statics[size_t(scene_slot)];
        if(scene.is_long||scene.ref<=0||size_t(scene.ref)>=heap.size())return false;
    }
    const int prompt_slot=s.pattern.visible_resume_prompt_slot;
    if(prompt_slot<0)return true;
    if(size_t(prompt_slot)>=object.fields.size())return false;
    const auto& prompt=object.fields[size_t(prompt_slot)];
    return !prompt.is_long&&!prompt.ref&&prompt.i==0;
}
#include "rts_sync_wait_runtime.inc"
static bool wrapped_wait_live(const Frame& fr,const JavaThreadContext& t,int canvas,bool receipt=true) {
    const auto& s=t.wait_frame;
    const auto& w=s.pattern.wrapped;
    if(!w.valid())return true;
    const auto& heap=VMS_HEAP(g_heap);
    if(!t.ref||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||fr.method!=s.method||
       fr.locals.size()<2||fr.locals[0].ref!=canvas||fr.locals[1].ref!=t.ref)return false;
    const auto& object=heap[canvas];
    if(object.cls!=fr.method->class_id||w.thread_slot<0||size_t(w.thread_slot)>=object.fields.size()||
       object.fields[w.thread_slot].ref!=t.ref||
       (receipt&&(s.canvas!=canvas||s.wrapped_canvas_generation!=object.generation||
                  s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us)))return false;
    if(!w.async())return true;
    int64_t phase=0,lifecycle=0;
    return frame_wait_static_int(fr,w.phase_cp,phase)&&!phase&&frame_wait_static_int(fr,w.lifecycle_cp,lifecycle)&&!lifecycle;
}
static FrameWaitPattern wrapped_wait_bind(const Frame& fr,const Method& clock) {
    const auto& method=*fr.method;
    if(method.native||method.name!="run"||method.desc!="()V"||(method.flags&0x0028))return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    auto field=[&](int cp,const char* type,bool is_static,bool own) -> uint64_t {
        const auto* f=wrapped_wait_field(cls,cid,cp,type,is_static,own);
        return f?(uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1):0;
    };
    const auto proof=recognize_wrapped_frame_wait(method.code,
        [&](int cp,const char* owner,const char* name,const char* desc) {
            return owner?frame_wait_member(cls,cp,owner,name,desc):wrapped_wait_canvas_call(cls,cp,name,desc);
        },field,[&](int cp) {
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);
        },method.handlers,[&](int cp,const char* name) {
            return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==7&&cp_class(cls,cp)==name;
        });
    if(!proof.valid()||wrapped_wait_method(cls,proof.start_clock_cp,nullptr,"()J",false)!=&clock||
       wrapped_wait_method(cls,proof.end_clock_cp,nullptr,"()J",false)!=&clock)return {};
    FrameWaitPattern pattern;
    pattern.start_pc=proof.start_pc;pattern.end_pc=proof.end_pc;pattern.wait_pc=proof.wait_pc;
    pattern.start.field=proof.start_field_cp;
    if(!proof.start_field_cp)pattern.start.local=2;
    pattern.elapsed.field=proof.elapsed_field_cp;
    pattern.repaint_pc=proof.repaint_pc;
    pattern.period_ms=50;
    if(proof.draw_helper_cp) {
        const auto* helper=frame_wait_private_method(cid,proof.draw_helper_cp,"()V",false);
        if(!helper||helper->code.size()!=23||!frame_wait_bytes(*helper,0,
           {0xb2,-1,-1,0xc6,0,11,0xb2,-1,-1,0xb9,-1,-1,1,0,0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1})||
           pure_wait_detail::u2(helper->code,0)!=pure_wait_detail::u2(helper->code,6)||
           !wrapped_wait_canvas_call(cls,pure_wait_detail::u2(helper->code,15),"repaint","()V")||
           !wrapped_wait_canvas_call(cls,pure_wait_detail::u2(helper->code,19),"serviceRepaints","()V"))return {};
        pattern.wrapped.paint_helper=helper;
        pattern.visible_service_pc=19;
    }
    pattern.wrapped.clock_method=&clock;
    pattern.wrapped.thread_slot=int(uint32_t(field(proof.thread_field_cp,"Ljava/lang/Thread;",false,true)))-1;
    pattern.wrapped.period_cp=proof.period_field_cp;
    pattern.wrapped.phase_cp=proof.phase_field_cp;
    pattern.wrapped.lifecycle_cp=proof.lifecycle_field_cp;
    return pattern;
}

static bool frame_wait_visible_receipt(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.wait_frame;
    if(s.pattern.staged.valid())return s.staged_painted;
    if(s.pattern.wrapped.valid())return s.wrapped_painted&&t.owned_draws==s.draws+1;
    if(s.pattern.rts_repaint_pc>=0)return s.rts_painted&&s.requested&&
        VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref;
    return (!s.pattern.terminal_sync||t.fixed_step_paint.clean)&&
        t.fixed_step_paint.method==fr.method&&t.fixed_step_paint.service_pc==s.pattern.visible_service_pc&&
        t.fixed_step_paint.draw==t.owned_draws;
}
static bool frame_wait_conditional_sync_live(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.wait_frame;
    return VMS_EXEC(g_speed_cap)==60&&!VMS_PLAT(g_host_frozen236)&&!t.interrupt_exception&&
        !thread_interrupted(t.ref)&&frame_wait_owner_live(fr,t,s.canvas)&&frame_wait_visible_receiver(fr,s.canvas)&&
        VMS_HEAP(g_heap)[s.canvas].generation==s.wrapped_canvas_generation&&
        t.owned_draws==s.draws+1&&&t==VMS_EXEC(g_speed_budget_owner)&&
        VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)&&frame_wait_visible_receipt(t,fr);
}
// Only a handler inside a descendant of the certified work can keep a
// completed draw. Throws in paint and throws reaching the runner revoke it.
static bool speed_frame_wait_inside_sync_work() {
    const auto& t=current_context();
    const auto& s=t.wait_frame;
    if(!s.pattern.conditional_sync||!s.active||!s.depth||VMS_RS(g_paint_depth)||
       VMS_EXEC(g_active_stack)!=&t.frames||t.frames.size()<=s.depth)return false;
    const auto& runner=t.frames[s.depth-1];
    const int submitted=s.pattern.staged.valid()?s.pattern.staged.paint_call:s.pattern.visible_service_pc;
    return runner.op_pc>submitted&&runner.op_pc<s.pattern.end_pc&&
        frame_wait_conditional_sync_live(t,runner);
}
static bool frame_wait_static_anchor_sync_live(const JavaThreadContext& t,const Frame& fr) {
    const auto& s=t.wait_frame;
    int64_t anchor=0,elapsed=0;
    return fr.pc==s.pattern.wait_pc+3&&!VMS_RS(g_repaint)&&!r4::state.active&&
        &t==VMS_EXEC(g_speed_budget_owner)&&t.owned_draws==s.draws+1&&frame_wait_visible_receipt(t,fr)&&
        VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)&&
        frame_wait_value(fr,s.pattern.start,anchor)&&anchor==s.started_ms&&
        frame_wait_value(fr,s.pattern.elapsed,elapsed)&&elapsed==s.elapsed_ms;
}
static void speed_frame_wait_sample(const Frame& fr,int64_t now_ms,size_t depth) {
    auto& t=current_context();auto& s=t.wait_frame;
    const auto& p=s.pattern;
    const int canvas=VMS_RS(g_current);
    if(!speed_period_us()||r4::state.active||VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend)||
       ((p.instance_period||p.conditional_sync||p.static_anchor_sync)&&VMS_EXEC(g_speed_cap)!=60)||
       !frame_wait_terminal_owner(fr,t,canvas)||
       fr.locals.empty()||fr.locals[0].ref!=canvas||canvas!=VMS_RS(g_shown))return;
    const bool start=fr.op_pc==p.start_pc;
    if(start&&(p.local_sync||p.visible_branch)&&VMS_RS(g_repaint)){
        speed_frame_wait_cancel_request(t);
        return;
    }
    const bool rts=p.rts_repaint_pc>=0;
    if(!wrapped_wait_live(fr,t,canvas,!start)||!async_canvas_wait_live(fr,t,canvas,!start)||
       (rts&&!frame_wait_rts_live(fr,t,canvas,!start))||
       (((p.visible_thread_slot>=0&&!p.terminal_sync)||p.staged.valid())&&!frame_wait_owner_live(fr,t,canvas))) {
        speed_frame_wait_cancel_request(t);
        return;
    }
    const bool flush=p.flush_pc>=0;
    const bool visible=p.visible_service_pc>=0;
    const bool empty_stack=p.staged.valid()?(start?!p.start.field:!p.staged.end_receiver):
        p.local_sync||p.period.static_field||(start&&(rts||(p.static_period_cp&&p.start.local>=0)));
    const bool receiver_on_stack=empty_stack?fr.stack.empty():
        fr.stack.size()==1&&fr.stack.back().ref==canvas;
    if(p.async_canvas.valid()&&(VMS_EXEC(g_active_stack)!=&t.frames||!receiver_on_stack)) {
        speed_frame_wait_cancel_request(t);
        return;
    }
    if(p.owned_submission()&&
       (!frame_wait_real_clock()||!t.ref||VMS_EXEC(g_active_stack)!=&t.frames||
        !receiver_on_stack||
        (flush&&!frame_wait_flush_receiver(fr,p,canvas))||
        (visible&&start&&!frame_wait_visible_receiver(fr,canvas)))) {
        speed_frame_wait_cancel_request(t);
        return;
    }
    if(start) {
        speed_frame_wait_cancel_request(t);
        // The previous completed draw supplies one real credit. The first
        // cycle, an unrelated service call or an already consumed credit does not.
        if(p.prior_sync&&(!frame_wait_visible_receiver(fr,canvas)||!frame_wait_visible_receipt(t,fr)||
           !t.owned_draws||!t.frame_due_us||t.frame_due_us<paint_clock_us()-120000||&t!=VMS_EXEC(g_speed_budget_owner)||
           VMS_EXEC(g_active_stack)!=&t.frames||t.interrupt_exception||thread_interrupted(t.ref)||
           !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||
           VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()))return;
        if((p.start.static_field||p.prefix)&&!fr.stack.empty())return;
        if(p.sync_paint()) {
            if(s.request==UINT64_MAX)return;
            ++s.request; // Unique identity for a synchronous paint spanning reentry/reset.
        }
        if(frame_wait_dynamic_period(p)) {
            int64_t period=0;
            if(!frame_wait_period_value(fr,p,period)||period<8||period>120) {s.stable_samples=0;return;}
            s.observed_period=period;s.pattern.period_ms=period;
            if(s.stable_period!=period){s.stable_period=period;s.stable_samples=0;}
        } else if(p.terminal_sync)s.observed_period=p.period_ms;
        s.canvas=canvas;s.cap_period=speed_period_us();
        s.depth=depth;s.draws=t.owned_draws;s.started_ms=now_ms;s.started_us=paint_clock_us();s.active=true;
        if(p.owned_submission()||p.wrapped.valid()||p.async_canvas.valid())
            s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
        if(p.wrapped.valid()||p.async_canvas.valid()||p.prior_sync||p.split_monitor||
           p.instance_period||p.conditional_sync||p.static_anchor_sync||p.terminal_sync)
            s.wrapped_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
        if(rts)s.rts_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    } else if(s.active&&s.depth==depth&&fr.op_pc==p.end_pc) {
        int64_t previous=0;
        s.complete=frame_wait_value(fr,p.start,previous)&&previous==s.started_ms&&now_ms>=previous&&
            now_ms-previous<p.period_ms&&
            (!flush||(s.flushed&&t.owned_draws==s.draws+1&&s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us))&&
            (!visible||(frame_wait_visible_receipt(t,fr)&&t.owned_draws==s.draws+uint64_t(!p.prior_sync)))&&
            (!p.sync_paint()||!VMS_RS(g_repaint))&&
            (!(p.start.static_field||p.prefix)||(fr.stack.empty()&&t.owned_draws==s.draws+1))&&
            (p.repaint_pc>=0?s.requested:((p.prior_sync?t.owned_draws==s.draws:t.owned_draws>s.draws)&&t.frame_due_us>0));
        s.elapsed_ms=now_ms-s.started_ms;
    }
}

static bool speed_frame_wait_clock(const Frame& fr,int64_t now_ms,bool* dependency_pending,const Method* clock) {
    if(dependency_pending)*dependency_pending=false;
    auto& t=current_context();auto& s=t.wait_frame;
    if((s.pattern.nested_sync||s.pattern.delegated_sync())&&s.active&&s.method==fr.method)return false;
    if(s.method==fr.method&&s.active&&s.pattern.staged.valid()&&
       (s.pattern.staged.clock!=clock||(fr.op_pc!=s.pattern.start_pc&&fr.op_pc!=s.pattern.end_pc)))return false;
    if(s.method!=fr.method||!s.pattern.valid()||
       (fr.op_pc!=s.pattern.start_pc&&fr.op_pc!=s.pattern.end_pc)||
       (s.pattern.staged.valid()&&s.pattern.staged.clock!=clock)) {
#ifdef J2ME_TEST_FRAME_WAIT_SCAN
        J2ME_TEST_FRAME_WAIT_SCAN();
#endif
        const auto& cls=VMS_CL(g_classes)[fr.method->class_id];
        bool dependency_retry=false;
        auto member=[&](int cp,const char* c,const char* n,const char* d){return frame_wait_member(cls,cp,c,n,d);};
        auto recognize=[&](int pc){
            if(clock)return frame_wait_bind_staged_sync(*fr.method,pc,clock);
            const auto bookkeeping=bind_staged_bookkeeping_wait(*fr.method,pc);
            if(bookkeeping.valid())return bookkeeping;
            const auto conditional=frame_wait_bind_conditional_sync(*fr.method,pc);
            if(conditional.valid())return conditional;
            if(pc==8) {
                const auto terminal=frame_wait_bind_terminal_sync(*fr.method,pc);
                if(terminal.valid())return terminal;
            }
            if(pc==3) {
                const auto pattern=frame_wait_bind_split_monitor(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(pc==38) {
                const auto pattern=frame_wait_bind_visible_branch(*fr.method);
                if(pattern.valid())return pattern;
            }
            if((pc==414||(pc==12&&fr.method->code.size()==1224&&fr.method->flags==0x0011))&&
               fr.method->name=="run"&&fr.method->desc=="()V"&&!fr.method->native&&!(fr.method->flags&0x0028)) {
                const auto proof=recognize_prior_sync_wait(fr.method->code,pc,jvm_op_length,member,
                    [&](int cp) -> uint64_t {
                        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9)return 0;
                        std::string c,n,d;if(!pacing_resolve_member(cls,cp,c,n,d)||d!="I")return 0;
                        const auto it=VMS_CL(g_class_index).find(c);if(it==VMS_CL(g_class_index).end())return 0;
                        const auto* f=find_field(it->second,n,d);
                        return f&&f->is_static&&!(f->flags&0x0040)&&f->slot>=0?
                            (uint64_t(f->owner+1)<<32)|uint32_t(f->slot+1):0;
                    },[&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
                    [&](int begin,int end,int enter,int leave,int lock){return frame_wait_safe_handlers(*fr.method,begin,end,enter,leave,lock);});
                if(proof.valid()) {
                    FrameWaitPattern p;p.start_pc=proof.start;p.end_pc=proof.end;p.wait_pc=proof.wait;
                    p.visible_service_pc=proof.service;p.start.local=2;p.elapsed.local=4;p.period_ms=proof.period;
                    p.local_sync=p.prior_sync=true;
                    if(pc==12) {
                        std::string owner,name,d;
                        const int cp=frame_wait_operand(*fr.method,6,0xb4);
                        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
                           !pacing_resolve_member(cls,cp,owner,name,d)||owner!=cls.name||d!="Ljava/lang/Thread;")return FrameWaitPattern{};
                        const auto* field=find_field(fr.method->class_id,name,d);
                        if(!field||field->owner!=fr.method->class_id||field->flags!=0x0002||field->slot<0)return FrameWaitPattern{};
                        p.terminal_sync=true;p.visible_thread_slot=field->slot;
                    }
                    return p;
                }
            }
            if(pc==7) {
                const auto pattern=frame_wait_bind_visible_local(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(pc==18) {
                const auto pattern=frame_wait_bind_async_canvas(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(pc==rts_sync_wait::start_pc&&fr.method->code.size()==192) {
                const auto pattern=frame_wait_bind_rts(*fr.method,dependency_retry);
                if(pattern.valid())return pattern;
            }
            if(pc==24||pc==29) {
                const auto pattern=frame_wait_bind_instance_period(*fr.method);
                if(pattern.valid()&&pc==pattern.start_pc)return pattern;
            }
            if(pc==12||pc==29) {
                const auto pattern=frame_wait_bind_static_period(*fr.method);
                if(pattern.valid()&&pc==pattern.start_pc)return pattern;
            }
            if(pc==12) {
                const auto pattern=frame_wait_bind_static_long_period(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(pc==12) {
                const auto pattern=frame_wait_bind_static_anchor_sync(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(pc==13) {
                const auto pattern=frame_wait_bind_miremi(*fr.method);
                if(pattern.valid())return pattern;
            }
            if(fr.method->code.size()==912&&!(fr.method->flags&0x0028)&&fr.method->name=="run"&&fr.method->desc=="()V"){
                auto field=[&](int cp,const char* desc,bool is_static){
                    std::string owner,name,d;
                    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
                       !pacing_resolve_member(cls,cp,owner,name,d)||owner!=cls.name||
                       (desc?d!=desc:(d.empty()||d.front()!='L')))return 0;
                    const auto* f=find_field(fr.method->class_id,name,d);
                    const bool worker=d=="Ljava/lang/Thread;"&&!is_static;
                    return f&&f->owner==fr.method->class_id&&f->is_static==is_static&&f->slot>=0&&
                        bool(f->flags&0x0040)==worker?f->slot+1:0;
                };
                const auto proof=recognize_movement_frame_wait(fr.method->code,pc,member,field,
                    [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
                    fr.method->handlers,[&](int cp,const char* name){
                        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==7&&cp_class(cls,cp)==name;
                    },jvm_op_length);
                if(proof.valid()){
                    FrameWaitPattern pattern;
                    pattern.movement=frame_wait_bind_movement(*fr.method,proof,field,dependency_retry);
                    if(!pattern.movement.valid())return pattern;
                    pattern.start_pc=135;pattern.end_pc=855;pattern.flush_pc=proof.flush_pc;
                    pattern.wait_pc=proof.wait_pc;pattern.period_ms=proof.period_ms;pattern.flush_work_cp=proof.draw_work_cp;
                    pattern.start.field=proof.start_cp;pattern.elapsed.field=proof.elapsed_cp;
                    return pattern;
                }
            }
            if(fr.method->code.size()==142&&!(fr.method->flags&0x0028)&&fr.method->name=="run"&&fr.method->desc=="()V"){
                auto field=[&](int cp,const char* desc){
                    std::string owner,name,d;
                    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
                       !pacing_resolve_member(cls,cp,owner,name,d)||owner!=cls.name||d!=desc)return 0;
                    const auto* f=find_field(fr.method->class_id,name,d);
                    return f&&f->owner==fr.method->class_id&&!f->is_static&&!(f->flags&0x0040)&&f->slot>=0?f->slot+1:0;
                };
                auto work=[&](int cp){
                    std::string owner,name,d;
                    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
                       !pacing_resolve_member(cls,cp,owner,name,d)||owner!=cls.name||
                       d!="(Ljavax/microedition/lcdui/Graphics;)V")return false;
                    const auto* m=find_method(fr.method->class_id,name,d,false);
                    // A synchronized draw helper acquires and releases its lock
                    // through the original Java invocation before this wait.
                    return m&&!m->native&&!(m->flags&0x0408);
                };
                const auto flush=recognize_flush_frame_wait(fr.method->code,pc,member,field,work,
                    [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);},
                    fr.method->handlers,[&](int cp){
                        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=7)return false;
                        const int name=cls.cp[cp].a;
                        return name>0&&size_t(name)<cls.cp.size()&&cls.cp[name].tag==1&&cls.cp[name].utf=="java/lang/Exception";
                    });
                if(flush.valid())return flush;
            }
            int visible_owner_slot=-1;
            auto pattern=recognize_frame_wait(fr.method->code,pc,jvm_op_length,
            [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
            [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},
            [&](int cp){return member(cp,"java/lang/Thread","yield","()V");},
            [&](int cp){if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[size_t(cp)].tag!=9)return false;
                std::string c,n,d;return pacing_resolve_member(cls,cp,c,n,d)&&d=="J";},
            [&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[size_t(cp)].tag==5?cls.cp[size_t(cp)].l:int64_t(0);},
            [&](int cp,const char* name,const char* desc,const char* owner){
                std::string c,n,d;
                if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[size_t(cp)].tag!=10||
                   !pacing_resolve_member(cls,cp,c,n,d)||n!=name||d!=desc)return false;
                const auto declared=VMS_CL(g_class_index).find(c);
                if(declared==VMS_CL(g_class_index).end()){dependency_retry=true;return false;}
                return frame_wait_canvas_native(declared->second,name,desc,owner);
            },
            [&](int cp,int begin,int enter,int leave,int lock,int identity_tail){
                return frame_wait_visible_wait_safe(*fr.method,cp,begin,enter,leave,lock,identity_tail,visible_owner_slot);
            });
            if(pattern.valid()&&(visible_owner_slot<0||pattern.period_ms==100)) {
                pattern.visible_thread_slot=visible_owner_slot;
                return pattern;
            }
            auto field_key=[&](int cp)->int64_t {
                std::string c,n,d;
                if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,c,n,d))return -1;
                if(d!="J")return 0;
                if(VMS_CL(g_class_index).find(c)==VMS_CL(g_class_index).end()) {dependency_retry=true;return -1;}
                const auto* field=pacing_loaded_static_long(cls,cp);
                if(!field||(field->flags&0x0040))return -1;
                return (int64_t(field->owner+1)<<32)+field->slot+1;
            };
            auto constant=[&](int cp){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);};
            auto handlers=[&](int begin,int end,int enter,int leave,int lock){
                return frame_wait_safe_handlers(*fr.method,begin,end,enter,leave,lock);
            };
            if(!(fr.method->flags&0x0028)&&fr.method->name=="run"&&fr.method->desc=="()V")
                pattern=recognize_sync_prefix_wait(fr.method->code,pc,jvm_op_length,
                    [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
                    [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},
                    [&](int cp,bool service){
                        std::string c,n,d;
                        if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||!pacing_resolve_member(cls,cp,c,n,d)||
                           n!=(service?"serviceRepaints":"repaint")||d!="()V")return false;
                        const auto declared=VMS_CL(g_class_index).find(c);
                        if(declared==VMS_CL(g_class_index).end()) {dependency_retry=true;return false;}
                        const auto* m=declared==VMS_CL(g_class_index).end()?nullptr:find_method(declared->second,n,d,true);
                        return m&&VMS_CL(g_classes)[m->class_id].name=="javax/microedition/lcdui/Canvas";
                    },
                    [&](int cp){std::string c,n,d;return pacing_resolve_member(cls,cp,c,n,d)&&
                        ((c=="java/lang/Thread"&&(n=="sleep"||n=="yield"||n=="join"))||
                         (c=="java/lang/Object"&&(n=="wait"||n=="notify"||n=="notifyAll")));},
                    field_key,constant,[&](int begin,int end,int enter,int leave,int lock){
                        return frame_wait_safe_handlers(*fr.method,begin,end,enter,leave,lock,true);});
            if(pattern.valid())return pattern;
            if(!(fr.method->flags&0x0028))pattern=recognize_mixed_frame_wait(fr.method->code,pc,jvm_op_length,
                [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
                [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},field_key,constant,handlers);
            if(pattern.valid())return pattern;
            if(!(fr.method->flags&0x0028))pattern=recognize_static_frame_wait(fr.method->code,pc,jvm_op_length,
                [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
                [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},field_key,constant,handlers);
            if(pattern.valid())return pattern;
            pattern=recognize_branched_frame_wait(fr.method->code,pc,jvm_op_length,
                [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
                [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},
                [&](int cp){return member(cp,"java/lang/Thread","yield","()V");});
            if(pattern.valid())return pattern;
            pattern=recognize_async_frame_wait(fr.method->code,pc,jvm_op_length,
                [&](int cp){return member(cp,"java/lang/System","currentTimeMillis","()J");},
                [&](int cp){return member(cp,"java/lang/Object","wait","(J)V");},
                [&](int cp){return member(cp,"java/lang/Thread","yield","()V");},
                [&](int cp){if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[size_t(cp)].tag!=9)return false;
                    std::string c,n,d;return pacing_resolve_member(cls,cp,c,n,d)&&d=="I";},
                [&](int cp){
                    if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[size_t(cp)].tag!=10)return false;
                    std::string c,n,d;if(!pacing_resolve_member(cls,cp,c,n,d)||n!="repaint"||d!="()V")return false;
                    const auto declared=VMS_CL(g_class_index).find(c);
                    if(declared==VMS_CL(g_class_index).end()) {dependency_retry=true;return false;}
                    const auto* m=declared==VMS_CL(g_class_index).end()?nullptr:find_method(declared->second,n,d,true);
                    return m&&VMS_CL(g_classes)[m->class_id].name=="javax/microedition/lcdui/Canvas";
                });
            if(pattern.valid())return pattern;
            return frame_wait_bind_staged_sync(*fr.method,pc,nullptr);
        };
        auto pattern=recognize(fr.op_pc);
        // A reset may happen between the two clock reads. Recognize an end
        // structurally as well, so its site's negative cache stays correct.
        if(!pattern.valid())for(int pc=0;pc<fr.op_pc;) {
            const int len=jvm_op_length(fr.method->code,size_t(pc));
            if(len<=0||pc+len>int(fr.method->code.size()))break;
            if(fr.method->code[size_t(pc)]==0xb8) {
                const auto candidate=recognize(pc);
                if(candidate.valid()&&candidate.end_pc==fr.op_pc){pattern=candidate;break;}
            }
            pc+=len;
        }
        // The original Java field/call instruction may load its declaring
        // class after this clock. Only permanent shape failures may poison
        // the clock site's negative cache; never load metadata speculatively.
        if(!pattern.valid()) {
            if(dependency_pending)*dependency_pending=dependency_retry;
            return dependency_retry;
        }
        speed_frame_wait_cancel_request(t);s.reset();s.method=fr.method;s.pattern=pattern;
    }
    // Only structural rejection is permanent in QuickSite.frame_wait.
    const auto* stack=VMS_EXEC(g_active_stack);
    speed_frame_wait_sample(fr,now_ms,stack?stack->size()-size_t(clock!=nullptr):0);
    return true;
}

static void speed_frame_wait_flushed(JavaThreadContext& t,int canvas) {
    auto& s=t.wait_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(!s.active||s.pattern.flush_pc<0||stack!=&t.frames||stack->empty()||stack->size()!=s.depth||
       canvas!=s.canvas||t.owned_draws!=s.draws+1||VMS_EXEC(g_speed_budget_owner)!=&t)return;
    const auto& caller=stack->back();
    s.flushed=caller.method==s.method&&caller.op_pc==s.pattern.flush_pc&&
        (!s.pattern.movement.valid()||frame_wait_movement_matches(caller,t));
}
static void speed_frame_wait_clock_cached(const Frame& fr,int64_t now_ms,QuickSite& site,const Method* clock) {
    auto& t=current_context();
    const auto& s=t.wait_frame;
    // This proof is armed at the original repaint, after the start sample.
    // Capture the end before javac reuses its local timestamp as the lock.
    if(s.active&&s.pattern.async_elapsed&&fr.method==s.method&&fr.op_pc==s.pattern.end_pc) {
        speed_frame_wait_sample(fr,now_ms,t.frames.size());
        return;
    }
    if(site.frame_wait==1)return;
    const size_t loaded=VMS_CL(g_classes).size();
    if(site.frame_wait==2&&size_t(site.frame_wait_class_count)==loaded)return;
    bool pending=false;
    const bool eligible=speed_frame_wait_clock(fr,now_ms,&pending,clock);
    if(pending) {
        // Unresolved external references are transient, but most may never
        // be used. Reconsider at most once per class-load count, not at every
        // clock poll. Eligible sites still process every dynamic frame edge.
        site.frame_wait=2;site.frame_wait_class_count=uint32_t(loaded);
    } else site.frame_wait=eligible?0:1;
}
static void speed_frame_wait_simple_clock(const Frame& wrapper,int64_t now_ms) {
    auto& t=current_context();
    const auto* stack=VMS_EXEC(g_active_stack);
    if(stack!=&t.frames||stack->size()<2||&stack->back()!=&wrapper||wrapper.pc!=3||
       !wrapper.stack.empty()||VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend))return;
    const auto& caller=(*stack)[stack->size()-2];
    if(caller.method->name!="run"||caller.pc!=caller.op_pc+3||caller.locals.empty()||
       size_t(caller.op_pc)>=caller.method->quick.size()||
       caller.locals[0].ref!=VMS_RS(g_current)||VMS_RS(g_current)!=VMS_RS(g_shown))return;
    const auto& clock=*wrapper.method;
    if(clock.native||(clock.flags&0x0528)!=0x0008||clock.desc!="()J"||
       !clock.handlers.empty()||clock.code[3]!=0xad)return;
    // A Java wrapper can be called from several unrelated clock sites.
    // Cache the source decision on its runner's call site.
    speed_frame_wait_clock_cached(caller,now_ms,caller.method->quick[size_t(caller.op_pc)],&clock);
}
static void speed_frame_wait_wrapped_clock(const Frame& wrapper,int64_t now_ms) {
    auto& t=current_context();
    auto& s=t.wait_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(stack!=&t.frames||stack->size()<2||&stack->back()!=&wrapper||wrapper.pc!=10||
       !wrapper.stack.empty()||VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend))return;
    const auto& caller=(*stack)[stack->size()-2];
    const size_t size=caller.method->code.size();
    const bool sync=size==119&&(caller.op_pc==25||caller.op_pc==52);
    const bool async=size==250&&(caller.op_pc==24||caller.op_pc==189);
    if((!sync&&!async)||caller.pc!=caller.op_pc+3||caller.locals.empty())return;
    const int canvas=VMS_RS(g_current);
    if(canvas<=0||caller.locals[0].ref!=canvas||canvas!=VMS_RS(g_shown))return;
    if(async&&caller.op_pc==24) {
        if(!caller.stack.empty())return;
    } else if(caller.stack.size()!=1||caller.stack.back().ref!=canvas)return;
    const auto& clock=*wrapper.method;
    const auto& cls=VMS_CL(g_classes)[clock.class_id];
    const int guard_cp=guarded_yield::u2(clock.code,1);
    int64_t guard=0;
    if(!frame_wait_static_int(wrapper,guard_cp,guard)||guard<1)return;
    if(s.method!=caller.method||s.pattern.wrapped.clock_method!=&clock) {
        if(clock.native||(clock.flags&0x0528)!=0x0008||clock.desc!="()J"||!clock.handlers.empty()||
           !guarded_yield::getter(clock.code,wrapper.op_pc)||
           !frame_wait_member(cls,guarded_yield::u2(clock.code,8),"java/lang/System","currentTimeMillis","()J"))return;
        const auto pattern=wrapped_wait_bind(caller,clock);
        if(!pattern.valid())return;
        speed_frame_wait_cancel_request(t);
        s.reset();s.method=caller.method;s.pattern=pattern;
    }
    speed_frame_wait_sample(caller,now_ms,stack->size()-1);
}

static bool frame_wait_unshared_monitor(int ref,const JavaThreadContext& t) {
    const auto& monitors=VMS_EXEC(g_monitors);
    const auto found=monitors.find(ref);
    return found!=monitors.end()&&found->second.owner==&t&&found->second.depth==1&&found->second.waiters.empty()&&
        std::none_of(monitors.begin(),monitors.end(),[&](const auto& m){return m.first!=ref&&m.second.owner==&t;});
}

static bool wrapped_wait_earlier(int64_t due,int64_t now,int64_t original_ms) {
    // The regular deadline helper uses one millisecond when due has passed.
    return due>0&&(due>now?due:now+1000)/1000<original_ms;
}

static FrameWaitAsyncHelper bind_async_helper_wait(const Method& loop,const Method& draw) {
    const int cid=loop.class_id;
    if(cid!=draw.class_id||draw.code.size()!=11||draw.code[7]!=0xb8)return {};
    const auto& cls=VMS_CL(g_classes)[cid];
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/lcdui/Canvas"||
       !frame_wait_canvas_native(cid,"repaint","()V","javax/microedition/lcdui/Canvas")||
       !frame_wait_canvas_native(cid,"isShown","()Z","javax/microedition/lcdui/Displayable")||
       !frame_wait_canvas_native(cid,"wait","(J)V","java/lang/Object"))return {};
    const int monitor_cp=(int(draw.code[8])<<8)|draw.code[9];
    const auto* monitor=wrapped_wait_method(cls,monitor_cp,nullptr,"(JLjava/lang/Object;)V",false);
    if(!monitor)return {};
    const auto& monitor_type=VMS_CL(g_classes)[monitor->class_id];
    if(monitor_type.init_state!=2)return {};
    const auto proof=recognize_async_helper_frame_wait(loop,draw,*monitor,cls.name,monitor_type.name,
        [&](const Method& method,int cp) {
            const auto& owner=VMS_CL(g_classes)[method.class_id];
            AsyncHelperFrameWaitMember result;
            if(pacing_resolve_member(owner,cp,result.owner,result.name,result.desc,true))result.tag=owner.cp[cp].tag;
            return result;
        },[&](int cp,const char* desc,uint16_t flags) {
            const auto* f=wrapped_wait_field(cls,cid,cp,desc,false,true);
            return f&&f->flags==flags?f->slot+1:0;
        },[&](const Method& method,int cp,const char* name) {
            return frame_wait_catch_is(VMS_CL(g_classes)[method.class_id],cp,name);
        });
    return proof.valid()?FrameWaitAsyncHelper{&loop,&draw,monitor,proof}:FrameWaitAsyncHelper{};
}

static bool async_helper_wait_gameplay(const JavaThreadContext& t,int canvas,
                                       const Frame& loop,const FrameWaitAsyncHelper& helper) {
    const auto& heap=VMS_HEAP(g_heap);
    if(!t.ref||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||loop.method!=helper.loop||
       loop.op_pc!=AsyncHelperFrameWaitProof::loop_call_pc||loop.locals.empty()||loop.locals[0].ref!=canvas)return false;
    const auto& object=heap[canvas];
    if(object.cls!=loop.method->class_id)return false;
    auto has_value=[&](int slot,int value) {
        if(slot<0||size_t(slot)>=object.fields.size())return false;
        const auto& field=object.fields[size_t(slot)];
        return !field.is_long&&!field.ref&&field.i==value;
    };
    return has_value(helper.proof.running_slot,1)&&has_value(helper.proof.exit_slot,0)&&
           has_value(helper.proof.mode_slot,AsyncHelperFrameWaitProof::gameplay_mode);
}

static bool async_helper_wait_live(const JavaThreadContext& t,int canvas) {
    const auto& state=t.wait_frame;
    const auto& helper=state.pattern.async_helper;
    if(!helper.valid())return true;
    const auto& frames=t.frames;
    if(frames.size()!=state.depth||state.depth<3||state.canvas!=canvas||
       !async_helper_wait_gameplay(t,canvas,frames[state.depth-3],helper)||
       state.wrapped_canvas_generation!=VMS_HEAP(g_heap)[canvas].generation||
       state.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us)return false;
    const auto& draw=frames[state.depth-2];
    const auto& wait=frames.back();
    return draw.method==helper.draw&&draw.op_pc==AsyncHelperFrameWaitProof::draw_call_pc&&
           draw.locals.size()>=2&&draw.locals[0].ref==canvas&&!draw.locals[1].ref&&!draw.locals[1].is_long&&
           draw.locals[1].i==AsyncHelperFrameWaitProof::period_ms&&
           wait.method==helper.monitor&&wait.op_pc==AsyncHelperFrameWaitProof::wait_pc&&
           wait.locals.size()>=4&&wait.locals[0].is_long&&wait.locals[0].l==AsyncHelperFrameWaitProof::period_ms&&
           wait.locals[2].ref==canvas&&wait.locals[3].ref==canvas;
}

static bool arm_async_helper_wait(JavaThreadContext& t,const std::vector<Frame>* stack,int canvas) {
    using Proof=AsyncHelperFrameWaitProof;
    const int period=speed_period_us();
    if(!period||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       stack!=&t.frames||stack->size()<2||t.state!=ThreadState::Runnable||t.timer.queue_wait||
       t.auto_fps.verified_gate_seen)return false;
    const auto& draw=stack->back();
    const auto& loop=(*stack)[stack->size()-2];
    if(draw.op_pc!=Proof::repaint_pc||loop.op_pc!=Proof::loop_call_pc||
       !draw.method||!loop.method||loop.method->code.size()!=390||
       draw.locals.size()<2||draw.locals[0].ref!=canvas||draw.locals[1].ref||draw.locals[1].is_long||
       draw.locals[1].i!=Proof::period_ms)return false;
    auto& state=t.wait_frame;
    auto helper=state.pattern.async_helper;
    if(helper.loop!=loop.method||helper.draw!=draw.method)helper=bind_async_helper_wait(*loop.method,*draw.method);
    TimerFrameTask timer;
    if(!helper.valid()||!async_helper_wait_gameplay(t,canvas,loop,helper)||
       state.request==UINT64_MAX||timer_drawing_task(t,timer))return false;
    state.reset();
    state.pattern.async_helper=helper;
    state.pattern.wait_pc=Proof::wait_pc;
    state.pattern.repaint_pc=Proof::repaint_pc;
    state.pattern.period_ms=Proof::period_ms;
    state.observed_period=Proof::period_ms;
    state.method=helper.monitor;
    state.depth=stack->size()+1;
    state.canvas=canvas;
    state.cap_period=period;
    state.draws=t.owned_draws;
    state.started_us=paint_clock_us();
    state.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    state.wrapped_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    state.active=state.requested=true;
    ++state.request;
    VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
    return true;
}

// The runner holds its Java Thread object's monitor, not its Canvas. A wait
// may be shortened only after that runner's own request completes a paint.
static FrameWaitPattern frame_wait_bind_terminal_self_monitor(const Method& method) {
    constexpr int cp=-1, repaint=1717, wait=1727;
    if(method.code.size()!=1745||method.native||method.flags!=0x0011||method.name!="run"||
       method.desc!="()V"||method.max_stack!=11||method.max_locals!=4||method.handlers.size()!=3||
       !frame_wait_bytes(method,0,{0x2a,0xb4,cp,cp,0x59,0x4c,0xc2,0x2a,0xb4,cp,cp,0x99,0x06,0xbe,
                                   0x2a,0xb4,cp,cp,0xaa})||
       !frame_wait_bytes(method,repaint-1,{0x2a,0xb6,cp,cp,0x2a,0xb4,cp,cp,0x14,cp,cp,0xb6,cp,cp,
                                          0xa7,0xf9,0x45,0x57,0xa7,0xf9,0x41,0x2b,0xc3,0xb1,
                                          0x4e,0x2b,0xc3,0x2d,0xbf})||
       !frame_wait_control_flow(method,[](int from,int to){return from<18||from>=1716||(to>=7&&to<=1716);}))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    auto field=[&](int pc,const char* desc)->const Field* {
        const int index=frame_wait_operand(method,pc,0xb4);
        std::string owner,name,type;
        if(index<=0||size_t(index)>=cls.cp.size()||cls.cp[index].tag!=9||
           !pacing_resolve_member(cls,index,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
        const auto* f=find_field(method.class_id,name,type);
        return f&&f->owner==method.class_id&&f->slot>=0&&f->flags==0?f:nullptr;
    };
    const auto* thread=field(1,"Ljava/lang/Thread;");
    const auto* running=field(8,"Z");
    const auto* mode=field(15,"I");
    const int period=frame_wait_operand(method,1724,0x14);
    if(!thread||!running||!mode||field(1721,"Ljava/lang/Thread;")!=thread||
       period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||cls.cp[period].l!=50||
       !wrapped_wait_canvas_call(cls,frame_wait_operand(method,repaint,0xb6),"repaint","()V")||
       !frame_wait_member(cls,frame_wait_operand(method,wait,0xb6),"java/lang/Object","wait","(J)V"))return {};
    const auto& caught=method.handlers[0];
    const auto& cleanup=method.handlers[1];
    const auto& rethrow=method.handlers[2];
    if(caught.start!=14||caught.end!=1730||caught.pc!=1733||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception")||
       cleanup.start!=7||cleanup.end!=1739||cleanup.pc!=1740||cleanup.catch_cp||
       rethrow.start!=1740||rethrow.end!=1743||rethrow.pc!=1740||rethrow.catch_cp)return {};
    FrameWaitPattern pattern;
    pattern.repaint_pc=repaint;pattern.wait_pc=wait;pattern.period_ms=50;pattern.terminal_self_monitor=true;
    pattern.self_monitor_thread_slot=thread->slot;
    pattern.self_monitor_running_slot=running->slot;
    pattern.self_monitor_mode_slot=mode->slot;
    return pattern;
}

static FrameWaitPattern frame_wait_bind_self_monitor(const Method& method) {
    const auto& code=method.code;
    if(code.size()!=865||method.native||method.flags!=0x0011||method.name!="run"||
       method.desc!="()V"||method.max_stack!=4||method.max_locals!=5||method.handlers.size()!=3)return {};
    constexpr int cp_byte=-1;
    constexpr int16_t prefix[]={
        0x2a,0xb4,cp_byte,cp_byte,0x59,0x4c,0xc2,0x2a,0xb4,cp_byte,cp_byte,0x99,0x03,0x4c,
        0x2a,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0xaa,
    };
    constexpr int16_t suffix[]={
        0x2a,0xb6,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x14,cp_byte,cp_byte,
        0xb6,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0x58,0xa7,0xfc,0xb7,0x57,0xa7,0xfc,0xb3,
        0x2b,0xc3,0xb1,0x3a,0x04,0x2b,0xc3,0x19,0x04,0xbf,
    };
    const auto same=[](int16_t shape,uint8_t actual){return shape==cp_byte||shape==actual;};
    if(!std::equal(std::begin(prefix),std::end(prefix),code.begin(),same)||
       !std::equal(std::begin(suffix),std::end(suffix),code.begin()+830,same))return {};
    auto word=[&](int at) {
        return (uint32_t(code[at])<<24)|(uint32_t(code[at+1])<<16)|(uint32_t(code[at+2])<<8)|code[at+3];
    };
    constexpr int next_state[]={242,830,810,139,178,488,640,666,76};
    if(word(28)!=830-25||word(32)!=0||word(36)!=8)return {};
    for(int i=0;i<9;++i)if(word(40+i*4)!=uint32_t(next_state[i]-25))return {};
    for(int pc=25;pc<830;) {
        const int length=jvm_op_length(code,size_t(pc));
        if(length<=0||pc+length>830)return {};
        const int op=code[pc];
        const auto target_valid=[&](int64_t offset) {
            return int64_t(pc)+offset>=7&&int64_t(pc)+offset<=830;
        };
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7) {
            if(!target_valid(int16_t((int(code[pc+1])<<8)|code[pc+2])))return {};
        } else if(op==0xaa||op==0xab) {
            const int aligned=(pc+4)&~3;
            if(!target_valid(int32_t(word(aligned))))return {};
            const int step=op==0xaa?4:8;
            for(int at=aligned+12;at+3<pc+length;at+=step)
                if(!target_valid(int32_t(word(at))))return {};
        } else if(op==0xa8||op==0xa9||op==0xc4||op==0xc8||op==0xc9)return {};
        pc+=length;
    }
    const auto& classes=VMS_CL(g_classes);
    const int cid=method.class_id;
    const auto& cls=classes[cid];
    const char* canvas="javax/microedition/lcdui/Canvas";
    if(cls.super_id<0||classes[cls.super_id].name!=canvas||
       !frame_wait_canvas_native(cid,"repaint","()V",canvas))return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto field=[&](int pc,const char* desc)->const Field* {
        const int index=cp(pc);
        std::string owner,name,type;
        if(index<=0||size_t(index)>=cls.cp.size()||cls.cp[index].tag!=9||
           !pacing_resolve_member(cls,index,owner,name,type)||owner!=cls.name||type!=desc)return nullptr;
        const auto* resolved=find_field(cid,name,type);
        return resolved&&resolved->owner==cid&&resolved->slot>=0&&resolved->flags==0?resolved:nullptr;
    };
    const auto* thread=field(1,"Ljava/lang/Thread;");
    const auto* running=field(8,"Z");
    const auto* mode=field(22,"I");
    const int period=cp(838);
    if(!thread||!running||!mode||field(835,"Ljava/lang/Thread;")!=thread||!field(18,"J")||
       period<=0||size_t(period)>=cls.cp.size()||cls.cp[period].tag!=5||cls.cp[period].l!=50||
       !frame_wait_member(cls,cp(831),cls.name.c_str(),"repaint","()V")||
       !frame_wait_member(cls,cp(841),"java/lang/Object","wait","(J)V")||
       !frame_wait_member(cls,cp(15),"java/lang/System","currentTimeMillis","()J")||
       !frame_wait_member(cls,cp(844),"java/lang/System","currentTimeMillis","()J"))return {};
    const auto& caught=method.handlers[0];
    const auto& cleanup=method.handlers[1];
    const auto& rethrow=method.handlers[2];
    if(caught.start!=14||caught.end!=848||caught.pc!=851||
       !frame_wait_catch_is(cls,caught.catch_cp,"java/lang/Exception")||
       cleanup.start!=7||cleanup.end!=857||cleanup.pc!=858||cleanup.catch_cp||
       rethrow.start!=858||rethrow.end!=862||rethrow.pc!=858||rethrow.catch_cp)return {};
    FrameWaitPattern proof;
    proof.repaint_pc=831;
    proof.wait_pc=841;
    proof.period_ms=50;
    proof.self_monitor_thread_slot=thread->slot;
    proof.self_monitor_running_slot=running->slot;
    proof.self_monitor_mode_slot=mode->slot;
    return proof;
}

static bool frame_wait_self_monitor_owner(const Frame& fr,const JavaThreadContext& t,int canvas,
                                         const FrameWaitPattern& p,int& mode) {
    const auto& heap=VMS_HEAP(g_heap);
    if(t.ref<=0||canvas<=0||size_t(canvas)>=heap.size()||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_midlet_state)!=MidletState::Active||
       startup_live()||fr.locals.size()<2||fr.locals[0].ref!=canvas||fr.locals[1].ref!=t.ref||
       heap[canvas].cls!=fr.method->class_id||t.interrupt_exception||thread_interrupted(t.ref))return false;
    const auto& fields=heap[canvas].fields;
    if(size_t(p.self_monitor_thread_slot)>=fields.size()||size_t(p.self_monitor_running_slot)>=fields.size()||
       size_t(p.self_monitor_mode_slot)>=fields.size())
        return false;
    const auto& thread=fields[p.self_monitor_thread_slot];
    const auto& running=fields[p.self_monitor_running_slot];
    const auto& active_mode=fields[p.self_monitor_mode_slot];
    mode=active_mode.i;
    return thread.ref==t.ref&&!thread.is_long&&!running.ref&&!running.is_long&&running.i==1&&
        !active_mode.ref&&!active_mode.is_long&&mode>=0&&mode<=(p.terminal_self_monitor?3:8);
}

static bool frame_wait_self_monitor_live(const JavaThreadContext& t,int canvas) {
    const auto& s=t.wait_frame;
    if(!s.pattern.self_thread_monitor())return true;
    int mode=-1;
    return t.frames.size()==s.depth&&!t.frames.empty()&&t.frames.back().method==s.method&&
        t.frames.back().op_pc==s.pattern.wait_pc&&t.frames.back().pc==s.pattern.wait_pc+3&&
        frame_wait_self_monitor_owner(t.frames.back(),t,canvas,s.pattern,mode)&&mode==s.self_monitor_mode&&
        s.canvas==canvas&&s.wrapped_canvas_generation==VMS_HEAP(g_heap)[canvas].generation&&
        s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us;
}

static bool arm_self_monitor_wait(JavaThreadContext& t,const std::vector<Frame>* stack,int canvas) {
    const int period=speed_period_us();
    if(!period||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       stack!=&t.frames||stack->empty()||t.state!=ThreadState::Runnable||t.timer.queue_wait||
       t.auto_fps.verified_gate_seen)return false;
    const auto& caller=stack->back();
    if(!caller.method||caller.pc!=caller.op_pc+3)return false;
    const bool terminal=caller.op_pc==1717&&caller.method->code.size()==1745;
    if((terminal&&VMS_EXEC(g_speed_cap)!=60)||
       (!terminal&&(caller.op_pc!=831||caller.method->code.size()!=865)))return false;
    auto& s=t.wait_frame;
    const auto p=s.method==caller.method&&s.pattern.self_thread_monitor()?s.pattern:
        (terminal?frame_wait_bind_terminal_self_monitor(*caller.method):frame_wait_bind_self_monitor(*caller.method));
    TimerFrameTask timer;
    int mode=-1;
    if(!p.self_thread_monitor()||!frame_wait_self_monitor_owner(caller,t,canvas,p,mode)||
       s.request==UINT64_MAX||!frame_wait_unshared_monitor(t.ref,t)||timer_drawing_task(t,timer))return false;
    s.reset();
    s.pattern=p;
    s.method=caller.method;
    s.depth=stack->size();
    s.canvas=canvas;
    s.cap_period=period;
    s.observed_period=p.period_ms;
    s.self_monitor_mode=mode;
    s.draws=t.owned_draws;
    s.started_us=paint_clock_us();
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;
    s.wrapped_canvas_generation=VMS_HEAP(g_heap)[canvas].generation;
    s.active=s.requested=true;
    ++s.request;
    VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
    return true;
}

static FrameWaitPattern frame_wait_bind_worker(const Method& method) {
    if(method.native||method.name!="run"||method.desc!="()V"||(method.code.size()!=58&&method.code.size()!=61))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    int slot=-1,canvas_type=-1;
    const auto proof=recognize_async_worker_frame_wait(method.code,method.flags,
        [&](int cp,const char* owner,const char* name,const char* desc) {
            if(*owner)return frame_wait_member(cls,cp,owner,name,desc);
            std::string c,n,d;
            if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
               !pacing_resolve_member(cls,cp,c,n,d)||n!=name||d!=desc)return false;
            const auto found=VMS_CL(g_class_index).find(c);
            return found!=VMS_CL(g_class_index).end()&&canvas_type>=0&&
                (found->second==canvas_type||(method.code.size()==61&&class_assignable(canvas_type,found->second)))&&
                frame_wait_canvas_native(canvas_type,name,desc,"javax/microedition/lcdui/Canvas");
        },[&](int cp) {
            std::string c,n,d;
            if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||
               !pacing_resolve_member(cls,cp,c,n,d)||c!=cls.name||d.size()<3||d.front()!='L'||d.back()!=';')return false;
            const auto* f=find_field(method.class_id,n,d);
            const auto found=VMS_CL(g_class_index).find(d.substr(1,d.size()-2));
            if(!f||f->owner!=method.class_id||f->is_static||f->slot<0||found==VMS_CL(g_class_index).end())return false;
            slot=f->slot;canvas_type=found->second;return true;
        },[&](int cp,int64_t value){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==value;},
        method.handlers,[&](int cp){return frame_wait_catch_is(cls,cp,"java/lang/Exception");});
    if(!proof.valid())return {};
    FrameWaitPattern p;
    p.worker_canvas_slot=slot;p.repaint_pc=8;p.wait_pc=proof.wait_pc;p.period_ms=100;
    return p;
}
static FrameWaitPattern frame_wait_bind_floor_worker(const Method& method) {
    if(method.native||method.name!="run"||method.desc!="()V"||(method.code.size()!=585&&method.code.size()!=581))return {};
    const auto& cls=VMS_CL(g_classes)[method.class_id];
    if(cls.super_id<0||VMS_CL(g_classes)[cls.super_id].name!="javax/microedition/midlet/MIDlet")return {};
    int slot=-1,canvas_type=-1;
    const auto proof=recognize_floor_worker_wait(method.code,method.flags,
        [&](int cp,const char* owner,const char* name,const char* desc) {
            if(*owner)return frame_wait_member(cls,cp,owner,name,desc);
            std::string c,n,d;
            if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=10||
               !pacing_resolve_member(cls,cp,c,n,d)||n!=name||d!=desc)return false;
            const auto found=VMS_CL(g_class_index).find(c);
            return found!=VMS_CL(g_class_index).end()&&canvas_type>=0&&class_assignable(canvas_type,found->second)&&
                frame_wait_canvas_native(canvas_type,name,desc,"javax/microedition/lcdui/Canvas");
        },[&](int cp,std::string_view desc,int flags) {
            std::string c,n,d;
            if(cp<=0||size_t(cp)>=cls.cp.size()||cls.cp[cp].tag!=9||!pacing_resolve_member(cls,cp,c,n,d)||
               c!=cls.name||(desc=="object"?(d.size()<3||d.front()!='L'||d.back()!=';'):d!=desc))return false;
            const auto* f=find_field(method.class_id,n,d);
            if(!f||f->owner!=method.class_id||f->slot<0||f->flags!=flags)return false;
            if(desc=="object") {
                const auto found=VMS_CL(g_class_index).find(d.substr(1,d.size()-2));
                if(found==VMS_CL(g_class_index).end())return false;
                slot=f->slot;canvas_type=found->second;
            }
            return true;
        },[&](int cp,int64_t value){return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5&&cls.cp[cp].l==value;},
        method.handlers,[&](int cp,const char* type){return frame_wait_catch_is(cls,cp,type);});
    if(!proof.valid()||slot<0)return {};
    FrameWaitPattern p;
    p.worker_canvas_slot=slot;p.worker_running_cp=proof.running_cp;
    p.worker_floor_start=proof.start_local;p.worker_floor_end=proof.end_local;
    p.repaint_pc=proof.repaint_pc;p.wait_pc=proof.wait_pc;p.period_ms=30;
    return p;
}
static bool frame_wait_worker_values(const Frame& frame,const FrameWaitState& s,int64_t& elapsed) {
    if(!s.pattern.worker_floor()) {
        if(frame.locals.size()<=3||!frame.locals[3].is_long)return false;
        elapsed=frame.locals[3].l;return elapsed>=0&&elapsed<100;
    }
    const int start=s.pattern.worker_floor_start,end=s.pattern.worker_floor_end;
    if(start<0||end<0||size_t(start)>=frame.locals.size()||size_t(end)>=frame.locals.size()||
       !frame.locals[start].is_long||!frame.locals[end].is_long)return false;
    const int64_t first=frame.locals[start].l,last=frame.locals[end].l;
    if(first!=s.started_ms||first<0||last<first||last-first>=s.pattern.period_ms)return false;
    elapsed=last-first;return true;
}
static bool frame_wait_worker_request(const Frame* frame,const FrameWaitState& s,int64_t requested,int64_t& elapsed) {
    return frame&&frame_wait_worker_values(*frame,s,elapsed)&&requested==std::max<int64_t>(1,s.pattern.period_ms-elapsed);
}
static bool frame_wait_worker_live(const JavaThreadContext& t,int canvas,bool at_wait=true) {
    const auto& s=t.wait_frame;
    if(!s.pattern.worker_receiver())return true;
    const auto& heap=VMS_HEAP(g_heap);
    if(!t.ref||s.worker_ref<=0||size_t(s.worker_ref)>=heap.size()||canvas<=0||size_t(canvas)>=heap.size()||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||!frame_wait_real_clock()||
       VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live()||thread_interrupted(t.ref)||t.interrupt_exception||
       t.frames.size()!=s.depth||t.frames.empty()||t.frames.back().method!=s.method||
       s.submission_clock_epoch!=VMS_EXEC(g_game_clock).real_us||
       s.wrapped_canvas_generation!=heap[canvas].generation)return false;
    const auto& frame=t.frames.back();
    const auto& receiver=heap[s.worker_ref];
    const int slot=s.pattern.worker_canvas_slot;
    bool samples=false;
    if(s.pattern.worker_floor()) {
        const auto& cls=VMS_CL(g_classes)[frame.method->class_id];
        const auto* running=pacing_loaded_static_integral(cls,s.pattern.worker_running_cp);
        if(s.worker_ref!=VMS_EXEC(g_midlet)||!running||running->owner!=frame.method->class_id||
           running->desc!="Z"||running->flags!=9||cls.init_state!=2||running->slot<0||
           size_t(running->slot)>=cls.statics.size())return false;
        const auto& enabled=cls.statics[running->slot];
        if(enabled.is_long||enabled.ref||enabled.i!=1)return false;
        if(!at_wait) {
            const int start=s.pattern.worker_floor_start;
            samples=start>=0&&size_t(start)<frame.locals.size()&&frame.locals[start].is_long&&frame.locals[start].l==s.started_ms;
        } else {
            int64_t elapsed=0;samples=frame_wait_worker_values(frame,s,elapsed)&&
                ((!s.complete&&!s.paced)||elapsed==s.elapsed_ms);
        }
    } else samples=frame.locals.size()>3&&frame.locals[3].is_long&&(!s.complete||frame.locals[3].l==s.elapsed_ms);
    if(s.pattern.worker_receiver()&&s.pattern.wait_pc==36&&(VMS_EXEC(g_speed_cap)!=60||frame.locals.size()<2||!frame.locals[1].is_long||
       frame.locals[1].l!=s.started_ms||thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=s.worker_ref))return false;
    return (!at_wait||(frame.op_pc==s.pattern.wait_pc&&frame.pc==s.pattern.wait_pc+3))&&samples&&
        !frame.locals.empty()&&frame.locals[0].ref==s.worker_ref&&receiver.generation==s.worker_generation&&
        receiver.cls==frame.method->class_id&&size_t(slot)<receiver.fields.size()&&
        !receiver.fields[slot].is_long&&receiver.fields[slot].ref==canvas&&
        frame_wait_canvas_native(heap[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas");
}
static bool frame_wait_floor_uncontended(int ref,const JavaThreadContext& t) {
    const auto blocked=[&](const JavaThreadContext& peer){return &peer!=&t&&peer.state==ThreadState::Blocked&&peer.monitor==ref;};
    if(blocked(VMS_EXEC(g_main_thread)))return false;
    for(const auto& peer:VMS_EXEC(g_threads))if(blocked(peer))return false;
    return true;
}
static int frame_wait_monitor_ref(const JavaThreadContext& t) {
    const auto& s=t.wait_frame;
    if(s.pattern.delegated_sync()&&s.delegated_monitor)return s.delegated_monitor;
    return s.pattern.worker_receiver()||s.pattern.nested_sync?s.worker_ref:s.pattern.self_thread_monitor()?t.ref:s.canvas;
}
static bool arm_worker_wait(JavaThreadContext& t,const std::vector<Frame>* stack,int canvas) {
    const int period=speed_period_us();
    if(!period||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       !t.ref||stack!=&t.frames||stack->empty()||t.state!=ThreadState::Runnable||t.timer.queue_wait||
       t.auto_fps.verified_gate_seen||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       !frame_wait_real_clock()||VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||VMS_EXEC(g_midlet_state)!=MidletState::Active||startup_live())return false;
    const auto& fr=stack->back();
    if(!fr.method||fr.op_pc!=8||fr.pc!=11||
       (fr.method->code.size()!=58&&fr.method->code.size()!=61)||fr.locals.size()<3||
       !fr.locals[1].is_long||thread_interrupted(t.ref)||t.interrupt_exception)return false;
    const auto& heap=VMS_HEAP(g_heap);
    const int ref=fr.locals[0].ref;
    if(ref<=0||size_t(ref)>=heap.size()||canvas<=0||size_t(canvas)>=heap.size()||heap[ref].cls!=fr.method->class_id)return false;
    if(fr.method->code.size()==61&&(period!=16667||stack->size()!=2||
       thread_field(t.ref,"target","Ljava/lang/Runnable;").ref!=ref||fr.locals[1].l<0))return false;
    auto& s=t.wait_frame;
    const auto p=s.method==fr.method&&s.pattern.worker_receiver()?s.pattern:frame_wait_bind_worker(*fr.method);
    TimerFrameTask timer;
    if(!p.worker_receiver()||size_t(p.worker_canvas_slot)>=heap[ref].fields.size()||
       heap[ref].fields[p.worker_canvas_slot].ref!=canvas||
       !frame_wait_canvas_native(heap[canvas].cls,"repaint","()V","javax/microedition/lcdui/Canvas")||
       s.request==UINT64_MAX||timer_drawing_task(t,timer))return false;
    s.reset();s.pattern=p;s.method=fr.method;s.depth=stack->size();s.canvas=canvas;
    s.worker_ref=ref;s.worker_generation=heap[ref].generation;s.wrapped_canvas_generation=heap[canvas].generation;
    s.cap_period=period;s.observed_period=100;s.started_ms=fr.locals[1].l;s.started_us=paint_clock_us();
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;s.draws=t.owned_draws;
    s.active=s.requested=true;++s.request;
    VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
    return true;
}

static bool arm_floor_worker_wait(JavaThreadContext& t,const std::vector<Frame>* stack,int canvas) {
    const int period=speed_period_us();
    if(!period||r4::state.active||!VMS_EXEC(g_can_suspend)||VMS_RS(g_paint_depth)||VMS_RS(g_repaint)||
       !t.ref||stack!=&t.frames||stack->empty()||t.state!=ThreadState::Runnable||t.timer.queue_wait||
       t.auto_fps.verified_gate_seen||!frame_wait_real_clock()||startup_live()||VMS_PLAT(g_host_paused)||
       VMS_PLAT(g_host_frozen236)||VMS_EXEC(g_notify_paused)||VMS_EXEC(g_notify_destroyed)||
       VMS_EXEC(g_midlet_state)!=MidletState::Active||thread_interrupted(t.ref)||t.interrupt_exception)return false;
    const auto& fr=stack->back();
    if(!fr.method||((fr.method->code.size()!=585||fr.op_pc!=565)&&(fr.method->code.size()!=581||fr.op_pc!=564))||
       fr.pc!=fr.op_pc+3||fr.locals.empty()||fr.locals[0].ref!=VMS_EXEC(g_midlet))return false;
    const auto& heap=VMS_HEAP(g_heap);const int ref=fr.locals[0].ref;
    if(ref<=0||size_t(ref)>=heap.size()||canvas<=0||size_t(canvas)>=heap.size()||heap[ref].cls!=fr.method->class_id||
       canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown))return false;
    auto& s=t.wait_frame;
    const auto p=s.method==fr.method&&s.pattern.worker_floor()?s.pattern:frame_wait_bind_floor_worker(*fr.method);
    TimerFrameTask timer;
    if(!p.worker_floor()||p.worker_floor_start<0||size_t(p.worker_floor_start)>=fr.locals.size()||
       !fr.locals[p.worker_floor_start].is_long||size_t(p.worker_canvas_slot)>=heap[ref].fields.size()||
       heap[ref].fields[p.worker_canvas_slot].ref!=canvas||s.request==UINT64_MAX||timer_drawing_task(t,timer))return false;
    s.reset();s.pattern=p;s.method=fr.method;s.depth=stack->size();s.canvas=canvas;
    s.worker_ref=ref;s.worker_generation=heap[ref].generation;s.wrapped_canvas_generation=heap[canvas].generation;
    s.cap_period=period;s.observed_period=30;s.started_ms=fr.locals[p.worker_floor_start].l;s.started_us=paint_clock_us();
    s.submission_clock_epoch=VMS_EXEC(g_game_clock).real_us;s.draws=t.owned_draws;
    if(!frame_wait_worker_live(t,canvas,false)){s.reset();return false;}
    s.active=s.requested=s.awaiting_paint=true;++s.request;
    VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
    return true;
}

#include "elapsed_repaint_wait_runtime.inc"
#include "guarded_flush_wait_runtime.inc"

#include "forwarded_flush_wait_runtime.inc"

#include "nested_sync_wait_runtime.inc"
#include "delegated_sync_wait_runtime.inc"

static void speed_recheck_owned_frame_wait(JavaThreadContext& t) {
    const auto& s=t.wait_frame;
    if(!speed_original_frame_wait(t))return;
    const auto& monitors=VMS_EXEC(g_monitors);
    const int monitor_ref=frame_wait_monitor_ref(t);
    const auto monitor=monitors.find(monitor_ref);
    const bool alone=t.monitor==monitor_ref&&t.reacquire&&t.restore_depth==1&&monitor!=monitors.end()&&
        !monitor->second.owner&&monitor->second.depth==0&&monitor->second.waiters.size()==1&&
        monitor->second.waiters.front()==&t;
    int64_t live_period=0;
    const bool live=t.frames.size()==s.depth&&!t.frames.empty()&&t.frames.back().op_pc==s.pattern.wait_pc&&
        (!s.pattern.terminal_sync||t.frames.back().pc==s.pattern.wait_pc+3);
    const bool guarded_flush=s.pattern.guarded_flush.valid();
    const bool forwarded_flush=s.pattern.forwarded_flush.valid();
    int64_t elapsed=0;
    const bool owner=live&&(s.pattern.async_elapsed?
        !VMS_RS(g_repaint)&&elapsed_repaint_wait_live(t.frames.back(),t)&&
            elapsed_repaint_wait_values(t.frames.back(),s,elapsed,false)&&t.owned_draws==s.draws+1&&&t==VMS_EXEC(g_speed_budget_owner):s.pattern.delegated_sync()?delegated_sync_wait_live(t,t.frames.back()):s.pattern.nested_sync?nested_sync_wait_live(t,t.frames.back()):guarded_flush?guarded_flush_wait_live(t,t.frames.back(),true):forwarded_flush?forwarded_flush_wait_live(t,t.frames.back()):((s.pattern.async_canvas.valid()||s.pattern.async_helper.valid()||s.pattern.self_thread_monitor()||s.pattern.worker_receiver())?
        async_canvas_wait_live(t.frames.back(),t,s.canvas)&&async_canvas_wait_samples(t.frames.back(),s)&&
            async_helper_wait_live(t,s.canvas)&&frame_wait_self_monitor_live(t,s.canvas)&&frame_wait_worker_live(t,s.canvas)&&
            t.owned_draws==s.draws+1&&&t==VMS_EXEC(g_speed_budget_owner):
        frame_wait_owner_live(t.frames.back(),t,s.canvas)));
    const bool instance_live=!s.pattern.instance_period||(live&& &t==VMS_EXEC(g_speed_budget_owner)&&
        t.owned_draws==s.draws+1&&frame_wait_visible_receipt(t,t.frames.back())&&
        VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas));
    if(alone&&owner&&instance_live&&(!(guarded_flush||forwarded_flush)||guarded_flush_wait_no_contender(monitor_ref,t))&&
       (!(s.pattern.terminal_sync||s.pattern.terminal_self_monitor)||
        (!VMS_RS(g_repaint)&&VMS_DIAG(g_p1).draw_canvas==resource_key_of(s.canvas)))&&
       (!s.pattern.conditional_sync||frame_wait_conditional_sync_live(t,t.frames.back()))&&
       (!s.pattern.static_anchor_sync||frame_wait_static_anchor_sync_live(t,t.frames.back()))&&
       (!(s.pattern.worker_floor()||s.pattern.split_monitor||s.pattern.nested_sync||s.pattern.delegated_sync()||
          s.pattern.instance_period||s.pattern.conditional_sync||s.pattern.static_anchor_sync||s.pattern.async_elapsed||s.pattern.terminal_sync||s.pattern.terminal_self_monitor)||
        frame_wait_floor_uncontended(monitor_ref,t))&&
       speed_period_us()==s.cap_period&&s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us&&
       (s.pattern.rts_repaint_pc<0||frame_wait_rts_live(t.frames.back(),t,s.canvas,true))&&
       (!s.pattern.static_period_required_ms||frame_wait_period_value(t.frames.back(),s.pattern,live_period))&&
       (!(s.pattern.instance_period||s.pattern.terminal_sync||(s.pattern.staged.valid()&&frame_wait_dynamic_period(s.pattern)))||
        (frame_wait_period_value(t.frames.back(),s.pattern,live_period)&&
           live_period==s.observed_period)))return;
    speed_reset_frame_wait(t);
    t.frame_prep.reset();
    t.sleep_paced=false;
}

// A completed preceding request can arrive before this loop reaches wait.
// Spend it only at the certified original monitor call, after its real work.
static int64_t frame_wait_floor_worker_wake(int ref,int64_t requested,JavaThreadContext& t,const Frame* fr) {
    auto& s=t.wait_frame;const int period=speed_period_us();int64_t elapsed=0;TimerFrameTask timer;
    const bool valid=period&&period==s.cap_period&&!r4::state.active&&!VMS_RS(g_paint_depth)&&VMS_EXEC(g_can_suspend)&&
        VMS_EXEC(g_active_stack)==&t.frames&&s.active&&s.requested&&s.worker_painted&&
        ref==s.worker_ref&&frame_wait_worker_live(t,s.canvas)&&frame_wait_worker_request(fr,s,requested,elapsed)&&
        VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref&&!VMS_RS(g_repaint)&&
        t.owned_draws==s.draws+1&&&t==VMS_EXEC(g_speed_budget_owner)&&t.frame_due_us==s.worker_draw_due_us&&
        t.frame_due_us>0&&paint_clock_us()-s.started_us<=120000&&frame_wait_unshared_monitor(ref,t)&&
        frame_wait_floor_uncontended(ref,t)&&
        !t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&!timer_drawing_task(t,timer);
    speed_frame_wait_cancel_request(t);
    if(!valid)return 0;
    s.elapsed_ms=elapsed;auto prep=t.frame_prep;prep.arm(s.canvas,period,s.method,s.pattern.wait_pc);
    const int64_t now=paint_clock_us(),wake=prep.wake_deadline(t.frame_due_us,now,period);
    if(!wrapped_wait_earlier(wake,now,thread_deadline(requested)))return 0;
    t.frame_prep=prep;t.frame_due_us=0;t.sleep_paced=false;s.paced=true;
    if(wait_trace_on)log_line("FLOOR_WORKER_FRAME_WAIT route=prior_paint wait_bci="+std::to_string(s.pattern.wait_pc));
    return speed_owned_frame_deadline(wake,now,requested,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}
static int64_t speed_frame_wait_wake_us(int ref,int64_t requested_ms,JavaThreadContext& t) {
    auto& s=t.wait_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    const Frame* caller=stack&&!stack->empty()?&stack->back():nullptr;
    int64_t elapsed=0;TimerFrameTask task;
    const int period=speed_period_us();
    const bool self_monitor=s.pattern.self_thread_monitor();
    const bool worker=s.pattern.worker_receiver();
    if(s.pattern.delegated_sync()&&s.active&&caller)return delegated_sync_wait_wake(t,*caller,ref,requested_ms);
    if(s.pattern.nested_sync&&s.active&&caller)return nested_sync_wait_wake(t,*caller,ref,requested_ms);
    if(s.pattern.worker_floor()&&s.worker_painted&&s.active)
        return frame_wait_floor_worker_wake(ref,requested_ms,t,caller);
    if(s.pattern.guarded_flush.valid()&&s.active)return guarded_flush_wait_wake(t,caller,ref,requested_ms);
    if(s.pattern.forwarded_flush.valid()&&s.active)return forwarded_flush_wait_wake(t,caller,ref,requested_ms);
    if(s.pattern.async_elapsed&&s.active) {
        if(period==s.cap_period&&!r4::state.active&&!VMS_RS(g_paint_depth)&&VMS_EXEC(g_can_suspend)&&
           caller&&ref==s.canvas&&stack==&t.frames&&s.requested&&VMS_RS(g_repaint)&&
           VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref&&VMS_EXEC(g_repaint_owner_ref)==t.ref&&
           VMS_EXEC(g_repaint_yield_canvas)==s.canvas&&t.owned_draws==s.draws&&
           elapsed_repaint_wait_live(*caller,t)&&elapsed_repaint_wait_values(*caller,s,elapsed)&&
           requested_ms==s.observed_period-elapsed&&frame_wait_unshared_monitor(ref,t)&&frame_wait_floor_uncontended(ref,t)) {
            s.elapsed_ms=elapsed;s.complete=s.awaiting_paint=true;
        } else speed_frame_wait_cancel_request(t);
        return 0;
    }
    if((s.pattern.async_helper.valid()||self_monitor||worker)&&s.active) {
        if(period&&period==s.cap_period&&!r4::state.active&&!VMS_RS(g_paint_depth)&&VMS_EXEC(g_can_suspend)&&
           s.requested&&stack==&t.frames&&ref==frame_wait_monitor_ref(t)&&
           (worker?frame_wait_worker_request(caller,s,requested_ms,elapsed):
             requested_ms==s.pattern.period_ms)&&
           VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref&&VMS_EXEC(g_repaint_owner_ref)==t.ref&&
           VMS_EXEC(g_repaint_yield_canvas)==s.canvas&&VMS_RS(g_repaint)&&t.owned_draws==s.draws&&
           !t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&!timer_drawing_task(t,task)&&
           paint_clock_us()-s.started_us<=120000&&async_helper_wait_live(t,s.canvas)&&
           frame_wait_self_monitor_live(t,s.canvas)&&frame_wait_worker_live(t,s.canvas)&&frame_wait_unshared_monitor(ref,t)&&
           (!(s.pattern.worker_floor()||s.pattern.terminal_self_monitor)||frame_wait_floor_uncontended(ref,t))) {
            if(worker)s.elapsed_ms=elapsed;
            s.complete=s.awaiting_paint=true;
        } else speed_frame_wait_cancel_request(t);
        return 0;
    }
    const bool async=s.pattern.repaint_pc>=0;
    int64_t field_period=0;
    int64_t static_anchor=0;
    const Method* prefix_method=caller&&s.pattern.prefix?caller->method:nullptr;
    const bool prefix_class=prefix_method&&prefix_method->class_id>=0&&
        size_t(prefix_method->class_id)<VMS_CL(g_classes).size();
    const Field* prefix_elapsed=prefix_class?
        pacing_loaded_static_long(VMS_CL(g_classes)[prefix_method->class_id],s.pattern.elapsed.static_field):nullptr;
    const bool prefix_values=!s.pattern.prefix||(prefix_elapsed&&
        prefix_elapsed->owner>=0&&size_t(prefix_elapsed->owner)<VMS_CL(g_classes).size()&&
        VMS_CL(g_classes)[prefix_elapsed->owner].init_state==2&&t.owned_draws==s.draws+1);
    const bool static_values=prefix_values&&
        (!s.pattern.start.static_field||(caller&&frame_wait_value(*caller,s.pattern.start,static_anchor)&&
        static_anchor==s.started_ms&&t.owned_draws==s.draws+1));
    const bool local_period=s.pattern.period_local<0||(caller&&
        size_t(s.pattern.period_local)<caller->locals.size()&&
        !caller->locals[size_t(s.pattern.period_local)].is_long&&
        caller->locals[size_t(s.pattern.period_local)].i==s.pattern.period_ms);
    const bool stable=local_period&&(!frame_wait_dynamic_period(s.pattern)||
        (caller&&frame_wait_period_value(*caller,s.pattern,field_period)&&field_period==s.observed_period));
    const auto* sync_anchor=caller&&s.pattern.sync_prefix?
        pacing_loaded_static_long(VMS_CL(g_classes)[caller->method->class_id],s.pattern.start.static_field):nullptr;
    const bool sync_ready=!s.pattern.sync_prefix||(sync_anchor&&
        VMS_CL(g_classes)[sync_anchor->owner].init_state==2&&VMS_EXEC(g_can_suspend)&&!VMS_RS(g_paint_depth)&&
        !VMS_RS(g_repaint)&&
        !VMS_PLAT(g_host_paused)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
        VMS_EXEC(g_midlet_state)==MidletState::Active);
    bool submission_ready=true;
    if(s.pattern.owned_submission()){
        int64_t anchor=0;
        const bool receipt=caller&&(s.pattern.flush_pc>=0?s.flushed&&
            frame_wait_value(*caller,s.pattern.start,anchor)&&anchor==s.started_ms:
            frame_wait_visible_receipt(t,*caller));
        const bool movement_ready=!s.pattern.movement.valid()||
            (caller&&frame_wait_movement_matches(*caller,t));
        submission_ready=receipt&&movement_ready&&caller&&stack==&t.frames&&caller->method==s.method&&
            t.owned_draws==s.draws+uint64_t(!s.pattern.prior_sync)&&!VMS_RS(g_repaint)&&frame_wait_real_clock()&&
            s.submission_clock_epoch==VMS_EXEC(g_game_clock).real_us&&
            !VMS_PLAT(g_host_paused)&&!VMS_EXEC(g_notify_paused)&&!VMS_EXEC(g_notify_destroyed)&&
            VMS_EXEC(g_midlet_state)==MidletState::Active&&VMS_DIAG(g_p1).draw_canvas==resource_key_of(ref)&&
            frame_wait_unshared_monitor(ref,t);
    }
    const bool wrapped_ready=!s.pattern.wrapped.valid()||(caller&&stack==&t.frames&&
        wrapped_wait_live(*caller,t,ref)&&
        (!s.pattern.wrapped.async()||frame_wait_unshared_monitor(ref,t)));
    const bool async_canvas_ready=!s.pattern.async_canvas.valid()||(caller&&stack==&t.frames&&
        async_canvas_wait_live(*caller,t,ref)&&async_canvas_wait_samples(*caller,s)&&
        frame_wait_unshared_monitor(ref,t));
    const bool rts=s.pattern.rts_repaint_pc>=0;
    const bool owner_ready=(s.pattern.visible_thread_slot<0&&!s.pattern.prior_sync&&!s.pattern.split_monitor&&!s.pattern.terminal_sync)||
        (caller&&frame_wait_owner_live(*caller,t,ref));
    const bool monitor_ready=(!(s.pattern.split_monitor||s.pattern.instance_period||s.pattern.conditional_sync||
        s.pattern.static_anchor_sync||s.pattern.terminal_sync)||frame_wait_floor_uncontended(ref,t))&&
        (!s.pattern.terminal_sync||(caller&&caller->pc==s.pattern.wait_pc+3))&&
        (!s.pattern.conditional_sync||(caller&&frame_wait_conditional_sync_live(t,*caller)));
    const bool static_sync_ready=!s.pattern.static_anchor_sync||(period==16667&&caller&&
        frame_wait_static_anchor_sync_live(t,*caller));
    bool rts_ready=!rts;
    if(rts&&caller&&stack==&t.frames&&frame_wait_rts_live(*caller,t,ref,true)&&
       caller->pc==s.pattern.wait_pc+3){
        const auto& fields=VMS_HEAP(g_heap)[ref].fields;
        const int elapsed_slot=s.pattern.rts_elapsed_slot;
        rts_ready=elapsed_slot>=0&&size_t(elapsed_slot)<fields.size()&&fields[elapsed_slot].is_long;
    }
    const bool eligible=period&&requested_ms>0&&requested_ms<=120&&!r4::state.active&&
        (!s.pattern.instance_period||period==16667)&&
        s.active&&s.complete&&caller&&caller->method==s.method&&caller->op_pc==s.pattern.wait_pc&&stack->size()==s.depth&&
        !caller->locals.empty()&&caller->locals[0].ref==ref&&ref==VMS_RS(g_current)&&ref==VMS_RS(g_shown)&&
        (async?s.requested:((s.pattern.prior_sync?t.owned_draws==s.draws:t.owned_draws>s.draws)&&t.frame_due_us>0&&&t==VMS_EXEC(g_speed_budget_owner)))&&
        stable&&static_values&&sync_ready&&submission_ready&&wrapped_ready&&async_canvas_ready&&owner_ready&&monitor_ready&&rts_ready&&static_sync_ready&&
        s.canvas==VMS_RS(g_current)&&s.cap_period==period&&
        paint_clock_us()-s.started_us<=std::max<int64_t>(120000,int64_t(period)*4)&&
        !t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&!timer_drawing_task(t,task)&&
        VMS_EXEC(g_game_clock).scale<=1.01&&frame_wait_value(*caller,s.pattern.elapsed,elapsed)&&
        elapsed==s.elapsed_ms&&requested_ms==s.pattern.period_ms-elapsed;
    if(async&&eligible) {
        s.stable_samples=std::min(3u,s.stable_samples+1);
        if(s.stable_samples>=2){s.awaiting_paint=true;return 0;}
    }
    const bool staged_painted=s.staged_painted;
    speed_frame_wait_cancel_request(t);
    if(!eligible||async)return 0;
    auto prep=t.frame_prep;
    prep.arm(VMS_RS(g_current),period,caller->method,caller->op_pc);
    const int64_t now=paint_clock_us(),wake=prep.wake_deadline(t.frame_due_us,now,period);
    const bool requires_earlier=s.pattern.staged.valid()||s.pattern.wrapped.valid()||
        s.pattern.visible_thread_slot>=0||s.pattern.split_monitor||s.pattern.terminal_sync;
    if(requires_earlier&&!wrapped_wait_earlier(wake,now,thread_deadline(requested_ms)))return 0;
    t.frame_prep=prep;
    t.frame_due_us=0;t.sleep_paced=!s.pattern.owned_submission();
    s.paced=true;
    s.staged_painted=staged_painted;
    if(s.pattern.terminal_sync&&wait_trace_on)
        log_line("TERMINAL_SYNC_FRAME_WAIT service_bci="+std::to_string(s.pattern.visible_service_pc)+
            " wait_bci="+std::to_string(caller->op_pc)+" requested_ms="+std::to_string(requested_ms));
    if(s.pattern.split_monitor&&wait_trace_on)
        log_line("SPLIT_MONITOR_FRAME_WAIT wait_bci="+std::to_string(caller->op_pc)+
            " requested_ms="+std::to_string(requested_ms)+" cap_us="+std::to_string(period));
    if(s.pattern.prior_sync&&wait_trace_on)log_line("PRIOR_SYNC_FRAME_WAIT wait_bci="+std::to_string(caller->op_pc)+
        " requested_ms="+std::to_string(requested_ms)+" cap_us="+std::to_string(period));
    if(s.pattern.instance_period&&wait_trace_on)
        log_line("INSTANCE_PERIOD_FRAME_WAIT wait_bci="+std::to_string(caller->op_pc)+
            " requested_ms="+std::to_string(requested_ms));
    if(s.pattern.conditional_sync&&wait_trace_on)
        log_line(std::string(s.pattern.staged.valid()?"STAGED_SYNC_FRAME_WAIT":"CONDITIONAL_SYNC_FRAME_WAIT")+
            " service_bci="+std::to_string(s.pattern.visible_service_pc)+
            " wait_bci="+std::to_string(caller->op_pc)+" requested_ms="+std::to_string(requested_ms));
    if(s.pattern.static_anchor_sync&&wait_trace_on)log_line("STATIC_ANCHOR_SYNC_FRAME_WAIT wait_bci="+
        std::to_string(caller->op_pc)+" requested_ms="+std::to_string(requested_ms));
    if(rts&&wait_trace_on)
        log_line("RTS_SYNC_FRAME_WAIT wait_bci="+std::to_string(caller->op_pc)+
            " requested_ms="+std::to_string(requested_ms)+" cap_us="+std::to_string(period));
    if((s.pattern.static_period_cp||s.pattern.period.static_field)&&wait_trace_on)
        log_line("STATIC_PERIOD_FRAME_WAIT wait_bci="+std::to_string(caller->op_pc)+
            " java_period_ms="+std::to_string(s.pattern.period_ms)+" cap_us="+std::to_string(period));
    return speed_owned_frame_deadline(wake,now,requested_ms,VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
}

// A pending MIDP repaint is coalesced globally. Replacing it revokes the old
// request certificate, even when another Canvas or the same thread requested
// the replacement. No wait deadline is changed at this point.
static void speed_frame_wait_repaint(int canvas) {
    const int previous=VMS_EXEC(g_exec_ctx).frame_wait_request_owner;
    if(previous) {
        VMS_EXEC(g_exec_ctx).frame_wait_request_owner=0;
        if(auto* owner=thread_context(previous))owner->wait_frame.cancel();
    }
    auto& t=current_context();auto& s=t.wait_frame;
    const auto* stack=VMS_EXEC(g_active_stack);
    if(arm_async_helper_wait(t,stack,canvas)||arm_self_monitor_wait(t,stack,canvas)||
       arm_worker_wait(t,stack,canvas)||arm_floor_worker_wait(t,stack,canvas)||arm_elapsed_repaint_wait(t,stack,canvas))return;
    const bool rts=s.pattern.rts_repaint_pc>=0;
    const int repaint_pc=rts?s.pattern.rts_repaint_pc:s.pattern.repaint_pc;
    if(!speed_period_us()||r4::state.active||VMS_RS(g_paint_depth)||!VMS_EXEC(g_can_suspend)||
       !s.active||repaint_pc<0||!stack||stack->size()!=s.depth||stack->empty()||
       stack->back().method!=s.method||stack->back().op_pc!=repaint_pc||
       canvas!=s.canvas||canvas!=VMS_RS(g_current)||canvas!=VMS_RS(g_shown)||
       stack->back().locals.empty()||stack->back().locals[0].ref!=canvas||t.timer.queue_wait)return;
    if(rts&&(stack!=&t.frames||s.request==UINT64_MAX||stack->back().pc!=repaint_pc+3||
       !frame_wait_rts_live(stack->back(),t,canvas,true)))return;
    if(s.pattern.wrapped.async()&&(stack!=&t.frames||s.request==UINT64_MAX||
       !wrapped_wait_live(stack->back(),t,canvas)))return;
    if(s.pattern.async_canvas.valid()&&(stack!=&t.frames||s.request==UINT64_MAX||
       !async_canvas_wait_live(stack->back(),t,canvas,true,&s.async_canvas_phase)))return;
    TimerFrameTask task;if(timer_drawing_task(t,task))return;
    ++s.request;s.requested=true;VMS_EXEC(g_exec_ctx).frame_wait_request_owner=t.ref;
}
static uint64_t speed_frame_wait_paint_token(JavaThreadContext* owner,int canvas,bool synchronous=false) {
    if(!owner)return 0;
    const auto& s=owner->wait_frame;
    if(s.pattern.sync_paint()&&s.active&&s.canvas==canvas) {
        if(s.pattern.staged.valid()) {
            const auto* stack=VMS_EXEC(g_active_stack);
            const bool helper=s.pattern.staged.helper!=nullptr;
            if(!synchronous||&current_context()!=owner||stack!=&owner->frames||!s.depth||
               stack->size()!=s.depth+size_t(helper))return 0;
            const auto& runner=(*stack)[s.depth-1];const auto& service=stack->back();
            if(!frame_wait_owner_live(runner,*owner,canvas)||runner.op_pc!=s.pattern.staged.paint_call||
               runner.pc!=runner.op_pc+3||service.method!=(helper?s.pattern.staged.helper:s.method)||
               service.op_pc!=s.pattern.visible_service_pc||service.pc!=service.op_pc+3||
               service.locals.empty()||service.locals[0].ref!=canvas)return 0;
        }
        if(s.pattern.rts_repaint_pc>=0){
            const auto* stack=VMS_EXEC(g_active_stack);
            if(!synchronous||!s.requested||VMS_EXEC(g_exec_ctx).frame_wait_request_owner!=owner->ref||
               stack!=&owner->frames||stack->size()!=s.depth||stack->empty()||&current_context()!=owner||
               stack->back().op_pc!=s.pattern.visible_service_pc||stack->back().pc!=s.pattern.visible_service_pc+3||
               !frame_wait_rts_live(stack->back(),*owner,canvas,true))return 0;
        }
        if(s.pattern.wrapped.valid()) {
            const auto* stack=VMS_EXEC(g_active_stack);
            if(stack!=&owner->frames||stack->size()!=s.depth+1||s.depth==0||&current_context()!=owner||
               VMS_EXEC(g_repaint_yield_canvas)!=canvas||VMS_EXEC(g_repaint_owner_ref)!=owner->ref)return 0;
            const auto& helper=stack->back();
            const auto& runner=(*stack)[s.depth-1];
            if(helper.method!=s.pattern.wrapped.paint_helper||helper.op_pc!=s.pattern.visible_service_pc||
               helper.locals.empty()||helper.locals[0].ref!=canvas||runner.op_pc!=36||
               !wrapped_wait_live(runner,*owner,canvas))return 0;
        }
        return s.request;
    }
    return VMS_EXEC(g_exec_ctx).frame_wait_request_owner==owner->ref&&s.requested&&s.awaiting_paint&&s.canvas==canvas?s.request:0;
}
static void speed_frame_wait_painted(JavaThreadContext* owner,int canvas,uint64_t request,bool independent=true) {
    if(!owner||!request)return;
    auto& t=*owner;auto& s=t.wait_frame;
    const bool wrapped=s.pattern.wrapped.valid();
    const bool helper=s.pattern.async_helper.valid();
    const bool self_monitor=s.pattern.self_thread_monitor();
    const bool worker=s.pattern.worker_receiver();
    const bool guarded_async=wrapped||s.pattern.async_canvas.valid()||helper||self_monitor||worker||s.pattern.async_elapsed;
    const int monitor_ref=frame_wait_monitor_ref(t);
    if(!s.active||s.request!=request||s.canvas!=canvas)return;
    if(s.pattern.worker_floor()&&t.state==ThreadState::Runnable) {
        TimerFrameTask timer;
        if(independent&&speed_period_us()==s.cap_period&&!r4::state.active&&!VMS_RS(g_repaint)&&
           VMS_EXEC(g_exec_ctx).frame_wait_request_owner==t.ref&&frame_wait_worker_live(t,canvas,false)&&
           t.owned_draws==s.draws+1&&t.frame_due_us>0&&&t==VMS_EXEC(g_speed_budget_owner)&&
           paint_clock_us()-s.started_us<=120000&&!t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&
           !timer_drawing_task(t,timer)) {
            s.worker_painted=true;s.worker_draw_due_us=t.frame_due_us;s.awaiting_paint=false;
        } else speed_frame_wait_cancel_request(t);
        return;
    }
    if(s.pattern.sync_paint()) {
        // The receipt is consumed only at the original Java wait.
        if(s.pattern.staged.valid()&&independent&&!VMS_RS(g_repaint)&&t.owned_draws==s.draws+1&&
           &t==VMS_EXEC(g_speed_budget_owner)&&t.frame_due_us>0)s.staged_painted=true;
        if(s.pattern.rts_repaint_pc>=0&&independent&&!VMS_RS(g_repaint)&&t.owned_draws==s.draws+1&&
           VMS_EXEC(g_speed_budget_owner)==&t&&t.frame_due_us>0&&VMS_EXEC(g_active_stack)==&t.frames&&
           t.frames.size()==s.depth&&!t.frames.empty()&&t.frames.back().op_pc==s.pattern.visible_service_pc&&
           frame_wait_rts_live(t.frames.back(),t,canvas,true))s.rts_painted=true;
        if(wrapped&&independent&&t.owned_draws==s.draws+1&&s.depth&&t.frames.size()==s.depth+1&&
           !VMS_RS(g_repaint)&&wrapped_wait_live(t.frames[s.depth-1],t,canvas))s.wrapped_painted=true;
        return;
    }
    if(guarded_async&&VMS_EXEC(g_exec_ctx).frame_wait_request_owner!=t.ref)return;
    const int period=speed_period_us();const int64_t now=paint_clock_us();
    TimerFrameTask task;int64_t field_period=0;
    const bool valid=period&&period==s.cap_period&&!r4::state.active&&s.active&&s.complete&&s.requested&&
        s.awaiting_paint&&s.request==request&&s.canvas==canvas&&canvas==VMS_RS(g_current)&&canvas==VMS_RS(g_shown)&&
        t.state==ThreadState::Waiting&&t.monitor==monitor_ref&&t.reacquire&&t.wake>monotonic_ms()&&!t.wake_us&&
        t.frames.size()==s.depth&&!t.frames.empty()&&t.frames.back().method==s.method&&t.frames.back().op_pc==s.pattern.wait_pc&&
        frame_wait_period_value(t.frames.back(),s.pattern,field_period)&&field_period==s.observed_period&&
        t.owned_draws==s.draws+1&&t.frame_due_us>0&&&t==VMS_EXEC(g_speed_budget_owner)&&
        now-s.started_us<=std::max<int64_t>(120000,int64_t(period)*4)&&
        !t.auto_fps.verified_gate_seen&&!t.timer.queue_wait&&!timer_drawing_task(t,task)&&VMS_EXEC(g_game_clock).scale<=1.01;
    bool original_wait=valid;
    if(guarded_async&&valid) {
        const auto& monitors=VMS_EXEC(g_monitors);
        const auto monitor=monitors.find(monitor_ref);
        original_wait=independent&&!VMS_RS(g_repaint)&&wrapped_wait_live(t.frames.back(),t,canvas)&&
            async_canvas_wait_live(t.frames.back(),t,canvas)&&async_canvas_wait_samples(t.frames.back(),s)&&
            async_helper_wait_live(t,canvas)&&frame_wait_self_monitor_live(t,canvas)&&frame_wait_worker_live(t,canvas)&&
            (!s.pattern.async_elapsed||(elapsed_repaint_wait_live(t.frames.back(),t)&&
                 frame_wait_floor_uncontended(monitor_ref,t)))&&
            (!(s.pattern.worker_floor()||s.pattern.terminal_self_monitor)||frame_wait_floor_uncontended(monitor_ref,t))&&
            t.restore_depth==1&&monitor!=monitors.end()&&!monitor->second.owner&&monitor->second.depth==0&&
            monitor->second.waiters.size()==1&&monitor->second.waiters.front()==&t;
    }
    speed_frame_wait_cancel_request(t);
    if(!original_wait)return;
    if(guarded_async) {
        auto prep=t.frame_prep;
        prep.arm(canvas,period,s.method,s.pattern.wait_pc);
        const int64_t wake=prep.wake_deadline(t.frame_due_us,now,period);
        const int64_t original=t.wake;
        if(!wrapped_wait_earlier(wake,now,original))return;
        t.frame_prep=prep;
        t.frame_due_us=0;
        t.sleep_paced=false;
        t.wake_us=speed_owned_frame_deadline(wake,now,s.pattern.period_ms-s.elapsed_ms,
            VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
        t.wake=thread_deadline(std::max<int64_t>(1,(t.wake_us-now+999)/1000));
        s.original_wake=original;
        s.paced=true;
        if(wait_trace_on)log_line(std::string(wrapped?"WRAPPED_FRAME_WAIT":
            helper?"ASYNC_HELPER_FRAME_WAIT":worker?"ASYNC_WORKER_FRAME_WAIT":s.pattern.async_elapsed?"ELAPSED_REPAINT_WAIT":self_monitor?"SELF_MONITOR_FRAME_WAIT":"ASYNC_CANVAS_FRAME_WAIT")+
            " route=async_paint bci="+std::to_string(s.pattern.wait_pc)+
            " thread="+std::to_string(t.ref)+" cap_us="+std::to_string(period)+
            " original_deadline_ms="+std::to_string(original)+" paced_deadline_us="+std::to_string(t.wake_us));
        return;
    }
    const int64_t due=t.frame_due_us;t.frame_due_us=0;t.sleep_paced=true;
    t.frame_prep.arm(canvas,period,s.method,s.pattern.wait_pc);
    const int64_t wake=t.frame_prep.wake_deadline(due,now,period);
    t.wake_us=speed_owned_frame_deadline(wake,now,s.pattern.period_ms-s.elapsed_ms,
        VMS_EXEC(g_speed_cut_us),VMS_EXEC(g_speed_add_us));
    t.wake=thread_deadline(std::max<int64_t>(1,(t.wake_us-now+999)/1000));
    s.paced=true;
}

// Failed paint revokes only the certificate captured for that callback. A
// reentrant mode/Canvas change may already have replaced it with a newer one.
// Cancellation must not alter the Java wait, its monitor or its deadline.
static void speed_frame_wait_paint_failed(JavaThreadContext* owner,int canvas,uint64_t request) {
    if(!owner||!request)return;
    const auto& s=owner->wait_frame;
    if(s.pattern.sync_paint()) {
        if(s.active&&s.request==request&&s.canvas==canvas)speed_frame_wait_cancel_request(*owner);
        return;
    }
    if(VMS_EXEC(g_exec_ctx).frame_wait_request_owner==owner->ref&&s.requested&&
       s.request==request&&s.canvas==canvas)
        speed_frame_wait_cancel_request(*owner);
}
