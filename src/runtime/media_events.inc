// VM-owned MMAPI events share the serial callback queue and its heap roots.
// The mixer only records completed handles; it never sees Java references.
namespace media_events {
constexpr const char* event_class="javax/microedition/media/PlayerEvent";
constexpr const char* player_class="javax/microedition/media/NativePlayer";
constexpr const char* listener_array="[Ljavax/microedition/media/PlayerListener;";
constexpr size_t control_limit=512;

static int slot(int cls,const char* name,const char* type) {
    const Field* field=find_field(cls,name,type);
    if(!field)die(std::string("MMAPI field missing: ")+name);
    return field->slot;
}
static int queued_player_class() {
    const auto it=VMS_CL(g_class_index).find(player_class);
    if(it==VMS_CL(g_class_index).end())return -1;
    const auto* start=find_method(it->second,"nStart","(ILjavax/microedition/media/NativePlayer;)Z",false);
    return start?it->second:-1;
}
static bool have_listeners(int snapshot) {
    return snapshot && !VMS_HEAP(g_heap)[snapshot].elems.empty();
}
static int listeners(int player) {
    const auto& object=VMS_HEAP(g_heap)[player];
    return object.fields[slot(object.cls,"listeners",listener_array)].ref;
}
static bool room(size_t needed) {
    const auto& queue=VMS_EXEC(g_serial_calls);
    if(!needed||queue.size()+needed<=control_limit)return true;
    const int cls=ensure_class(event_class);
    size_t controls=needed;
    for(int ref:queue)if(VMS_HEAP(g_heap)[ref].cls==cls&&++controls>control_limit){
        throw_new("java/lang/IllegalStateException","media listener queue full");
        return false;
    }
    return true;
}
static void enqueue(int ref) {
    p1_serial_enqueue();
    auto& queue=VMS_EXEC(g_serial_calls);
    queue.push_back(ref);
    cont_serial_enqueued(queue.size());
}
static bool pending(int ref) {
    const auto& o=VMS_HEAP(g_heap)[ref];
    if(o.cls<0 || VMS_CL(g_classes)[o.cls].name!=event_class)return false;
    auto* field=find_field(o.cls,"ready","Z");
    return field && !o.fields[field->slot].i;
}
static void cancel(int ref) {
    auto& queue=VMS_EXEC(g_serial_calls);
    auto it=std::find(queue.begin(),queue.end(),ref);
    if(it==queue.end())return;
    const auto offset=it-queue.begin();
    auto& times=VMS_DIAG(g_p1).serial_times;
    if(times.size()==queue.size())times.erase(times.begin()+offset);
    if(g_cont.pending_seq.size()==queue.size())g_cont.pending_seq.erase(g_cont.pending_seq.begin()+offset);
    queue.erase(it);
}
static void set_state(int player,int state) {
    auto& object=VMS_HEAP(g_heap)[player];
    object.fields[slot(object.cls,"state","I")]=Value::of_i(state);
}
static void publish(int player,int snapshot,const char* name,int64_t time=0,bool timed=true) {
    if(!have_listeners(snapshot))return;
    const int event=literal_string(name);
    int data=0;
    if(timed) {
        const int boxed=ensure_class("java/lang/Long");
        data=alloc_obj(boxed);
        VMS_HEAP(g_heap)[data].fields[slot(boxed,"value","J")]=Value::of_l(time);
    }
    const int cls=ensure_class(event_class);
    const int ref=alloc_obj(cls);
    auto& fields=VMS_HEAP(g_heap)[ref].fields;
    fields[slot(cls,"player","Ljavax/microedition/media/Player;")]=Value::of_ref(player);
    fields[slot(cls,"listeners",listener_array)]=Value::of_ref(snapshot);
    fields[slot(cls,"event","Ljava/lang/String;")]=Value::of_ref(event);
    fields[slot(cls,"data","Ljava/lang/Object;")]=Value::of_ref(data);
    if(auto* field=find_field(cls,"ready","Z"))fields[field->slot]=Value::of_i(1);
    enqueue(ref);
}
static void complete(int cls,int handle,int64_t time) {
    const int players=VMS_CL(g_classes)[cls].statics[slot(cls,"players","[Ljavax/microedition/media/NativePlayer;")].ref;
    if(!players)return;
    const int handle_slot=slot(cls,"handle","I"),state_slot=slot(cls,"state","I");
    for(size_t i=0;i<VMS_HEAP(g_heap)[players].elems.size();++i) {
        const int ref=VMS_HEAP(g_heap)[players].elems.get(i).ref;
        if(!ref)continue;
        auto& fields=VMS_HEAP(g_heap)[ref].fields;
        if(fields[handle_slot].i!=handle || fields[state_slot].i!=j2me_audio::Engine::Started)continue;
        fields[state_slot]=Value::of_i(j2me_audio::Engine::Prefetched);
        // A full control queue can still have at most MaxHandles completions:
        // no replay is admitted until the preceding completion has been moved.
        publish(ref,listeners(ref),"endOfMedia",time);
        return;
    }
}
static void collect() {
    if(!p7_pending_ends())return;
    const int cls=queued_player_class();
    if(cls<0)return;
    auto& mixer=VMS_PLAT(g_audio);
    int handle;
    for(size_t n=0;n<j2me_audio::Engine::MaxHandles && mixer.pollEnd(handle);++n) {
        const auto time=mixer.time(handle);
        audio_event("end handle="+std::to_string(handle)+" media_us="+std::to_string(time));
        if(VMS_PLAT(g_tones).erase(handle))mixer.close(handle);
        else complete(cls,handle,time);
    }
}
} // namespace media_events
