// c5: instant_state.inc is compiled by the Switch host AND by desktop test harnesses that supply their own
// host globals (g_menu_settings, g_launched_path). Switch-only platform state goes through J2ME_ISP().
#if defined(__SWITCH__)
#define J2ME_ISP(n) VMS_PLAT(n)
#define J2ME_ISP_DECL_LAUNCHED_PATH  VMS_PLAT_ACCESSOR(g_launched_path, std::string)
#else
#define J2ME_ISP(n) n
#define J2ME_ISP_DECL_LAUNCHED_PATH static std::string g_launched_path;
#endif
#include "instant_state_slots.h"
#include "api_state_envelope.h"
#include "api_sets_generated.h"
#include "rebuilt_api_frames.h"
#include "r53_fix_api_frames.h"
#include "j2s5_payload.h"
#include "ui/io_commit_hook.h"
#include <atomic>
#include <mutex>

using j2s5::SavState;
using j2s5::SavValue;
using j2s5::SavFrame;
using j2s5::SavThread;
using j2s5::SavObj;
using j2s5::SavClass;
using j2s5::SavMonitor;
using j2s5::BinW;
using j2s5::encode_state;
using j2s5::sav_array_width;
using j2s5::sav_array_refs;


static SavValue sav_value(const Value& v) { return {v.i, v.ref, v.l, uint8_t(v.is_long ? 1 : 0)}; }
static Value unsav_value(const SavValue& v) { Value x; x.i = v.i; x.ref = v.ref; x.l = v.l; x.is_long = v.is_long != 0; return x; }

// Stable slot identities catch superclass additions and same-sized field
// reorderings before any live objects are replaced.
static std::string sav_class_schema(const Class& cls, bool statics) {
    std::vector<std::string> slots(statics ? cls.statics.size() : size_t(cls.instance_fields));
    const Class* c = &cls;
    while (c) {
        for (auto& f : c->fields) if (f.is_static == statics && f.slot >= 0 && size_t(f.slot) < slots.size()) {
            BinW key; key.str(c->name); key.str(f.name); key.str(f.desc);
            slots[f.slot] = std::move(key.b);
        }
        if (statics || c->super_id < 0) break;
        c = &VMS_CL(g_classes)[c->super_id];
    }
    BinW schema; schema.u32(uint32_t(slots.size()));
    for (auto& key : slots) schema.str(key);
    return schema.b;
}
static int sav_thread_index(JavaThreadContext* t) {
    if (!t) return -1;
    if (t == &VMS_EXEC(g_main_thread)) return 0;
    int i = 1;
    for (auto& th : VMS_EXEC(g_threads)) { if (&th == t) return i; ++i; }
    return -1;
}
static SavFrame sav_frame(const Frame& fr) {
    SavFrame s;
    if (fr.method) {
        s.cls = VMS_CL(g_classes)[fr.method->class_id].name;
        s.name = fr.method->name; s.desc = fr.method->desc;
        s.stub = fr.method == &VMS_CL(g_classes)[fr.method->class_id].init_stub;
    }
    s.pc = fr.pc; s.op_pc = fr.op_pc; s.sync_monitor = fr.sync_monitor;
    if (fr.init_class >= 0 && fr.init_class < (int)VMS_CL(g_classes).size()) s.init_class = VMS_CL(g_classes)[fr.init_class].name;
    s.sync_acquired = fr.sync_acquired; s.entry_checked = fr.entry_checked;
    s.return_object = fr.return_object; s.init_super_pending = fr.init_super_pending;
    s.constructed = sav_value(fr.constructed);
    for (auto& v : fr.locals) s.locals.push_back(sav_value(v));
    for (auto& v : fr.stack) s.stack.push_back(sav_value(v));
    return s;
}
static bool save_clock_frozen() { const auto& c = VMS_EXEC(g_save_clock); return c.valid && c.exec_epoch == c.anchor_epoch; }
static int64_t save_now_ms() { return save_clock_frozen() ? VMS_EXEC(g_save_clock).ms : monotonic_ms(); }
static int64_t save_now_us() { return save_clock_frozen() ? VMS_EXEC(g_save_clock).us : paint_clock_us(); }
static SavThread sav_thread(const JavaThreadContext& t) {
    SavThread s;
    s.ref = t.ref; s.state = int(t.state);
    // L3 and HOME shift waiting threads' deadlines on thaw. Saving must
    // preserve the same remaining wait, not count time spent in the menu.
    // An unexecuted restore and deterministic playback own their clocks.
    const bool frozen = VMS_PLAT(g_host_frozen236) && !save_clock_frozen() &&
        !r4::state.active && VMS_PLAT(g_host_freeze_started236) > 0;
    const int64_t now = frozen ? VMS_PLAT(g_host_freeze_started236) / 1000 : save_now_ms();
    const int64_t now_us = frozen ? VMS_PLAT(g_host_freeze_started236) : save_now_us();
    // J2S5: a delta is only meaningful when its flag is set; unset deadlines are written as 0 (no "now" leak).
    // Runtime proof is deliberately not serialized. Restore the original
    // pending deadline when the snapshot resumes without that proof.
    const bool counter_wait=t.counter_gate_sleep.pending&&t.state==ThreadState::Sleeping&&t.wake_us==t.counter_gate_sleep.deadline_us;
    const int64_t frame_wait=speed_original_frame_wait(t);
    const int64_t wake=frame_wait?frame_wait:counter_wait?t.counter_gate_sleep.original_ms:t.wake;
    const bool paced_wake=frame_wait||serial_worker_owns_wake(t)||paired_frame_owns_wake(t)||
        board_frame_gate_owns_wake(t)||repeat_frame_owns_wake(t)||bracketed_draw_sleep_owns_wake(t);
    const int64_t wake_us=paced_wake?0:counter_wait?t.counter_gate_sleep.original_us:t.wake_us;
    s.has_wake = wake != 0; s.wake_delta = s.has_wake ? wake - now : 0;
    s.has_sample = t.sleep_sample_due != 0; s.sample_delta = s.has_sample ? t.sleep_sample_due - now : 0;
    s.has_wake_us = wake_us != 0; s.wake_us_delta = s.has_wake_us ? wake_us - now_us : 0;
    s.sleep_request = t.sleep_request; s.monitor = t.monitor; s.restore_depth = t.restore_depth;
    s.join_target = t.join_target; s.unhandled = t.unhandled; s.init_wait = t.init_wait;
    if (t.init_wait >= 0 && t.init_wait < (int)VMS_CL(g_classes).size()) s.init_wait_class = VMS_CL(g_classes)[t.init_wait].name;
    s.reacquire = t.reacquire; s.interrupt_exception = t.interrupt_exception; s.begun = t.begun;
    for (auto& fr : t.frames) s.frames.push_back(sav_frame(fr));
    return s;
}
static Value sav_array_value(const uint8_t* bytes, const std::string& desc, size_t width) {
    uint64_t bits = 0;
    for (size_t k = 0; k < width; ++k) bits |= uint64_t(bytes[k]) << (8 * k);
    if (sav_array_refs(desc)) return Value::of_ref(int32_t(bits));
    if (width == 8) return Value::of_l(int64_t(bits));
    return Value::of_i(int32_t(bits)); // ArrayStorage.set handles Java narrowing.
}

// Sample VM lifecycle on the owner thread, before any async handoff. The
// overlay also stops host input/audio, but is not itself a MIDlet pause.
static bool capture_lifecycle(j2s5::Lifecycle& out) {
    const auto& startup = startup_runtime();
    const auto& state = startup.state;
    if (VMS_EXEC(g_notify_destroyed) || VMS_EXEC(g_midlet_state) == MidletState::Destroyed ||
        state.host_pause_requested || state.retry_requires_explicit ||
        (state.phase == startup_compat::Phase::Paused && state.resume_requested)) {
        // The explicit startup reducer owns these transitions. An ordinary
        // snapshot has no startup token and must not silently replay them.
        log_line("SAVE deferred reason=unsettled_lifecycle");
        return false;
    }
    out = {};
    if (VMS_EXEC(g_midlet_state) == MidletState::Paused) {
        const bool compat_overlay = state.policy == startup_compat::StartupPolicy::ExplicitCompat &&
            state.host_frozen && !startup.pause_host;
        const bool host = VMS_PLAT(g_host_paused) && !VMS_PLAT(g_host_frozen236) && !compat_overlay;
        out.owner = host ? j2s5::PauseOwner::Host : j2s5::PauseOwner::Application;
    } else if (VMS_EXEC(g_notify_paused)) {
        // A keyReleased callback on the way into L3 may request pause just
        // before the freeze. Keep shown intact: the first owner-boundary
        // visibility pass still owes exactly one hide, but no pauseApp.
        out.owner = j2s5::PauseOwner::Application;
    }
    out.resume_requested = VMS_EXEC(g_midlet_resume);
    return true;
}

struct SavReport {
    // Async file decoding must not touch main-thread log counters. Return
    // one bounded diagnostic per request, even for a long legacy scan.
    std::string* deferred=nullptr;
    void operator()(const std::string& text) const {
        if(deferred)*deferred=text;
        else log_line(text);
    }
};
// A worker can finish while a native callback pumps Java threads. Its list
// node remains until a later outer thread_resume, which may never run when it
// was the last worker. GC correctly stops rooting that finished context, so
// its identity can already be a free or reused heap slot at snapshot time.
// Only unfinished workers have resumable continuations. Remove inert nodes
// from the saved copy, preserving worker order and remapping dependent IDs.
// This also repairs J2S5 files written before finished nodes were omitted.
static bool sav_compact_finished_threads(SavState& s, SavReport report={}) {
    std::vector<int> ids(s.threads.size()+1,-1);ids[0]=0;
    size_t kept=0,removed=0;
    auto reject=[&](const char* why){report(std::string("SAVE invalid state: ")+why);return false;};
    for(size_t i=0;i<s.threads.size();++i) {
        const auto& t=s.threads[i];
        if(t.state!=int(ThreadState::Terminated)){ids[i+1]=int(++kept);continue;}
        // finish_thread clears all executable/ownership state. Ref values
        // within the old heap may be stale; out-of-range values are corrupt.
        if(!t.begun || !t.frames.empty() || t.monitor || t.join_target || t.restore_depth<0 ||
           t.reacquire || t.interrupt_exception || t.has_wake || t.init_wait!=-1 || !t.init_wait_class.empty() ||
           t.ref<=0 || size_t(t.ref)>=s.heap.size() || t.unhandled<0 || size_t(t.unhandled)>=s.heap.size())
            return reject("terminated worker has continuation, ownership, or invalid identity");
        ++removed;
    }
    if(!removed)return true;
    auto retained=[&](int id,bool optional){return (optional&&id==-1)||(id>=0&&size_t(id)<ids.size()&&ids[size_t(id)]>=0);};
    // Complete this preflight before rewriting any saved IDs or list entries.
    for(const auto& c:s.classes)if(!retained(c.init_owner,true))return reject("terminated or invalid class initialization owner");
    for(const auto& m:s.monitors) {
        if(!retained(m.owner,true))return reject("terminated or invalid monitor owner");
        for(int id:m.waiters)if(!retained(id,false))return reject("terminated or invalid monitor waiter");
    }
    for(auto& c:s.classes)if(c.init_owner>=0)c.init_owner=ids[size_t(c.init_owner)];
    for(auto& m:s.monitors) {
        if(m.owner>=0)m.owner=ids[size_t(m.owner)];
        for(int& id:m.waiters)id=ids[size_t(id)];
    }
    std::vector<SavThread> threads;threads.reserve(kept);
    for(auto& t:s.threads)if(t.state!=int(ThreadState::Terminated))threads.push_back(std::move(t));
    s.threads.swap(threads);
    report("SAVE threads compacted="+std::to_string(removed)+" kept="+std::to_string(kept)+" reason=finished_without_continuation");
    return true;
}

static bool capture_state(SavState& s, const std::string& jar) {
    for(const auto& t:VMS_EXEC(g_threads))if(t.state==ThreadState::Terminated&&t.executing) {
        log_line("SAVE invalid state: terminated worker is still executing");return false;
    }
    if(VMS_RS(g_current)>0&&size_t(VMS_RS(g_current))<VMS_HEAP(g_heap).size()) {
        ScreenMeta m=screen_meta(VMS_HEAP(g_heap)[VMS_RS(g_current)].text);
        if(m.w!=VMS_RS(g_screen_w)||m.h!=VMS_RS(g_screen_h))m.notified=false;
        m.w=VMS_RS(g_screen_w);m.h=VMS_RS(g_screen_h);screen_meta_set(VMS_RS(g_current),m);
    }
    s = SavState{};
    if (!capture_lifecycle(s.lifecycle)) return false;
    s.jar = jar;
    speed_sync_clock();
    s.game_millis = speed_period_us() || VMS_EXEC(g_game_clock_inherited)?VMS_EXEC(g_game_clock).value_us(save_now_us())/1000:now_ms();
    s.clock_scale = speed_period_us()?VMS_EXEC(g_game_clock).scale:1.0;
    s.heap.resize(VMS_HEAP(g_heap).size());
    for (size_t i = 0; i < VMS_HEAP(g_heap).size(); ++i) {
        const Obj& o = VMS_HEAP(g_heap)[i];
        SavObj& d = s.heap[i];
        if (o.cls >= 0 && o.cls < (int)VMS_CL(g_classes).size()) d.cls = VMS_CL(g_classes)[o.cls].name;
        d.fields.reserve(o.fields.size());
        for (auto& v : o.fields) d.fields.push_back(sav_value(v));
        d.text = o.text; d.array_desc = o.array_desc; d.is_array = o.is_array;
        if (o.is_array) {
            d.array_length = uint32_t(o.elems.size());
            const size_t width = sav_array_width(o.array_desc);
            if (!width) return false;
            const size_t nbytes = o.elems.payload_bytes();
            if (nbytes != uint64_t(d.array_length) * width) return false;
            d.array_data.resize(nbytes);
            if (nbytes) o.elems.copy_to_little_endian(d.array_data.data());
        }
        d.pixels = o.pixels; d.alpha = o.alpha; d.width = o.width; d.height = o.height;
    }
    s.free_list = VMS_HEAP(g_free);
    for (auto& c : VMS_CL(g_classes)) {
        SavClass sc; sc.name = c.name; sc.instance_schema = sav_class_schema(c, false); sc.static_schema = sav_class_schema(c, true); sc.init_state = c.init_state; sc.init_error = c.init_error; sc.init_owner = sav_thread_index(static_cast<JavaThreadContext*>(c.init_owner));
        for (auto& v : c.statics) sc.statics.push_back(sav_value(v));
        s.classes.push_back(std::move(sc));
    }
    // J2S5: classes are written sorted by name (restore re-loads them in a different order; apply matches by name).
    std::sort(s.classes.begin(), s.classes.end(), [](const SavClass& x, const SavClass& y) { return x.name < y.name; });
    s.has_main = true; s.main = sav_thread(VMS_EXEC(g_main_thread));
    for (auto& t : VMS_EXEC(g_threads)) s.threads.push_back(sav_thread(t));
    for (auto& kv : VMS_EXEC(g_monitors)) {
        SavMonitor m; m.ref = kv.first; m.owner = sav_thread_index(kv.second.owner); m.depth = kv.second.depth;
        for (auto* w : kv.second.waiters) m.waiters.push_back(sav_thread_index(w));
        s.monitors.push_back(std::move(m));
    }
    // J2S5: hash-container tables are written sorted by key (deterministic raw bytes).
    std::sort(s.monitors.begin(), s.monitors.end(), [](const SavMonitor& a, const SavMonitor& b) { return a.ref < b.ref; });
    for (auto& kv : VMS_CL(g_class_objects)) s.class_objects.push_back(kv);
    for (auto& kv : VMS_RS(g_gfx_color)) s.gfx_color.push_back(kv);
    for (auto& kv : VMS_RS(g_gfx_target)) s.gfx_target.push_back(kv);
    for (auto& kv : VMS_RS(g_gfx_tx)) s.gfx_tx.push_back(kv);
    for (auto& kv : VMS_RS(g_gfx_ty)) s.gfx_ty.push_back(kv);
    for (auto& kv : VMS_RS(g_offscreen)) s.offscreen.push_back(kv);
    for (auto& kv : VMS_RS(g_clip)) s.clips.push_back({kv.first, kv.second.x, kv.second.y, kv.second.w, kv.second.h, kv.second.on});
    std::sort(s.class_objects.begin(), s.class_objects.end());
    for (auto* xs : {&s.gfx_color, &s.gfx_target, &s.gfx_tx, &s.gfx_ty, &s.offscreen}) std::sort(xs->begin(), xs->end());
    std::sort(s.clips.begin(), s.clips.end(), [](const SavState::SavClip& a, const SavState::SavClip& b) { return a.ref < b.ref; });
    s.midlet = VMS_EXEC(g_midlet); s.current = VMS_RS(g_current); s.display = VMS_RS(g_display); s.shown = VMS_RS(g_shown); s.alert_return = VMS_RS(g_alert_return);
    s.has_alert = VMS_RS(g_alert_deadline) != 0; s.alert_deadline_delta = s.has_alert ? VMS_RS(g_alert_deadline) - save_now_ms() : 0; s.alert_remaining = VMS_RS(g_alert_remaining);
    s.rms = VMS_PLAT(g_rms_suite); s.fb = VMS_RS(g_fb);
    for (int r : VMS_EXEC(g_serial_calls)) s.serial.push_back(r);
    for (auto& player : VMS_PLAT(g_audio).capture()) if (!VMS_PLAT(g_tones).count(player.handle)) s.audio.push_back(std::move(player));
    return sav_compact_finished_threads(s);
}
// Class-launch harnesses use a logical suite name; ordinary JAR launches
// already supply the SHA-256 identity. Both have a stable envelope key.
static std::string sav_suite_fingerprint(const std::string& suite) {
    return api_state_envelope::fingerprint(suite)?suite:
        rms_jar_identity(reinterpret_cast<const uint8_t*>(suite.data()),suite.size());
}
// Both capture and the frozen-sheet preflight must satisfy the same display
// root contract as the full transactional restore. This uses only saved data.
static bool sav_display_roots(const SavState& s) {
    if (s.midlet <= 0 || s.current <= 0) return false;
    for (int ref : {s.midlet, s.current, s.display, s.shown, s.alert_return}) {
        if (ref && (ref < 0 || size_t(ref) >= s.heap.size() || s.heap[ref].cls.empty() ||
                    s.heap[ref].is_array)) return false;
    }
    return true;
}
struct SavEnvelope : api_state_envelope::RecordView {
    std::unique_ptr<char[]> workspace;
};
static bool sav_read_api_envelope(const std::string& bytes, SavEnvelope& record,
                                  std::string& error) {
    static const std::vector<std::string> ids{
        api_sets::active_id, rebuilt_api_frames::id, r53_fix_api_frames::id, previous_api_frames::id
    };
    return api_state_envelope::decode_view(bytes,ids,record,error,&record.workspace);
}
static bool sav_old_api_class_unsafe(const api_state_envelope::RecordView& record,const std::string& name) {
    const auto has_name=[&](const auto& changed){return std::find(changed.begin(),changed.end(),name)!=changed.end();};
    return record.api==r53_fix_api_frames::id ? has_name(r53_fix_api_frames::changed_classes)
                                                : has_name(rebuilt_api_frames::changed_classes);
}
static bool sav_old_api_frame_unsafe(const api_state_envelope::RecordView& record,
                                     const std::string& cls, const std::string& name,
                                     const std::string& desc, int pc, int op_pc) {
    if(record.legacy && cls=="javax/microedition/lcdui/game/Sprite")return true;
    if((record.legacy||record.api==previous_api_frames::id) &&
       !previous_api_frames::compatible(cls,name,desc,pc,op_pc))return true;
    if(sav_old_api_class_unsafe(record,cls))return true;
    const auto has_frame=[&](const auto& changed){
        return std::any_of(changed.begin(),changed.end(),[&](const auto& method){
            return cls==method.owner && name==method.name && desc==method.descriptor;
        });
    };
    return record.api==r53_fix_api_frames::id ? has_frame(r53_fix_api_frames::changed)
                                                : has_frame(rebuilt_api_frames::changed);
}
static bool decode_state(const std::string& bytes, SavState& out, SavReport report={}) {
    SavState s;
    SavEnvelope record; std::string error;
    if(!sav_read_api_envelope(bytes,record,error)) {
        report("SAVE rejected API envelope: "+error);return false;
    }
    if(!j2s5::decode_state_payload(record.payload,record.payload_size,s))return false;
    if(!sav_compact_finished_threads(s,report))return false;
    if(!record.legacy) {
        if(record.jar!=sav_suite_fingerprint(s.rms)) {
            report("SAVE rejected API envelope: suite_mismatch");return false;
        }
    }
    if(record.api!=api_sets::active_id){
        if(std::any_of(s.classes.begin(),s.classes.end(),[&](const auto& cls){return sav_old_api_class_unsafe(record,cls.name);})){
            report("SAVE rejected: previous_api_class_changed");return false;
        }
        auto unsafe=[&](const SavThread& thread){
            for(const auto& frame:thread.frames)
                if(sav_old_api_frame_unsafe(record,frame.cls,frame.name,frame.desc,frame.pc,frame.op_pc))return true;
            return false;
        };
        if(unsafe(s.main)||std::any_of(s.threads.begin(),s.threads.end(),unsafe)){
            report(record.legacy?"SAVE rejected: legacy_api_continuation_without_identity":"SAVE rejected: previous_api_continuation_changed");return false;
        }
    }
    out = std::move(s);
    return true;
}
using InstantStateReadiness = instant_slots::Result;
// A save owns the captured VM bytes, not whatever occupies these
// paths when compression finishes. Keep a bounded receipt of each approved
// version. A missing file is a precondition too, including the two sidecars.
struct InstantWriteGuard {
    enum class Check { Current, Changed, Unreadable };
    struct Revision {
        uint64_t size=0; // Zero means absent: an empty file never passes ownership checks.
        std::string header, legacy_sha;
        Check check(const std::string& file) const {
            struct stat st{};
            errno=0;
            if(stat(file.c_str(),&st)!=0){
                if(errno!=ENOENT)return Check::Unreadable;
                return size ? Check::Changed : Check::Current;
            }
            if(!S_ISREG(st.st_mode) || st.st_size<0)return Check::Unreadable;
            if(!size || uint64_t(st.st_size)!=size)return Check::Changed;
            if(!header.empty()){
                char bytes[api_state_envelope::header_size];
                size_t n=0;bool missing=false;
                if(!instant_state_file::read_prefix(file,bytes,sizeof(bytes),n,missing) ||
                   n!=sizeof(bytes) || header.size()!=n)return Check::Unreadable;
                return std::memcmp(bytes,header.data(),n)==0 ? Check::Current : Check::Changed;
            }
            // Bare J2S5 has no envelope. Compare the whole validated version,
            // streaming it on the worker without a second snapshot allocation.
            FILE* f=std::fopen(file.c_str(),"rb");
            if(!f)return Check::Unreadable;
            uint8_t bytes[8192];
            rms_suite_identity_detail::Sha256 hash;
            uint64_t remaining=size;
            while(remaining){
                const size_t n=std::fread(bytes,1,std::min<uint64_t>(remaining,sizeof(bytes)),f);
                if(!n)break;
                hash.update(bytes,n);
                remaining-=n;
            }
            const bool ok=!remaining && std::fgetc(f)==EOF && !std::ferror(f);
            if(std::fclose(f)!=0 || !ok)return Check::Unreadable;
            return hash.finish()==legacy_sha ? Check::Current : Check::Changed;
        }
    };
    static constexpr const char* suffixes[]={"",".previous",".tmp"};
    static constexpr size_t count=sizeof(suffixes)/sizeof(suffixes[0]);
    Revision files[count];
    Check check(const std::string& base) const {
        for(size_t i=0;i<count;++i){
            const auto result=files[i].check(base+suffixes[i]);
            if(result!=Check::Current)return result;
        }
        return Check::Current;
    }
};
static instant_slots::Paths instant_slot_paths(const std::string& jar, const std::string& identity) {
    return {instant_state_path("sha256-" + sav_suite_fingerprint(identity)), instant_state_path(jar)};
}
static const std::string& live_instant_midlet() {
    static const std::string none;
    const auto& heap=VMS_HEAP(g_heap);
    const int root=VMS_EXEC(g_midlet);
    if(root<=0 || size_t(root)>=heap.size())return none;
    const int cls=heap[root].cls;
    const auto& classes=VMS_CL(g_classes);
    return cls>=0 && size_t(cls)<classes.size()?classes[cls].name:none;
}
// Only the complete J2S6 envelope binds both suite and payload digest.
// A bare J2S5 prefix can match another suite even at the same size/mtime;
// always inspect the full legacy payload before authorizing an overwrite.
struct VerifiedSaveSlot {
    std::string path, identity, midlet;
    uint64_t size = 0;
    int64_t mtime = 0;
    char header[api_state_envelope::header_size] = {};
};
static std::mutex g_verified_save_slots_mu;
static std::vector<VerifiedSaveSlot> g_verified_save_slots;
static void verified_slot_erase(const std::string& path) {
    std::lock_guard<std::mutex> lk(g_verified_save_slots_mu);
    g_verified_save_slots.erase(
        std::remove_if(g_verified_save_slots.begin(), g_verified_save_slots.end(),
                       [&](const VerifiedSaveSlot& e) { return e.path == path; }),
        g_verified_save_slots.end());
}
static void verified_slot_record(const std::string& path, const std::string& identity, const char* hdr, size_t hdr_len,
                                 const std::string& midlet = {}) {
    if (path.empty() || identity.empty() || !hdr || hdr_len < api_state_envelope::header_size ||
        std::memcmp(hdr, "J2S6", 4) != 0) return;
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return;
    std::lock_guard<std::mutex> lk(g_verified_save_slots_mu);
    g_verified_save_slots.erase(
        std::remove_if(g_verified_save_slots.begin(), g_verified_save_slots.end(),
                       [&](const VerifiedSaveSlot& e) { return e.path == path; }),
        g_verified_save_slots.end());
    if (g_verified_save_slots.size() >= 32) g_verified_save_slots.erase(g_verified_save_slots.begin());
    VerifiedSaveSlot e;
    e.path = path; e.identity = identity; e.midlet = midlet;
    e.size = uint64_t(st.st_size); e.mtime = int64_t(st.st_mtime);
    std::memcpy(e.header, hdr, sizeof(e.header));
    g_verified_save_slots.push_back(std::move(e));
}
static bool verified_slot_matches(const std::string& path, const std::string& identity,
                                  const std::string& expected_midlet, InstantWriteGuard::Revision* approved=nullptr) {
    VerifiedSaveSlot snap;
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(g_verified_save_slots_mu);
        for (const auto& e : g_verified_save_slots) {
            if (e.path != path || e.identity != identity ||
                (!expected_midlet.empty() && e.midlet != expected_midlet)) continue;
            snap = e;
            found = true;
            break;
        }
    }
    if (!found) return false;
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (uint64_t(st.st_size) != snap.size || int64_t(st.st_mtime) != snap.mtime) return false;
    char buf[api_state_envelope::header_size];
    size_t got = 0; bool missing = false;
    if (!instant_state_file::read_prefix(path, buf, sizeof(buf), got, missing)) return false;
    if (got != sizeof(buf) || std::memcmp(buf, snap.header, sizeof(buf)) != 0) return false;
    if (approved) { approved->size=snap.size; approved->header.assign(buf,sizeof(buf)); }
    return true;
}
struct AsyncInstantSaveReport {
    bool pending = false;
    bool ok = false;
    size_t raw_bytes = 0;
    size_t stored_bytes = 0;
    int64_t compress_sha_us = 0;
    int64_t io_us = 0;
    std::string path;
    uint64_t request = 0;
    bool slot_changed = false;
};
// Only the VM owner submits. A zero ticket means no asynchronous handoff.
static uint64_t g_save_request_serial=0;
static std::atomic<uint64_t> g_instant_save_commit_gen{0};
static std::mutex g_async_save_report_mu;
static AsyncInstantSaveReport g_async_save_report;
static bool take_async_instant_save_report(AsyncInstantSaveReport& out) {
    std::lock_guard<std::mutex> lk(g_async_save_report_mu);
    if (!g_async_save_report.pending) return false;
    out = std::move(g_async_save_report);
    g_async_save_report = AsyncInstantSaveReport{};
    return true;
}
// Cheaply skip unrelated enveloped slots during legacy rename discovery. An
// affirmative ownership decision always checks the complete payload and suite.
struct SlotReadTiming {
    int64_t read_done=0;
    std::string format;
    std::string matched_file;
    std::string header208;
};
static InstantStateReadiness inspect_instant_file(const std::string& file, const std::string& identity,
                                                  SavState* out=nullptr, SlotReadTiming* timing=nullptr,
                                                  bool skip_foreign=false, const std::string& expected_midlet={},
                                                  SavReport report={}, InstantWriteGuard::Revision* approved=nullptr) {
    using R = InstantStateReadiness;
    if (skip_foreign && api_state_envelope::fingerprint(identity)) {
        char prefix[136]{}; size_t got = 0; bool missing = false;
        if (!instant_state_file::read_prefix(file, prefix, sizeof(prefix), got, missing))
            return missing ? R::Missing : R::Unreadable;
        if (got == sizeof(prefix) && !std::memcmp(prefix,"J2S6",4) &&
            std::memcmp(prefix+72,identity.data(),64)) return R::WrongGame;
    }
    std::string bytes; bool missing=false;
    if (!instant_state_file::read(file,bytes,missing)) return missing ? R::Missing : R::Unreadable;
    const int64_t read_done=timing ? paint_clock_us() : 0;
    if (timing) report("LOAD restore_phase=state_decode bytes="+std::to_string(bytes.size()));
    if (!out) {
        // Streaming zero-allocation verification path when SavState is not needed.
        SavEnvelope record; std::string error;
        if (!sav_read_api_envelope(bytes,record,error)) {
            log_line("SAVE rejected API envelope: " + error);
            return R::Unreadable;
        }
        const bool check_api = (record.api != api_sets::active_id);
        j2s5::InspectSummary sum;
        auto frame_unsafe = [&](const std::string& fcls, const std::string& fname, const std::string& fdesc, int fpc, int fop_pc) {
            return sav_old_api_frame_unsafe(record,fcls,fname,fdesc,fpc,fop_pc);
        };
        auto class_unsafe = [&](const std::string& name){return sav_old_api_class_unsafe(record,name);};
        if (!j2s5::inspect_state_payload(record.payload, record.payload_size, int(ThreadState::Terminated),
                                         check_api, frame_unsafe, class_unsafe, sum, expected_midlet)) {
            return R::Unreadable;
        }
        if (!record.legacy && record.jar != sav_suite_fingerprint(sum.rms)) {
            log_line("SAVE rejected API envelope: suite_mismatch");
            return R::Unreadable;
        }
        if (!sum.api_classes_ok) {
            log_line("SAVE rejected: previous_api_class_changed");
            return R::Unreadable;
        }
        if (!sum.api_frames_ok) {
            log_line(record.legacy ? "SAVE rejected: legacy_api_continuation_without_identity"
                                   : "SAVE rejected: previous_api_continuation_changed");
            return R::Unreadable;
        }
        if (identity.empty() || sum.rms != identity) return R::WrongGame;
        if (!sum.display_roots_ok) return R::Unreadable;
        if (!sum.midlet_matches) return R::WrongMidlet;
        if (approved) {
            approved->size=bytes.size();
            if (record.legacy) approved->legacy_sha=rms_jar_identity(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size());
            else approved->header=bytes.substr(0,api_state_envelope::header_size);
        }
        verified_slot_record(file, identity, bytes.data(), bytes.size(), expected_midlet);
        return R::Ready;
    }
    SavState state;
    if (!decode_state(bytes,state,report)) return R::Unreadable;
    if (identity.empty() || state.rms != identity) return R::WrongGame;
    if (!sav_display_roots(state)) return R::Unreadable;
    if (!expected_midlet.empty() && state.heap[state.midlet].cls != expected_midlet) return R::WrongMidlet;
    *out = std::move(state);
    if (timing) {
        timing->read_done = read_done;
        timing->format = bytes.substr(0,4);
        timing->matched_file = file;
        timing->header208 = timing->format == "J2S6"
            ? bytes.substr(0, api_state_envelope::header_size) : std::string{};
    }
    return R::Ready;
}
static InstantStateReadiness read_instant_slot(const std::string& jar, const std::string& identity,
                                               SavState& state, SlotReadTiming* timing=nullptr,
                                               const std::string& expected_midlet={}) {
    host_io_hook::flush_domain(host_io_hook::InstantSave);
    if (identity.empty()) return InstantStateReadiness::WrongGame;
    const auto paths=instant_slot_paths(jar,identity);
    return instant_slots::locate(paths, [&](const std::string& file) {
        return inspect_instant_file(file,identity,&state,timing,instant_slots::other_basename(paths,file),expected_midlet);
#ifdef __SWITCH__
    },current_legacy_index(),identity);
#else
    });
#endif
}
// Legacy class IDs refer to the saved class sequence, never today's load order.
static std::string sav_wait_name(const SavState& s, const SavThread& t) {
    if (s.version >= 3) return t.init_wait_class;
    return t.init_wait >= 0 && size_t(t.init_wait) < s.classes.size() ? s.classes[t.init_wait].name : std::string{};
}
static int sav_owner(const SavState& s, const SavClass& c) {
    if (s.version >= 3) return c.init_owner;
    int owner = -1;
    auto inspect = [&](const SavThread& t, int id) {
        for (auto& f : t.frames) if (f.init_class == c.name) {
            if (owner >= 0 && owner != id) owner = -2;
            else if (owner != -2) owner = id;
        }
    };
    if (s.has_main) inspect(s.main, 0);
    for (size_t i = 0; i < s.threads.size(); ++i) inspect(s.threads[i], int(i + 1));
    return owner;
}
// Validate against private class and heap tables. Swapping deques preserves
// the live Method pointers held by suspended frames.
struct SavPreparedClasses {
    std::deque<Class> classes;
    std::unordered_map<std::string, int> class_index;
};
struct SavPreflightScope {
    bool ready=false;
    SavPreparedClasses* prepared=nullptr;
    std::deque<Class> classes;
    std::unordered_map<std::string, int> class_index;
    std::deque<Obj> heap;
    std::vector<int> free_list;
    int alloc_since = VMS_HEAP(g_alloc_since);
    SavPreflightScope() {
        if(!host_render_lifecycle::epoch_changed(uint64_t(resver::g_epoch)+1))return;
        VMS_CL(g_classes).swap(classes); VMS_CL(g_class_index).swap(class_index);
        VMS_HEAP(g_heap).swap(heap); VMS_HEAP(g_free).swap(free_list); resver::bump_epoch(); heap_raw_rebuild(); native_prep_runtime::epoch_changed(resver::g_epoch); p7::pool().epoch_clear(resver::g_epoch);
        VMS_HEAP(g_heap).emplace_back();
        heap_raw_rebuild();
        ready=true;
    }
    ~SavPreflightScope() {
        if(!ready)return;
        // Always restore the live VM. The platform hook fail-closes its native
        // owner before reporting an error; no worker borrows these heap tables.
        if(!host_render_lifecycle::epoch_changed(uint64_t(resver::g_epoch)+1))
            log_line("RENDEROWNER preflight rollback: native owner unavailable");
        VMS_CL(g_classes).swap(classes); VMS_CL(g_class_index).swap(class_index);
        VMS_HEAP(g_heap).swap(heap); VMS_HEAP(g_free).swap(free_list); resver::bump_epoch(); heap_raw_rebuild(); native_prep_runtime::epoch_changed(resver::g_epoch); p7::pool().epoch_clear(resver::g_epoch);
        VMS_HEAP(g_alloc_since) = alloc_since;
        if(prepared) {
            classes.swap(prepared->classes);
            class_index.swap(prepared->class_index);
        }
    }
};
// Preflight finishes before stop_thread or replacing any live objects/stacks.
static bool validate_state(const SavState& s,bool use_saved_size=false,SavPreparedClasses* prepared=nullptr) {
    auto reject = [](const std::string& why) { log_line(std::string("SAVE invalid state: ") + why); return false; };
    if (!s.lifecycle.valid()) return reject("lifecycle");
    if(s.current>0&&size_t(s.current)<s.heap.size()) {
        const ScreenMeta m=screen_meta(s.heap[s.current].text);
        if(!logical_screen::valid(m.w,m.h)||(!use_saved_size&&(m.w!=VMS_RS(g_screen_w)||m.h!=VMS_RS(g_screen_h)))||
           s.fb.size()!=size_t(m.w)*m.h*3)return reject("logical canvas size mismatch; use the saved game's .screen setting (legacy default 240x320)");
    }
    if(s.version>=4 && (s.game_millis<0 || s.game_millis>INT64_MAX/1000 || !std::isfinite(s.clock_scale) || s.clock_scale<1 || s.clock_scale>16))return reject("game clock");
    if (s.heap.empty() || !s.has_main || s.heap[0].is_array || !s.heap[0].cls.empty()) return reject("heap/main");
    // Every valid free slot is already neither an array nor a class instance.
    // Check duplicates once; no hash lookup is needed per saved reference.
    if (!s.free_list.empty()) {
        std::vector<uint8_t> seen(s.heap.size(), 0);
        for (int r : s.free_list) {
            if (r <= 0 || size_t(r) >= s.heap.size() || seen[r] ||
                !s.heap[r].cls.empty() || s.heap[r].is_array) return reject("free list");
            seen[r] = 1;
        }
    }
    auto ref = [&](int r) { return r == 0 || (r > 0 && size_t(r) < s.heap.size() &&
        (s.heap[r].is_array || !s.heap[r].cls.empty())); };
    auto vals = [&](const std::vector<SavValue>& vs) { for (auto& v : vs) if (v.is_long > 1 || !ref(v.ref)) return false; return true; };
    auto tid = [&](int id) { return id >= 0 && size_t(id) <= s.threads.size(); };
    auto name = [&](const std::string& n) {
        if (n.empty() || n.size() > 65535 || n.find('\0') != std::string::npos || n.find('.') != std::string::npos) return false;
        return load_class_file(n, ClassLoadMode::Snapshot) >= 0;
    };
    if (!sav_display_roots(s)) return reject("display roots");
    std::unordered_map<std::string, const SavClass*> classes;
    for (auto& c : s.classes) {
        if (!classes.emplace(c.name, &c).second || c.init_state < 0 || c.init_state > 3 || !ref(c.init_error) || !vals(c.statics)) return reject("class metadata");
        if (c.init_state == 1 && !tid(sav_owner(s, c))) return reject("initialization owner");
        if (s.version >= 3 && c.init_state != 1 && c.init_owner != -1) return reject("unexpected initialization owner");
    }
    // Roots, IDs and class-table structure can be rejected before touching
    // the live heap epoch or invalidating prepared native resources.
    if(!host_render_lifecycle::barrier(m3g_raster_scope::Boundary::Save))return false;
    SavPreflightScope scope;
    if(!scope.ready)return false;
    for (auto& o : s.heap) {
        if (!vals(o.fields)) return reject("object fields");
        if (!o.cls.empty()) {
            if (!name(o.cls)) return reject("missing object class");
            if (size_t(VMS_CL(g_classes)[VMS_CL(g_class_index).at(o.cls)].instance_fields) != o.fields.size()) return reject(std::string(s.version < 3 ? "legacy field layout mismatch: " : "instance field layout mismatch: ") + o.cls);
        }
        if (o.width < 0 || o.height < 0 || (!o.pixels.empty() && (uint64_t(o.width) * uint64_t(o.height) * 3 != o.pixels.size())) ||
            (!o.alpha.empty() && uint64_t(o.width) * uint64_t(o.height) != o.alpha.size())) return reject("image dimensions");
        if (o.is_array) {
            size_t width = sav_array_width(o.array_desc);
            size_t count = o.elems.empty() ? o.array_length : o.elems.size();
            if (!width || count > uint32_t(INT32_MAX) || (!o.elems.empty() ? !vals(o.elems) : uint64_t(count) * width != o.array_data.size())) return reject("array payload");
            if (o.elems.empty() && sav_array_refs(o.array_desc)) {
                // Descriptor and packed length are already proven. Reference
                // words are always little-endian and need not be aligned.
                if (width != 4) return reject("array reference width");
                for (size_t i = 0; i < count; ++i) {
                    const uint8_t* p = o.array_data.data() + i * 4;
                    const uint32_t id = uint32_t(p[0]) | uint32_t(p[1]) << 8 |
                                        uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
                    if (!ref(int32_t(id))) return reject("array reference");
                }
            }
        } else if (o.array_length || !o.array_data.empty() || !o.elems.empty()) return reject("non-array payload");
    }
    for (auto& c : s.classes) {
        if (!name(c.name)) return reject("missing class: " + c.name);
        if (VMS_CL(g_classes)[VMS_CL(g_class_index).at(c.name)].statics.size() != c.statics.size()) return reject(std::string(s.version < 3 ? "legacy static layout mismatch: " : "static layout mismatch: ") + c.name);
        const auto& loaded = VMS_CL(g_classes)[VMS_CL(g_class_index).at(c.name)];
        if (s.version >= 3 && (sav_class_schema(loaded, false) != c.instance_schema || sav_class_schema(loaded, true) != c.static_schema)) return reject("class field schema changed: " + c.name);
        if (c.name == kLiteralRootsClass) {
            const Field* field = find_field(VMS_CL(g_class_index).at(c.name), "roots", "[Ljava/lang/String;");
            if (!field || size_t(field->slot) >= c.statics.size()) return reject("literal root field");
            const int root = c.statics[field->slot].ref;
            if (root) {
                const auto& array = s.heap[root];
                if (!array.is_array || array.array_desc != "[Ljava/lang/String;") return reject("literal root array");
                std::unordered_set<std::string> texts;
                bool ended = false;
                const size_t count = array.elems.empty() ? array.array_length : array.elems.size();
                for (size_t i = 0; i < count; ++i) {
                    const int r = array.elems.empty() ? sav_array_value(array.array_data.data() + i * 4, array.array_desc, 4).ref : array.elems[i].ref;
                    if (!r) { ended = true; continue; }
                    if (ended || s.heap[r].cls != "java/lang/String" || !texts.insert(s.heap[r].text).second)
                        return reject("literal root entry");
                }
            }
        }
    }
    auto thread = [&](const SavThread& t, int id) {
        if (t.state < int(ThreadState::Runnable) || t.state > int(ThreadState::Terminated) || !ref(t.ref) || !ref(t.monitor) || !ref(t.join_target) || !ref(t.unhandled) || t.restore_depth < 0) return false;
        auto java_thread = [&](int r) {
            if (!r) return true;
            if (s.heap[r].cls.empty()) return false;
            return find_field(VMS_CL(g_class_index).at(s.heap[r].cls), "vmState", "I") != nullptr;
        };
        if ((id != 0 && !t.ref) || !java_thread(t.ref) || !java_thread(t.join_target)) return false;
        const std::string waiting = sav_wait_name(s, t);
        if (t.state == int(ThreadState::Initializing)) {
            auto c = classes.find(waiting);
            if (c == classes.end() || c->second->init_state != 1 || sav_owner(s, *c->second) == id) return false;
        } else if (!waiting.empty() || (s.version < 3 && t.init_wait != -1)) return false;
        for (auto& f : t.frames) {
            if (!name(f.cls) || f.name.empty() || !ref(f.sync_monitor) || f.constructed.is_long > 1 || !ref(f.constructed.ref) || !vals(f.locals) || !vals(f.stack)) return false;
            int cid = VMS_CL(g_class_index).at(f.cls);
            Method* m = f.stub ? nullptr : find_method(cid, f.name, f.desc, true);
            if (f.stub && (f.name != "<clinit>" || f.desc != "()V" || f.init_class != f.cls || find_method(cid, "<clinit>", "()V", false))) return false;
            if (!f.stub && !m) return false;
            size_t code_size = f.stub ? 1 : m->code.size();
            if (f.pc < 0 || (code_size ? size_t(f.pc) >= code_size : f.pc != 0) || f.op_pc < 0 || (code_size ? size_t(f.op_pc) >= code_size : f.op_pc != 0) ||
                (!f.stub && f.locals.size() < size_t(std::max(0, int(m->max_locals))))) return false;
            if (!f.init_class.empty()) {
                auto c = classes.find(f.init_class);
                if (c == classes.end() || c->second->init_state != 1 || sav_owner(s, *c->second) != id) return false;
            } else if (f.init_super_pending) return false;
        }
        return true;
    };
    if (!thread(s.main, 0)) return reject("main thread");
    for (size_t i = 0; i < s.threads.size(); ++i) if (!thread(s.threads[i], int(i + 1))) return reject("worker thread");
    for (auto& c : s.classes) if (c.init_state == 1) {
        int id = sav_owner(s, c);
        const auto& t = id == 0 ? s.main : s.threads[id - 1];
        bool found = false;
        for (auto& f : t.frames) if (f.init_class == c.name) found = true;
        if (!found || t.state == int(ThreadState::Terminated)) return reject("missing initializer frame");
    }
    std::unordered_set<int> monitors;
    for (auto& m : s.monitors) {
        if (!m.ref || !ref(m.ref) || !monitors.insert(m.ref).second || m.depth < 0 ||
            (m.owner == -1 ? m.depth != 0 : (!tid(m.owner) || m.depth == 0))) return reject("monitor");
        for (int id : m.waiters) if (!tid(id)) return reject("monitor waiter");
    }
    for (auto& p : s.class_objects) if (!name(p.first) || !ref(p.second)) return reject("class object");
    auto pairs = [&](const std::vector<std::pair<int, int>>& ps, bool targets) {
        for (auto& p : ps) if (!p.first || !ref(p.first) || (targets && !ref(p.second))) return false;
        return true;
    };
    if (!pairs(s.gfx_color, false) || !pairs(s.gfx_tx, false) || !pairs(s.gfx_ty, false) || !pairs(s.gfx_target, true) || !pairs(s.offscreen, true)) return reject("graphics binding");
    for (auto& c : s.clips) if (!ref(c.ref)) return reject("clip");
    for (int r : s.serial) if (!r || !ref(r)) return reject("serial callback");
    // Retain only this restore's freshly parsed, fully checked metadata. Every
    // class must have saved statics so the new heap gets the actual saved
    // ConstantValue references. Incomplete states keep normal class loading
    // and initialize constants during apply.
    if(prepared) {
        bool complete=true;
        for(const auto& c:VMS_CL(g_classes)) if(!classes.count(c.name)){complete=false;break;}
        if(complete)scope.prepared=prepared;
    }
    return true;
}

static bool apply_frame(Frame& fr, const SavFrame& s) {
    if (s.cls.empty() || s.name.empty()) return false;
    int cid = ensure_class(s.cls);
    if (s.stub) {
        auto& m = VMS_CL(g_classes)[cid].init_stub;
        m.class_id = cid; m.name = "<clinit>"; m.desc = "()V"; m.code = {177};
        fr.method = &m;
    }
    else fr.method = find_method(cid, s.name, s.desc, true);
    if (!fr.method) return false;
    fr.pc = s.pc; fr.op_pc = s.op_pc; fr.sync_monitor = s.sync_monitor;
    fr.init_class = s.init_class.empty() || !VMS_CL(g_class_index).count(s.init_class) ? -1 : VMS_CL(g_class_index)[s.init_class];
    fr.sync_acquired = s.sync_acquired; fr.entry_checked = s.entry_checked;
    fr.return_object = s.return_object; fr.init_super_pending = s.init_super_pending;
    fr.constructed = unsav_value(s.constructed);
    fr.locals.clear(); for (auto& v : s.locals) fr.locals.push_back(unsav_value(v));
    fr.stack.clear(); for (auto& v : s.stack) fr.stack.push_back(unsav_value(v));
    return true;
}
static bool apply_thread(JavaThreadContext& t, const SavThread& s, const std::string& wait) {
    const int64_t now = VMS_EXEC(g_save_clock).ms, now_us = VMS_EXEC(g_save_clock).us;  // one restore instant
    t = JavaThreadContext{};
    t.ref = s.ref; t.state = ThreadState(s.state);
    auto deadline = [](int64_t clock, int64_t delta) { return delta > INT64_MAX - clock ? INT64_MAX : clock + delta; };
    t.wake = s.has_wake ? deadline(now, s.wake_delta) : 0;
    t.sleep_sample_due = s.has_sample ? deadline(now, s.sample_delta) : 0;
    t.wake_us = s.has_wake_us ? deadline(now_us, s.wake_us_delta) : 0;
    t.sleep_request = s.sleep_request; t.monitor = s.monitor; t.restore_depth = s.restore_depth;
    t.join_target = s.join_target; t.unhandled = s.unhandled; t.init_wait = wait.empty() ? -1 : VMS_CL(g_class_index).at(wait);
    t.reacquire = s.reacquire; t.interrupt_exception = s.interrupt_exception; t.begun = s.begun;
    t.executing = false;
    for (auto& frs : s.frames) {
        Frame fr;
        if (!apply_frame(fr, frs)) return false;
        t.frames.push_back(std::move(fr));
    }
    return true;
}
// Only legacy-default (240x320, including tagless J2S5) sessions migrate.
// A current explicit setting or verified source-size hint can repair the old
// host default; unknown games and already nondefault saves keep their geometry.
// This changes live host surfaces only. The J2S5 file and game-owned Images,
// Java fields, stacks and RMS are not rewritten.
static void restore_screen_fit(const ScreenMeta& saved,const canvas_resolution::Choice& selected) {
    if(saved.w!=240||saved.h!=320||!logical_screen::valid(selected.w,selected.h)||
       (selected.w==saved.w&&selected.h==saved.h))return;
    auto resized=[&](const std::vector<uint8_t>& src,int channels,uint8_t fill){
        std::vector<uint8_t> dst(size_t(selected.w)*selected.h*channels,fill);
        const int width=std::min(saved.w,selected.w),height=std::min(saved.h,selected.h);
        for(int y=0;y<height;++y)std::memcpy(dst.data()+size_t(y)*selected.w*channels,
            src.data()+size_t(y)*saved.w*channels,size_t(width)*channels);
        return dst;
    };
    VMS_RS(g_fb)=resized(VMS_RS(g_fb),3,0);
    std::unordered_set<int> buffers;
    for(const auto& kv:VMS_RS(g_offscreen)) {
        const int ref=kv.second;
        if(ref<=0||size_t(ref)>=VMS_HEAP(g_heap).size()||buffers.count(ref))continue;
        Obj& image=VMS_HEAP(g_heap)[ref];
        if(image.width!=saved.w||image.height!=saved.h||image.pixels.size()!=size_t(saved.w)*saved.h*3)continue;
        image.pixels=resized(image.pixels,3,255);
        if(!image.alpha.empty())image.alpha=resized(image.alpha,1,255);
        image.width=selected.w;image.height=selected.h;
        if(const Field* f=find_field(image.cls,"width","I"))image.fields[f->slot]=Value::of_i(selected.w);
        if(const Field* f=find_field(image.cls,"height","I"))image.fields[f->slot]=Value::of_i(selected.h);
        image_layout_dirty(ref);buffers.insert(ref);
    }
    // Retained GameCanvas Graphics otherwise keep their old default clip and
    // truncate a larger canvas. Preserve every explicitly narrowed clip.
    for(const auto& kv:VMS_RS(g_gfx_target))if(kv.second==0||buffers.count(kv.second)) {
        auto it=VMS_RS(g_clip).find(kv.first);if(it==VMS_RS(g_clip).end())continue;
        Clip& c=it->second;
        if(c.on&&c.x==0&&c.y==0&&c.w==saved.w&&c.h==saved.h){c.w=selected.w;c.h=selected.h;}
    }
    VMS_RS(g_screen_w)=selected.w;VMS_RS(g_screen_h)=selected.h;
    // Keep the saved DSB1 dimensions until the next ordinary host_events turn.
    // display_visibility then sends sizeChanged once under its normal reentry
    // guards, before painting; no Java callback runs inside state application.
    VMS_RS(g_repaint)=true;VMS_RS(g_fb_dirty)=true;
    log_line("CANVAS migrated="+std::to_string(saved.w)+"x"+std::to_string(saved.h)+
             " size="+std::to_string(selected.w)+"x"+std::to_string(selected.h)+
             " source="+selected.source+" boundary=legacy_default_live_only");
}
// Rebind saved Java rate owners before the first restored STARTED audio block.
// This scans existing objects only: no class initialization, allocation or Java calls.
static void restore_media_rates() {
    int controlClass=-1,playerClass=-1;
    for(const auto& entry:VMS_CL(g_class_index)) {
        if(entry.first=="javax/microedition/media/RateControlImpl") controlClass=entry.second;
        else if(entry.first=="javax/microedition/media/NativePlayer") playerClass=entry.second;
    }
    if(controlClass<0 || playerClass<0) return;
    if(VMS_CL(g_classes)[controlClass].init_state!=2) return;
    auto slot=[](int cls,const char* name,const char* desc,bool isStatic) {
        for(const auto& field:VMS_CL(g_classes)[cls].fields)
            if(field.name==name && field.desc==desc && field.is_static==isStatic) return field.slot;
        return -1;
    };
    int registrySlot=slot(controlClass,"controls","[Ljavax/microedition/media/RateControlImpl;",true);
    int ownerSlot=slot(controlClass,"owner","Ljavax/microedition/media/NativePlayer;",false);
    int rateSlot=slot(controlClass,"rate","I",false);
    int handleSlot=slot(playerClass,"handle","I",false),stateSlot=slot(playerClass,"state","I",false);
    const auto& statics=VMS_CL(g_classes)[controlClass].statics;
    if(registrySlot<0 || size_t(registrySlot)>=statics.size() || ownerSlot<0 || rateSlot<0 || handleSlot<0 || stateSlot<0) return;
    const int registry=statics[size_t(registrySlot)].ref;
    auto valid=[](int ref){return ref>0 && size_t(ref)<VMS_HEAP(g_heap).size();};
    if(!valid(registry) || !VMS_HEAP(g_heap)[registry].is_array || VMS_HEAP(g_heap)[registry].array_desc!="[Ljavax/microedition/media/RateControlImpl;") return;
    const auto& entries=VMS_HEAP(g_heap)[registry].elems;
    for(size_t i=0;i<entries.size() && i<64;++i) {
        int ref=entries.get(i).ref;
        if(!valid(ref) || VMS_HEAP(g_heap)[ref].cls!=controlClass) continue;
        const auto& fields=VMS_HEAP(g_heap)[ref].fields;
        if(size_t(ownerSlot)>=fields.size() || size_t(rateSlot)>=fields.size()) continue;
        int owner=fields[size_t(ownerSlot)].ref;
        int rate=fields[size_t(rateSlot)].i;
        if(rate<50000 || rate>200000) continue;
        if(!valid(owner) || VMS_HEAP(g_heap)[owner].cls!=playerClass) continue;
        const auto& player=VMS_HEAP(g_heap)[owner].fields;
        if(size_t(handleSlot)>=player.size() || size_t(stateSlot)>=player.size() || player[size_t(stateSlot)].i==0) continue;
        int handle=player[size_t(handleSlot)].i;
        if(handle>0) VMS_PLAT(g_audio).rate(handle,rate);
    }
}
// Reconstruct the exact bytes of the restored RecordStore, independently of
// the current SD card. The comparison runs once at its first subsequent write.
// A partially constructed or unrecognizable handle must be closed and reopened.
static void restore_rms_write_guard() {
    auto& guard = VMS_PLAT(g_rms_restore_guard);
    guard = {}; guard.active = true;
    auto found = VMS_CL(g_class_index).find("javax/microedition/rms/RecordStore");
    if (found == VMS_CL(g_class_index).end()) return;
    const auto& heap = VMS_HEAP(g_heap);
    auto field = [&](const Obj& o, const char* name, const char* desc) -> Value {
        const Field* f = find_field(o.cls, name, desc);
        return f && !f->is_static && f->slot >= 0 && size_t(f->slot) < o.fields.size()
            ? o.fields[f->slot] : Value{};
    };
    auto valid = [&](int ref) { return ref > 0 && size_t(ref) < heap.size(); };
    auto word = [](rms_suite_identity_detail::Sha256& hash, uint32_t n) {
        const uint8_t bytes[] = {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
        hash.update(bytes, sizeof(bytes));
    };
    for (const auto& o : heap) {
        if (o.cls != found->second || field(o, "references", "I").i <= 0) continue;
        const std::string name = read_string(field(o, "name", "Ljava/lang/String;").ref);
        const int recs = field(o, "recs", "Ljava/util/Vector;").ref;
        if (name.empty() || !valid(recs) || heap[recs].cls < 0) continue;
        const int rows = field(heap[recs], "elementData", "[Ljava/lang/Object;").ref;
        const int count = field(heap[recs], "elementCount", "I").i;
        const int next = field(o, "nextId", "I").i;
        if (!valid(rows) || heap[rows].array_desc != "[Ljava/lang/Object;" || count < 0 ||
            size_t(count) > heap[rows].elems.size() || next <= 0 || next - 1 != count) continue;
        const uint32_t version = field(o, "version", "I").i;
        const uint64_t modified = field(o, "modified", "J").l;
        rms_suite_identity_detail::Sha256 modern, legacy;
        bool legacy_possible = version == 0 && modified == 0, complete = true;
        for (uint32_t n : {0xd24d5332u, 1u, uint32_t(next), version, uint32_t(modified >> 32),
                           uint32_t(modified), uint32_t(count)}) word(modern, n);
        for (int i = 0; i < count; ++i) {
            const int ref = heap[rows].elems.get(i).ref;
            if (!ref) { word(modern, UINT32_MAX); legacy_possible = false; continue; }
            if (!valid(ref) || heap[ref].array_desc != "[B") { complete = false; break; }
            const auto& data = heap[ref].elems;
            word(modern, uint32_t(data.size()));
            if (data.size()) modern.update(data.read_bytes(), data.size());
            if (legacy_possible) {
                word(legacy, uint32_t(data.size()));
                if (data.size()) legacy.update(data.read_bytes(), data.size());
            }
        }
        if (complete) guard.expected[name] = {modern.finish(), legacy_possible ? legacy.finish() : ""};
    }
}
struct SavRestoreInstant { int64_t ms, us; };
struct SavApplyTiming { int64_t preflight_us=0; bool metadata_reused=false; };
static bool apply_state(const SavState& s,bool use_saved_size=false,SavApplyTiming* timing=nullptr,
                        const SavRestoreInstant* instant=nullptr) {
    const int64_t preflight_begin=paint_clock_us();
    SavPreparedClasses prepared;
    if (!validate_state(s,use_saved_size,&prepared)) return false;
    if(timing){timing->preflight_us=paint_clock_us()-preflight_begin;timing->metadata_reused=!prepared.classes.empty();}
    if(!host_render_lifecycle::barrier(m3g_raster_scope::Boundary::Save)||!host_render_lifecycle::epoch_changed(uint64_t(resver::g_epoch)+1))return false;
    input_window_reset(); // The incoming state owns a different set of input observations.
    if (instant) {
        auto& clock = VMS_EXEC(g_save_clock);
        clock.valid = false;
        clock.ms = instant->ms;
        clock.us = instant->us;
    }
    std::unordered_set<std::string> names;
    if (prepared.classes.empty()) {
        for (auto& c : s.classes) if (!c.name.empty()) names.insert(c.name);
        for (auto& o : s.heap) if (!o.cls.empty()) names.insert(o.cls);
        auto note_frame = [&](const SavFrame& fr) { if (!fr.cls.empty()) names.insert(fr.cls); if (!fr.init_class.empty()) names.insert(fr.init_class); };
        if (s.has_main) for (auto& fr : s.main.frames) note_frame(fr);
        for (auto& t : s.threads) for (auto& fr : t.frames) note_frame(fr);
    }
    // Preflight passed before changing live geometry or stopping threads.
    // Apply the exact saved geometry first; the restore entry point may then
    // migrate a legacy-default host surface using a trusted current choice.
    if(use_saved_size) {
        const ScreenMeta meta=screen_meta(s.heap[s.current].text);
        VMS_RS(g_screen_w)=meta.w;VMS_RS(g_screen_h)=meta.h;
        log_line("CANVAS size="+std::to_string(meta.w)+"x"+std::to_string(meta.h)+" source=instant_state");
    }
    stop_thread();
    VMS_PLAT(g_rms_suite) = s.rms; VMS_PLAT(g_rms_import_legacy) = false;
    VMS_EXEC(g_execution_profile).reset();VMS_HEAP(g_frame_buffer_pool).clear();VMS_HEAP(g_primitive_buffers).clear();
    VMS_HEAP(g_gc_mark_scratch).clear();VMS_HEAP(g_gc_work_scratch).clear();
    VMS_CL(g_classes).clear(); VMS_CL(g_class_index).clear();
    VMS_HEAP(g_heap).assign(1, Obj{}); VMS_HEAP(g_free).clear(); resver::bump_epoch(); native_prep_runtime::epoch_changed(resver::g_epoch); p7::pool().epoch_clear(resver::g_epoch); // P2.5 restore
    g_failed_game_heap=false; // The previous heap is gone, not merely swapped for preflight.
    VMS_RS(g_gfx_color).clear(); VMS_RS(g_gfx_target).clear(); VMS_RS(g_gfx_tx).clear(); VMS_RS(g_gfx_ty).clear(); VMS_RS(g_clip).clear(); VMS_RS(g_offscreen).clear();
    VMS_RS(g_current) = VMS_RS(g_display) = VMS_EXEC(g_midlet) = VMS_RS(g_shown) = VMS_RS(g_alert_return) = 0;
    if(!prepared.classes.empty()) {
        VMS_CL(g_classes).swap(prepared.classes);
        VMS_CL(g_class_index).swap(prepared.class_index);
    } else for (auto& name : names) ensure_class(name);
    for (auto& sc : s.classes) {
        auto it = VMS_CL(g_class_index).find(sc.name);
        if (it == VMS_CL(g_class_index).end()) continue;
        Class& c = VMS_CL(g_classes)[it->second];
        c.init_state = sc.init_state; c.init_error = sc.init_error; c.init_owner = nullptr;
        size_t n = std::min(c.statics.size(), sc.statics.size());
        for (size_t i = 0; i < n; ++i) c.statics[i] = unsav_value(sc.statics[i]);
    }
    VMS_HEAP(g_heap).assign(s.heap.size(), Obj{});
    for (size_t i = 0; i < s.heap.size(); ++i) {
        const SavObj& src = s.heap[i];
        Obj& o = VMS_HEAP(g_heap)[i];
        if (!src.cls.empty()) {
            const auto cls = VMS_CL(g_class_index).find(src.cls);
            if (cls != VMS_CL(g_class_index).end()) o.cls = cls->second;
        }
        int slots = o.cls >= 0 ? VMS_CL(g_classes)[o.cls].instance_fields : 0;
        o.fields.assign(std::max(slots, (int)src.fields.size()), Value{});
        for (size_t k = 0; k < src.fields.size() && k < o.fields.size(); ++k) o.fields[k] = unsav_value(src.fields[k]);
        o.sync_fields_fast();
        o.text = src.text; o.array_desc = src.array_desc; o.is_array = src.is_array;
        o.is_object_array = src.is_array && src.array_desc == "[Ljava/lang/Object;";
        if (src.is_array) {
            size_t count = src.elems.empty() ? src.array_length : src.elems.size();
            if (!o.elems.reset(src.array_desc, count)) return false;
            if (src.elems.empty()) {
                if (!o.elems.load_from_little_endian(src.array_data.data(), src.array_data.size())) return false;
            } else {
                for (size_t k = 0; k < count; ++k) o.elems.set(k, unsav_value(src.elems[k]));
            }
        }
        o.pixels = src.pixels; o.alpha = src.alpha; o.width = src.width; o.height = src.height;
        if (!o.pixels.empty()) { o.image_layout_version = o.image_content_version = resver::tick(); ++resver::g_stats.image_layout; }
    }
    VMS_HEAP(g_free) = s.free_list;
    heap_raw_rebuild();
    VMS_HEAP(g_gc_free_slots_vacant) = std::none_of(s.free_list.begin(),s.free_list.end(),gc_slot_live);
    // Class preparation can create temporary literal roots before replacing
    // the heap. New J2S5 snapshots restore the ordinary saved static array;
    // legacy J2S5 has no such class and must not retain a temporary heap handle.
    VMS_CL(g_literal_cache) = LiteralCache{};
    bool saved_literal_roots = false;
    for (const auto& c : s.classes) if (c.name == kLiteralRootsClass) saved_literal_roots = true;
    if (!saved_literal_roots && VMS_CL(g_class_index).count(kLiteralRootsClass)) {
        const int cid = VMS_CL(g_class_index).at(kLiteralRootsClass);
        if (const Field* f = find_field(cid, "roots", "[Ljava/lang/String;")) VMS_CL(g_classes)[cid].statics[f->slot] = Value{};
    }
    if (s.has_main && !apply_thread(VMS_EXEC(g_main_thread), s.main, sav_wait_name(s, s.main))) return false;
    VMS_EXEC(g_threads).clear();
    for (auto& st : s.threads) { VMS_EXEC(g_threads).emplace_back(); if (!apply_thread(VMS_EXEC(g_threads).back(), st, sav_wait_name(s, st))) return false; }
    std::vector<JavaThreadContext*> ids;
    ids.push_back(&VMS_EXEC(g_main_thread));
    for (auto& t : VMS_EXEC(g_threads)) ids.push_back(&t);
    auto thread_at = [&](int id) -> JavaThreadContext* { return id >= 0 && id < (int)ids.size() ? ids[id] : nullptr; };
    for (auto& c : s.classes) if (c.init_state == 1)
        VMS_CL(g_classes)[VMS_CL(g_class_index).at(c.name)].init_owner = thread_at(sav_owner(s, c));
    VMS_EXEC(g_monitors).clear();
    for (auto& m : s.monitors) {
        Monitor mon; mon.owner = thread_at(m.owner); mon.depth = m.depth;
        for (int id : m.waiters) if (auto* t = thread_at(id)) mon.waiters.push_back(t);
        VMS_EXEC(g_monitors)[m.ref] = std::move(mon);
    }
    VMS_CL(g_class_objects).clear();
    for (auto& kv : s.class_objects) VMS_CL(g_class_objects)[kv.first] = kv.second;
    for (auto& kv : s.gfx_color) VMS_RS(g_gfx_color)[kv.first] = kv.second;
    for (auto& kv : s.gfx_target) VMS_RS(g_gfx_target)[kv.first] = kv.second;
    for (auto& kv : s.gfx_tx) VMS_RS(g_gfx_tx)[kv.first] = kv.second;
    for (auto& kv : s.gfx_ty) VMS_RS(g_gfx_ty)[kv.first] = kv.second;
    for (auto& kv : s.offscreen) VMS_RS(g_offscreen)[kv.first] = kv.second;
    for (auto& c : s.clips) VMS_RS(g_clip)[c.ref] = Clip{c.x, c.y, c.w, c.h, c.on};
    VMS_EXEC(g_midlet) = s.midlet; VMS_RS(g_current) = s.current; VMS_RS(g_display) = s.display; VMS_RS(g_shown) = s.shown; VMS_RS(g_alert_return) = s.alert_return;
    const int64_t now = VMS_EXEC(g_save_clock).ms;
    VMS_RS(g_alert_deadline) = s.has_alert ? (s.alert_deadline_delta > INT64_MAX - now ? INT64_MAX : now + s.alert_deadline_delta) : 0;
    VMS_RS(g_alert_remaining) = s.alert_remaining;
    VMS_PLAT(g_rms_suite) = s.rms;
    if (s.fb.size() == (size_t)VMS_RS(g_screen_w) * (size_t)VMS_RS(g_screen_h) * 3) VMS_RS(g_fb) = s.fb;
    else {
        VMS_RS(g_fb).assign((size_t)VMS_RS(g_screen_w) * (size_t)VMS_RS(g_screen_h) * 3, 0);
        const size_t n = std::min(VMS_RS(g_fb).size(), s.fb.size());
        if (n) std::memcpy(VMS_RS(g_fb).data(), s.fb.data(), n);
    }
    VMS_EXEC(g_serial_calls).clear();cont_new_epoch(); // restored tasks are a new epoch, their order is untracked
    for (int r : s.serial) VMS_EXEC(g_serial_calls).push_back(r);
    VMS_PLAT(g_pressed_keys).clear(); VMS_PLAT(g_command_keys).clear(); VMS_PLAT(g_key_states) = 0;
    // Host presses are not resumed. Otherwise a saved held GameCanvas key
    // survives without a matching release event after continuing the game.
    for (size_t ref = 1; ref < VMS_HEAP(g_heap).size(); ++ref) reset_game_keys(int(ref));
    VMS_HEAP(g_array_payload_live) = 0;
    for (auto& o : VMS_HEAP(g_heap)) if (o.is_array) VMS_HEAP(g_array_payload_live) += o.elems.payload_bytes();
    VMS_HEAP(g_array_payload_peak) = std::max(VMS_HEAP(g_array_payload_peak), VMS_HEAP(g_array_payload_live));
    // Restore lifecycle only after validating the entire incoming snapshot.
    // In particular, never carry a retiring VM's resume request into this one.
    const bool paused = s.lifecycle.paused();
    VMS_EXEC(g_midlet_state) = paused ? MidletState::Paused : MidletState::Active;
    VMS_PLAT(g_host_paused) = s.lifecycle.owner == j2s5::PauseOwner::Host;
    VMS_EXEC(g_midlet_resume) = s.lifecycle.resume_requested;
    if (paused && s.has_alert) {
        VMS_RS(g_alert_remaining) = std::max<int64_t>(0, s.alert_deadline_delta);
        VMS_RS(g_alert_deadline) = 0;
    } else if (!paused && !s.has_alert) {
        // An active game saved under L3 had its timer suspended by the
        // overlay. It will not receive lifecycle_resume after restoration.
        resume_alert_deadline(now);
    }
    VMS_PLAT(g_host_frozen236)=false;VMS_PLAT(g_host_freeze_started236)=0; VMS_EXEC(g_notify_destroyed) = VMS_EXEC(g_notify_paused) = false;
    // Preserve the game's epoch, but relearn its rate from the restored loop.
    // Earlier releases could save an unproven 8x rate that suppresses all waits.
    VMS_EXEC(g_game_clock).start(VMS_EXEC(g_save_clock).us,s.game_millis,1.0);
    if (paused) VMS_EXEC(g_game_clock).pause(VMS_EXEC(g_save_clock).us, true);
    // P8.4 (P8-BUG-01): the current per-game speed (speed.cfg, already in g_speed_cap) wins; J2S5 carries no
    // speed value. game_millis is kept and the clock is re-aligned at scale 1 for the current rate.
    log_line("SPEEDRESTORE game_millis="+std::to_string(s.game_millis)+" saved_clock_scale="+std::to_string(s.clock_scale)+
             " saved_speed="+(s.clock_scale>1.0001?"capped":"unknown")+" current_speed="+host_speed::log_name(VMS_EXEC(g_speed_cap))+
             " new_clock_scale="+std::to_string(VMS_EXEC(g_game_clock).scale)+" source=speed.cfg");
    g_p84_sleep = {}; g_p84_sleep.left = 120;
    VMS_EXEC(g_game_clock_mode)=VMS_EXEC(g_speed_cap);
    VMS_EXEC(g_game_clock_inherited)=true;
    speed_reset_learning();
    VMS_EXEC(g_running_thread) = nullptr; VMS_EXEC(g_active_stack) = nullptr; VMS_HEAP(g_root_stacks).clear(); native_roots_reset();
    // Snapshots contain the pending Java invoke, never a native event stack.
    VMS_EXEC(g_exec_ctx).event_callback_owner=nullptr;
    VMS_EXEC(g_exec_ctx).active_paint_canvas=0;
    VMS_EXEC(g_main_thread).service_repaints_deferred=false;
    for(auto& thread:VMS_EXEC(g_threads))thread.service_repaints_deferred=false;
    update_thread_live();
    VMS_RS(g_repaint) = true; VMS_RS(g_fb_dirty) = true;
    // Stop the output sink before attaching players. Engine::restore resets
    // its own pause bit, so restore that bit too before the next pump.
    if (paused) audio_suspend(true);
    const int audio_restored = VMS_PLAT(g_audio).restore(s.audio);
    if (paused) VMS_PLAT(g_audio).pause(true);
    restore_rms_write_guard();
    restore_media_rates();
    if (!paused) audio_suspend(false);
    log_line("SAVE audio players=" + std::to_string(s.audio.size()) + " restored=" + std::to_string(audio_restored) +
             " loaded=" + std::to_string(VMS_PLAT(g_audio).loadedPlayers()) + " started=" + std::to_string(VMS_PLAT(g_audio).activePlayers()));
    reset_runtime_stats();
    return VMS_EXEC(g_midlet) > 0 && VMS_RS(g_current) > 0;
}

J2ME_ISP_DECL_LAUNCHED_PATH
// S7 remains observational for ordinary suspended Java/serial state and other
// diagnostic flags. Only pending audio ends are refused below: J2S5 does not
// serialize that queue, so committing would lose END_OF_MEDIA on restore.
// snapshot_freezable / SnapshotCheckStats live in src/p2s5_rootscope.inc.
// Single-pass direct J2S6 serializer from live VM state: produces byte-for-byte
// identical output to capture_state() + encode_state() + api_state_envelope::encode()
// without deep-copying the heap or reallocating the output buffer.
static bool capture_live_state_j2s5_buffer(const std::string& jar, std::string& out_bytes,
                                           std::string& out_jar_fp,
                                           size_t& out_heap, size_t& out_threads, size_t& out_audio) {
    out_heap = out_threads = out_audio = 0;
    j2s5::Lifecycle lifecycle;
    if (!capture_lifecycle(lifecycle)) return false;
    for (const auto& t : VMS_EXEC(g_threads)) if (t.state == ThreadState::Terminated && t.executing) {
        log_line("SAVE invalid state: terminated worker is still executing"); return false;
    }
    const auto& heap = VMS_HEAP(g_heap);
    const auto& classes_live = VMS_CL(g_classes);
    if (VMS_RS(g_current) > 0 && size_t(VMS_RS(g_current)) < heap.size()) {
        ScreenMeta m = screen_meta(VMS_HEAP(g_heap)[VMS_RS(g_current)].text);
        if (m.w != VMS_RS(g_screen_w) || m.h != VMS_RS(g_screen_h)) m.notified = false;
        m.w = VMS_RS(g_screen_w); m.h = VMS_RS(g_screen_h); screen_meta_set(VMS_RS(g_current), m);
    }
    speed_sync_clock();
    const int64_t game_millis = speed_period_us() || VMS_EXEC(g_game_clock_inherited)
        ? VMS_EXEC(g_game_clock).value_us(save_now_us()) / 1000 : now_ms();
    const double clock_scale = speed_period_us() ? VMS_EXEC(g_game_clock).scale : 1.0;
    if (game_millis < 0 || game_millis > INT64_MAX / 1000 || !std::isfinite(clock_scale) ||
        clock_scale < 1.0 || clock_scale > 16.0) return false;

    // Display roots preflight directly on live heap (identical to sav_display_roots).
    const int midlet = VMS_EXEC(g_midlet), current = VMS_RS(g_current), display = VMS_RS(g_display);
    const int shown = VMS_RS(g_shown), alert_return = VMS_RS(g_alert_return);
    if (midlet <= 0 || current <= 0) {
        log_line("SAVE refused: no recoverable display roots"); return false;
    }
    for (int ref : {midlet, current, display, shown, alert_return}) {
        if (ref) {
            if (ref < 0 || size_t(ref) >= heap.size() || heap[size_t(ref)].is_array ||
                heap[size_t(ref)].cls < 0 || size_t(heap[size_t(ref)].cls) >= classes_live.size() ||
                classes_live[size_t(heap[size_t(ref)].cls)].name.empty()) {
                log_line("SAVE refused: no recoverable display roots"); return false;
            }
        }
    }

    // Validate arrays & estimate exact payload size before allocating one single buffer.
    size_t heap_bytes = 4;
    for (size_t i = 0; i < heap.size(); ++i) {
        const Obj& o = heap[i];
        const size_t cls_len = (o.cls >= 0 && size_t(o.cls) < classes_live.size()) ? classes_live[size_t(o.cls)].name.size() : 0;
        size_t arr_bytes = 0;
        if (o.is_array) {
            const size_t width = sav_array_width(o.array_desc);
            if (!width) return false;
            arr_bytes = o.elems.payload_bytes();
            if (arr_bytes != uint64_t(o.elems.size()) * width) return false;
        }
        heap_bytes += 4 + cls_len + 4 + o.fields.size() * 17 + 4 + o.text.size() + 4 + o.array_desc.size()
                    + 1 + 4 + 4 + arr_bytes + 4 + o.pixels.size() + 4 + o.alpha.size() + 8;
        if (heap_bytes > api_state_envelope::limit) return false;
    }

    // Small metadata tables (classes, threads, monitors, gfx bindings, audio).
    std::vector<SavClass> classes;
    classes.reserve(classes_live.size());
    for (const auto& c : classes_live) {
        SavClass sc;
        sc.name = c.name;
        sc.instance_schema = sav_class_schema(c, false);
        sc.static_schema = sav_class_schema(c, true);
        sc.init_state = c.init_state; sc.init_error = c.init_error;
        sc.init_owner = sav_thread_index(static_cast<JavaThreadContext*>(c.init_owner));
        sc.statics.reserve(c.statics.size());
        for (const auto& v : c.statics) sc.statics.push_back(sav_value(v));
        classes.push_back(std::move(sc));
    }
    std::sort(classes.begin(), classes.end(), [](const SavClass& x, const SavClass& y) { return x.name < y.name; });

    SavThread main_thr = sav_thread(VMS_EXEC(g_main_thread));
    std::vector<SavThread> threads;
    threads.reserve(VMS_EXEC(g_threads).size());
    for (const auto& t : VMS_EXEC(g_threads)) threads.push_back(sav_thread(t));

    std::vector<SavMonitor> monitors;
    monitors.reserve(VMS_EXEC(g_monitors).size());
    for (const auto& kv : VMS_EXEC(g_monitors)) {
        SavMonitor m; m.ref = kv.first; m.owner = sav_thread_index(kv.second.owner); m.depth = kv.second.depth;
        m.waiters.reserve(kv.second.waiters.size());
        for (auto* wt : kv.second.waiters) m.waiters.push_back(sav_thread_index(wt));
        monitors.push_back(std::move(m));
    }
    std::sort(monitors.begin(), monitors.end(), [](const SavMonitor& a, const SavMonitor& b) { return a.ref < b.ref; });

    // Compact finished worker threads (exact same rules as sav_compact_finished_threads).
    {
        std::vector<int> ids(threads.size() + 1, -1); ids[0] = 0;
        size_t kept = 0, removed = 0;
        auto reject = [](const char* why) { log_line(std::string("SAVE invalid state: ") + why); return false; };
        for (size_t i = 0; i < threads.size(); ++i) {
            const auto& t = threads[i];
            if (t.state != int(ThreadState::Terminated)) { ids[i + 1] = int(++kept); continue; }
            if (!t.begun || !t.frames.empty() || t.monitor || t.join_target || t.restore_depth < 0 ||
                t.reacquire || t.interrupt_exception || t.has_wake || t.init_wait != -1 || !t.init_wait_class.empty() ||
                t.ref <= 0 || size_t(t.ref) >= heap.size() || t.unhandled < 0 || size_t(t.unhandled) >= heap.size())
                return reject("terminated worker has continuation, ownership, or invalid identity");
            ++removed;
        }
        if (removed) {
            auto retained = [&](int id, bool optional) {
                return (optional && id == -1) || (id >= 0 && size_t(id) < ids.size() && ids[size_t(id)] >= 0);
            };
            for (const auto& c : classes) if (!retained(c.init_owner, true)) return reject("terminated or invalid class initialization owner");
            for (const auto& m : monitors) {
                if (!retained(m.owner, true)) return reject("terminated or invalid monitor owner");
                for (int id : m.waiters) if (!retained(id, false)) return reject("terminated or invalid monitor waiter");
            }
            for (auto& c : classes) if (c.init_owner >= 0) c.init_owner = ids[size_t(c.init_owner)];
            for (auto& m : monitors) {
                if (m.owner >= 0) m.owner = ids[size_t(m.owner)];
                for (int& id : m.waiters) id = ids[size_t(id)];
            }
            std::vector<SavThread> live_threads; live_threads.reserve(kept);
            for (auto& t : threads) if (t.state != int(ThreadState::Terminated)) live_threads.push_back(std::move(t));
            threads.swap(live_threads);
            log_line("SAVE threads compacted=" + std::to_string(removed) + " kept=" + std::to_string(kept) + " reason=finished_without_continuation");
        }
    }

    std::vector<std::pair<std::string, int>> class_objects(VMS_CL(g_class_objects).begin(), VMS_CL(g_class_objects).end());
    std::vector<std::pair<int, int>> gfx_color(VMS_RS(g_gfx_color).begin(), VMS_RS(g_gfx_color).end());
    std::vector<std::pair<int, int>> gfx_target(VMS_RS(g_gfx_target).begin(), VMS_RS(g_gfx_target).end());
    std::vector<std::pair<int, int>> gfx_tx(VMS_RS(g_gfx_tx).begin(), VMS_RS(g_gfx_tx).end());
    std::vector<std::pair<int, int>> gfx_ty(VMS_RS(g_gfx_ty).begin(), VMS_RS(g_gfx_ty).end());
    std::vector<std::pair<int, int>> offscreen(VMS_RS(g_offscreen).begin(), VMS_RS(g_offscreen).end());
    std::vector<SavState::SavClip> clips;
    clips.reserve(VMS_RS(g_clip).size());
    for (const auto& kv : VMS_RS(g_clip)) clips.push_back({kv.first, kv.second.x, kv.second.y, kv.second.w, kv.second.h, kv.second.on});
    std::sort(class_objects.begin(), class_objects.end());
    for (auto* xs : {&gfx_color, &gfx_target, &gfx_tx, &gfx_ty, &offscreen}) std::sort(xs->begin(), xs->end());
    std::sort(clips.begin(), clips.end(), [](const SavState::SavClip& a, const SavState::SavClip& b) { return a.ref < b.ref; });

    std::vector<j2me_audio::SavedPlayer> audio;
    for (auto& player : VMS_PLAT(g_audio).capture()) if (!VMS_PLAT(g_tones).count(player.handle)) audio.push_back(std::move(player));

    if (audio.size() > 64) return false;
    const bool has_alert = VMS_RS(g_alert_deadline) != 0;
    const int64_t alert_deadline_delta = has_alert ? VMS_RS(g_alert_deadline) - save_now_ms() : 0;
    const int64_t alert_remaining = VMS_RS(g_alert_remaining);
    const std::string& rms = VMS_PLAT(g_rms_suite);
    const auto& fb = VMS_RS(g_fb);

    // Use the same wire walk for sizing and writing. A fixed padding
    // estimate missed large monitor, frame, binding and clip tables: crossing
    // capacity near the end could double allocation and copy the whole heap.
    auto write_tail = [&](auto& w) {
        w.u32(uint32_t(VMS_HEAP(g_free).size()));
        for (int r : VMS_HEAP(g_free)) w.i32(r);
        w.u32(uint32_t(classes.size()));
        for (const auto& c : classes) {
            w.str(c.name); w.str(c.instance_schema); w.str(c.static_schema);
            w.i32(c.init_state); w.i32(c.init_error); w.i32(c.init_owner); w.vals(c.statics);
        }
        w.u8(1); // has_main
        j2s5::write_thread(w, main_thr);
        w.u32(uint32_t(threads.size()));
        for (const auto& t : threads) j2s5::write_thread(w, t);
        w.u32(uint32_t(monitors.size()));
        for (const auto& m : monitors) {
            w.i32(m.ref); w.i32(m.owner); w.i32(m.depth);
            w.u32(uint32_t(m.waiters.size()));
            for (int id : m.waiters) w.i32(id);
        }
        w.u32(uint32_t(class_objects.size()));
        for (const auto& kv : class_objects) { w.str(kv.first); w.i32(kv.second); }
        auto write_pairs = [&](const std::vector<std::pair<int, int>>& xs) {
            w.u32(uint32_t(xs.size()));
            for (const auto& kv : xs) { w.i32(kv.first); w.i32(kv.second); }
        };
        write_pairs(gfx_color); write_pairs(gfx_target); write_pairs(gfx_tx); write_pairs(gfx_ty); write_pairs(offscreen);
        w.u32(uint32_t(clips.size()));
        for (const auto& c : clips) { w.i32(c.ref); w.i32(c.x); w.i32(c.y); w.i32(c.w); w.i32(c.h); w.u8(c.on ? 1 : 0); }
        w.i32(midlet); w.i32(current); w.i32(display); w.i32(shown); w.i32(alert_return);
        w.u8(has_alert ? 1 : 0); w.i64(alert_deadline_delta); w.i64(alert_remaining);
        w.str(rms);
        w.raw(fb.data(), fb.size());
        w.u32(uint32_t(VMS_EXEC(g_serial_calls).size()));
        for (int r : VMS_EXEC(g_serial_calls)) w.i32(r);
        j2s5::write_audio_header(w, lifecycle, uint32_t(audio.size()));
        for (const auto& p : audio) {
            w.i32(p.handle); w.i32(p.state); w.i32(p.volume); w.i32(p.loops); w.i32(p.remaining);
            w.i64(int64_t(p.frame)); w.u8(p.midi ? 1 : 0); w.u32(p.pcmRate); w.i32(p.pcmChannels);
            w.raw(reinterpret_cast<const uint8_t*>(p.pcm.data()), p.pcm.size() * sizeof(int16_t));
            w.u32(uint32_t(p.events.size()));
            for (const auto& e : p.events) { w.i64(int64_t(e.at)); w.u32(e.order); w.u32(e.tempo); w.u8(e.status); w.u8(e.a); w.u8(e.b); }
        }
    };
    j2s5::WireSize tail;
    write_tail(tail);
    const uint64_t total = api_state_envelope::header_size + 24u + jar.size() + heap_bytes + tail.bytes;
    if (total > api_state_envelope::limit) return false;

    BinW w;
    w.reserve(size_t(total));
    w.b.resize(api_state_envelope::header_size, '\0');
    w.b.append("J2S5", 4);
    w.str(jar);
    w.i64(game_millis);
    w.i64(int64_t(clock_scale * 1000000));
    w.u32(uint32_t(heap.size()));
    static const std::string kEmptyStr;
    for (size_t i = 0; i < heap.size(); ++i) {
        const Obj& o = heap[i];
        w.str((o.cls >= 0 && size_t(o.cls) < classes_live.size()) ? classes_live[size_t(o.cls)].name : kEmptyStr);
        w.u32(uint32_t(o.fields.size()));
        for (const auto& v : o.fields) w.val_raw(v.i, v.ref, v.l, uint8_t(v.is_long ? 1 : 0));
        w.str(o.text);
        w.str(o.array_desc);
        w.u8(o.is_array ? 1 : 0);
        if (o.is_array) {
            const size_t nbytes = o.elems.payload_bytes();
            w.u32(uint32_t(o.elems.size()));
            w.u32(uint32_t(nbytes));
            o.elems.append_to_little_endian(w.b);
        } else {
            w.u32(0);
            w.u32(0);
        }
        w.raw(o.pixels.data(), o.pixels.size());
        w.raw(o.alpha.data(), o.alpha.size());
        w.i32(o.width);
        w.i32(o.height);
    }
    write_tail(w);

    out_jar_fp = sav_suite_fingerprint(rms);
    out_heap = heap.size();
    out_threads = threads.size();
    out_audio = audio.size();
    out_bytes.swap(w.b);
    return true;
}

static bool encode_live_state_j2s6(const std::string& jar, std::string& out_bytes,
                                   size_t& out_heap, size_t& out_threads, size_t& out_audio) {
    std::string jar_fp, error;
    if (!capture_live_state_j2s5_buffer(jar, out_bytes, jar_fp, out_heap, out_threads, out_audio)) return false;
    return api_state_envelope::encode_in_place_v2(api_sets::active_id, jar_fp, out_bytes, error);
}

static bool save_instant_state(const std::string& jar, bool* audio_pending = nullptr,
                              const std::string& expected_midlet={}, bool* other_midlet=nullptr,
                              uint64_t* queued_request=nullptr, bool* slot_changed=nullptr) {
    if(queued_request)*queued_request=0;
    if(slot_changed)*slot_changed=false;
    if(audio_pending)*audio_pending=false;
    if(other_midlet)*other_midlet=false;
    if(startup_state_blocked()){log_line("STARTUP save_refused reason=initialization_pending");return false;}
    if(r4::state.active){log_line("R4 save unsupported before I/O");return false;}
    const int64_t save_t0 = paint_clock_us();
    if(!host_render_lifecycle::barrier(m3g_raster_scope::Boundary::Save)){log_line("SAVE deferred: renderer not quiescent");return false;}
    native_prep_runtime::Pause prep_pause;
    p7::pool().drain(); // P7.2: workers quiesced before J2S5 capture
    if (jar.empty() || VMS_EXEC(g_midlet) <= 0) return false;
    // The accessor fences both in-flight and not-yet-submitted P7 audio work.
    // Never consume callbacks while frozen, or capture/touch files on refusal.
    if(VMS_PLAT(g_audio).pendingEnds()) {
        if(audio_pending)*audio_pending=true;
        log_line("SAVE deferred reason=audio_pending_ends retry_after_resume=1 capture=0 io=0");
        return false;
    }
    S0_HOOK(s0_assert_snapshot_safe());
    { std::string reasons; ++g_snap_check.checks;
      if (snapshot_freezable(reasons)) { ++g_snap_check.freezable; log_line("SAVE check freezable=1 gpu_fence=untracked"); }
      else { ++g_snap_check.would_refuse; log_line("SAVE check freezable=0 reasons="+reasons+" would_refuse=1 action=observe_only"); } }
    if (VMS_RS(g_current) <= 0) { log_line("SAVE refused: no current display"); return false; }
    using R=InstantStateReadiness;
    const auto& identity=VMS_PLAT(g_rms_suite);
    const auto paths = instant_slot_paths(jar,identity);
    const auto& path = paths.keyed;
    host_io_hook::flush_domain(host_io_hook::InstantSave);
    const int64_t inspect_t0 = paint_clock_us();
    bool pre_hit = false, keyed_present=false;
    const auto async_commit = host_io_hook::submit_p1();
    InstantWriteGuard guard;
    auto inspect_owned=[&](const std::string& file, InstantWriteGuard::Revision* approved=nullptr){
        if (verified_slot_matches(file, identity, expected_midlet, approved)) {
            pre_hit = true;
            return R::Ready;
        }
        return inspect_instant_file(file,identity,nullptr,nullptr,instant_slots::other_basename(paths,file),expected_midlet,{},approved);
    };
    auto other_application=[&]{
        if(other_midlet)*other_midlet=true;
        log_line("SAVE refused: slot belongs to another application");
        return false;
    };
    for (size_t i=0;i<InstantWriteGuard::count;++i) {
        const std::string suffix=InstantWriteGuard::suffixes[i];
        const std::string target = path + suffix;
        if (!suffix.empty()) {
            struct stat st{};
            errno = 0;
            if (stat(target.c_str(), &st) != 0 && errno == ENOENT) continue;
        }
        const auto owner = inspect_owned(target,&guard.files[i]);
        if (owner == R::WrongMidlet) return other_application();
        if (owner != R::Ready && owner != R::Missing) return false;
        if (owner == R::Ready && suffix != ".tmp") keyed_present=true;
    }
    // With no readable keyed slot, keep a sibling's old basename slot visible
    // to launcher X. Writing the keyed slot would otherwise hide that save.
    if (!keyed_present && !expected_midlet.empty() && !instant_slots::same_path(paths.keyed,paths.legacy)) {
#ifdef __SWITCH__
        const auto* index=current_legacy_index();
        if (!index && g_save_probe_available) {g_legacy_save_wait=true;return false;}
        if(instant_slots::locate_legacy(paths,inspect_owned,index,identity)==R::WrongMidlet)return other_application();
#else
        if(instant_slots::locate_legacy(paths,inspect_owned)==R::WrongMidlet)return other_application();
#endif
    }
    const int64_t encode_t0 = paint_clock_us();
    std::string raw_buf, jar_fp;
    size_t saved_heap = 0, saved_threads = 0, saved_audio = 0;
    if (!capture_live_state_j2s5_buffer(jar, raw_buf, jar_fp, saved_heap, saved_threads, saved_audio)) return false;
    const size_t raw_bytes = raw_buf.size();
    const std::string midlet_name = live_instant_midlet();
    if (async_commit) {
        const int64_t queue_t0 = paint_clock_us();
        verified_slot_erase(path);
        const std::string api_id = api_sets::active_id;
        const std::string save_path = path;
        const std::string save_identity = identity;
        auto buf_ptr = std::make_shared<std::string>(std::move(raw_buf));
        if(++g_save_request_serial==0)++g_save_request_serial;
        const auto request=g_save_request_serial;
        const bool queued = async_commit(host_io_hook::InstantSave,
            [buf_ptr, api_id, jar_fp, save_path, save_identity, midlet_name, raw_bytes, request, guard]() -> bool {
                const int64_t c0 = paint_clock_us();
                std::string err;
                if (!api_state_envelope::encode_in_place_v2(api_id, jar_fp, *buf_ptr, err)) {
                    verified_slot_erase(save_path);
                    std::lock_guard<std::mutex> lk(g_async_save_report_mu);
                    g_async_save_report = {true, false, raw_bytes, 0, paint_clock_us() - c0, 0, save_path, request};
                    return false;
                }
                const int64_t io0 = paint_clock_us();
                mkdir("sdmc:/switch", 0777);
                mkdir("sdmc:/switch/j2me", 0777);
                mkdir("sdmc:/switch/j2me/state", 0777);
                const auto revision=guard.check(save_path);
                const bool ok = revision==InstantWriteGuard::Check::Current && instant_state_file::save(save_path, *buf_ptr);
                const int64_t done = paint_clock_us();
                const size_t stored_bytes = buf_ptr->size();
                if (ok) {
                    verified_slot_record(save_path, save_identity, buf_ptr->data(), buf_ptr->size(), midlet_name);
                    g_instant_save_commit_gen.fetch_add(1, std::memory_order_release);
                } else {
                    verified_slot_erase(save_path);
                }
                std::string().swap(*buf_ptr);
                {
                    std::lock_guard<std::mutex> lk(g_async_save_report_mu);
                    g_async_save_report = {true, ok, raw_bytes, stored_bytes, io0 - c0, done - io0, save_path, request,
                                           revision==InstantWriteGuard::Check::Changed};
                }
                return ok;
            },
            "即时存档未写入", 0);
        if (queued) {
            if(queued_request)*queued_request=request;
            const int64_t done = paint_clock_us();
            log_line("SAVE instant async=1 raw_bytes=" + std::to_string(raw_bytes) +
                     " heap=" + std::to_string(saved_heap) +
                     " threads=" + std::to_string(saved_threads) + " audio=" + std::to_string(saved_audio) +
                     " path=" + path +
                     " bezel=" + std::to_string(J2ME_ISP(g_menu_settings).bezel) +
                     " show_fps=" + std::to_string(J2ME_ISP(g_menu_settings).show_fps ? 1 : 0) +
                     " speed=" + host_speed::log_name(VMS_EXEC(g_speed_cap)));
            log_line("SAVE_TIMING inspect_us=" + std::to_string(encode_t0 - inspect_t0) +
                     " encode_sha_us=" + std::to_string(queue_t0 - encode_t0) +
                     " io_us=" + std::to_string(done - queue_t0) +
                     " total_us=" + std::to_string(done - save_t0) +
                     " pre_cache=" + std::to_string(pre_hit ? 1 : 0) + " async=1");
            p8_count_summary("save", false);
            j2melog::request_flush();
            return true;
        }
        raw_buf = std::move(*buf_ptr);
    }
    std::string encode_err;
    if (!api_state_envelope::encode_in_place_v2(api_sets::active_id, jar_fp, raw_buf, encode_err)) return false;
    const int64_t io_t0 = paint_clock_us();
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/j2me", 0777);
    mkdir("sdmc:/switch/j2me/state", 0777);
    // Capture and compression can outlast a slot replacement even when
    // P1 never started or declined the job. Keep the original receipt;
    // re-approving a new same-suite version now would lose that progress.
    const auto revision=guard.check(path);
    if (revision!=InstantWriteGuard::Check::Current) {
        verified_slot_erase(path);
        const bool changed=revision==InstantWriteGuard::Check::Changed;
        if(slot_changed)*slot_changed=changed;
        log_line(changed?"SAVE refused reason=slot_changed":"SAVE refused reason=slot_unreadable");
        return false;
    }
    if (!instant_state_file::save(path, raw_buf)) { verified_slot_erase(path); return false; }
    verified_slot_record(path, identity, raw_buf.data(), raw_buf.size(), midlet_name);
    const int64_t io_done = paint_clock_us();
    log_line("SAVE instant bytes=" + std::to_string(raw_buf.size()) + " raw_bytes=" + std::to_string(raw_bytes) +
             " heap=" + std::to_string(saved_heap) +
             " threads=" + std::to_string(saved_threads) + " audio=" + std::to_string(saved_audio) +
             " path=" + path +
             " bezel=" + std::to_string(J2ME_ISP(g_menu_settings).bezel) +
             " show_fps=" + std::to_string(J2ME_ISP(g_menu_settings).show_fps ? 1 : 0) +
             " speed=" + host_speed::log_name(VMS_EXEC(g_speed_cap)));
    log_line("SAVE_TIMING inspect_us=" + std::to_string(encode_t0 - inspect_t0) +
             " encode_sha_us=" + std::to_string(io_t0 - encode_t0) +
             " io_us=" + std::to_string(io_done - io_t0) +
             " total_us=" + std::to_string(io_done - save_t0) +
             " pre_cache=" + std::to_string(pre_hit ? 1 : 0) + " async=0");
    p8_count_summary("save", false); // P8.2: HOME/close may follow; window stays open (cumulative)
    j2melog::request_flush(); // P8.7: wake async logger on Core 2 without stalling Core 0 UI
    return true;
}
// P2.2 (user ruling 2026-10-13): the Y-sheet save must snapshot with audio paused.
// Audio has no separate thread: the sink is pumped from this main loop, and on Switch
// audio_suspend(true) -> SwitchAudioSink::suspend -> audoutStopAudioOut, which synchronizes
// with the playing block before returning. The previous pause state is restored afterwards.
// J2S5 bytes are unaffected (the engine pause flag is not part of the state), RMS is not touched.
static bool sheet_save_instant_state(const std::string& jar, bool* audio_pending = nullptr,
                                    const std::string& expected_midlet={},bool* other_midlet=nullptr,
                                    uint64_t* queued_request=nullptr, bool* slot_changed=nullptr) {
    if(queued_request)*queued_request=0;
    if(slot_changed)*slot_changed=false;
    if(audio_pending)*audio_pending=false;
    if(other_midlet)*other_midlet=false;
    if(r4::state.active)return false;
    const bool was_paused = VMS_PLAT(g_audio).paused();
    if (!was_paused) audio_suspend(true);
    const bool ok = save_instant_state(jar,audio_pending,expected_midlet,other_midlet,queued_request,slot_changed);
    if (!was_paused) audio_suspend(false);
    return ok;
}
static InstantStateReadiness delete_owned_instant_state(const std::string& jar,const std::string& identity,
                                                        const std::string& expected_midlet={}) {
    using R=InstantStateReadiness;
    host_io_hook::flush_domain(host_io_hook::InstantSave);
    if (jar.empty() || identity.empty()) return R::Unreadable;
#ifdef __SWITCH__
    const auto* index=current_delete_index();
    if(!index&&g_save_probe_available)return indexed_delete_wait();
#endif
    const auto paths=instant_slot_paths(jar,identity);
    const auto started=paint_clock_us();
    verified_slot_erase(paths.keyed);
    verified_slot_erase(paths.legacy);
    std::vector<std::string> removed;
    const auto result=instant_slots::erase(paths, [&](const std::string& file) {
        return inspect_instant_file(file,identity,nullptr,nullptr,instant_slots::other_basename(paths,file),expected_midlet);
#ifdef __SWITCH__
    },index,identity,&removed);
    const auto checked=paint_clock_us();
    publish_indexed_delete(paths,identity,result,removed);
    log_line("SAVE_DELETE_TIMING indexed="+std::to_string(index!=nullptr)+
        " delete_us="+std::to_string(checked-started)+
        " mark_us="+std::to_string(paint_clock_us()-checked)+
        " removed="+std::to_string(removed.size())+" result="+std::to_string(int(result)));
    // The filesystem can reject a later unlink even after discovery succeeded.
    // Never present a partial cleanup as all-or-nothing.
    if(result==R::Unreadable&&!removed.empty())return R::Partial;
#else
    },nullptr,{},&removed);
    (void)started;
#endif
    return result;
}
// A destructive launcher action always hashes the fresh archive. Stream it
// rather than retaining up to 32 MiB while opening another complete save.
static bool delete_jar_identity(const std::string& jar,std::string& identity,size_t& bytes) {
    struct stat before{},after{};
    if(stat(jar.c_str(),&before)!=0||!S_ISREG(before.st_mode)||before.st_size<0||
       uint64_t(before.st_size)>kJarLoadLimits.input_bytes)return false;
    std::ifstream in(jar,std::ios::binary);
    if(!in)return false;
    rms_suite_identity_detail::Sha256 digest;
    char block[8192];size_t total=0;
    for(;;){
        in.read(block,sizeof(block));
        const size_t n=size_t(in.gcount());
        if(in.bad()||(in.fail()&&!in.eof())||n>size_t(before.st_size)-total)return false;
        digest.update(reinterpret_cast<const uint8_t*>(block),n);
        total+=n;
        if(in.eof())break;
    }
    if(total!=size_t(before.st_size)||stat(jar.c_str(),&after)!=0||
       before.st_mode!=after.st_mode||before.st_dev!=after.st_dev||before.st_ino!=after.st_ino||
       before.st_size!=after.st_size||before.st_mtime!=after.st_mtime||before.st_ctime!=after.st_ctime)return false;
#if defined(__linux__) || defined(__SWITCH__)
    if(before.st_mtim.tv_nsec!=after.st_mtim.tv_nsec||before.st_ctim.tv_nsec!=after.st_ctim.tv_nsec)return false;
#endif
    identity=digest.finish();bytes=total;
    return true;
}
static InstantStateReadiness delete_selected_instant_state(const std::string& jar) {
#ifdef __SWITCH__
    if(g_save_probe_available&&!current_delete_index())return indexed_delete_wait();
#endif
    const auto begin=paint_clock_us();
    size_t bytes=0;std::string identity;
    if(!delete_jar_identity(jar,identity,bytes))return InstantStateReadiness::Unreadable;
    const auto done=paint_clock_us();
    auto r=delete_owned_instant_state(jar,identity);
    log_line("SAVE_DELETE_REQUEST selected_jar_bytes="+std::to_string(bytes)+
             " jar_read_us="+std::to_string(done-begin)+
             " after_read_us="+std::to_string(paint_clock_us()-done)+" jar_sha_streamed=1");
    return r;
}
// Fast ownership/status check for callers that do not apply a snapshot.
static InstantStateReadiness check_instant_state(const std::string& jar,const std::string& identity) {
    host_io_hook::flush_domain(host_io_hook::InstantSave);
    if (identity.empty()) return InstantStateReadiness::WrongGame;
    const auto paths = instant_slot_paths(jar, identity);
    return instant_slots::locate(paths, [&](const std::string& file) {
        return inspect_instant_file(file, identity, nullptr, nullptr, instant_slots::other_basename(paths, file));
    });
}

// Owns decoded save data, never live VM objects or class metadata.
struct PreparedInstantState {
    SavState state;
    SlotReadTiming io;
    int64_t read_begin=0, decode_done=0;
};
static InstantStateReadiness read_prepared_instant_state(const std::string& jar, const std::string& identity,
                                                        PreparedInstantState& out,const std::string& expected_midlet={}) {
    out.read_begin=paint_clock_us();
    log_line("LOAD restore_phase=state_read");
    const auto result=read_instant_slot(jar,identity,out.state,&out.io,expected_midlet);
    out.decode_done=paint_clock_us();
    return result;
}
// Owner thread only: validation temporarily swaps VM class and heap tables.
static InstantStateReadiness validate_instant_reload(const PreparedInstantState& out) {
    if(startup_state_blocked()||r4::state.active)return InstantStateReadiness::Unreadable;
    native_prep_runtime::Pause prep_pause;
    p7::pool().drain();
    return validate_state(out.state,true) ? InstantStateReadiness::Ready : InstantStateReadiness::Unreadable;
}
// L3 must prove the state can be applied before it retires the current game.
// On success the caller holds the exact state that was checked, across teardown.
static InstantStateReadiness prepare_instant_reload(const std::string& jar, const std::string& identity,
                                                    PreparedInstantState& out,const std::string& expected_midlet={}) {
    if(startup_state_blocked()||r4::state.active)return InstantStateReadiness::Unreadable;
    auto result=read_prepared_instant_state(jar,identity,out,expected_midlet);
    if(result!=InstantStateReadiness::Ready)return result;
    return validate_instant_reload(out);
}
static bool restore_prepared_instant_state(const std::string& jar,const std::string& identity,
                                           const PreparedInstantState& input) {
    if(input.state.rms!=identity)return false;
    const auto& state=input.state;
    const auto& io=input.io;
    if (state.jar != jar) log_line("SAVE jar_moved from=" + state.jar + " to=" + jar + " sha256=" + identity);
    log_line("LOAD restore_phase=render_barrier");
    if(!host_render_lifecycle::barrier(m3g_raster_scope::Boundary::Save)){log_line("RESTORE deferred: renderer not quiescent");return false;}
    log_line("LOAD restore_phase=worker_drain");
    native_prep_runtime::Pause prep_pause;
    p7::pool().drain(); // P7.2: workers quiesced before J2S5 restore
    const SavRestoreInstant instant{monotonic_ms(),paint_clock_us()};
    // Keep the snapshot's saved logical geometry exactly as stored. Do not
    // infer a replacement size from JAR/vendor metadata or migrate 240x320
    // surfaces automatically. Explicit .screen applies only on cold launch.
    SavApplyTiming timing;
    const int64_t apply_begin=paint_clock_us();
    log_line("LOAD restore_phase=validate_apply");
    if (!apply_state(state,true,&timing,&instant)) { log_line("SAVE apply failed"); return false; }
    if (!io.matched_file.empty() && !io.header208.empty()) {
        verified_slot_record(io.matched_file, identity, io.header208.data(), io.header208.size(),state.heap[state.midlet].cls);
    }
    log_line("SAVELOAD_TIMING read_us="+std::to_string(io.read_done-input.read_begin)+" decode_us="+std::to_string(input.decode_done-io.read_done)+
        " preflight_us="+std::to_string(timing.preflight_us)+" apply_us="+std::to_string(paint_clock_us()-apply_begin-timing.preflight_us)+
        " metadata_reused="+std::to_string(timing.metadata_reused));
    log_line("CANVAS autosize_restore=disabled source=saved_snapshot");
    VMS_EXEC(g_farm_startup).start(identity,monotonic_ms());
    if(VMS_EXEC(g_farm_startup).waiting()) {
        if(farm_startup_ready()) VMS_EXEC(g_farm_startup).update(monotonic_ms(),true);
        else if(startup_defer_visibility(VMS_RS(g_current))) VMS_EXEC(g_farm_startup).pending_show=VMS_RS(g_current);
    }
    if (state.lifecycle.paused()) VMS_EXEC(g_farm_startup).pause(monotonic_ms());
    log_line("SAVE restored heap=" + std::to_string(VMS_HEAP(g_heap).size()) + " threads=" + std::to_string(VMS_EXEC(g_threads).size()) +
             " canvas=" + (VMS_RS(g_current) > 0 && VMS_HEAP(g_heap)[VMS_RS(g_current)].cls >= 0 ? VMS_CL(g_classes)[VMS_HEAP(g_heap)[VMS_RS(g_current)].cls].name : std::string("-")) +
             " bezel=" + std::to_string(J2ME_ISP(g_menu_settings).bezel) + " fps=" + std::to_string(J2ME_ISP(g_menu_settings).show_fps) +
             " speed=" + host_speed::log_name(VMS_EXEC(g_speed_cap)));
    { auto& c = VMS_EXEC(g_save_clock); c.anchor_epoch = c.exec_epoch; c.valid = true; }  // logical time stands still until the VM executes
    p8_caught_reset(); p8_count_open_continue(); // P8.2: continue sessions get a P7COUNT window too
    const int diagnostic_midlet=VMS_EXEC(g_midlet);
    p1_new_launch(identity,diagnostic_midlet>0&&size_t(diagnostic_midlet)<VMS_HEAP(g_heap).size()&&VMS_HEAP(g_heap)[diagnostic_midlet].cls>=0?VMS_CL(g_classes)[VMS_HEAP(g_heap)[diagnostic_midlet].cls].name:"restored_midlet");
    log_line("DIAGRESTORE identity_bound=1 saved_format="+io.format+" diagnostic_state=transient_only");
    return true;
}
static bool restore_instant_state(const std::string& jar, const std::string& expected_identity = "",
                                  InstantStateReadiness* reason=nullptr) {
    if(reason)*reason=InstantStateReadiness::Unreadable;
    if(startup_state_blocked()){log_line("STARTUP restore_refused reason=initialization_pending");return false;}
    if(r4::state.active){log_line("R4 restore unsupported before I/O");return false;}
    std::string identity = expected_identity;
    if (identity.empty()) {
        std::vector<uint8_t> jar_bytes;
        std::string jar_error;
        if (!read_jar(jar, jar_bytes, jar_error)) { log_line("SAVE jar identity unavailable: " + jar_error); return false; }
        identity = rms_jar_identity(jar_bytes.data(), jar_bytes.size());
    }
    PreparedInstantState input;
    const auto result=read_prepared_instant_state(jar,identity,input);
    if(result!=InstantStateReadiness::Ready){
        if(reason)*reason=result;
        log_line(result == InstantStateReadiness::WrongGame ? "SAVE jar identity mismatch" : "SAVE slot unavailable");
        return false;
    }
    return restore_prepared_instant_state(jar,identity,input);
}
