// Run with an unmodified candidate JAR, its Canvas class and update class.
// The fixture supplies class names only; production recognition uses field identities and control flow.
#define main emulator_main
#include "../src/j2mevm.cpp"
#undef main
#include <cassert>

static void timestamp_vm(const char* api,const char* fixtures){
    VMS_CL(g_classpath).push_back(api);VMS_CL(g_classpath).push_back(fixtures);
    const int cid=ensure_class("NativeGestureTimestampFixture");
    const int noise=ensure_class("NativeGestureStatsFixture"),debounce=ensure_class("NativeGestureDebounceFixture");
    const int counters=ensure_class("NativeGestureCounterStatsFixture");
    ensure_class("java/lang/System");
    assert(!native_gesture::certify(noise) && !native_gesture::certify(debounce) && !native_gesture::certify(counters));
    assert(native_gesture::certify(cid) && native_gesture::state.timestamp);
    auto* press=find_method(cid,"keyPressed","(I)V",true);
    auto* release=find_method(cid,"keyReleased","(I)V",true);
    VMS_EXEC(g_midlet_state)=MidletState::Active;
    // Class initialization may load another VM class and invalidate a receipt.
    // Establish the normal running scene before testing paired physical events.
    const int warm=alloc_obj(cid);VMS_RS(g_current)=VMS_RS(g_shown)=warm;
    run_event_callback(press,{Value::of_ref(warm),Value::of_i('5')},CallbackKind::Key);
    run_event_callback(release,{Value::of_ref(warm),Value::of_i('5')},CallbackKind::Key);
    auto& jit=VMS_NATIVE(g_native_jit);
    const bool enabled=jit.enabled,available=jit.available;
    jit.enabled=jit.available=true;
    for(bool has_certificate:{false,true}){
        const int ref=alloc_obj(cid);VMS_RS(g_current)=VMS_RS(g_shown)=ref;
        VMS_EXEC(g_speed_cap)=60;speed_sync_clock();VMS_EXEC(g_game_clock).rate(paint_clock_us(),3);
        native_gesture_reset();
        if(has_certificate)assert(native_gesture::certify(cid));
        assert(!native_gesture_compiled_ready());
        const auto scan=input_scan_plan;
        const int selection=find_field(cid,"selection","I")->slot;
        const int64_t start=paint_clock_us()-4000000;
        auto edge=[&](bool up,int64_t t){
            NativeGestureKeyEvent physical(ref,'5',up,t);
            run_event_callback(up?release:press,{Value::of_ref(ref),Value::of_i('5')},CallbackKind::Key);
            assert(!VMS_EXEC(g_thrown));
        };
        edge(false,start);edge(true,start+10000);
        assert(input_scan_plan==scan && !native_gesture_compiled_ready() && !native_gesture_active());
        assert(VMS_HEAP(g_heap)[ref].fields[selection].i==1);
        native_gesture_poll();assert(native_gesture_compiled_ready());
        edge(false,start+20000);
        assert(VMS_HEAP(g_heap)[ref].fields[selection].i==3); // Java's original pre-admission first press counts.
        edge(true,start+30000);
        native_gesture_poll();assert(!native_gesture_active()); // Real wall clock has already expired this receipt.
        edge(false,start+271000);
        assert(VMS_HEAP(g_heap)[ref].fields[selection].i==1); // Known 251ms overrides Java's short interval.
        edge(true,start+281000);
        const auto certificate=native_gesture::state.epoch,prior_scan=input_scan_jit;
        jit.clear();assert(!native_gesture_compiled_ready());
        edge(false,start+400000);
        assert(!native_gesture_active() && input_scan_jit==prior_scan && !native_gesture_compiled_ready());
        native_gesture_poll();
        assert(native_gesture_compiled_ready() && input_scan_jit==jit.epoch() &&
               native_gesture::state.epoch==certificate);
        native_gesture_reset();
    }
    jit.enabled=enabled;jit.available=available;
    std::cout<<"PASS: original cold P/R plus 20ms P, known idle expiry, host-only admission across JIT epochs\n";
    for(int cap:{30,60}){
        VMS_EXEC(g_speed_cap)=cap;speed_sync_clock();
        VMS_EXEC(g_game_clock).rate(paint_clock_us(),3.0);
        const int ref=alloc_obj(cid);VMS_RS(g_current)=VMS_RS(g_shown)=ref;
        native_gesture_reset();
        {NativeGestureKeyEvent first(ref,'5',false);assert(!native_gesture_active() && native_gesture::state.certified<0);}
        native_gesture_poll();
        assert(native_gesture::state.pressed==press && (VMS_CL(g_classes)[cid].native_gesture_reported&4));
        auto slot=[&](const char* name,const char* desc){return find_field(cid,name,desc)->slot;};
        auto count=[&](const char* name){return VMS_HEAP(g_heap)[ref].fields[slot(name,"I")].i;};
        auto key=[&](bool up,int64_t when,int code='5'){
            NativeGestureKeyEvent physical(ref,code,up,when);
            const int64_t before=game_current_ms();
            run_event_callback(up?release:press,{Value::of_ref(ref),Value::of_i(code)},CallbackKind::Key);
            assert(!VMS_EXEC(g_thrown));
            if(!up){
                const auto stamp=VMS_HEAP(g_heap)[ref].fields[slot("stamp","J")].l;
                assert(stamp>=before && stamp<=game_current_ms());
            }
        };
        const int64_t start=paint_clock_us()-4000000;
        key(false,start);key(true,start+100000);
        assert(count("selection")==1);
        key(false,start+249000);assert(count("selection")==3);
        key(true,start+249000+349000);assert(count("selection")==1);
        key(false,start+700000);assert(count("selection")==1);  // Host gap >250 ms; game clock barely advanced.
        key(true,start+1051000);assert(count("selection")==2);  // 351 ms despite the short Java interval.
        key(false,start+1150000);key(true,start+1160000);
        key(false,start+1401000);assert(count("selection")==1); // Exactly 251 ms between physical downs.
        key(true,start+1411000);
        native_gesture_reset();
        native_gesture_poll();
        int direction_presses=0;
        auto direction=[&](bool up,int64_t when){
            key(up,when,-3);
            if(!up)++direction_presses; // Each call completed the original Java handler.
        };
        direction(false,start+1450000);direction(true,start+1460000);
        direction(false,start+1699000);
        assert(direction_presses==2 && count("selection")==3); // Actual Java same-key double action.
        // A long physical direction hold leaves this Java timestamp comparison
        // untouched. The original callbacks ran back-to-back, so Java selects short.
        direction(true,start+2199000);
        assert(count("selection")==1);
        native_gesture_reset();
    }
    for(int cap:{0,30}){
        VMS_EXEC(g_speed_cap)=cap;speed_sync_clock();VMS_EXEC(g_game_clock).rate(paint_clock_us(),1.0);
        const int ref=alloc_obj(cid);VMS_RS(g_current)=VMS_RS(g_shown)=ref;
        const int64_t t=paint_clock_us()-1000000;
        for(auto edge:std::vector<std::pair<bool,int64_t>>{{false,t},{true,t+10000},{false,t+700000}}){
            NativeGestureKeyEvent physical(ref,'5',edge.first,edge.second);
            assert(!native_gesture_active());
            run_event_callback(edge.first?release:press,{Value::of_ref(ref),Value::of_i('5')},CallbackKind::Key);
        }
        // The unmodified callback uses its own Java timestamps, still close.
        assert(VMS_HEAP(g_heap)[ref].fields[find_field(cid,"selection","I")->slot].i==3);
    }
    // Simulate a class file that writes another instance's private timestamp
    // from a constructor. No user JAR or class on disk is modified.
    native_gesture_reset();
    auto& cl=VMS_CL(g_classes)[cid];
    const auto slots=native_gesture::field_slots(cl,cid);
    const int stamp_slot=find_field(cid,"stamp","J")->slot;
    const int cp=int(std::find(slots.begin(),slots.end(),stamp_slot)-slots.begin());
    assert(cp>0 && size_t(cp)<slots.size());
    Method injected;injected.name="<init>";injected.desc="(Ljava/lang/Object;)V";injected.class_id=cid;
    injected.code={43,9,181,uint8_t(cp>>8),uint8_t(cp),177};
    cl.methods.push_back(std::move(injected));assert(!native_gesture::certify(cid));
    native_gesture_reset();cl.methods.pop_back();
    // (pickOther ? other : this).stamp = 0; both references have the correct
    // Java type. Looking only at the last aload_0 would authorize the wrong one.
    const auto* init=find_method(cid,"<init>","()V",false);
    assert(init && init->code.size()>=4 && init->code[1]==183);
    Method branch;branch.name="<init>";branch.desc="(LNativeGestureTimestampFixture;Z)V";branch.class_id=cid;
    branch.code={42,183,init->code[2],init->code[3],28,153,0,7,43,167,0,4,
                 42,9,181,uint8_t(cp>>8),uint8_t(cp),177};
    cl.methods.push_back(std::move(branch));assert(!native_gesture::certify(cid));
    native_gesture_reset();cl.methods.pop_back();
    Method handler;handler.name="<init>";handler.desc="()V";handler.class_id=cid;
    handler.code={42,9,181,uint8_t(cp>>8),uint8_t(cp),177};
    handler.handlers.push_back({0,1,1,0});
    cl.methods.push_back(std::move(handler));assert(!native_gesture::certify(cid));
    native_gesture_reset();cl.methods.pop_back();
    std::cout<<"PASS: real timestamp callbacks, unchanged Java stamp, physical 249/349/351ms and negative Canvases\n";
}
int main(int argc,char** argv){
    if(argc==3){timestamp_vm(argv[1],argv[2]);return 0;}
    if(argc!=5){std::cerr<<"usage: native_gesture_vm_checks classes jar canvas update\n";return 2;}
    VMS_CL(g_classpath).push_back(argv[1]);
    std::vector<uint8_t> bytes;std::string error;
    assert(read_whole(argv[2],bytes) && unzip(bytes,VMS_CL(g_jar_files),error));
    const int cid=ensure_class(argv[3]);ensure_class(argv[4]);
    assert(native_gesture::certify(cid));
    auto& s=native_gesture::state;
    using native_gesture::Role;
    std::map<Role,int> counts;
    for(const auto& pair:s.methods){
        for(const auto& hook:pair.second.sites){
            ++counts[hook.role];
            assert(pair.second.distance[size_t(hook.pc)]==0);
            if(hook.compare>=0)assert(pair.second.distance[size_t(hook.compare)]==0);
            std::cout<<pair.first->name<<pair.first->desc<<" pc="<<hook.pc<<" compare="<<hook.compare
                     <<" role="<<int(hook.role)<<"\n";
        }
    }
    for(auto unique:{Role::Arm,Role::Marker,Role::AgeReset,Role::WindowGate,Role::ShortOrLong,Role::LongOnce})
        assert(counts[unique]==1);
    assert(counts[Role::Cancel]>0 && !counts[Role::Decay] && !counts[Role::AgeTick]);
    assert(!native_gesture_active());
    native_gesture_reset();
    assert(s.methods.empty() && !s.active);
    VMS_EXEC(g_midlet_state)=MidletState::Active;VMS_EXEC(g_speed_cap)=60;speed_sync_clock();
    VMS_EXEC(g_game_clock).rate(paint_clock_us(),3);
    const int ref=alloc_obj(cid);VMS_RS(g_current)=VMS_RS(g_shown)=ref;
    native_gesture_poll();assert(VMS_CL(g_classes)[cid].native_gesture_reported&2);
    std::cout<<"PASS: class loader, real field binding, consumption, active clear and region fences\n";
}
