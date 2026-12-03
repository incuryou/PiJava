#include "native_gesture.h"
#include <cmath>

static int jvm_op_length(const std::vector<uint8_t>&,size_t);
static void native_gesture_invalidate_compiled(Method*);
static void native_gesture_restore_compiled();
static void native_gesture_refresh_compiled();
static bool native_gesture_compiled_ready();
static void native_gesture_prepare_compiled();

namespace native_gesture {
struct MethodSites {
    std::vector<Site> sites;
    std::vector<uint16_t> distance;
};
struct Runtime {
    Binding binding;
    std::unordered_map<const Method*,MethodSites> methods;
    uint64_t epoch=1;
    int certified=-1,canvas=0,key=-1,physical_code=0,event_code=0;
    bool guarded=false;
    bool active=false,callback=false,qualified=false,age_valid=false,timestamp=false,releasing=false;
    bool has_double=false,direction_event=false;
    const Method* pressed=nullptr;
    Windows windows;
    int64_t physical_time=0;
    uint64_t edge=0;
};
static Runtime state;

static void stop(){
    if(state.guarded){state.guarded=false;native_gesture_restore_compiled();}
    state.active=state.callback=state.qualified=state.age_valid=state.releasing=state.direction_event=false;
    state.windows={};state.key=-1;state.canvas=0;++state.edge;
}
static void idle(){
    // The fast path no longer needs a guard, but an expired/consumed first press
    // remains known on this Canvas until a lifecycle or eligibility change.
    const auto prior=state.windows;const int canvas=state.canvas;
    stop();
    if(prior.window_known){
        state.canvas=canvas;state.windows.window_known=true;state.windows.armed_at=prior.armed_at;
    }
}
static std::vector<int> field_slots(const Class& c,int canvas_class){
    std::vector<int> slots(c.cp.size(),-1);
    for(size_t i=1;i<c.cp.size();++i){
        if(c.cp[i].tag!=9)continue;
        std::string owner,name,desc;
        if(!pacing_resolve_member(c,int(i),owner,name,desc))continue;
        const auto it=VMS_CL(g_class_index).find(owner);
        if(it==VMS_CL(g_class_index).end())continue;
        const Field* f=find_field(it->second,name,desc);
        if(f && !f->is_static && f->owner==canvas_class)slots[i]=f->slot;
    }
    return slots;
}
static bool decode(const Method& m,const std::vector<int>& fields,Code& out,bool timestamp_ops=false){
    out.clear();
    const auto& c=m.code;
    for(size_t pc=0;pc<c.size();){
        const int length=jvm_op_length(c,pc);
        if(length<=0 || size_t(length)>c.size()-pc)return false;
        Op op;op.pc=int(pc);op.op=c[pc];
        if(op.op>=2 && op.op<=8)op.constant=op.op-3;
        else if(op.op==16)op.constant=int8_t(c[pc+1]);
        else if(op.op==17)op.constant=int16_t(ru16(&c[pc+1]));
        else if(op.op==20 && timestamp_ops){
            const int cp=ru16(&c[pc+1]);const auto& pool=VMS_CL(g_classes)[m.class_id].cp;
            if(cp<=0 || size_t(cp)>=pool.size())return false;
            if(pool[cp].tag==5 && pool[cp].l>0 && pool[cp].l<=INT32_MAX)op.constant=int(pool[cp].l);
        }
        else if((op.op>=153 && op.op<=167) || op.op==198 || op.op==199)
            op.target=int(pc)+int16_t(ru16(&c[pc+1]));
        else if(op.op>=178 && op.op<=185){
            op.cp=ru16(&c[pc+1]);
            if(size_t(op.cp)>=fields.size())return false;
            op.field=fields[size_t(op.cp)];
            if(timestamp_ops && (op.op==182 || op.op==183 || op.op==184)){
                const auto& cl=VMS_CL(g_classes)[m.class_id];
                std::string owner,name,desc;
                if(!pacing_resolve_member(cl,op.cp,owner,name,desc))return false;
                op.clock=op.op==184 && owner=="java/lang/System" && name=="currentTimeMillis" && desc=="()J";
                if(op.op!=184 && owner==cl.name && desc=="(I)V")
                    for(size_t k=0;k<cl.methods.size();++k){
                        const auto& action=cl.methods[k];
                        if(action.name==name && action.desc==desc && (action.flags&(0x0002|0x0010) || cl.flags&0x0010) &&
                           !(action.flags&(0x0008|0x0100|0x0400)) && &action!=&m)op.action=int(k);
                    }
            }
        }
        out.push_back(op);pc+=size_t(length);
    }
    return true;
}
// Some older compilers spill a duplicate of this into an argument local before
// a straight-line initializer. Prove the alias dominates the store, including
// rejecting side entrances and exception handlers; another instance is not this.
static bool initializes_this(const Method& m,const Code& ops,size_t store,int cls){
    if(m.class_id!=cls || m.name!="<init>" || store<2)return false;
    const size_t load=store-2;
    size_t source=load;
    if(ops[load].op!=42){
        if(ops[load].op<43 || ops[load].op>45)return false;
        const int save=ops[load].op+33;
        size_t at=load;
        while(at>0){
            --at;
            const int op=ops[at].op;
            if(op==save)break;
            if((op>=54 && op<=86) || op==132 || op==196 || (op>=153 && op<=177) || op>=198)return false;
        }
        if(ops[at].op!=save || !at)return false;
        source=ops[at-1].op==89 && at>=2?at-2:at-1;
        if(ops[source].op!=42)return false;
    }
    const auto inside=[&](int64_t pc){return pc>ops[source].pc && pc<=ops[store].pc;};
    for(const auto& handler:m.handlers)if(inside(handler.pc))return false;
    for(size_t i=0;i<ops.size();++i){
        const auto& item=ops[i];
        if(item.op==168 || item.op==169 || item.op==201 ||
           (item.op==196 && m.code[item.pc+1]==169))return false;
        if(inside(item.target))return false;
        auto enters=[&](size_t offset){return inside(int64_t(item.pc)+int32_t(ru32(&m.code[offset])));};
        if(item.op==200 && enters(size_t(item.pc)+1))return false;
        if(item.op==170 || item.op==171){
            const size_t q=(size_t(item.pc)+4)&~size_t(3);
            if(enters(q))return false;
            const size_t end=i+1<ops.size()?size_t(ops[i+1].pc):m.code.size();
            for(size_t off=q+12;off<end;off+=item.op==170?4:8)if(enters(off))return false;
        }
    }
    return true;
}
// The exact op budget is a lower bound on the number of Java instructions to
// the next protected site across all control-flow paths. A compiled block
// cannot step past that point, even if it takes a branch or enters mid-region.
static bool distances(const Method& m,const Code& ops,MethodSites& sites){
    using Edges=std::vector<std::vector<int>>;
    Edges predecessors(m.code.size());
    std::vector<bool> start(m.code.size());
    for(auto& op:ops)start[op.pc]=true;
    auto link=[&](int from,int64_t to){
        if(to<0 || size_t(to)>=start.size() || !start[size_t(to)])return false;
        predecessors[size_t(to)].push_back(from);return true;
    };
    for(size_t i=0;i<ops.size();++i){
        const auto& n=ops[i];
        if(n.op==168 || n.op==169 || n.op==201 || (n.op==196 && m.code[n.pc+1]==169))return false;
        if((n.op>=172 && n.op<=177) || n.op==191)continue;
        if(n.op==170 || n.op==171){
            size_t q=(size_t(n.pc)+4)&~size_t(3);
            auto jump=[&](size_t at){return link(n.pc,int64_t(n.pc)+int32_t(ru32(&m.code[at])));};
            if(!jump(q))return false;
            const size_t end=i+1<ops.size()?size_t(ops[i+1].pc):m.code.size();
            for(size_t at=q+12;at<end;at+=n.op==170?4:8)if(!jump(at))return false;
            continue;
        }
        if(n.op==200){if(!link(n.pc,int64_t(n.pc)+int32_t(ru32(&m.code[n.pc+1]))))return false;continue;}
        if((n.op>=153 && n.op<=167) || n.op==198 || n.op==199){
            if(!link(n.pc,n.pc+int16_t(ru16(&m.code[n.pc+1]))))return false;
            if(n.op==167)continue;
        }
        if(i+1>=ops.size() || !link(n.pc,ops[i+1].pc))return false;
    }
    auto fill=[&](std::vector<uint16_t>& out){
        std::vector<int> queue;
        out.assign(m.code.size(),UINT16_MAX);
        auto add=[&](int pc){if(out[pc]){out[pc]=0;queue.push_back(pc);}};
        for(const auto& s:sites.sites){
            add(s.pc);
            if(s.compare>=0)add(s.compare);
        }
        for(size_t i=0;i<queue.size();++i){
            const int pc=queue[i];
            if(out[pc]>=UINT16_MAX-1)continue;
            for(int pred:predecessors[pc])if(out[pred]==UINT16_MAX){
                out[pred]=uint16_t(out[pc]+1);queue.push_back(pred);
            }
        }
    };
    fill(sites.distance);
    return true;
}
static bool timestamp_plan(int cls,Method* press,Method* release,const Code& p,const Code& r){
    TimestampBinding b;
    if(!timestamp_callbacks(p,r,b))return false;
    const auto& cl=VMS_CL(g_classes)[cls];
    auto private_type=[&](int slot,const char* type){
        for(const auto& f:cl.fields)
            if(!f.is_static && (f.flags&0x0002) && f.slot==slot && f.desc==type)return true;
        return false;
    };
    if(!private_type(b.key,"I") || !private_type(b.held,"Z") || !private_type(b.stamp,"J"))return false;
    const auto slots=field_slots(cl,cls);
    // Timing comparisons that merely count or log two outcomes are ambiguous.
    // Require each action to choose a distinct visible state and repaint this
    // Canvas. The paint method must draw an actual primitive for each state.
    Method* paint=find_method(cls,"paint","(Ljavax/microedition/lcdui/Graphics;)V",true);
    Method* repaint=find_method(cls,"repaint","()V",true);
    if(!paint || paint->class_id!=cls || !repaint || !repaint->native ||
       VMS_CL(g_classes)[repaint->class_id].name!="javax/microedition/lcdui/Canvas")return false;
    Code drawing;
    if(!decode(*paint,slots,drawing))return false;
    std::set<int> labels;
    int selection=-1;
    std::vector<int> actions;
    if(b.double_read>=0)actions.push_back(p[22].action);
    if(b.hold_read>=0){actions.push_back(r[17].action);actions.push_back(r[21].action);}
    for(const int id:actions){
        const auto& action=cl.methods[size_t(id)];Code ops;
        if(!decode(action,slots,ops) || ops.size()!=6 || !pattern(ops,0,{42,-1,181,42,182,177}) ||
           !action.handlers.empty() || ops[1].constant<0 || ops[2].field<0)return false;
        const int label=ops[1].constant,slot=ops[2].field;
        if(!labels.insert(label).second || (selection>=0 && selection!=slot) || slot==b.key ||
           !private_type(slot,"I"))return false;
        selection=slot;
        std::string owner,name,desc;
        if(!pacing_resolve_member(cl,ops[4].cp,owner,name,desc) ||
           (owner!=cl.name && owner!="javax/microedition/lcdui/Canvas") || name!="repaint" || desc!="()V")return false;
        bool draws=false;
        for(size_t i=0;i<drawing.size();++i){
            if(!pattern(drawing,i,{42,180,-1,160,43}) ||
               drawing[i+1].field!=slot || drawing[i+2].constant!=label)continue;
            // Keep the actual Graphics argument on the stack. Coordinates may
            // use constants, locals, or arithmetic on this Canvas's int fields.
            int args=0;
            for(size_t j=i+5;j<drawing.size() && drawing[j].pc<drawing[i+3].target;++j){
                const auto& n=drawing[j];
                if((n.op>=2 && n.op<=8) || n.op==16 || n.op==17 || n.op==21 || (n.op>=26 && n.op<=29)){++args;continue;}
                if(pattern(drawing,j,{42,180}) && drawing[j+1].field>=0){
                    ++args;++j;continue;
                }
                if((n.op==96 || n.op==100 || n.op==104) && args>=2){--args;continue;}
                if(n.op==182 && args==4 && n.pc+3==drawing[i+3].target &&
                   pacing_resolve_member(cl,n.cp,owner,name,desc) && owner=="javax/microedition/lcdui/Graphics" &&
                   desc=="(IIII)V" && (name=="fillRect" || name=="drawRect" || name=="drawLine"))draws=true;
                break;
            }
        }
        if(!draws)return false;
    }
    // Refuse even malformed outside writers. A private declaration by itself is
    // insufficient evidence on a VM that can run older, unverified class files.
    for(const auto& owner:VMS_CL(g_classes)){
        const auto refs=field_slots(owner,cls);
        if(std::none_of(refs.begin(),refs.end(),[&](int n){return n==b.key || n==b.stamp || n==b.held;}))continue;
        for(const auto& m:owner.methods){
            if(&m==press || &m==release)continue;
            Code ops;if(!decode(m,refs,ops))return false;
            for(size_t i=0;i<ops.size();++i){
                const auto& op=ops[i];
                if(op.op!=181 || (op.field!=b.key && op.field!=b.held && op.field!=b.stamp))continue;
                if(!i || (ops[i-1].op!=3 && ops[i-1].op!=9) || !initializes_this(m,ops,i,cls))return false;
            }
        }
    }
    decltype(state.methods) plan;
    auto& ps=plan[press];
    if(b.double_read>=0)ps.sites.push_back({b.double_read,Role::TimeDouble,b.double_cmp});
    ps.sites.push_back({b.stamp_pc,Role::Stamp});
    auto& rs=plan[release];
    if(b.hold_read>=0)rs.sites.push_back({b.hold_read,Role::TimeHold,b.hold_cmp});
    rs.sites.push_back({b.release_pc,Role::ReleaseStamp});
    if(!distances(*press,p,ps) || !distances(*release,r,rs))return false;
    state.timestamp=true;state.has_double=b.double_read>=0;
    state.binding={};state.binding.key=b.key;state.binding.released=b.held;
    state.methods=std::move(plan);state.pressed=press;
    for(auto* m:{press,release})m->native_gesture_epoch=state.epoch;
    return true;
}
static bool certify(int cls){
    state.certified=cls;state.methods.clear();state.pressed=nullptr;state.timestamp=state.has_double=false;
    auto& canvas=VMS_CL(g_classes)[cls];
    Method* press=find_method(cls,"keyPressed","(I)V",true);
    Method* release=find_method(cls,"keyReleased","(I)V",true);
    if(!press || !release || press->class_id!=cls || release->class_id!=cls ||
       !press->handlers.empty() || !release->handlers.empty())return false;
    if(press->code.size()<8 || release->code.size()<8 || press->code[0]!=42 || press->code[1]!=180 ||
       release->code[0]!=42 || release->code[1]!=180)return false;
    auto slots=field_slots(canvas,cls);
    Code p,r;
    Binding b;
    if(!decode(*press,slots,p,true) || !decode(*release,slots,r,true))return false;
    if(!callbacks(p,r,b))return timestamp_plan(cls,press,release,p,r);
    auto type=[&](int slot){for(const auto& f:canvas.fields)if(!f.is_static && f.slot==slot)return f.desc;return std::string{};};
    if(type(b.window)!="B" || type(b.key)!="B" || type(b.age)!="I" || type(b.released)!="Z")return false;
    std::string owner,name,desc;
    if(!pacing_resolve_member(canvas,b.mapper,owner,name,desc) || owner!=canvas.name || desc!="(I)B")return false;
    decltype(state.methods) plan;
    int ntick=0,nage=0,nshort=0,nonce=0;
    bool consumed_marker=false;

    for(const auto& c:VMS_CL(g_classes)){
        slots=field_slots(c,cls);
        if(std::find(slots.begin(),slots.end(),b.window)==slots.end() &&
           std::find(slots.begin(),slots.end(),b.age)==slots.end())continue;
        for(const auto& m:c.methods){
            Code ops;
            if(!decode(m,slots,ops))return false;
            std::map<int,Role> sites;
            bool consumes=false,selects=false;
            for(size_t i=0;i<ops.size();++i){
                const auto& op=ops[i];
                if(pattern(ops,i,{180,-1,160}) && op.field==b.window && ops[i+1].constant==b.count+1){
                    for(size_t j=i+3;j+1<ops.size() && ops[j+1].pc<ops[i+2].target;++j)
                        if(ops[j].constant==0 && ops[j+1].op==181 && ops[j+1].field==b.window)consumes=true;
                }
                if(decay(ops,i,b)){
                    ++ntick;sites[ops[i+16].pc]=Role::Decay;
                }
                if(increment(ops,i,b)){++nage;sites[ops[i+6].pc]=Role::AgeTick;}
                if(short_or_long(ops,i,b)){++nshort;selects=true;sites[op.pc]=Role::ShortOrLong;}
                if(long_once(ops,i,b)){++nonce;sites[op.pc]=Role::LongOnce;}
                if(&m==press && op.pc==b.press_gate)sites[op.pc]=Role::WindowGate;
                if(op.op!=181 || (op.field!=b.window && op.field!=b.age))continue;
                if(&m==press && op.pc==b.arm)sites[op.pc]=Role::Arm;
                else if(&m==press && op.pc==b.marker)sites[op.pc]=Role::Marker;
                else if(&m==press && op.pc==b.reset_age)sites[op.pc]=Role::AgeReset;
                else if(!sites.count(op.pc)){
                    if(i && ops[i-1].constant==0 && initializes_this(m,ops,i,cls))continue;
                    // Even zero-to-zero invalidates the shadow. Do not admit short
                    // external setters that could already have an inline-cache body.
                    if(op.field!=b.window || !i || ops[i-1].constant!=0 || m.code.size()<=256)return false;
                    sites[op.pc]=Role::Cancel;
                }
            }
            consumed_marker|=consumes && selects;
            if(!sites.empty()){
                if(!m.handlers.empty())return false;
                auto& out=plan[&m];
                for(size_t i=0;i<ops.size();++i){
                    const auto hit=sites.find(ops[i].pc);
                    if(hit==sites.end() || hit->second==Role::Decay || hit->second==Role::AgeTick)continue;
                    const auto role=hit->second;
                    const int compare=role==Role::WindowGate?ops[i+1].pc:
                        (role==Role::ShortOrLong || role==Role::LongOnce)?ops[i+2].pc:-1;
                    out.sites.push_back({hit->first,role,compare});
                }
                if(out.sites.empty()){plan.erase(&m);continue;}
                if(!distances(m,ops,out))return false;
            }
        }
    }
    if(ntick!=1 || nage!=1 || nshort!=1 || nonce!=1 || !consumed_marker)return false;
    state.has_double=true;state.binding=b;state.pressed=press;state.methods=std::move(plan);
    for(const auto& item:state.methods){
        auto* method=const_cast<Method*>(item.first);
        method->native_gesture_epoch=state.epoch;
    }
    return true;
}
static bool guard(){
    if(!native_gesture_compiled_ready()){stop();return false;}
    if(!state.guarded){
        state.guarded=true;
        for(const auto& item:state.methods)native_gesture_invalidate_compiled(const_cast<Method*>(item.first));
    }
    native_gesture_refresh_compiled();
    return true;
}
static const Site* site(const Method* m,int pc){
    const auto it=state.methods.find(m);
    if(it==state.methods.end())return nullptr;
    const auto& list=it->second.sites;
    auto match=std::lower_bound(list.begin(),list.end(),pc,[](const Site& s,int n){return s.pc<n;});
    return match!=list.end() && match->pc==pc?&*match:nullptr;
}
static bool live(int64_t now){
    const double scale=input_native_speed(now);
    if(state.canvas!=VMS_RS(g_current) || !input_timing_canvas() ||
       !std::isfinite(scale) || scale<1.35){stop();return false;}
    return true;
}
static int field(int slot){return VMS_HEAP(g_heap)[state.canvas].fields[size_t(slot)].i;}
}

static bool native_gesture_marked(const Method* m){
    return m && m->native_gesture_epoch==native_gesture::state.epoch;
}
static bool native_gesture_active(){return native_gesture::state.active;}
static bool native_gesture_method_guard(const Method* m){
    return native_gesture_active() && native_gesture_marked(m) && native_gesture_compiled_ready();
}
static int native_gesture_budget(const Method* m,int pc){
    const auto& d=native_gesture::state.methods.at(m).distance;
    return pc>=0 && size_t(pc)<d.size()?d[size_t(pc)]:0;
}
static void native_gesture_reset(){
    auto& s=native_gesture::state;
    native_gesture::stop();s.methods.clear();s.pressed=nullptr;s.certified=-1;++s.epoch;
}
static void native_gesture_poll(){
    using namespace native_gesture;
    if(state.active && !native_gesture_compiled_ready())stop();
    if(!state.active){
        const int ref=VMS_RS(g_current);
        if(ref<=0 || ref!=VMS_RS(g_shown) || size_t(ref)>=VMS_HEAP(g_heap).size())return;
        const int cls=VMS_HEAP(g_heap)[ref].cls;
        if(cls<0)return;
        if(state.certified==cls){
            if(state.pressed && !native_gesture_compiled_ready() &&
               input_native_speed(paint_clock_us())>=1.35 && input_timing_canvas())native_gesture_prepare_compiled();
            return;
        }
        if(!(input_native_speed(paint_clock_us())>=1.35) || !input_timing_canvas())return;
        native_gesture_reset();
        const bool accepted=certify(cls);
        if(accepted && !native_gesture_compiled_ready())native_gesture_prepare_compiled();
        auto& canvas=VMS_CL(g_classes)[cls];
        const uint8_t outcome=accepted?(state.timestamp?4:2):1;
        if(!(canvas.native_gesture_reported&outcome)){
            canvas.native_gesture_reported|=outcome;
            const char* profile=!accepted?"passthrough":state.timestamp?"timestamp":"frame_counter";
            log_line(std::string("INPUTWINDOW profile=")+profile+" double_ms=250 hold_ms=350 canvas="+canvas.name);
        }
        return;
    }
    const auto now=paint_clock_us();
    if(!live(now) || state.callback)return;
    native_gesture_refresh_compiled();
    if(state.age_valid && field(state.binding.key)!=state.key)state.age_valid=false;
    if(!state.age_valid && !state.windows.window_live(now))idle();
}
struct NativeGestureKeyEvent {
    uint64_t edge=0;
    int64_t alias_release=-1;
    NativeGestureKeyEvent(int canvas,int code,bool release,int64_t observed_edge_us=0){
        using namespace native_gesture;
        auto& s=state;
        const int64_t now=paint_clock_us();
        const int64_t edge_time=observed_edge_us>0 && observed_edge_us<=now?observed_edge_us:now;
        if(canvas<=0 || canvas!=VMS_RS(g_current) || canvas!=VMS_RS(g_shown) ||
           size_t(canvas)>=VMS_HEAP(g_heap).size() || !(input_native_speed(now)>=1.35) || !input_timing_canvas() ||
           !native_gesture_compiled_ready()){
            stop();return;
        }
        if(s.canvas && canvas!=s.canvas)stop();
        if(release){
            if(s.active && s.canvas==canvas && code==s.physical_code){
                s.windows.end_hold(edge_time);
                if(s.timestamp){edge=++s.edge;s.releasing=true;s.callback=true;s.physical_time=edge_time;}
            }else if(!s.timestamp && s.active && s.age_valid && !field(s.binding.released)){
                // Two phone codes can map to the same game key. Accept this
                // release only if the original callback sets its release flag.
                edge=s.edge;alias_release=edge_time;
            }
            return;
        }
        s.callback=false;s.qualified=false;s.releasing=false;
        const int action=game_key_action(code);
        s.direction_event=action==1 || action==2 || action==5 || action==6;
        if(s.direction_event && !s.has_double){
            stop();return;
        }
        const int cls=VMS_HEAP(g_heap)[canvas].cls;
        // Certificate discovery is host maintenance. Never delay a physical
        // callback to scan classes; the first edge on a new screen can be raw.
        if(s.certified!=cls || !s.pressed){stop();return;}
        if(s.direction_event)s.age_valid=false;
        edge=++s.edge;
        s.active=true;s.callback=true;s.canvas=canvas;s.event_code=code;s.physical_time=edge_time;
        // A direction need not be eligible in the game. Retain its ordinary
        // movement path unless Java actually reaches a double-press decision.
        if(!s.direction_event)guard();
    }
    ~NativeGestureKeyEvent(){
        auto& s=native_gesture::state;
        if(alias_release>=0){
            if(edge==s.edge && s.active && s.canvas==VMS_RS(g_current) &&
               native_gesture::field(s.binding.released))s.windows.end_hold(alias_release);
            return;
        }
        if(edge && edge==s.edge){
            s.callback=false;s.qualified=false;s.releasing=false;
            if(!s.guarded && !s.age_valid && s.windows.armed_at<0)native_gesture::idle();
            // Other edges from this physical sample may still await dispatch.
            // Expire the receipt on the host poll after the batch has finished.
        }
    }
};

// Keep the stack's actual Java value until the immediate comparison executes.
static void native_gesture_read(Frame& fr,int ref){
    using namespace native_gesture;
    auto& s=state;fr.native_gesture_branch=-1;
    if(ref!=s.canvas)return;
    const auto* hit=site(fr.method,fr.op_pc);
    if(!hit || hit->compare<0)return;
    fr.native_gesture_branch=hit->compare;fr.native_gesture_role=uint8_t(hit->role);
    fr.native_gesture_edge=s.edge;
}
static int native_gesture_compare(Frame& fr,int value,int threshold,bool physical_callback=false){
    using namespace native_gesture;
    if(fr.native_gesture_branch!=fr.op_pc)return value;
    fr.native_gesture_branch=-1;
    auto& s=state;
    const int64_t now=paint_clock_us();
    if(!s.active || fr.native_gesture_edge!=s.edge || !live(now))return value;
    if(!native_gesture_compiled_ready()){stop();return value;}
    const auto role=Role(fr.native_gesture_role);
    if(role==Role::TimeDouble || role==Role::TimeHold){
        if(!physical_callback || !s.callback)return value;
        if(role==Role::TimeDouble && !s.releasing && s.windows.window_known)
            return s.windows.window_live(s.physical_time)?-1:1;
        if(role==Role::TimeHold && s.releasing && s.age_valid)return s.windows.long_hold(s.physical_time)?1:-1;
        return value;
    }
    if(role==Role::WindowGate && physical_callback && s.callback && fr.method==s.pressed){
        if(!guard())return value;
        s.qualified=true;s.key=field(s.binding.key);
        return s.windows.window_known?int(s.windows.window_live(s.physical_time)):value;
    }
    if(!s.age_valid || field(s.binding.key)!=s.key || threshold!=s.binding.count+1)return value;
    if(role==Role::ShortOrLong)return s.windows.long_hold(now)?threshold:threshold-1;
    if(role==Role::LongOnce)
        return !field(s.binding.released) && s.windows.take_long(now)?threshold:threshold-1;
    return value;
}
static void native_gesture_write(const Frame& fr,int ref,int value,bool physical_callback){
    using namespace native_gesture;
    auto& s=state;
    if(ref!=s.canvas)return;
    const auto* hit=site(fr.method,fr.op_pc);
    if(!hit)return;
    if(hit->role==Role::Stamp){
        if(physical_callback && s.callback && !s.releasing){
            if(!guard())return;
            s.key=field(s.binding.key);s.physical_code=s.event_code;s.age_valid=!s.direction_event;
            if(s.has_double)s.windows.arm(s.physical_time);
            if(s.age_valid)s.windows.begin_hold(s.physical_time);
        }else s.windows={};
    }else if(hit->role==Role::ReleaseStamp){
        s.age_valid=false;
    }else if(hit->role==Role::Arm){
        if(physical_callback && s.callback && s.qualified && value==s.binding.count)s.windows.arm(s.physical_time);
        else s.windows.clear_window();
    }else if(hit->role==Role::Cancel || hit->role==Role::Marker)s.windows.clear_window();
    else if(hit->role==Role::AgeReset){
        s.age_valid=physical_callback && s.callback && s.qualified && !s.direction_event;
        if(s.age_valid){s.physical_code=s.event_code;s.windows.begin_hold(s.physical_time);}
    }
}
