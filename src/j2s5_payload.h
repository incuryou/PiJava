#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "array_descriptor.h"
#include "audio_snapshot.h"

// Wire records only. Host identity, class resolution, finished-thread migration,
// and resource ownership belong to the capture/restore adapter.
namespace j2s5 {
// Instant state. Host bezel, FPS and speed stay outside this file and keep working after restore.
struct SavValue { int32_t i = 0, ref = 0; int64_t l = 0; uint8_t is_long = 0; };
struct SavFrame {
    std::string cls, name, desc, init_class;
    bool stub = false, sync_acquired = false, entry_checked = false, return_object = false, init_super_pending = false;
    int pc = 0, op_pc = 0, sync_monitor = 0;
    SavValue constructed;
    std::vector<SavValue> locals, stack;
};
struct SavThread {
    int ref = 0, sleep_request = 0, monitor = 0, restore_depth = 0, join_target = 0, unhandled = 0, init_wait = -1;
    std::string init_wait_class;
    int state = 0;
    int64_t wake_delta = 0, sample_delta = 0, wake_us_delta = 0;
    bool has_wake = false, has_sample = false, has_wake_us = false;
    bool reacquire = false, interrupt_exception = false, begun = false;
    std::vector<SavFrame> frames;
};
struct SavObj {
    std::string cls, text, array_desc;
    bool is_array = false;
    std::vector<SavValue> fields, elems; // elems is used only for legacy input.
    std::vector<uint8_t> array_data;
    uint32_t array_length = 0;
    std::vector<uint8_t> pixels, alpha;
    int width = 0, height = 0;
};
struct SavClass { std::string name, instance_schema, static_schema; int init_state = 0, init_error = 0, init_owner = -1; std::vector<SavValue> statics; };
struct SavMonitor { int ref = 0, owner = -1, depth = 0; std::vector<int> waiters; };
// Persist lifecycle ownership, not an L3/HOME overlay or the audio sink's
// temporary suspension. Existing payloads have neither field and load running.
enum class PauseOwner : uint8_t { Running = 0, Application = 1, Host = 2 };
struct Lifecycle {
    PauseOwner owner = PauseOwner::Running;
    bool resume_requested = false;
    bool valid() const { return uint8_t(owner) <= uint8_t(PauseOwner::Host); }
    bool paused() const { return owner != PauseOwner::Running; }
};
struct SavState {
    int version = 5;  // J2S5 (P2.1-c4): deterministic raw bytes; J2S1..J2S4 are rejected
    int64_t game_millis = 0;
    double clock_scale = 1.0;
    std::string jar;
    std::vector<SavObj> heap;
    std::vector<int> free_list;
    std::vector<SavClass> classes;
    std::vector<SavThread> threads;
    SavThread main;
    bool has_main = false;
    std::vector<SavMonitor> monitors;
    std::vector<std::pair<std::string, int>> class_objects;
    std::vector<std::pair<int, int>> gfx_color, gfx_target, gfx_tx, gfx_ty, offscreen;
    struct SavClip { int ref, x, y, w, h; bool on; };
    std::vector<SavClip> clips;
    int midlet = 0, current = 0, display = 0, shown = 0, alert_return = 0;
    int64_t alert_deadline_delta = 0, alert_remaining = -1;
    bool has_alert = false;
    std::string rms;
    std::vector<uint8_t> fb;
    std::vector<int> serial;
    std::vector<j2me_audio::SavedPlayer> audio;
    Lifecycle lifecycle;
};

struct BinW {
    std::string b;
    void reserve(size_t n) { b.reserve(n); }
    void u8(uint8_t v) { b.push_back(char(v)); }
    void u32(uint32_t v) {
        char tmp[4] = { char(v & 255), char((v >> 8) & 255), char((v >> 16) & 255), char((v >> 24) & 255) };
        b.append(tmp, 4);
    }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void i64(int64_t v) {
        uint64_t u = uint64_t(v);
        char tmp[8];
        for (int i = 0; i < 8; ++i) tmp[i] = char((u >> (8 * i)) & 255);
        b.append(tmp, 8);
    }
    void str(const std::string& s) { u32(uint32_t(s.size())); if (!s.empty()) b.append(s); }
    void raw(const uint8_t* p, size_t n) { u32(uint32_t(n)); if (n) b.append(reinterpret_cast<const char*>(p), n); }
    void val_raw(int32_t vi, int32_t vref, int64_t vl, uint8_t vis_long) {
        uint32_t ui = uint32_t(vi), ur = uint32_t(vref);
        uint64_t ul = uint64_t(vl);
        char tmp[17];
        tmp[0] = char(ui & 255); tmp[1] = char((ui >> 8) & 255); tmp[2] = char((ui >> 16) & 255); tmp[3] = char((ui >> 24) & 255);
        tmp[4] = char(ur & 255); tmp[5] = char((ur >> 8) & 255); tmp[6] = char((ur >> 16) & 255); tmp[7] = char((ur >> 24) & 255);
        for (int i = 0; i < 8; ++i) tmp[8 + i] = char((ul >> (8 * i)) & 255);
        tmp[16] = char(vis_long);
        b.append(tmp, 17);
    }
    void val(const SavValue& v) { val_raw(v.i, v.ref, v.l, v.is_long); }
    void vals(const std::vector<SavValue>& xs) { u32(uint32_t(xs.size())); for (auto& v : xs) val(v); }
};
struct BinR {
    const uint8_t* p; const uint8_t* e; bool ok = true;
    bool need(size_t n) { if (!ok || n > size_t(e - p)) { ok = false; return false; } return true; }
    uint8_t u8() { if (!need(1)) return 0; return *p++; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(p[i]) << (8 * i); p += 4; return v; }
    int32_t i32() { return int32_t(u32()); }
    int64_t i64() { if (!need(8)) return 0; uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= uint64_t(p[i]) << (8 * i); p += 8; return int64_t(v); }
    std::string str() { uint32_t n = u32(); if (!need(n)) return {}; std::string s(reinterpret_cast<const char*>(p), n); p += n; return s; }
    std::vector<uint8_t> raw() { uint32_t n = u32(); if (!need(n)) return {}; std::vector<uint8_t> s(p, p + n); p += n; return s; }
    uint32_t skip_str() { uint32_t n = u32(); if (!need(n)) return 0; p += n; return n; }
    uint32_t skip_raw() { uint32_t n = u32(); if (!need(n)) return 0; p += n; return n; }
    bool skip_bytes(size_t n) { if (!need(n)) return false; p += n; return true; }
    void skip_vals() {
        uint32_t n = u32();
        if (n > 10000000 || !need(size_t(n) * 17)) { ok = false; return; }
        for (uint32_t i = 0; i < n; ++i) {
            if (p[16] > 1) { ok = false; return; }
            p += 17;
        }
    }
    uint32_t count(uint32_t limit, size_t minimum) {
        uint32_t n = u32();
        if (n > limit || (minimum && n > size_t(e - p) / minimum)) { ok = false; return 0; }
        return n;
    }
    SavValue val() { SavValue v; v.i = i32(); v.ref = i32(); v.l = i64(); v.is_long = u8(); if (v.is_long > 1) ok = false; return v; }
    std::vector<SavValue> vals() { uint32_t n = u32(); std::vector<SavValue> xs; if (n > 10000000 || !need(size_t(n) * 17)) { ok = false; return xs; } xs.reserve(n); for (uint32_t i = 0; i < n && ok; ++i) xs.push_back(val()); return xs; }
};

// No payload is dereferenced by this counter. It shares frame, thread
// and capture-tail layout with the real writer to avoid size drift.
struct WireSize {
    uint64_t bytes = 0;
    void u8(uint8_t) { ++bytes; }
    void u32(uint32_t) { bytes += 4; }
    void i32(int32_t) { bytes += 4; }
    void i64(int64_t) { bytes += 8; }
    void str(const std::string& s) { bytes += 4 + s.size(); }
    void raw(const uint8_t*, size_t n) { bytes += 4 + n; }
    void val(const SavValue&) { bytes += 17; }
    void vals(const std::vector<SavValue>& xs) { bytes += 4 + xs.size() * 17; }
};

// PLC1 precedes the audio count only when non-default lifecycle data is
// needed. The tag is outside the valid count range, so older readers reject
// these snapshots rather than running a paused MIDlet. No sidecar, and the
// outer J2S6 digest covers the lifecycle record along with the Java state.
constexpr uint32_t lifecycle_tag = 0x31434c50u;
template<class Writer>
inline void write_audio_header(Writer& w, const Lifecycle& lifecycle, uint32_t count) {
    if (lifecycle.paused() || lifecycle.resume_requested) {
        w.u32(lifecycle_tag);
        w.u8(uint8_t(lifecycle.owner));
        w.u8(lifecycle.resume_requested);
        w.u8(0); w.u8(0);
    }
    w.u32(count);
}
inline bool read_audio_header(BinR& r, Lifecycle& lifecycle, uint32_t& count) {
    lifecycle = {};
    count = r.u32();
    if (count == lifecycle_tag) {
        lifecycle.owner = PauseOwner(r.u8());
        const uint8_t resume = r.u8();
        if (!lifecycle.valid() || resume > 1 || (!lifecycle.paused() && !resume) ||
            r.u8() != 0 || r.u8() != 0) return false;
        lifecycle.resume_requested = resume != 0;
        count = r.u32();
    }
    return r.ok && count <= 64;
}

template<class Writer>
inline void write_frame(Writer& w, const SavFrame& fr) {
    w.str(fr.cls); w.str(fr.name); w.str(fr.desc); w.u8(fr.stub ? 1 : 0);
    w.i32(fr.pc); w.i32(fr.op_pc); w.i32(fr.sync_monitor); w.str(fr.init_class);
    w.u8(fr.sync_acquired); w.u8(fr.entry_checked); w.u8(fr.return_object); w.u8(fr.init_super_pending);
    w.val(fr.constructed); w.vals(fr.locals); w.vals(fr.stack);
}
template<class Writer>
inline void write_thread(Writer& w, const SavThread& t) {
    w.i32(t.ref); w.i32(t.state);
    w.u8(t.has_wake); w.i64(t.wake_delta); w.u8(t.has_sample); w.i64(t.sample_delta); w.u8(t.has_wake_us); w.i64(t.wake_us_delta);
    w.i32(t.sleep_request); w.i32(t.monitor); w.i32(t.restore_depth); w.i32(t.join_target); w.i32(t.unhandled); w.str(t.init_wait_class);
    w.u8(t.reacquire); w.u8(t.interrupt_exception); w.u8(t.begun);
    w.u32(uint32_t(t.frames.size()));
    for (auto& fr : t.frames) write_frame(w, fr);
}
inline SavFrame read_frame(BinR& r) {
    SavFrame fr;
    fr.cls = r.str(); fr.name = r.str(); fr.desc = r.str(); fr.stub = r.u8() != 0;
    fr.pc = r.i32(); fr.op_pc = r.i32(); fr.sync_monitor = r.i32(); fr.init_class = r.str();
    fr.sync_acquired = r.u8(); fr.entry_checked = r.u8(); fr.return_object = r.u8(); fr.init_super_pending = r.u8();
    fr.constructed = r.val(); fr.locals = r.vals(); fr.stack = r.vals();
    return fr;
}
inline SavThread read_thread(BinR& r) {
    SavThread t;
    t.ref = r.i32(); t.state = r.i32();
    t.has_wake = r.u8(); t.wake_delta = r.i64(); t.has_sample = r.u8(); t.sample_delta = r.i64(); t.has_wake_us = r.u8(); t.wake_us_delta = r.i64();
    t.sleep_request = r.i32(); t.monitor = r.i32(); t.restore_depth = r.i32(); t.join_target = r.i32(); t.unhandled = r.i32();
    t.init_wait_class = r.str();
    t.reacquire = r.u8(); t.interrupt_exception = r.u8(); t.begun = r.u8();
    uint32_t n = r.count(100000, 43);
    for (uint32_t i = 0; i < n && r.ok; ++i) t.frames.push_back(read_frame(r));
    return t;
}

inline size_t sav_array_width(const std::string& desc) {
    char kind = 0;
    size_t width = 0;
    return array_descriptor::parse(desc,kind,width) ? width : 0;
}
inline bool sav_array_refs(const std::string& desc) { return desc.size() > 1 && (desc[1] == '[' || desc[1] == 'L'); }
inline void sav_array_append(std::vector<uint8_t>& bytes, const SavValue& v, const std::string& desc, size_t width) {
    uint64_t bits = sav_array_refs(desc) ? uint32_t(v.ref) : width == 8 ? uint64_t(v.l) : uint32_t(v.i);
    if (desc == "[Z") bits &= 1;
    for (size_t k = 0; k < width; ++k) bytes.push_back(uint8_t(bits >> (8 * k)));
}
inline bool encode_state(const SavState& s, std::string& out) {
    if (!s.lifecycle.valid() || s.audio.size() > 64) return false;
    if(s.version != 5 || s.game_millis<0 || s.game_millis>INT64_MAX/1000 || !std::isfinite(s.clock_scale) || s.clock_scale<1 || s.clock_scale>16)return false;
    BinW w;
    w.b.append("J2S5", 4);
    w.str(s.jar);
    w.i64(s.game_millis); w.i64(int64_t(s.clock_scale*1000000));
    w.u32(uint32_t(s.heap.size()));
    for (auto& o : s.heap) {
        w.str(o.cls); w.vals(o.fields); w.str(o.text); w.str(o.array_desc); w.u8(o.is_array ? 1 : 0);
        if (!o.elems.empty()) { // Migration/testing of an old expanded snapshot.
            std::vector<uint8_t> data;
            size_t width = sav_array_width(o.array_desc);
            if (!width) return false;
            for (auto& v : o.elems) sav_array_append(data, v, o.array_desc, width);
            w.u32(uint32_t(o.elems.size())); w.raw(data.data(), data.size());
        } else { w.u32(o.array_length); w.raw(o.array_data.data(), o.array_data.size()); }
        w.raw(o.pixels.data(), o.pixels.size()); w.raw(o.alpha.data(), o.alpha.size()); w.i32(o.width); w.i32(o.height);
    }
    w.u32(uint32_t(s.free_list.size())); for (int r : s.free_list) w.i32(r);
    w.u32(uint32_t(s.classes.size()));
    for (auto& c : s.classes) { w.str(c.name); w.str(c.instance_schema); w.str(c.static_schema); w.i32(c.init_state); w.i32(c.init_error); w.i32(c.init_owner); w.vals(c.statics); }
    w.u8(s.has_main ? 1 : 0); if (s.has_main) write_thread(w, s.main);
    w.u32(uint32_t(s.threads.size())); for (auto& t : s.threads) write_thread(w, t);
    w.u32(uint32_t(s.monitors.size()));
    for (auto& m : s.monitors) { w.i32(m.ref); w.i32(m.owner); w.i32(m.depth); w.u32(uint32_t(m.waiters.size())); for (int id : m.waiters) w.i32(id); }
    w.u32(uint32_t(s.class_objects.size())); for (auto& kv : s.class_objects) { w.str(kv.first); w.i32(kv.second); }
    auto pairs = [&](const std::vector<std::pair<int, int>>& xs) { w.u32(uint32_t(xs.size())); for (auto& kv : xs) { w.i32(kv.first); w.i32(kv.second); } };
    pairs(s.gfx_color); pairs(s.gfx_target); pairs(s.gfx_tx); pairs(s.gfx_ty); pairs(s.offscreen);
    w.u32(uint32_t(s.clips.size()));
    for (auto& c : s.clips) { w.i32(c.ref); w.i32(c.x); w.i32(c.y); w.i32(c.w); w.i32(c.h); w.u8(c.on ? 1 : 0); }
    w.i32(s.midlet); w.i32(s.current); w.i32(s.display); w.i32(s.shown); w.i32(s.alert_return);
    w.u8(s.has_alert); w.i64(s.alert_deadline_delta); w.i64(s.alert_remaining);
    w.str(s.rms); w.raw(s.fb.data(), s.fb.size());
    w.u32(uint32_t(s.serial.size())); for (int r : s.serial) w.i32(r);
    write_audio_header(w, s.lifecycle, uint32_t(s.audio.size()));
    for (auto& p : s.audio) {
        w.i32(p.handle); w.i32(p.state); w.i32(p.volume); w.i32(p.loops); w.i32(p.remaining);
        w.i64(int64_t(p.frame)); w.u8(p.midi ? 1 : 0); w.u32(p.pcmRate); w.i32(p.pcmChannels);
        w.raw(reinterpret_cast<const uint8_t*>(p.pcm.data()), p.pcm.size() * sizeof(int16_t));
        w.u32(uint32_t(p.events.size()));
        for (auto& e : p.events) { w.i64(int64_t(e.at)); w.u32(e.order); w.u32(e.tempo); w.u8(e.status); w.u8(e.a); w.u8(e.b); }
    }
    out.swap(w.b); return true;
}
inline bool decode_state_payload(const char* data, size_t size, SavState& out) {
    if (!data || size < 4 || std::memcmp(data, "J2S5", 4) != 0) return false;
    SavState s;
    BinR r{reinterpret_cast<const uint8_t*>(data) + 4, reinterpret_cast<const uint8_t*>(data) + size};
    s.jar = r.str();
    s.game_millis=r.i64(); s.clock_scale=double(r.i64())/1000000;
    if(s.game_millis<0 || s.game_millis>INT64_MAX/1000 || s.clock_scale<1 || s.clock_scale>16)return false;
    uint32_t nheap = r.count(2000000, 41);
    s.heap.resize(nheap);
    for (uint32_t i = 0; i < nheap && r.ok; ++i) {
        auto& o = s.heap[i];
        o.cls = r.str(); o.fields = r.vals(); o.text = r.str(); o.array_desc = r.str(); o.is_array = r.u8() != 0;
        o.array_length = r.u32(); o.array_data = r.raw();
        o.pixels = r.raw(); o.alpha = r.raw(); o.width = r.i32(); o.height = r.i32();
    }
    uint32_t nfree = r.count(2000000, 4);
    for (uint32_t i = 0; i < nfree && r.ok; ++i) s.free_list.push_back(r.i32());
    uint32_t nclass = r.count(100000, 16);
    for (uint32_t i = 0; i < nclass && r.ok; ++i) {
        SavClass c; c.name = r.str(); c.instance_schema = r.str(); c.static_schema = r.str(); c.init_state = r.i32(); c.init_error = r.i32(); c.init_owner = r.i32(); c.statics = r.vals(); s.classes.push_back(std::move(c));
    }
    s.has_main = r.u8() != 0; if (s.has_main) s.main = read_thread(r);
    uint32_t nthread = r.count(100000, 64);
    for (uint32_t i = 0; i < nthread && r.ok; ++i) s.threads.push_back(read_thread(r));
    uint32_t nmon = r.count(2000000, 16);
    for (uint32_t i = 0; i < nmon && r.ok; ++i) {
        SavMonitor m; m.ref = r.i32(); m.owner = r.i32(); m.depth = r.i32(); uint32_t nw = r.count(100000, 4);
        for (uint32_t k = 0; k < nw && r.ok; ++k) m.waiters.push_back(r.i32());
        s.monitors.push_back(std::move(m));
    }
    uint32_t nco = r.count(2000000, 8);
    for (uint32_t i = 0; i < nco && r.ok; ++i) s.class_objects.push_back({r.str(), r.i32()});
    auto pairs = [&](std::vector<std::pair<int, int>>& xs) {
        uint32_t n = r.count(2000000, 8); for (uint32_t i = 0; i < n && r.ok; ++i) xs.push_back({r.i32(), r.i32()});
    };
    pairs(s.gfx_color); pairs(s.gfx_target); pairs(s.gfx_tx); pairs(s.gfx_ty); pairs(s.offscreen);
    uint32_t nclip = r.count(2000000, 21);
    for (uint32_t i = 0; i < nclip && r.ok; ++i) {
        SavState::SavClip c; c.ref = r.i32(); c.x = r.i32(); c.y = r.i32(); c.w = r.i32(); c.h = r.i32(); c.on = r.u8() != 0; s.clips.push_back(c);
    }
    s.midlet = r.i32(); s.current = r.i32(); s.display = r.i32(); s.shown = r.i32(); s.alert_return = r.i32();
    s.has_alert = r.u8() != 0; s.alert_deadline_delta = r.i64(); s.alert_remaining = r.i64();
    s.rms = r.str(); s.fb = r.raw();
    uint32_t nserial = r.count(2000000, 4);
    for (uint32_t i = 0; i < nserial && r.ok; ++i) s.serial.push_back(r.i32());
    uint32_t naudio;
    if (!read_audio_header(r, s.lifecycle, naudio)) return false;
    for (uint32_t i = 0; i < naudio && r.ok; ++i) {
        j2me_audio::SavedPlayer p;
        p.handle = r.i32(); p.state = r.i32(); p.volume = r.i32(); p.loops = r.i32(); p.remaining = r.i32();
        p.frame = uint64_t(r.i64()); p.midi = r.u8() != 0; p.pcmRate = r.u32(); p.pcmChannels = r.i32();
        // Wire bytes may be unaligned. Check the complete field before
        // allocation and copy directly into the player, without a PCM staging vector.
        const uint32_t pcm_bytes = r.u32();
        if ((pcm_bytes & 1u) || !r.need(pcm_bytes)) return false;
        p.pcm.resize(pcm_bytes / 2);
        if (pcm_bytes) {
            std::memcpy(p.pcm.data(), r.p, pcm_bytes);
            r.p += pcm_bytes;
        }
        uint32_t ne = r.count(100000, 19);
        p.events.reserve(ne);
        for (uint32_t k = 0; k < ne && r.ok; ++k) {
            j2me_audio::SavedEvent e;
            e.at = uint64_t(r.i64()); e.order = r.u32(); e.tempo = r.u32(); e.status = r.u8(); e.a = r.u8(); e.b = r.u8();
            p.events.push_back(e);
        }
        s.audio.push_back(std::move(p));
    }
    if (!r.ok || r.p != r.e) return false;
    out = std::move(s);
    return true;
}
inline bool decode_state_payload(const std::string& bytes, SavState& out) {
    return decode_state_payload(bytes.data(), bytes.size(), out);
}

struct InspectSummary {
    std::string rms;
    bool display_roots_ok = false;
    bool midlet_matches = true;
    bool api_frames_ok = true;
    bool api_classes_ok = true;
};

// Zero-allocation streaming validator for J2S5 payloads (used by ownership checks
// when SavState is not needed). Mirrors decode_state_payload + finished-thread
// compaction checks + sav_display_roots + optional API compatibility.
template <typename FrameUnsafeFn, typename ClassUnsafeFn>
inline bool inspect_state_payload(const char* data, size_t size, int terminated_state_value,
                                  bool check_api, FrameUnsafeFn&& frame_unsafe, ClassUnsafeFn&& class_unsafe,
                                  InspectSummary& out, const std::string& expected_midlet = {}) {
    out = InspectSummary{};
    if (!data || size < 4 || std::memcmp(data, "J2S5", 4) != 0) return false;
    BinR r{reinterpret_cast<const uint8_t*>(data) + 4, reinterpret_cast<const uint8_t*>(data) + size};
    r.skip_str(); // jar
    const int64_t game_millis = r.i64();
    const double clock_scale = double(r.i64()) / 1000000.0;
    if (!r.ok || game_millis < 0 || game_millis > INT64_MAX / 1000 || clock_scale < 1.0 || clock_scale > 16.0) return false;

    const uint32_t nheap = r.count(2000000, 41);
    if (!r.ok) return false;
    constexpr uint8_t display_root=1, matching_midlet=2;
    std::vector<uint8_t> root_eligible(nheap, 0);
    for (uint32_t i = 0; i < nheap && r.ok; ++i) {
        const uint32_t cls_len = r.skip_str();
        const bool class_matches=cls_len>0 && cls_len==expected_midlet.size() &&
            std::memcmp(r.p-cls_len,expected_midlet.data(),cls_len)==0;
        r.skip_vals();
        r.skip_str(); // text
        r.skip_str(); // array_desc
        const bool is_arr = r.u8() != 0;
        r.u32();      // array_length
        r.skip_raw(); // array_data
        r.skip_raw(); // pixels
        r.skip_raw(); // alpha
        r.skip_bytes(8); // width, height
        if (cls_len > 0 && !is_arr)
            root_eligible[i] = display_root | (class_matches ? matching_midlet : 0);
    }
    if (!r.ok) return false;

    const uint32_t nfree = r.count(2000000, 4);
    if (!r.ok || !r.skip_bytes(size_t(nfree) * 4)) return false;

    const uint32_t nclass = r.count(100000, 16);
    if (!r.ok) return false;
    std::vector<int> class_init_owners;
    class_init_owners.reserve(nclass);
    for (uint32_t i = 0; i < nclass && r.ok; ++i) {
        if (check_api && out.api_classes_ok) out.api_classes_ok = !class_unsafe(r.str());
        else r.skip_str(); // name
        r.skip_str(); // instance_schema
        r.skip_str(); // static_schema
        r.skip_bytes(8); // init_state, init_error
        class_init_owners.push_back(r.i32());
        r.skip_vals(); // statics
    }
    if (!r.ok) return false;

    auto inspect_frame = [&]() {
        if (check_api) {
            const std::string fcls = r.str();
            const std::string fname = r.str();
            const std::string fdesc = r.str();
            r.u8(); // stub
            const int fpc = r.i32();
            const int fop_pc = r.i32();
            r.i32(); // sync_monitor
            r.skip_str(); // init_class
            r.skip_bytes(4); // flags
            const SavValue c = r.val(); (void)c;
            r.skip_vals(); // locals
            r.skip_vals(); // stack
            if (r.ok && out.api_frames_ok && frame_unsafe(fcls, fname, fdesc, fpc, fop_pc)) {
                out.api_frames_ok = false;
            }
        } else {
            r.skip_str(); r.skip_str(); r.skip_str();
            r.skip_bytes(13); // stub(1) + pc(4) + op_pc(4) + sync_monitor(4)
            r.skip_str(); // init_class
            r.skip_bytes(4); // flags
            const SavValue c = r.val(); (void)c;
            r.skip_vals(); // locals
            r.skip_vals(); // stack
        }
    };

    auto inspect_thread = [&](bool is_worker, bool& is_terminated_valid) {
        is_terminated_valid = false;
        const int tref = r.i32();
        const int tstate = r.i32();
        const uint8_t has_wake = r.u8(); r.skip_bytes(8);
        r.skip_bytes(18); // has_sample(1)+sample_delta(8)+has_wake_us(1)+wake_us_delta(8)
        r.i32(); // sleep_request
        const int tmon = r.i32();
        const int trestore = r.i32();
        const int tjoin = r.i32();
        const int tunhandled = r.i32();
        const uint32_t wait_len = r.skip_str();
        const uint8_t treacq = r.u8();
        const uint8_t tintr = r.u8();
        const uint8_t tbegun = r.u8();
        const uint32_t nf = r.count(100000, 43);
        for (uint32_t k = 0; k < nf && r.ok; ++k) inspect_frame();
        if (!r.ok) return true;
        if (is_worker && tstate == terminated_state_value) {
            if (!tbegun || nf != 0 || tmon != 0 || tjoin != 0 || trestore < 0 ||
                treacq != 0 || tintr != 0 || has_wake != 0 || wait_len != 0 ||
                tref <= 0 || size_t(tref) >= nheap || tunhandled < 0 || size_t(tunhandled) >= nheap) {
                return false;
            }
            is_terminated_valid = true;
        }
        return true;
    };

    const bool has_main = r.u8() != 0;
    if (!has_main) return false;
    bool dummy = false;
    if (!inspect_thread(false, dummy) || !r.ok) return false;
    const uint32_t nthread = r.count(100000, 64);
    if (!r.ok) return false;
    std::vector<int> ids(size_t(nthread) + 1, -1);
    ids[0] = 0;
    size_t kept = 0, removed = 0;
    for (uint32_t i = 0; i < nthread && r.ok; ++i) {
        bool term = false;
        if (!inspect_thread(true, term) || !r.ok) return false;
        if (term) ++removed;
        else ids[size_t(i) + 1] = int(++kept);
    }
    if (!r.ok) return false;
    auto retained = [&](int id, bool optional) {
        return (optional && id == -1) || (id >= 0 && size_t(id) < ids.size() && ids[size_t(id)] >= 0);
    };
    if (removed) {
        for (int owner : class_init_owners) if (!retained(owner, true)) return false;
    }

    const uint32_t nmon = r.count(2000000, 16);
    if (!r.ok) return false;
    for (uint32_t i = 0; i < nmon && r.ok; ++i) {
        r.i32(); // ref
        const int owner = r.i32();
        r.i32(); // depth
        if (removed && !retained(owner, true)) return false;
        const uint32_t nw = r.count(100000, 4);
        if (!r.ok) return false;
        if (removed) {
            for (uint32_t k = 0; k < nw && r.ok; ++k) if (!retained(r.i32(), false)) return false;
        } else if (!r.skip_bytes(size_t(nw) * 4)) {
            return false;
        }
    }
    if (!r.ok) return false;

    const uint32_t nco = r.count(2000000, 8);
    if (!r.ok) return false;
    for (uint32_t i = 0; i < nco && r.ok; ++i) { r.skip_str(); r.skip_bytes(4); }
    for (int p = 0; p < 5 && r.ok; ++p) {
        const uint32_t np = r.count(2000000, 8);
        if (!r.ok || !r.skip_bytes(size_t(np) * 8)) return false;
    }
    const uint32_t nclip = r.count(2000000, 21);
    if (!r.ok || !r.skip_bytes(size_t(nclip) * 21)) return false;

    const int midlet = r.i32();
    const int current = r.i32();
    const int display = r.i32();
    const int shown = r.i32();
    const int alert_return = r.i32();
    r.skip_bytes(17); // has_alert(1) + alert_deadline_delta(8) + alert_remaining(8)
    out.rms = r.str();
    r.skip_raw(); // fb
    const uint32_t nserial = r.count(2000000, 4);
    if (!r.ok || !r.skip_bytes(size_t(nserial) * 4)) return false;

    Lifecycle lifecycle;
    uint32_t naudio;
    if (!read_audio_header(r, lifecycle, naudio)) return false;
    for (uint32_t i = 0; i < naudio && r.ok; ++i) {
        if (!r.skip_bytes(37)) return false; // 5*i32 + i64 + u8 + u32 + i32
        const uint32_t pcm_bytes = r.skip_raw();
        if (!r.ok || (pcm_bytes & 1u) != 0) return false;
        const uint32_t ne = r.count(100000, 19);
        if (!r.ok || !r.skip_bytes(size_t(ne) * 19)) return false;
    }
    if (!r.ok || r.p != r.e) return false;

    bool roots_ok = (midlet > 0 && current > 0);
    if (roots_ok) {
        for (int ref : {midlet, current, display, shown, alert_return}) {
            if (ref && (ref < 0 || size_t(ref) >= nheap || !root_eligible[size_t(ref)])) {
                roots_ok = false;
                break;
            }
        }
    }
    out.display_roots_ok = roots_ok;
    out.midlet_matches = expected_midlet.empty() || (roots_ok && (root_eligible[midlet]&matching_midlet));
    return true;
}

} // namespace j2s5
