#include "../jit_region.h"
static void jitstale_log(const char* kind, const char* reason, const Method* m, int entry_pc, int exit_pc, int done, uint32_t expected, uint32_t got, const char* action, bool force = false);
static void jitstale_session_reset();   // 0.2.114: per-session JITSTALE rate limit (defined after jitstale_log)
static void jit_install_failure_log(Method* m,int pc,const char* kind) {
    const auto& eng=VMS_NATIVE(g_native_jit);const auto& pool=jit236::code_pool_stats();
    const char* mode=eng.last_failure_mode==jit236::InstallMode::Fresh?"Fresh":
        eng.last_failure_mode==jit236::InstallMode::Dedicated?"Dedicated":"Normal";
    const std::string who=m?VMS_CL(g_classes)[m->class_id].name+"."+m->name+m->desc:"-";
    log_line(std::string("JITRESOURCE kind=")+kind+" method="+who+" pc="+std::to_string(pc)+" mode="+mode+
        " request_bytes="+std::to_string(eng.last_failure_bytes)+" request_pages="+std::to_string((eng.last_failure_bytes+4095)/4096)+
        " error="+jit236::Executable::last_error()+" result="+std::to_string(jit236::Executable::last_result())+
        " resource_wait="+std::to_string(eng.resource_paused())+" generation="+std::to_string(eng.admission_generation())+
        " retirement_seq="+std::to_string(jit236::retirement_sequence())+" blocks="+std::to_string(pool.blocks)+
        " slices="+std::to_string(pool.slices)+" quarantine_pages="+std::to_string(pool.quarantined_pages)+
        " releases="+std::to_string(pool.quarantine_releases));
}
// Called only for invokestatic after the existing class-initialization check.
// No Java heap allocation, monitor or callback can occur in admitted leaves.
static bool jit_try_call(Method* m,const Value* values,int count,unsigned budget,Value& value,unsigned& executed) {
    if(!VMS_NATIVE(g_native_jit).enabled||!VMS_NATIVE(g_native_jit).available||m->native||!(m->flags&8)||count<0||count>16)return false;
    // Re-arm only resource-wait tickets before the outer negative-cache fast
    // path and before constructing constants for an already-hot candidate.
    VMS_NATIVE(g_native_jit).rearm_site(m->jit_site);
    if(m->jit_site.epoch==VMS_NATIVE(g_native_jit).epoch()&&m->jit_site.entry==-2)return false;
    std::vector<jit236::Constant> constants;
    // Constant pool entries are copied only once, after a method becomes hot.
    if(m->jit_site.epoch==VMS_NATIVE(g_native_jit).epoch()&&m->jit_site.entry==-1&&m->jit_site.calls>=jit236::Engine::HotThreshold){
        const auto& cp=VMS_CL(g_classes)[m->class_id].cp;constants.resize(cp.size());
        for(size_t i=0;i<cp.size();++i)if(cp[i].tag==3)constants[i]={true,int32_t(cp[i].a)};
    }
    const jit236::Spec spec{m->code.data(),m->code.size(),&m->desc,m->flags,m->max_locals,m->max_stack,
        !m->handlers.empty(),!m->name.empty()&&m->name[0]=='<',&constants};
    const uint64_t failures_before=VMS_NATIVE(g_native_jit).stats.permission_failures;
    if(!VMS_NATIVE(g_native_jit).prepare(m->jit_site,spec)) {
        if(VMS_NATIVE(g_native_jit).stats.permission_failures!=failures_before)jit_install_failure_log(m,0,"leaf");
        return false;
    }
    int32_t args[16]{};for(int i=0;i<count;++i){if(values[i].ref||values[i].is_long)return false;args[i]=values[i].i;}
    int32_t result=0;if(!VMS_NATIVE(g_native_jit).call(m->jit_site,args,unsigned(count),budget,result,executed)){
        auto& st=VMS_NATIVE(g_native_jit).last_stale;   // 0.2.113: one JITSTALE line per caught stale leaf call
        if(st.hit){st.hit=false;jitstale_log("leaf","id_mismatch",m,0,-1,0,st.expected,st.got,st.reinstalled?"interpret_and_reinstall_fresh_page":"interpret_reinstall_failed");}
        return false;}
    value=Value::of_i(result);return true;
}

// ---------------- P6.2 T2: region JIT glue (only reached when the JIT is enabled) ----------------
// Helpers mirror execute_fast_batch's checks exactly; a failed check means "do not execute this op here".
static uint64_t jitr_h_getfield(int32_t ref, int32_t slot, int32_t) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size() || slot < 0) return jitr::Bail;
    const Obj& o = *g_heap_raw[size_t(ref)];
    if (uint32_t(slot) >= o.fast_fields_len) return jitr::Bail;
    const Value& v = o.fast_fields[size_t(slot)];
    if (v.is_long || v.l != 0 || v.ref < 0) return jitr::Bail;          // only (i,ref) values are representable
    return jitr::pack(v.i, v.ref);
}
// Resolved static reads only. Class/slot indices belong to this engine epoch;
// reset/restore clears regions with the existing epoch boundary. Never cache a
// Value/address: another Java instruction may have changed the static meanwhile.
static uint64_t jitr_h_getstatic(int32_t cls, int32_t slot, int32_t) {
    if (cls < 0 || size_t(cls) >= VMS_CL(g_classes).size() || slot < 0) return jitr::Bail;
    const auto& c = VMS_CL(g_classes)[size_t(cls)];
    if (c.init_state != 2 || size_t(slot) >= c.statics.size()) return jitr::Bail;
    const Value& v = c.statics[size_t(slot)];
    if (v.is_long || v.l != 0 || v.ref < 0) return jitr::Bail;
    return jitr::pack(v.i, v.ref);
}
static uint64_t jitr_h_aload(int32_t ref, int32_t idx, int32_t) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size() || idx < 0) return jitr::Bail;
    const auto& elems = g_heap_raw[size_t(ref)]->elems;
    if (size_t(idx) >= elems.size()) return jitr::Bail;
    switch (elems.kind()) {
    case 'I': return jitr::pack(elems.get_int_fast(size_t(idx)), 0);
    case 'S': return jitr::pack(elems.get_short_fast(size_t(idx)), 0);
    case 'B': case 'Z': return jitr::pack(elems.get_byte_fast(size_t(idx)), 0);
    case 'C': return jitr::pack(elems.get_char_fast(size_t(idx)), 0);
    case 'R': {
        const int32_t r = elems.get_ref_fast(size_t(idx));
        if (r < 0) return jitr::Bail;
        return jitr::pack(0, r);
    }
    default: break;
    }
    const Value v = elems.get(size_t(idx));
    if (v.is_long || v.l != 0 || v.ref < 0) return jitr::Bail;
    return jitr::pack(v.i, v.ref);
}
static uint64_t jitr_h_alen(int32_t ref, int32_t, int32_t) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size()) return jitr::Bail;
    return jitr::pack(int32_t(g_heap_raw[size_t(ref)]->elems.size()), 0);
}
// Only primitive int[] writes: no reference barrier, allocation or Java call.
// Check everything before mutating; the interpreter owns null/bounds/type failures.
static uint64_t jitr_h_iastore(int32_t ref, int32_t idx, int32_t value) {
    if(ref<=0 || size_t(ref)>=g_heap_raw.size() || idx<0)return jitr::Bail;
    auto& a=*g_heap_raw[size_t(ref)];
    if(!a.is_array || a.elems.kind()!='I' || size_t(idx)>=a.elems.size())return jitr::Bail;
    a.elems.set_int_fast(size_t(idx),value);
    return 0;
}
static uint64_t jitr_h_fastore(int32_t ref, int32_t idx, int32_t value) {
    if(ref<=0 || size_t(ref)>=g_heap_raw.size() || idx<0)return jitr::Bail;
    auto& a=*g_heap_raw[size_t(ref)];
    if(!a.is_array || a.elems.kind()!='F' || size_t(idx)>=a.elems.size())return jitr::Bail;
    a.elems.set_int_fast(size_t(idx),value);
    return 0;
}
enum JitrM3gNativeId : uint8_t {
    M3GN_NONE = 0,
    M3GN_GATHER242 = 1, M3GN_EMIT242 = 2, M3GN_LIGHTING242 = 3,
    M3GN_IDENTITY = 4, M3GN_INVERT = 5, M3GN_COMPOSITE = 6, M3GN_TRANSFORM_TO = 7,
    M3GN_SKIN_BLOCK = 8, M3GN_QUANTIZE = 9, M3GN_ELIGIBLE = 10,
    M3GN_ROW240 = 11, M3GN_XFORM_VECS = 12, M3GN_XFORM_VERTS = 13, M3GN_XFORM_TEX = 14, M3GN_XFORM_MUL = 15
};
static uint8_t jitr_m3g_native_id(const Class& owner, const Method& m, uint8_t argc, bool is_static) {
    if (!m.native || bool(m.flags & 0x0008) != is_static) return M3GN_NONE;
    const std::string& cn = owner.name;
    const std::string& name = m.name;
    if (is_static) {
        if (cn == "javax/microedition/m3g/Triangle") {
            if (argc == 10 && name == "_gather242" && m.desc == "([F[[FLjavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexBuffer;IIIIZI)I") return M3GN_GATHER242;
            if (argc == 9  && name == "_emit242" && m.desc == "(Ljavax/microedition/m3g/Triangle;[F[[F[IIZZZI)Z") return M3GN_EMIT242;
            if (argc == 20 && name == "_lighting242" && m.desc == "([FLjavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/Transform;Ljavax/microedition/m3g/Material;IZZLjavax/microedition/m3g/M3GVector;[F[FI[IIIIIIII[I)Z") return M3GN_LIGHTING242;
        } else if (cn == "javax/microedition/m3g/M3GMesh242") {
            if (argc == 1  && name == "identity" && m.desc == "([F)Z") return M3GN_IDENTITY;
            if (argc == 2  && name == "invert" && m.desc == "([F[F)Z") return M3GN_INVERT;
            if (argc == 2  && name == "composite" && m.desc == "(Ljavax/microedition/m3g/Transformable;Ljavax/microedition/m3g/Transform;)Z") return M3GN_COMPOSITE;
            if (argc == 3  && name == "transformTo" && m.desc == "(Ljavax/microedition/m3g/Node;Ljavax/microedition/m3g/Node;Ljavax/microedition/m3g/Transform;)I") return M3GN_TRANSFORM_TO;
            if (argc == 10 && name == "skinBlock" && m.desc == "(Ljavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexArray;[[F[I[F[F[F[FII)Z") return M3GN_SKIN_BLOCK;
            if (argc == 10 && name == "quantize" && m.desc == "([FLjava/lang/Object;IIIFFFFZ)Z") return M3GN_QUANTIZE;
            if (argc == 5  && name == "eligible" && m.desc == "(Ljavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexArray;Ljavax/microedition/m3g/VertexBuffer;)Z") return M3GN_ELIGIBLE;
        }
    } else {
        if (cn == "javax/microedition/m3g/Graphics3D") {
            if (argc == 22 && name == "_rasterRow240" && m.desc == "(IIIIIIIFFFFFFIIIIZIFFF)Z") return M3GN_ROW240;
        } else if (cn == "javax/microedition/m3g/Transform") {
            if (argc == 1 && name == "_transformVectors" && m.desc == "([F)Z") return M3GN_XFORM_VECS;
            if (argc == 3 && name == "_transformVertices" && m.desc == "(Ljavax/microedition/m3g/VertexArray;[FZ)Z") return M3GN_XFORM_VERTS;
            if (argc == 1 && name == "_transformTexCoords" && m.desc == "([F)Z") return M3GN_XFORM_TEX;
            if (argc == 3 && name == "_multiply" && m.desc == "([F[F[F)Z") return M3GN_XFORM_MUL;
        }
    }
    return M3GN_NONE;
}
static int32_t* g_jitr_slots = nullptr; static unsigned g_jitr_locals = 0; static Frame* g_jitr_frame = nullptr;
static Method* g_jitr_method = nullptr;
struct JitrDeoptFrame {
    Method* method = nullptr;
    int pc = 0, op_pc = 0;
    std::vector<Value> locals;
    std::vector<Value> stack;
};
static bool g_jitr_deopt_pending = false;
static uint32_t g_jitr_deopt_ops = 0;
static unsigned g_jitr_deopt_caller_base_depth = 0;
static int g_jitr_deopt_caller_next_pc = 0;
static std::vector<JitrDeoptFrame> g_jitr_deopt_frames;
static unsigned g_jitr_method_depth = 0;
static unsigned g_rl_eager_depth = 0;
static uint64_t jitr_h_m3g_native(int32_t packed_ad, int32_t cls_or_cid, int32_t id_pack) {
    const unsigned argc = uint32_t(packed_ad) & 0xffu;
    const unsigned depth = (uint32_t(packed_ad) >> 8) & 0xffffu;
    const bool is_inst = (uint32_t(packed_ad) >> 24) != 0;
    const unsigned need = argc + (is_inst ? 1u : 0u);
    if (!g_jitr_slots || argc > 24 || depth < need || depth > jitr::MaxStack) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - need);
    auto ai = [&](unsigned k) -> int32_t { return sp[2 * k]; };
    auto ar = [&](unsigned k) -> int32_t { return sp[2 * k + 1]; };
    int cid = cls_or_cid;
    unsigned nid = uint32_t(id_pack) & 0xffu;
    if (is_inst) {
        const int32_t recv = ar(0);
        if (recv <= 0 || size_t(recv) >= g_heap_raw.size()) return jitr::Bail;
        const auto& o = *g_heap_raw[size_t(recv)];
        if (o.is_array || o.cls < 0 || (cls_or_cid >= 0 && o.cls != cls_or_cid)) return jitr::Bail;
        cid = int(uint32_t(id_pack) >> 8);
    }
    auto& ndepth = VMS_EXEC(g_exec_ctx).native_call_depth;
    ++ndepth;
    int32_t res = 0;
    switch (nid) {
    case M3GN_GATHER242:
        res = m3g_assembly242::gather(cid, ar(0), ar(1), ar(2), ar(3), ai(4), ai(5), ai(6), ai(7), ai(8) != 0, ai(9));
        break;
    case M3GN_EMIT242:
        res = m3g_assembly242::emit(ar(0), ar(1), ar(2), ar(3), ai(4), ai(5) != 0, ai(6) != 0, ai(7) != 0, ai(8)) ? 1 : 0;
        break;
    case M3GN_LIGHTING242: {
        m3g_lighting242::Input in{ar(0), ar(1), ar(2), ar(3), ai(4), ai(5) != 0, ai(6) != 0,
            ar(7), ar(8), ar(9), ai(10), ar(11), ai(12),
            {ai(13), ai(14), ai(15)}, {ai(16), ai(17), ai(18)}, ar(19)};
        res = m3g_lighting242::draw(cid, in) ? 1 : 0;
        break;
    }
    case M3GN_IDENTITY:
        res = m3g_mesh242::identity(ar(0)) ? 1 : 0;
        break;
    case M3GN_INVERT:
        res = m3g_mesh242::invert(ar(0), ar(1)) ? 1 : 0;
        break;
    case M3GN_COMPOSITE:
        res = m3g_mesh242::composite(ar(0), ar(1)) ? 1 : 0;
        break;
    case M3GN_TRANSFORM_TO:
        res = m3g_mesh242::transform_to(ar(0), ar(1), ar(2));
        break;
    case M3GN_SKIN_BLOCK:
        res = m3g_mesh242::skin_block(ar(0), ar(1), ar(2), ar(3), ar(4), ar(5), ar(6), ar(7), ai(8), ai(9)) ? 1 : 0;
        break;
    case M3GN_QUANTIZE:
        res = m3g_mesh242::quantize(ar(0), ar(1), ai(2), ai(3), ai(4), bits_f(ai(5)), bits_f(ai(6)), bits_f(ai(7)), bits_f(ai(8)), ai(9) != 0) ? 1 : 0;
        break;
    case M3GN_ELIGIBLE:
        res = m3g_mesh242::eligible_skin(ar(0), ar(1), ar(2), ar(3), ar(4)) ? 1 : 0;
        break;
    case M3GN_ROW240: {
        m3g_row240::Input in;
        in.index = ai(1); in.x = ai(2); in.y = ai(3); in.count = ai(4);
        in.color = ai(5); in.flags = ai(6); in.alpha_threshold = ai(7);
        in.z = bits_f(ai(8)); in.z_step = bits_f(ai(9)); in.pw = bits_f(ai(10)); in.pw_step = bits_f(ai(11));
        in.inv_pw = bits_f(ai(12)); in.inv_pw_step = bits_f(ai(13));
        in.fog = ai(14); in.fog_step = ai(15); in.fog_rb = ai(16); in.fog_g = ai(17);
        in.perspective = ai(18) != 0; in.fog_mode = ai(19);
        in.fog_far_norm = bits_f(ai(20)); in.inv_fog_div = bits_f(ai(21)); in.fog_density = bits_f(ai(22));
        res = m3g_row240::draw(ar(0), cid, in) ? 1 : 0;
        break;
    }
    case M3GN_XFORM_VECS:
        res = m3g_transform_vectors(ar(0), ar(1)) ? 1 : 0;
        break;
    case M3GN_XFORM_VERTS:
        res = m3g_transform_vertices(ar(0), ar(1), ar(2), ai(3) != 0) ? 1 : 0;
        break;
    case M3GN_XFORM_TEX:
        res = m3g_transform_texcoords(ar(0), ar(1)) ? 1 : 0;
        break;
    case M3GN_XFORM_MUL:
        res = m3g_multiply(ar(1), ar(2), ar(3)) ? 1 : 0;
        break;
    default:
        --ndepth;
        return jitr::Bail;
    }
    --ndepth;
    return jitr::pack(res, 0);
}
// Byte/boolean/char/short stores consume JVM int operands, with the same
// narrowing and checked payload write as the interpreter. All failures return
// BEFORE mutation, so null/bounds/type exceptions remain interpreter-owned.
template<int Op>
static uint64_t jitr_h_narrow_store(int32_t ref,int32_t idx,int32_t value) {
    static_assert(Op==84||Op==85||Op==86,"primitive store opcode");
    if(ref<=0||size_t(ref)>=g_heap_raw.size()||idx<0)return jitr::Bail;
    auto& a=*g_heap_raw[size_t(ref)];
    if(!a.is_array||size_t(idx)>=a.elems.size())return jitr::Bail;
    const char k=a.elems.kind();
    if constexpr(Op==84) {
        if(k!='B' && k!='Z')return jitr::Bail;
        const uint32_t bits=uint32_t(value);
        a.elems.set_byte_fast(size_t(idx), int8_t(k=='Z'?(bits&1u):(bits&0xffu)));
    } else if constexpr(Op==85) {
        if(k!='C')return jitr::Bail;
        store_array_element(a,size_t(idx),Op,Value::of_i(value));
    } else {
        if(k!='S')return jitr::Bail;
        a.elems.set_short_fast(size_t(idx), int16_t(uint32_t(value)&0xffffu));
    }
    return 0;
}
struct JitCastSite { std::string name; int ok_cls = -1, no_cls = -1; };
static std::vector<JitCastSite> g_jitr_casts;
// ---- P6.3 T3 / R52 helpers: inline layout, monomorphic IC guard, putfield, int_scratch, static leaf/gfx ----
static jitr::RuntimeState g_jitr_rt;
static const jitr::RuntimeLayout* jitr_init_layout() {
    static jitr::RuntimeLayout ly;
    static bool done = false;
    if (done) return ly.enabled ? &ly : nullptr;
    done = true;
#if J2ME_OPT_COMPACT_VALUE
    if (sizeof(Value) != 16) return nullptr;
    // Runtime verify Value compact bitfield ABI: bytes[0..3]=i, bytes[4..7]=(ref:31 | is_long:1), bytes[8..15]=l.
    auto hi32 = [](const Value& v) -> uint32_t { uint32_t w = 0; std::memcpy(&w, reinterpret_cast<const char*>(&v) + 4, 4); return w; };
    Value v1 = Value::of_ref(1);
    Value v2 = Value::of_l(0);
    Value v3; v3.ref = -1;
    if (hi32(v1) != 1u || hi32(v2) != 0x80000000u || (hi32(v3) >> 30) != 1u) return nullptr;
    Obj sample;
    const uintptr_t base = reinterpret_cast<uintptr_t>(&sample);
    auto off = [&](const void* p) -> uint16_t { return uint16_t(reinterpret_cast<uintptr_t>(p) - base); };
    ly.off_cls = off(&sample.cls);
    ly.off_is_array = off(&sample.is_array);
    ly.off_is_object_array = off(&sample.is_object_array);
    ly.off_indexed_key = off(&sample.indexed_key);
    ly.off_fast_fields = off(&sample.fast_fields);
    ly.off_fast_fields_len = off(&sample.fast_fields_len);
    ly.off_fast_monitor = off(&sample.fast_monitor);
    Monitor msample;
    ly.off_mon_owner = uint16_t(reinterpret_cast<uintptr_t>(&msample.owner) - reinterpret_cast<uintptr_t>(&msample));
    ly.off_arr_fast_data = off(sample.elems.fast_data_ptr());
    ly.off_arr_length = off(sample.elems.length_ptr());
    ly.off_arr_kind = off(sample.elems.kind_ptr());
    ly.off_arr_content_ver = off(sample.elems.content_version_ptr());
    // Inline aastore uses scaled unsigned A64 64-bit offsets; otherwise retain the helper.
    if (sizeof(size_t) == 8 && sizeof(Obj) <= 32768) {
        const auto version = off(sample.elems.reference_version_ptr());
        const auto written = off(sample.elems.last_reference_write_ptr());
        if (((version | written) & 7u) == 0) {
            ly.off_arr_ref_ver = version;
            ly.off_arr_last_ref_write = written;
        }
    }
    JitCastSite csample;
    ly.off_cast_stride = uint16_t(sizeof(JitCastSite));
    ly.off_cast_ok_cls = uint16_t(reinterpret_cast<uintptr_t>(&csample.ok_cls) - reinterpret_cast<uintptr_t>(&csample));
    ly.off_cast_no_cls = uint16_t(reinterpret_cast<uintptr_t>(&csample.no_cls) - reinterpret_cast<uintptr_t>(&csample));
    ly.off_array_elem_cls = off(&sample.array_elem_cls);
    ly.sizeof_value = uint16_t(sizeof(Value));
    ly.enabled = true;
    return &ly;
#else
    return nullptr;
#endif
}
static uint64_t jitr_h_putfield(int32_t depth, int32_t slot, int32_t) {
    if (!g_jitr_slots || depth < 2 || unsigned(depth) > jitr::MaxStack || slot < 0) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + unsigned(depth - 2));
    const int32_t ref = sp[1];
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size()) return jitr::Bail;
    Obj& o = *g_heap_raw[size_t(ref)];
    if (o.indexed_key || uint32_t(slot) >= o.fast_fields_len) return jitr::Bail;
    Value v; v.i = sp[2]; v.ref = sp[3];
    if (v.ref < 0) return jitr::Bail;
    o.fast_fields[size_t(slot)] = v;
    return 0;
}
static uint64_t jitr_h_putstatic(int32_t depth, int32_t cls, int32_t slot) {
    if (!g_jitr_slots || depth < 1 || unsigned(depth) > jitr::MaxStack || cls < 0 || size_t(cls) >= VMS_CL(g_classes).size() || slot < 0) return jitr::Bail;
    auto& c = VMS_CL(g_classes)[size_t(cls)];
    if (c.init_state != 2 || size_t(slot) >= c.statics.size()) return jitr::Bail;
    if (counter_gate_watched_static(cls, slot)) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + unsigned(depth - 1));
    Value v; v.i = sp[0]; v.ref = sp[1];
    if (v.ref < 0) return jitr::Bail;
    c.statics[size_t(slot)] = v;
    return 0;
}
static uint64_t jitr_h_aastore(int32_t ref, int32_t idx, int32_t val_ref) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size() || idx < 0 || val_ref < 0) return jitr::Bail;
    Obj& a = *g_heap_raw[size_t(ref)];
    if (!a.is_array || a.elems.kind() != 'R' || size_t(idx) >= a.elems.size()) return jitr::Bail;
    if (a.array_elem_cls == -1) a.array_elem_cls = resolve_array_elem_cls_fast(a.array_desc);
    if (val_ref != 0) {
        if (size_t(val_ref) >= g_heap_raw.size()) return jitr::Bail;
        if (a.array_elem_cls != -2) {
            const Obj& vo = *g_heap_raw[size_t(val_ref)];
            if (vo.is_array || vo.cls < 0 || size_t(vo.cls) >= VMS_CL(g_classes).size()) return jitr::Bail;
            if (a.array_elem_cls < 0) return jitr::Bail;
            if (vo.cls != a.array_elem_cls && !class_assignable(vo.cls, a.array_elem_cls)) return jitr::Bail;
        }
    }
    a.elems.set_ref_fast(size_t(idx), val_ref);
    return 0;
}
static std::vector<std::string> g_jitr_anew_descs;
static uint64_t jitr_h_anewarray(int32_t count, int32_t desc_idx, int32_t) {
    if (count < 0 || count > 4096) return jitr::Bail;
    if (VMS_HEAP(g_free).empty() && VMS_HEAP(g_heap).size() >= size_t(Value::max_reference)) return jitr::Bail;
    // Preserve interpreter GC safepoints: bail before allocation if GC budget is near threshold.
    if (VMS_HEAP(g_alloc_since) >= 8192 || VMS_HEAP(g_array_alloc_since_gc) + uint64_t(count) * 4u >= 4u * 1024u * 1024u)
        return jitr::Bail;
    std::string prim_desc;
    const std::string* desc = nullptr;
    if (desc_idx < 0) {
        const int atype = -desc_idx;
        if (atype < 4 || atype > 11) return jitr::Bail;
        static const char types[] = "ZCFDBSIJ";
        prim_desc.push_back('[');
        prim_desc.push_back(types[atype - 4]);
        desc = &prim_desc;
    } else {
        if (size_t(desc_idx) >= g_jitr_anew_descs.size()) return jitr::Bail;
        desc = &g_jitr_anew_descs[size_t(desc_idx)];
    }
    const int ref = alloc_array(*desc, size_t(count));
    heap_raw_ensure();
    g_jitr_rt.heap_data = reinterpret_cast<const void* const*>(g_heap_raw.data());
    g_jitr_rt.heap_size = g_heap_raw.size();
    return jitr::pack(0, ref);
}
static uint64_t jitr_h_newobj(int32_t cid, int32_t, int32_t) {
    if (cid < 0 || size_t(cid) >= VMS_CL(g_classes).size()) return jitr::Bail;
    const Class& c = VMS_CL(g_classes)[size_t(cid)];
    if (c.init_state != 2 || (c.flags & (0x0200 | 0x0400))) return jitr::Bail;
    if (VMS_HEAP(g_free).empty() && VMS_HEAP(g_heap).size() >= size_t(Value::max_reference)) return jitr::Bail;
    // Preserve interpreter GC safepoints: bail before allocation if GC threshold is near.
    if (VMS_HEAP(g_alloc_since) >= 8192 || VMS_HEAP(g_array_alloc_since_gc) >= 4u * 1024u * 1024u)
        return jitr::Bail;
    const int ref = alloc_obj(cid);
    heap_raw_ensure();
    g_jitr_rt.heap_data = reinterpret_cast<const void* const*>(g_heap_raw.data());
    g_jitr_rt.heap_size = g_heap_raw.size();
    return jitr::pack(0, ref);
}
static uint64_t jitr_h_int_scratch(int32_t n_arg, int32_t site_idx, int32_t local_ref) {
    if (!g_jitr_frame || !g_jitr_frame->method || site_idx < 0 || size_t(site_idx) >= g_jitr_frame->method->int_scratch_sites.size()) return jitr::Bail;
    const auto& plan = g_jitr_frame->method->int_scratch_sites[size_t(site_idx)];
    if (n_arg != plan.size || g_jitr_frame->int_scratch_site != plan.site || local_ref <= 0 || size_t(local_ref) >= g_heap_raw.size()) return jitr::Bail;
    if (!(g_jitr_frame->int_scratch_ref == resource_key_of(local_ref))) return jitr::Bail;
    Obj& a = *g_heap_raw[size_t(local_ref)];
    if (!a.is_array || a.elems.kind() != 'I' || a.elems.size() != size_t(plan.size)) return jitr::Bail;
    std::memset(a.elems.int_bytes_for_write(), 0, size_t(plan.size) * 4u);
    return jitr::pack(0, local_ref);
}
static uint64_t jitr_h_static_leaf(int32_t packed, int32_t loc, int32_t) {
    const unsigned argc = uint32_t(packed) & 255u, depth = uint32_t(packed) >> 8;
    if (!g_jitr_slots || argc > 8 || depth < argc || depth > jitr::MaxStack) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - argc);
    int32_t args[8]{};
    for (unsigned i = 0; i < argc; ++i) {
        if (sp[2 * i + 1] != 0) return jitr::Bail;
        args[i] = sp[2 * i];
    }
    int32_t result = 0; unsigned executed = 0;
    if (!VMS_NATIVE(g_native_jit).call(t->jit_site, args, argc, 96, result, executed)) return jitr::Bail;
    return jitr::pack(result, 0);
}
static uint64_t jitr_h_icsetter(int32_t packed, int32_t cls, int32_t slots_packed) {
    const unsigned argc = uint32_t(packed) & 255u, depth = uint32_t(packed) >> 8;
    if (!g_jitr_slots || argc < 1 || argc > 2 || depth < argc + 1 || depth > jitr::MaxStack) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - argc - 1);
    const int32_t ref = sp[1];
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size()) return jitr::Bail;
    Obj& o = *g_heap_raw[size_t(ref)];
    if (o.is_array || o.cls < 0 || (cls >= 0 && o.cls != cls) || o.indexed_key) return jitr::Bail;
    const uint32_t s1 = uint32_t(slots_packed) & 0xffffu, s2 = (uint32_t(slots_packed) >> 16) & 0xffffu;
    if (s1 >= o.fast_fields_len || sp[3] < 0) return jitr::Bail;
    if (argc == 2 && (s2 >= o.fast_fields_len || sp[5] < 0)) return jitr::Bail;
    Value v1; v1.i = sp[2]; v1.ref = sp[3]; o.fast_fields[s1] = v1;
    if (argc == 2) { Value v2; v2.i = sp[4]; v2.ref = sp[5]; o.fast_fields[s2] = v2; }
    return 0;
}
static inline bool jitr_ic_cls_match(int32_t obj_cls, int32_t packed_cls) {
    if (packed_cls < 0) return true;
    const int32_t c1 = packed_cls & 0xffff;
    const int32_t c2 = ((packed_cls >> 16) & 0xffff) - 1;
    return obj_cls == c1 || (c2 >= 0 && obj_cls == c2);
}
static uint64_t jitr_h_icchk(int32_t ref, int32_t cls, int32_t) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size()) return jitr::Bail;
    const auto& o = *g_heap_raw[size_t(ref)]; if (o.is_array || o.cls < 0) return jitr::Bail;
    if (!jitr_ic_cls_match(o.cls, cls)) return jitr::Bail;   // cls < 0: invokespecial — any concrete class
    return 0;
}
static uint64_t jitr_h_icget(int32_t ref, int32_t cls, int32_t slot) {
    if (ref <= 0 || size_t(ref) >= g_heap_raw.size() || slot < 0) return jitr::Bail;
    const auto& o = *g_heap_raw[size_t(ref)];
    if (o.is_array || o.cls < 0 || !jitr_ic_cls_match(o.cls, cls) || uint32_t(slot) >= o.fast_fields_len) return jitr::Bail;
    const Value& v = o.fast_fields[size_t(slot)];
    if (v.is_long || v.l != 0 || v.ref < 0) return jitr::Bail;
    return jitr::pack(v.i, v.ref);
}
static bool classify_read_leaf(const Method& m);
static bool classify_static_read_leaf(const Method& m);
static bool classify_extended_read_leaf(const Method& m, bool allow_static, int depth = 0);
static uint64_t g_read_leaf_jit_gen = 1;
static bool jitr_run_compiled_read_leaf_direct(Method* m, const int32_t* src_pairs, unsigned count,
                                               unsigned budget, uint64_t& out_packed, uint32_t& out_ops);
static bool classify_switch_field_leaf(const Method& m);
static bool prepare_switch_field_cache(Method& m);
static bool is_reference_test_leaf(const Method& m);
static bool execute_read_leaf(Method* m, const Value* args, int count, unsigned budget, Value& result, unsigned& executed);
static bool classify_early_void_leaf(const Method& m);
static bool execute_early_void_leaf(Method* m, const Value* args, int count, unsigned budget);
static bool classify_write_leaf(const Method& m, bool allow_static);
static bool write_leaf_has_cold_call(const Method& m);
static bool execute_write_leaf(Method* m, const Value* args, int count, unsigned budget, Value& result, unsigned& executed);
static bool execute_write_leaf(Method* m, const Value* args, int count, unsigned budget, unsigned& executed);
static void jitr_attach_readleaf_direct(jitr::IcSite& ic, Method* t);
static bool jitr_method_jit_ready(const Method* t);
static uint64_t jitr_h_method_jit(int32_t packed, int32_t cls, int32_t loc);
static int jvm_op_length(const std::vector<uint8_t>& c, size_t pc);
static uint64_t jitr_h_static_readleaf(int32_t packed, int32_t loc, int32_t) {
    const uint32_t dyn_budget = g_jitr_rt.ic_budget;
    g_jitr_rt.ic_budget = 0;
    const unsigned argc = uint32_t(packed) & 255u, depth = uint32_t(packed) >> 8;
    if (!g_jitr_slots || argc > 8 || depth < argc || depth > jitr::MaxStack) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t) return jitr::Bail;
    unsigned max_b = (t->read_leaf_kind == 5) ? 512u : 128u;
    if (dyn_budget) {
        if (dyn_budget < 2) return jitr::Bail;
        max_b = std::min<unsigned>(max_b, dyn_budget - 1u);
    }
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - argc);
    uint64_t direct_ret = 0; uint32_t direct_ops = 0;
    if (jitr_run_compiled_read_leaf_direct(t, sp, argc, max_b, direct_ret, direct_ops)) {
        g_jitr_rt.last_ic_ops = 1u + direct_ops;
        return direct_ret;
    }
    Value args[8]{};
    for (unsigned i = 0; i < argc; ++i) { args[i].i = sp[2 * i]; args[i].ref = sp[2 * i + 1]; }
    Value result{}; unsigned executed = 0;
    if (!execute_read_leaf(t, args, int(argc), max_b, result, executed)) return jitr::Bail;
    if (result.is_long || result.l != 0 || result.ref < 0) return jitr::Bail;
    g_jitr_rt.last_ic_ops = 1u + executed;
    return jitr::pack(result.i, result.ref);
}
static uint64_t jitr_h_early_void_leaf(int32_t packed, int32_t cls, int32_t loc) {
    const unsigned argc = uint32_t(packed) & 255u;
    const unsigned depth = (uint32_t(packed) >> 8) & 0xffffu;
    const bool is_inst = (uint32_t(packed) >> 24) != 0;
    const unsigned need = argc + (is_inst ? 1u : 0u);
    if (!g_jitr_slots || need > 8 || depth < need || depth > jitr::MaxStack) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t || t->early_void_kind != 1) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - need);
    Value args[8]{};
    for (unsigned i = 0; i < need; ++i) { args[i].i = sp[2 * i]; args[i].ref = sp[2 * i + 1]; }
    if (is_inst && jitr_h_icchk(args[0].ref, cls, 0) == jitr::Bail) return jitr::Bail;
    if (!execute_early_void_leaf(t, args, int(need), 64)) return jitr::Bail;
    return 0;
}
static uint64_t jitr_h_icwriteleaf(int32_t packed, int32_t cls, int32_t loc) {
    const uint32_t dyn_budget = g_jitr_rt.ic_budget;
    g_jitr_rt.ic_budget = 0;
    const unsigned argc = uint32_t(packed) & 255u;
    const unsigned depth = (uint32_t(packed) >> 8) & 0xffffu;
    const bool is_inst = (uint32_t(packed) >> 24) != 0;
    const unsigned need = argc + (is_inst ? 1u : 0u);
    if (!g_jitr_slots || need > 8 || depth < need || depth > jitr::MaxStack) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t || t->write_leaf_kind != 1) return jitr::Bail;
    unsigned max_b = 192u;
    if (dyn_budget) {
        if (dyn_budget < 2) return jitr::Bail;
        max_b = std::min<unsigned>(192u, dyn_budget - 1u);
    }
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - need);
    Value args[8]{};
    for (unsigned i = 0; i < need; ++i) { args[i].i = sp[2 * i]; args[i].ref = sp[2 * i + 1]; }
    if (is_inst && jitr_h_icchk(args[0].ref, cls, 0) == jitr::Bail) return jitr::Bail;
    Value result{};
    unsigned executed = 0;
    if (!execute_write_leaf(t, args, int(need), max_b, result, executed)) return jitr::Bail;
    g_jitr_rt.last_ic_ops = 1u + executed;
    const bool is_void = !t->desc.empty() && t->desc.back() == 'V';
    if (is_void) return 0;
    return jitr::pack(result.i, result.ref);
}
// Inlined classify_read_leaf callee. Class guard / null / leaf decline -> Bail
// so the interpreter re-executes the invoke (including NPE at this pc).
static uint64_t jitr_h_icreadleaf(int32_t ref, int32_t cls, int32_t loc) {
    const uint32_t dyn_budget = g_jitr_rt.ic_budget;
    g_jitr_rt.ic_budget = 0;
    if (jitr_h_icchk(ref, cls, 0) == jitr::Bail) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t) return jitr::Bail;
    unsigned max_b = (t->read_leaf_kind == 5) ? 512u : 128u;
    if (dyn_budget) {
        if (dyn_budget < 2) return jitr::Bail;
        max_b = std::min<unsigned>(max_b, dyn_budget - 1u);
    }
    if (g_jitr_slots) {
        const int32_t self_pair[2] = {0, ref};
        uint64_t direct_ret = 0; uint32_t direct_ops = 0;
        if (jitr_run_compiled_read_leaf_direct(t, self_pair, 1, max_b, direct_ret, direct_ops)) {
            g_jitr_rt.last_ic_ops = 1u + direct_ops;
            return direct_ret;
        }
    }
    Value args[1]; args[0] = Value::of_ref(ref);
    Value result{}; unsigned executed = 0;
    if (!execute_read_leaf(t, args, 1, max_b, result, executed)) return jitr::Bail;
    if (result.is_long || result.l != 0 || result.ref < 0) return jitr::Bail;
    g_jitr_rt.last_ic_ops = 1u + executed;
    return jitr::pack(result.i, result.ref);
}
// Arguments stay in the live region slots until all checks succeed. Straight-line
// leaves charge fixed exact ops; branched leaves use FAST_DYN_COST (ic_budget /
// last_ic_ops) for exact per-path op-count accounting. A declined scratch run
// has zero Java effects.
static uint64_t jitr_h_icreadleaf_args(int32_t packed, int32_t cls, int32_t loc) {
    const uint32_t dyn_budget = g_jitr_rt.ic_budget;
    g_jitr_rt.ic_budget = 0;
    const unsigned argc=uint32_t(packed)&255u,depth=uint32_t(packed)>>8;
    if(!g_jitr_slots||argc<1||argc>7||depth<argc+1||depth>jitr::MaxStack)return jitr::Bail;
    Method* t=method_at(uint32_t(loc));
    if(!t)return jitr::Bail;
    if(t->cached_argc==255){const int a=count_args(t->desc);t->cached_argc=uint8_t(a>=0&&a<255?a:254);}
    if(t->cached_argc!=argc)return jitr::Bail;
    unsigned max_b = (t->read_leaf_kind == 5) ? 512u : 128u;
    if (dyn_budget) {
        if (dyn_budget < 2) return jitr::Bail;
        max_b = std::min<unsigned>(max_b, dyn_budget - 1u);
    }
    const unsigned base=depth-argc-1;
    const int32_t* sp=g_jitr_slots+2+2*(g_jitr_locals+base);
    if(jitr_h_icchk(sp[1],cls,0)==jitr::Bail)return jitr::Bail;
    uint64_t direct_ret=0; uint32_t direct_ops=0;
    if(jitr_run_compiled_read_leaf_direct(t,sp,argc+1,max_b,direct_ret,direct_ops)){
        g_jitr_rt.last_ic_ops=1u+direct_ops;
        return direct_ret;
    }
    Value args[8];
    for(unsigned i=0;i<=argc;++i){
        args[i].i=sp[2*i];
        args[i].ref=sp[2*i+1];
    }
    Value result{};unsigned executed=0;
    if(!execute_read_leaf(t,args,int(argc+1),max_b,result,executed))return jitr::Bail;
    if(result.is_long||result.l!=0||result.ref<0)return jitr::Bail;
    g_jitr_rt.last_ic_ops = 1u + executed;
    return jitr::pack(result.i,result.ref);
}
// Only read the reviewed Vector through the same monitor, array and bounds
// protocol as the interpreter. A compiled region cannot allocate the first
// monitor record or suspend on a foreign owner.
static uint64_t jitr_h_icvector_read(int32_t packed,int32_t cls,int32_t loc) {
    const unsigned argc=uint32_t(packed)&255u,depth=uint32_t(packed)>>8;
    if(!g_jitr_slots||argc>1||depth<argc+1||depth>jitr::MaxStack)return jitr::Bail;
    Method* method=method_at(uint32_t(loc));
    if(!method||method->class_id!=cls)return jitr::Bail;
    const int32_t* slot=g_jitr_slots+2+2*(g_jitr_locals+depth-argc-1);
    Value args[2]{};
    for(unsigned i=0;i<=argc;++i){args[i].i=slot[2*i];args[i].ref=slot[2*i+1];}
    Value result{};
    if(!library_intrinsic_dispatch(argc?LibVectorGet:LibVectorSize,method,args,result,true))return jitr::Bail;
    return jitr::pack(result.i,result.ref);
}
// Exact arities of the synchronous Graphics intrinsics. Image and RGB-colour
// guards below exclude every Java exception before calling the rasterizer.
static int jitr_gfx_argc(unsigned id) {
    switch(id) {
    case 1:case 3:case 6:case 7:case 9:case 18:case 24:return 4;
    case 2:return 9;
    case 4:case 25:case 26:return 1;
    case 5:return 3;
    case 8:return 2;
    case 17:return 8;
    case 19:case 20:case 21:case 22:case 23:return 6;
    case 27:return 5;
    case 28:return 10;
    default:return jitr::graphics_query(id)?0:-1;
    }
}
// Graphics intrinsics use the same gfx_intrinsic() as the interpreter. Args are read from the live region slots
// (g_jitr_slots); a class miss or null returns Bail so the invoke is re-executed by the interpreter.
static uint64_t g_jitr_gfx_bail_slots = 0, g_jitr_gfx_bail_cls = 0, g_jitr_gfx_ok = 0;
static uint64_t jitr_h_icgfx(int32_t ref, int32_t cls, int32_t pack) {
    const unsigned argc = (uint32_t(pack) >> 8) & 0xff, depth = (uint32_t(pack) >> 16) & 0xffff, id = uint32_t(pack) & 0xff;
    if (!g_jitr_slots || int(argc)!=jitr_gfx_argc(id) || depth < argc + 1 || depth > jitr::MaxStack) {
        ++g_jitr_gfx_bail_slots;
        
        return jitr::Bail; }
    if (jitr_h_icchk(ref, cls, 0) == jitr::Bail) {
        ++g_jitr_gfx_bail_cls;
        
        return jitr::Bail; }
    if(jitr::graphics_query(id)){
        Frame* caller=g_jitr_frame;
        Method* method=nullptr;
        const int pc=g_jitr_slots[0];
        Method* owner_m=caller?caller->method:g_jitr_method;
        if(owner_m){
            if(pc<0||size_t(pc)>=owner_m->quick.size())return jitr::Bail;
            const auto& site=owner_m->quick[size_t(pc)];
            if(site.kind!=4||site.vclass!=cls||site.intrinsic!=id)return jitr::Bail;
            method=method_at((uint32_t(site.va)<<16)|uint32_t(site.vb));
            if(!method)return jitr::Bail;
        }
        const int previous_pc=caller?caller->op_pc:0;
        if(caller)caller->op_pc=pc;
        const int result=gfx_query_intrinsic(id,ref,method);
        if(caller)caller->op_pc=previous_pc;
        ++g_jitr_gfx_ok;
        return jitr::pack(result,0);
    }
    if(!g_jitr_frame&&id==1&&VMS_RS(g_screen_w)==360&&VMS_RS(g_screen_h)==360)return jitr::Bail;
    Value a[12]; const unsigned base = depth - argc - 1;
    for (unsigned i = 0; i <= argc; ++i) { a[i].i = g_jitr_slots[2 + 2 * (g_jitr_locals + base + i)]; a[i].ref = g_jitr_slots[3 + 2 * (g_jitr_locals + base + i)]; }
    // Slots are not GC roots. No throwing operation, counter increment or
    // pixel/state write may precede these checks. The interpreter owns errors.
    if(id==5) {
        for(unsigned i=1;i<=3;++i)if(a[i].i<0||a[i].i>255)return jitr::Bail;
    } else if(id==1||id==2) {
        const int image=a[1].ref;
        if(image<=0||size_t(image)>=g_heap_raw.size())return jitr::Bail;
        const auto& src=*g_heap_raw[size_t(image)];
        if(src.is_array||src.cls<0)return jitr::Bail;
        if(!gfx_anchor_ok(a[id==1?4:9].i,false))return jitr::Bail;
        if(id==2) {
            const GfxFastCache* gf=gfx_fast_of(ref);
            const int target=gf?gf->target:0;
            if(target==image||
               a[2].i<0||a[3].i<0||a[4].i<0||a[5].i<0||
               int64_t(a[2].i)+a[4].i>src.width||int64_t(a[3].i)+a[5].i>src.height||
               a[6].i<0||a[6].i>7)return jitr::Bail;
        }
    } else if(id==17) {
        const int arr=a[1].ref;
        if(arr<=0||size_t(arr)>=g_heap_raw.size())return jitr::Bail;
        const auto& ao=*g_heap_raw[size_t(arr)];
        if(!ao.is_array||ao.elems.kind()!='I')return jitr::Bail;
        if(!raster_primitives::array_range(ao.elems.size(),a[2].i,a[3].i,a[6].i,a[7].i))return jitr::Bail;
    } else if(id==24) {
        const int sref=a[1].ref;
        if(sref<=0||size_t(sref)>=g_heap_raw.size()||g_heap_raw[size_t(sref)]->is_array)return jitr::Bail;
        if(!gfx_anchor_ok(a[4].i,true))return jitr::Bail;
    } else if(id==27) {
        const int img=a[1].ref;
        if(img<=0||size_t(img)>=g_heap_raw.size()||g_heap_raw[size_t(img)]->is_array)return jitr::Bail;
        if(pixel_compat236::transform(a[5].i)<0)return jitr::Bail;
        const int anchor=a[4].i, horiz=anchor&13, vert=anchor&50;
        if(anchor&&((anchor&~63)||(horiz!=1&&horiz!=4&&horiz!=8)||(vert!=2&&vert!=16&&vert!=32)))return jitr::Bail;
    } else if(id==28) {
        const int arr=a[1].ref, w=a[7].i, h=a[8].i, fmt=a[10].i;
        if(arr<=0||size_t(arr)>=g_heap_raw.size())return jitr::Bail;
        const auto& ao=*g_heap_raw[size_t(arr)];
        if(!ao.is_array||ao.elems.kind()!='I')return jitr::Bail;
        if(w<0||h<0||pixel_compat236::transform(a[9].i)<0||(fmt!=888&&fmt!=8888&&fmt!=0x8888))return jitr::Bail;
        if(!raster_primitives::array_range(ao.elems.size(),a[3].i,a[4].i,w,h))return jitr::Bail;
    }
    // drawLine diagnostics and existing image compatibility guards need the
    // precise invocation BCI. Restore the live frame before returning to JIT.
    Frame* caller=(id==1||id==2||id==9)?g_jitr_frame:nullptr;
    const int previous_pc=caller?caller->op_pc:0;
    if(caller)caller->op_pc=g_jitr_slots[0];
    gfx_intrinsic(uint8_t(id), a);
    if(caller)caller->op_pc=previous_pc;
    if (VMS_EXEC(g_thrown)) return jitr::Bail;
    ++g_jitr_gfx_ok; return 0;
}
static uint64_t jitr_h_static_gfx(int32_t packed, int32_t loc, int32_t) {
    const unsigned argc = uint32_t(packed) & 255u, depth = uint32_t(packed) >> 8;
    if (!g_jitr_slots || argc > 10 || depth < argc || depth > jitr::MaxStack) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t || t->static_gfx_plan.state != 2) return jitr::Bail;
    const auto& pl = t->static_gfx_plan;
    const unsigned id = pl.intrinsic, gargc = pl.gfx_argc;
    if (gargc + 1 > 12) return jitr::Bail;
    const int32_t* sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + depth - argc);
    Value a[12]{};
    for (unsigned i = 0; i <= gargc; ++i) {
        if (pl.src_param[i] >= 0) {
            const unsigned p = unsigned(pl.src_param[i]);
            if (p >= argc) return jitr::Bail;
            a[i].i = sp[2 * p]; a[i].ref = sp[2 * p + 1];
        } else if (pl.src_param[i] == -2) {
            const int sc = pl.src_static_cls[i], ss = pl.src_const[i];
            if (sc < 0 || size_t(sc) >= VMS_CL(g_classes).size() || ss < 0) return jitr::Bail;
            const auto& cls = VMS_CL(g_classes)[size_t(sc)];
            if (cls.init_state != 2 || size_t(ss) >= cls.statics.size()) return jitr::Bail;
            const Value& sv = cls.statics[size_t(ss)];
            if (sv.is_long || sv.l != 0 || sv.ref < 0) return jitr::Bail;
            a[i] = sv;
        } else if (pl.src_param[i] == -3) {
            a[i] = Value::of_ref(0);
        } else {
            a[i].i = pl.src_const[i]; a[i].ref = 0;
        }
    }
    const int ref = a[0].ref;
    if (jitr_h_icchk(ref, pl.gfx_vclass, 0) == jitr::Bail) return jitr::Bail;
    if (pl.returns_int) {
        Method* qm = method_at(pl.query_loc);
        if (!qm) return jitr::Bail;
        Frame* caller = g_jitr_frame;
        const int previous_pc = caller ? caller->op_pc : 0;
        if (caller) caller->op_pc = g_jitr_slots[0];
        const int result = gfx_query_intrinsic(id, ref, qm);
        if (caller) caller->op_pc = previous_pc;
        ++g_jitr_gfx_ok;
        return jitr::pack(result, 0);
    }
    if (pl.second_intrinsic) {
        if (pl.cond_cls < 0 || size_t(pl.cond_cls) >= VMS_CL(g_classes).size() || pl.cond_slot < 0) return jitr::Bail;
        const auto& cc = VMS_CL(g_classes)[size_t(pl.cond_cls)];
        if (cc.init_state != 2 || size_t(pl.cond_slot) >= cc.statics.size()) return jitr::Bail;
    }
    if (id == 5) {
        for (unsigned i = 1; i <= 3; ++i) if (a[i].i < 0 || a[i].i > 255) return jitr::Bail;
    } else if (id == 1 || id == 2) {
        const int image = a[1].ref;
        if (image <= 0 || size_t(image) >= g_heap_raw.size()) return jitr::Bail;
        const auto& src = *g_heap_raw[size_t(image)];
        if (src.is_array || src.cls < 0) return jitr::Bail;
        if (!gfx_anchor_ok(a[id == 1 ? 4 : 9].i, false)) return jitr::Bail;
        if (id == 2) {
            const GfxFastCache* gf = gfx_fast_of(ref);
            const int target = gf ? gf->target : 0;
            if (target == image ||
                a[2].i < 0 || a[3].i < 0 || a[4].i < 0 || a[5].i < 0 ||
                int64_t(a[2].i) + a[4].i > src.width || int64_t(a[3].i) + a[5].i > src.height ||
                a[6].i < 0 || a[6].i > 7) return jitr::Bail;
        }
    } else if (id == 17) {
        const int arr = a[1].ref;
        if (arr <= 0 || size_t(arr) >= g_heap_raw.size()) return jitr::Bail;
        const auto& ao = *g_heap_raw[size_t(arr)];
        if (!ao.is_array || ao.elems.kind() != 'I') return jitr::Bail;
        if (!raster_primitives::array_range(ao.elems.size(), a[2].i, a[3].i, a[6].i, a[7].i)) return jitr::Bail;
    } else if (id == 24) {
        const int sref = a[1].ref;
        if (sref <= 0 || size_t(sref) >= g_heap_raw.size() || g_heap_raw[size_t(sref)]->is_array) return jitr::Bail;
        if (!gfx_anchor_ok(a[4].i, true)) return jitr::Bail;
    } else if (id == 27) {
        const int img = a[1].ref;
        if (img <= 0 || size_t(img) >= g_heap_raw.size() || g_heap_raw[size_t(img)]->is_array) return jitr::Bail;
        if (pixel_compat236::transform(a[5].i) < 0) return jitr::Bail;
        const int anchor = a[4].i, horiz = anchor & 13, vert = anchor & 50;
        if (anchor && ((anchor & ~63) || (horiz != 1 && horiz != 4 && horiz != 8) || (vert != 2 && vert != 16 && vert != 32))) return jitr::Bail;
    } else if (id == 28) {
        const int arr = a[1].ref, w = a[7].i, h = a[8].i, fmt = a[10].i;
        if (arr <= 0 || size_t(arr) >= g_heap_raw.size()) return jitr::Bail;
        const auto& ao = *g_heap_raw[size_t(arr)];
        if (!ao.is_array || ao.elems.kind() != 'I') return jitr::Bail;
        if (w < 0 || h < 0 || pixel_compat236::transform(a[9].i) < 0 || (fmt != 888 && fmt != 8888 && fmt != 0x8888)) return jitr::Bail;
        if (!raster_primitives::array_range(ao.elems.size(), a[3].i, a[4].i, w, h)) return jitr::Bail;
    }
    Frame* caller = (id == 1 || id == 2 || id == 9 || pl.second_intrinsic == 9) ? g_jitr_frame : nullptr;
    const int previous_pc = caller ? caller->op_pc : 0;
    if (caller) caller->op_pc = g_jitr_slots[0];
    gfx_intrinsic(uint8_t(id), a);
    if (!VMS_EXEC(g_thrown) && pl.second_intrinsic) {
        const bool cond = VMS_CL(g_classes)[size_t(pl.cond_cls)].statics[size_t(pl.cond_slot)].i != 0;
        if (cond != pl.cond_invert) gfx_intrinsic(pl.second_intrinsic, a);
    }
    if (caller) caller->op_pc = previous_pc;
    if (VMS_EXEC(g_thrown)) return jitr::Bail;
    ++g_jitr_gfx_ok;
    return 0;
}
static bool jitr_parse_static_gfx(Method& t, unsigned argc) {
#ifdef J2ME_P61_PROF
    (void)t; (void)argc; return false;
#else
    if (t.static_gfx_plan.state == 2) return true;
    if (t.static_gfx_plan.state == 1) return false;
    const bool is_void = !t.desc.empty() && t.desc.back() == 'V';
    const bool is_int = !t.desc.empty() && t.desc.back() == 'I';
    if (t.native || (t.flags & (0x0008 | 0x0020 | 0x0100 | 0x0400)) != 0x0008 || !t.handlers.empty() ||
        t.code.size() < 5 || t.code.size() > 72 || argc > 10 || (!is_void && !is_int) ||
        t.desc.find('J') != std::string::npos || t.desc.find('D') != std::string::npos || count_args(t.desc) != int(argc)) {
        t.static_gfx_plan.state = 1; return false;
    }
    if (t.class_id < 0 || size_t(t.class_id) >= VMS_CL(g_classes).size()) { t.static_gfx_plan.state = 1; return false; }
    const auto& cp = VMS_CL(g_classes)[size_t(t.class_id)].cp;
    const auto& b = t.code;
    Method::StaticGfxPlan pl;
    unsigned pushed = 0, ops = 0;
    size_t p = 0;
    while (p < b.size()) {
        const int op = b[p];
        if (op == 182 || op == 185) break;
        if (pushed >= 12) { t.static_gfx_plan.state = 1; return false; }
        if (op == 21 || op == 25) {
            if (p + 1 >= b.size() || b[p + 1] >= argc) { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed++] = int8_t(b[p + 1]); p += 2;
        } else if ((op >= 26 && op <= 29) || (op >= 42 && op <= 45)) {
            const unsigned idx = unsigned((op - 26) % 4);
            if (idx >= argc) { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed++] = int8_t(idx); p += 1;
        } else if (op == 1) {
            pl.src_param[pushed++] = -3; p += 1;
        } else if (op >= 2 && op <= 8) {
            pl.src_param[pushed] = -1; pl.src_const[pushed++] = op - 3; p += 1;
        } else if (op == 16) {
            if (p + 1 >= b.size()) { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed] = -1; pl.src_const[pushed++] = int8_t(b[p + 1]); p += 2;
        } else if (op == 17) {
            if (p + 2 >= b.size()) { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed] = -1; pl.src_const[pushed++] = jitr::s16(b.data() + p + 1); p += 3;
        } else if (op == 18 || op == 19) {
            const size_t extra = op == 18 ? 1u : 2u;
            if (p + extra >= b.size()) { t.static_gfx_plan.state = 1; return false; }
            const unsigned cidx = op == 18 ? b[p + 1] : unsigned((b[p + 1] << 8) | b[p + 2]);
            if (cidx >= cp.size() || (cp[cidx].tag != 3 && cp[cidx].tag != 4)) { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed] = -1; pl.src_const[pushed++] = cp[cidx].a; p += 1u + extra;
        } else if (op == 178) {
            if (p + 2 >= b.size()) { t.static_gfx_plan.state = 1; return false; }
            if (p >= t.quick.size()) return false;
            const QuickSite& sq = t.quick[p];
            if (sq.kind == 0) return false;
            if (sq.kind != 1 || sq.a < 0 || size_t(sq.a) >= VMS_CL(g_classes).size() || sq.b < 0) {
                t.static_gfx_plan.state = 1; return false;
            }
            const unsigned cidx = (unsigned(b[p + 1]) << 8) | b[p + 2];
            if (cidx == 0 || cidx >= cp.size() || cp[cidx].tag != 9) { t.static_gfx_plan.state = 1; return false; }
            const int nti = cp[cidx].b;
            if (nti <= 0 || size_t(nti) >= cp.size() || cp[size_t(nti)].tag != 12) { t.static_gfx_plan.state = 1; return false; }
            const int di = cp[size_t(nti)].b;
            if (di <= 0 || size_t(di) >= cp.size() || cp[size_t(di)].tag != 1) { t.static_gfx_plan.state = 1; return false; }
            const auto& fd = cp[size_t(di)].utf;
            if (fd.empty() || fd[0] == 'J' || fd[0] == 'D') { t.static_gfx_plan.state = 1; return false; }
            pl.src_param[pushed] = -2;
            pl.src_static_cls[pushed] = sq.a;
            pl.src_const[pushed++] = sq.b;
            p += 3;
        } else {
            t.static_gfx_plan.state = 1; return false;
        }
        ++ops;
    }
    const size_t inv_len = (p < b.size() && b[p] == 185) ? 5u : 3u;
    if (p + inv_len + 1 > b.size() || (b[p] != 182 && b[p] != 185)) { t.static_gfx_plan.state = 1; return false; }
    if (p >= t.quick.size()) return false;
    const QuickSite& gq = t.quick[p];
    if (gq.kind != 4 || !gq.intrinsic || gq.vclass < 0) {
        if (gq.kind != 0) t.static_gfx_plan.state = 1;
        return false;
    }
    const bool is_query = jitr::graphics_query(gq.intrinsic);
    if (is_int != is_query) { t.static_gfx_plan.state = 1; return false; }
    const int gargc = jitr_gfx_argc(gq.intrinsic);
    if (gargc < 0 || gargc > 10 || pushed != unsigned(gargc) + 1u) { t.static_gfx_plan.state = 1; return false; }
    if (b[p] == 185 && (b[p + 3] != unsigned(gargc) + 1u || b[p + 4] != 0)) { t.static_gfx_plan.state = 1; return false; }
    if (p + inv_len + 1 == b.size() && b[p + inv_len] == (is_query ? 172 : 177)) {
        pl.intrinsic = gq.intrinsic; pl.gfx_argc = uint8_t(gargc); pl.gfx_vclass = gq.vclass;
        pl.returns_int = is_query;
        pl.query_loc = (uint32_t(gq.va) << 16) | uint32_t(gq.vb);
        pl.callee_ops = uint8_t(ops + 2);
        pl.state = 2;
        t.static_gfx_plan = pl;
        return true;
    }
    // Optional conditional 2nd Graphics call with identical arguments: <call1>; getstatic <flag>; ifeq/ifne -> ret; <call2>; return
    if (b[p] == 182 && !is_query && !r4::state.active && b.back() == 177 && p + 9 + p + 4 == b.size() &&
        b[p + 3] == 178 && (b[p + 6] == 153 || b[p + 6] == 154) &&
        int(p + 6) + jitr::s16(b.data() + p + 7) == int(b.size() - 1) &&
        std::equal(b.begin(), b.begin() + ptrdiff_t(p), b.begin() + ptrdiff_t(p + 9)) &&
        b[p + 9 + p] == 182) {
        const size_t cpc = p + 3, i2pc = p + 9 + p;
        if (i2pc >= t.quick.size()) return false;
        const QuickSite& cq = t.quick[cpc];
        const QuickSite& gq2 = t.quick[i2pc];
        if (cq.kind != 1 || gq2.kind != 4) return false;
        const bool safe2 = gq2.intrinsic == 3 || gq2.intrinsic == 4 || gq2.intrinsic == 6 || gq2.intrinsic == 7 || gq2.intrinsic == 8 || gq2.intrinsic == 9;
        if (!safe2 || gq2.vclass != gq.vclass || jitr_gfx_argc(gq2.intrinsic) != gargc ||
            cq.a < 0 || size_t(cq.a) >= VMS_CL(g_classes).size() || cq.b < 0) {
            t.static_gfx_plan.state = 1; return false;
        }
        pl.intrinsic = gq.intrinsic; pl.second_intrinsic = gq2.intrinsic;
        pl.gfx_argc = uint8_t(gargc); pl.gfx_vclass = gq.vclass;
        pl.cond_cls = cq.a; pl.cond_slot = cq.b; pl.cond_invert = (b[p + 6] == 154);
        pl.callee_ops = uint8_t(std::min<unsigned>(ops * 2u + 5u, 250u));
        pl.state = 2;
        t.static_gfx_plan = pl;
        return true;
    }
    t.static_gfx_plan.state = 1;
    return false;
#endif
}
static uint64_t jitr_h_cast(int32_t ref, int32_t site, int32_t) {
    if (ref == 0) return 0;                                                   // null passes checkcast
    if (ref < 0 || size_t(ref) >= g_heap_raw.size() || size_t(site) >= g_jitr_casts.size()) return jitr::Bail;
    const auto& o = *g_heap_raw[size_t(ref)]; if (!o.is_array && o.cls >= 0 && o.cls == g_jitr_casts[size_t(site)].ok_cls) return 0;
    return jitr::Bail;                                                        // unknown / failing -> interpreter decides and throws
}
static uint64_t jitr_h_inst(int32_t ref, int32_t site, int32_t) {
    if (ref == 0) return jitr::pack(0, 0);
    if (ref < 0 || size_t(ref) >= g_heap_raw.size() || size_t(site) >= g_jitr_casts.size()) return jitr::Bail;
    const auto& o = *g_heap_raw[size_t(ref)]; const auto& c = g_jitr_casts[size_t(site)];
    if (o.is_array || o.cls < 0) return jitr::Bail;
    if (o.cls == c.ok_cls) return jitr::pack(1, 0); if (o.cls == c.no_cls) return jitr::pack(0, 0);
    return jitr::Bail;
}
// Learn a cast site's receiver class in VM context, at the exact point the interpreter is about to evaluate the
// same type_compatible() for the same op (identical side effects, which are idempotent class loads).
static void jitr_learn_cast(int site, int ref) {
    if (site < 0 || size_t(site) >= g_jitr_casts.size() || ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return;
    const auto& o = VMS_HEAP(g_heap)[ref]; if (o.is_array || o.cls < 0) return;
    auto& c = g_jitr_casts[size_t(site)]; if (o.cls == c.ok_cls || o.cls == c.no_cls) return;
    const int cls = o.cls; const bool ok = type_compatible(ref, c.name);
    if (ok && c.ok_cls < 0) c.ok_cls = cls; else if (!ok && c.no_cls < 0) c.no_cls = cls;
}
static bool city_method_traced_name(const Method* m) {   // same set as city_method_enter(); keep those calls interpreted
    const std::string& owner = VMS_CL(g_classes)[m->class_id].name;
    return (owner=="ca"&&((m->name=="c"&&m->desc=="(I)V")||(m->name=="d"&&m->desc=="()V")))||((owner=="i"||owner=="ac")&&m->name=="a"&&m->desc=="(I)V")||
        (owner=="ac"&&m->name=="<init>")||(owner=="j"&&((m->name=="c"&&m->desc=="(I)V")||(m->name=="g"&&m->desc=="()V")));
}
// V7: Polymorphic invokevirtual/invokeinterface side-table cache (zero QuickSite bloat)
// and 2-way same-target PIC tracking for inherited virtual methods.
struct PolyInvokeSlot {
    uint64_t epoch = 0;
    const Method* caller = nullptr;
    int32_t pc = -1;
    int32_t runtime_cls = -1;
    Method* target = nullptr;
    int32_t va = -1, vb = -1;
    uint8_t argc = 0, flags = 0, intrinsic = 0, library_intrinsic = 0;
};
static std::array<PolyInvokeSlot, 2048> g_poly_invoke_cache{};
struct JitrPolySameTarget {
    uint64_t epoch = 0;
    int32_t c1 = -1, c2 = -1, va = -1, vb = -1;
};
static std::unordered_map<uint64_t, JitrPolySameTarget> g_jitr_poly_same_target;
static inline uint64_t jitr_poly_key(const Method* caller, int pc) {
    return (uint64_t(reinterpret_cast<uintptr_t>(caller)) << 16) ^ uint64_t(uint32_t(pc));
}
static inline void jitr_poly_record_same(const Method* caller, int pc, int32_t c1, int32_t c2, int32_t va, int32_t vb) {
    if (!caller || pc < 0 || c1 < 0 || c2 < 0 || c1 == c2 || c1 > 0xffff || c2 > 0x7ffe) return;
    if (g_jitr_poly_same_target.size() >= 1024 && g_jitr_poly_same_target.find(jitr_poly_key(caller, pc)) == g_jitr_poly_same_target.end()) return;
    auto& e = g_jitr_poly_same_target[jitr_poly_key(caller, pc)];
    if (e.epoch != resver::g_epoch || e.va != va || e.vb != vb) {
        e = {resver::g_epoch, c1, c2, va, vb};
    }
}
static inline int32_t jitr_poly_pack_cls(const Method* caller, int pc, int32_t base_cls, int32_t va, int32_t vb) {
    if (base_cls < 0 || g_jitr_poly_same_target.empty()) return base_cls;
    auto it = g_jitr_poly_same_target.find(jitr_poly_key(caller, pc));
    if (it == g_jitr_poly_same_target.end()) return base_cls;
    const auto& e = it->second;
    if (e.epoch != resver::g_epoch || e.va != va || e.vb != vb) return base_cls;
    return jitr::pack_ic_cls(e.c1, e.c2);
}
static inline bool jitr_poly_has_pair(const Method* caller, int pc) {
    if (g_jitr_poly_same_target.empty()) return false;
    auto it = g_jitr_poly_same_target.find(jitr_poly_key(caller, pc));
    return it != g_jitr_poly_same_target.end() && it->second.epoch == resver::g_epoch && it->second.c1 >= 0 && it->second.c2 >= 0;
}
// Recognise a trivial callee for the monomorphic (or 2-way inherited) IC. Only bodies whose every op is a pure read are inlined.
static jitr::IcSite jitr_ic_for(const Method* caller, int pc) {
    jitr::IcSite ic; const auto& c = caller->code; const int op = c[size_t(pc)];
    if (size_t(pc) >= caller->quick.size()) return ic;
    const QuickSite& q = caller->quick[size_t(pc)];
    // Interface calls share the resolved virtual target/class guard. Their
    // count/reserved operands are part of a five-byte instruction; only the
    // existing non-wide, bounded callees below can be represented here.
    if (op == 185 && (size_t(pc) + 4 >= c.size() || c[size_t(pc) + 3] != unsigned(q.argc) + 1 || c[size_t(pc) + 4] != 0)) return ic;
    if(op==184){
#ifndef J2ME_P61_PROF
        if(q.kind!=3||q.a<0||q.b<0||size_t(q.a)>=VMS_CL(g_classes).size())return ic;
        auto& owner=VMS_CL(g_classes)[q.a];
        // Initialization is monotonic in this suite epoch. Reset/restore
        // invalidate all compiled regions along with the recorded call site.
        if(owner.init_state!=2||size_t(q.b)>=owner.methods.size())return ic;
        auto& target=owner.methods[q.b];
        if(owner.name=="java/lang/Math"&&q.argc==1&&!q.flags){
            static constexpr uint8_t verified[]={26,156,0,8,26,116,167,0,4,26,172};
            if(target.name=="abs"&&target.desc=="(I)I"&&target.class_id==q.a&&!target.native&&
               target.max_locals==1&&target.max_stack==1&&
               (target.flags&(0x0008|0x0020|0x0100|0x0400))==0x0008&&target.handlers.empty()&&
               target.code.size()==sizeof(verified)&&std::equal(target.code.begin(),target.code.end(),verified)){
                ic.kind=jitr::IC_STATIC_ABS;ic.argc=1;
                ic.cost=jitr::AbsNonnegativeCost;ic.value=jitr::AbsNegativeCost;
                return ic;
            }
        }
        if(!r4::state.active&&q.argc==2&&!q.flags&&!target.native&&(target.flags&(0x0008|0x0020|0x0100|0x0400))==0x0008&&target.handlers.empty()&&target.desc=="(II)I"){
            auto is_math_mm=[&](const Class& oc,const Method& m)->int{
                if(oc.name!="java/lang/Math"||m.desc!="(II)I"||m.native||!m.handlers.empty())return -1;
                if(m.name=="min")return 0;
                if(m.name=="max")return 1;
                return -1;
            };
            int mm=is_math_mm(owner,target);
            if(mm>=0){ic.kind=jitr::IC_STATIC_MINMAX;ic.argc=2;ic.cost=6;ic.value=mm;return ic;}
            if(target.code.size()==6&&target.code[0]==26&&target.code[1]==27&&target.code[2]==184&&target.code[5]==172&&2<target.quick.size()){
                const auto& iq=target.quick[2];
                if(iq.kind==3&&iq.argc==2&&!iq.flags&&iq.a>=0&&size_t(iq.a)<VMS_CL(g_classes).size()){
                    const auto& ioc=VMS_CL(g_classes)[size_t(iq.a)];
                    if(ioc.init_state==2&&size_t(iq.b)<ioc.methods.size()){
                        mm=is_math_mm(ioc,ioc.methods[size_t(iq.b)]);
                        if(mm>=0){ic.kind=jitr::IC_STATIC_MINMAX;ic.argc=2;ic.cost=10;ic.value=mm;return ic;}
                    }
                }
            }
        }
        if(!(q.flags&1)&&q.argc==1&&!target.native&&(target.flags&(0x0008|0x0020|0x0100|0x0400))==0x0008&&target.handlers.empty()&&
           target.code.size()==8&&target.code[0]==42&&(target.code[1]==198||target.code[1]==199)&&
           target.code[2]==0&&target.code[3]==5&&(target.code[4]==3||target.code[4]==4)&&target.code[5]==172&&
           (target.code[6]==3||target.code[6]==4)&&target.code[7]==172&&!target.desc.empty()&&target.desc.back()=='Z'){
            const uint8_t on_null=target.code[target.code[1]==198?6:4]-3;
            const uint8_t on_nonnull=target.code[target.code[1]==198?4:6]-3;
            ic.kind=jitr::IC_STATIC_REFTEST;ic.argc=1;ic.cost=5;ic.value=int32_t(on_null|(on_nonnull<<1));
            return ic;
        }
        const uint32_t loc=(uint32_t(q.a)<<16)|uint32_t(q.b);
        if(q.argc<=10&&!city_method_traced_name(&target)&&jitr_parse_static_gfx(target,q.argc)){
            ic.kind=jitr::IC_STATIC_GFX;ic.argc=q.argc;ic.slot=int32_t(loc);
            ic.value=target.static_gfx_plan.returns_int?1:0;
            ic.cost=uint8_t(std::min<unsigned>(1u+target.static_gfx_plan.callee_ops,255u));
            return ic;
        }
        if(!(q.flags&1)&&q.argc<=8&&!target.native&&!city_method_traced_name(&target)&&
           (target.flags&(0x0008|0x0020|0x0100|0x0400))==0x0008&&target.handlers.empty()&&
           target.jit_site.epoch==VMS_NATIVE(g_native_jit).epoch()&&target.jit_site.entry>=0&&
           target.code.size()<=160){
            // Verify acyclic pure int leaf so conservative static op count bounds execution.
            const auto& tb=target.code;
            unsigned ops=0; bool acyclic=true;
            for(size_t p=0;p<tb.size();){
                const int len=jvm_op_length(tb,p);
                if(len<=0||p+size_t(len)>tb.size()){acyclic=false;break;}
                const int ins=tb[p];
                if((ins>=153&&ins<=167)||ins==198||ins==199){
                    const int dst=int(p)+jitr::s16(tb.data()+p+1);
                    if(dst<=int(p)){acyclic=false;break;}
                } else if(ins==170||ins==171||ins==200||ins==201){acyclic=false;break;}
                ++ops; p+=size_t(len);
            }
            if(acyclic&&ops>0&&ops<=90&&count_args(target.desc)==int(q.argc)){
                ic.kind=jitr::IC_STATIC_LEAF;ic.argc=q.argc;ic.slot=int32_t(loc);
                ic.cost=uint8_t(std::min<unsigned>(1u+ops,255u));
                return ic;
            }
        }
        if(!r4::state.active&&!(q.flags&1)&&q.argc<=8&&!target.native&&!city_method_traced_name(&target)&&
           classify_static_read_leaf(target)&&count_args(target.desc)==int(q.argc)){
            bool has_branch = false;
            auto count_sops=[&](const Method& lm,int depth,auto& self_fn)->unsigned{
                unsigned ops=0;
                for(size_t p=0;p<lm.code.size();){
                    const int len=jvm_op_length(lm.code,p);
                    if(len<=0)return 0;
                    const int ins=lm.code[p];
                    if((ins>=153&&ins<=167)||ins==198||ins==199||
                       ((ins==172||ins==176)&&p+size_t(len)!=lm.code.size())) has_branch = true;
                    if((ins==182||ins==183||ins==184)&&depth<2&&p<lm.quick.size()){
                        const auto& sq=lm.quick[p];
                        const Method* sub=nullptr;
                        if(ins==182&&sq.kind==4)sub=method_at((uint32_t(sq.va)<<16)|uint32_t(sq.vb));
                        else if((ins==183||ins==184)&&sq.kind==3)sub=method_at((uint32_t(sq.a)<<16)|uint32_t(sq.b));
                        if(!sub||sub==&lm)return 0;
                        const unsigned sops=self_fn(*sub,depth+1,self_fn);
                        if(!sops)return 0;
                        ops+=1+sops;
                    } else ++ops;
                    p+=size_t(len);
                }
                return ops;
            };
            const unsigned ops=count_sops(target,0,count_sops);
            if(ops>0&&ops<=120){
                ic.kind=jitr::IC_STATIC_READLEAF;ic.argc=q.argc;ic.slot=int32_t(loc);
                if(has_branch){
                    ic.fast_subkind=jitr::FAST_DYN_COST;
                    ic.cost=2;
                }else{
                    ic.cost=uint8_t(std::min<unsigned>(1u+ops,255u));
                }
                jitr_attach_readleaf_direct(ic,&target);
                return ic;
            }
        }
        if(!r4::state.active&&!(q.flags&1)&&q.argc<=8&&!target.native&&!city_method_traced_name(&target)&&
           count_args(target.desc)==int(q.argc)&&
           !(target.read_leaf_jit_epoch==g_read_leaf_jit_gen&&target.read_leaf_jit_state==2)&&
           classify_extended_read_leaf(target,true)){
            ic.kind=jitr::IC_STATIC_READLEAF;ic.argc=q.argc;ic.slot=int32_t(loc);
            ic.fast_subkind=jitr::FAST_DYN_COST;ic.cost=2;
            jitr_attach_readleaf_direct(ic,&target);
            return ic;
        }
        if(!r4::state.active&&!VMS_EXEC(g_execution_profile).enabled&&q.argc<=8&&!target.native&&
           !city_method_traced_name(&target)&&jitr_method_jit_ready(&target)&&count_args(target.desc)==int(q.argc)){
            ic.kind=jitr::IC_METHOD_JIT;ic.argc=q.argc;ic.slot=int32_t(loc);ic.cls=-1;
            ic.value=(q.flags&1)?0:1;
            ic.fast_subkind=jitr::FAST_DYN_COST;ic.cost=3;
            return ic;
        }
        if(!r4::state.active&&q.argc<=8&&!target.native&&!city_method_traced_name(&target)&&
           count_args(target.desc)==int(q.argc)){
            if(target.write_leaf_kind==0||target.write_leaf_kind==3)
                target.write_leaf_kind=classify_write_leaf(target,true)?1:(write_leaf_has_cold_call(target)?3:2);
            if(target.write_leaf_kind==1){
                ic.kind=jitr::IC_WRITELEAF;ic.argc=q.argc;ic.slot=int32_t(loc);ic.cls=-1;
                ic.value=(q.flags&1)?0:1;
                ic.fast_subkind=jitr::FAST_DYN_COST;ic.cost=2;
                return ic;
            }
            if(q.flags&1){
                if(target.early_void_kind==0)target.early_void_kind=classify_early_void_leaf(target)?1:2;
                if(target.early_void_kind==1){
                    ic.kind=jitr::IC_EARLY_VOID_LEAF;ic.argc=q.argc;ic.slot=int32_t(loc);ic.cls=-1;ic.cost=16;
                    return ic;
                }
            }
        }
        if(!(q.flags&1)&&target.native&&!r4::state.active&&!VMS_EXEC(g_execution_profile).enabled&&q.argc<=24){
            const uint8_t nid=jitr_m3g_native_id(owner,target,q.argc,true);
            if(nid!=M3GN_NONE){
                ic.kind=jitr::IC_STATIC_NATIVE;ic.argc=q.argc;ic.slot=target.class_id;ic.value=int32_t(nid);ic.cost=1;
                return ic;
            }
        }
#endif
        return ic;
    }
    if (q.library_intrinsic) {
        const int kind=q.library_intrinsic;
        if((kind!=LibVectorSize&&kind!=LibVectorGet)||op!=182||q.kind!=4||
           q.flags||q.argc!=unsigned(kind==LibVectorGet)||q.vclass<0||q.va!=q.vclass)return ic;
        const uint32_t loc=(uint32_t(q.va)<<16)|uint32_t(q.vb);
        Method* target=method_at(loc);
        if(!target||library_intrinsic_kind(target)!=kind)return ic;
        const auto& vcls=VMS_CL(g_classes)[size_t(q.vclass)];
        if(vcls.trusted_library!=LibVector||vcls.init_state!=2||vcls.library_count_slot<0||vcls.library_keys_slot<0||
           vcls.library_count_slot>32767||vcls.library_keys_slot>32767)return ic;
        ic.kind=jitr::IC_VECTOR_READ;ic.argc=q.argc;ic.cls=q.vclass;ic.slot=int32_t(loc);
        ic.value=vcls.library_count_slot|(vcls.library_keys_slot<<16);
        ic.cost=uint8_t(1+library_intrinsic_ops(kind));return ic;
    }
    if (q.flags >> 1) return ic;
    if (q.intrinsic) {   // Checked synchronous calls; failure exits before effects.
        const bool query=jitr::graphics_query(q.intrinsic);
        if (bool(q.flags&1)==query || int(q.argc)!=jitr_gfx_argc(q.intrinsic)) return ic;
#ifdef J2ME_P61_PROF
        if(query)return ic;
#endif
        if ((op == 182 || op == 185) && q.kind == 4 && q.vclass >= 0) {
            ic.kind = jitr::IC_GFX; ic.argc = q.argc;
            ic.cls = query ? q.vclass : jitr_poly_pack_cls(caller, pc, q.vclass, q.va, q.vb);
            ic.value = q.intrinsic; ic.cost = 1;
        }
        return ic;
    }
    Method* t = nullptr; int cls = -2;
    if ((op == 182 || op == 185) && q.kind == 4 && q.vclass >= 0) {
        t = method_at((uint32_t(q.va) << 16) | uint32_t(q.vb));
        cls = q.vclass;
    }
    else if (op == 183 && q.kind == 3) { t = method_at((uint32_t(q.a) << 16) | uint32_t(q.b)); cls = -2; }
    if (!t) return ic;
#ifndef J2ME_P61_PROF
    if (t->native && !(q.flags & 1) && !r4::state.active && !VMS_EXEC(g_execution_profile).enabled && (op == 182 || op == 183) && q.argc <= 24 &&
        t->class_id >= 0 && size_t(t->class_id) < VMS_CL(g_classes).size()) {
        const uint8_t nid = jitr_m3g_native_id(VMS_CL(g_classes)[size_t(t->class_id)], *t, q.argc, false);
        if (nid != M3GN_NONE) {
            ic.kind = jitr::IC_INST_NATIVE; ic.argc = q.argc; ic.cls = cls;
            ic.slot = t->class_id; ic.value = int32_t(nid); ic.cost = 1;
            return ic;
        }
    }
#endif
    if (cls >= 0 && (op == 182 || op == 185) && q.kind == 4) cls = jitr_poly_pack_cls(caller, pc, cls, q.va, q.vb);
    if (t->native || (t->flags & (0x0008 | 0x0020 | 0x0400 | 0x0100)) || t->name == "<init>" || t->name == "<clinit>" || !t->handlers.empty()) return ic;
    if (city_method_traced_name(t)) return ic;
    if (t->desc.find('J') != std::string::npos || t->desc.find('D') != std::string::npos) return ic;   // no long/double args/returns
    if (q.argc > 8) return ic;
    const auto& b = t->code; const char rt = t->desc.back();
    const uint32_t loc=q.kind==4 ? (uint32_t(q.va)<<16)|uint32_t(q.vb) : (uint32_t(q.a)<<16)|uint32_t(q.b);
    ic.argc = q.argc; ic.cls = cls;
    auto field_ok = [&](int fpc) -> int {
        if (size_t(fpc) >= t->quick.size()) return -1; const QuickSite& fq = t->quick[size_t(fpc)];
        if (fq.kind != 1 || fq.b < 0) return -1;
        std::string fc, fn, fd; resolve_member(VMS_CL(g_classes)[t->class_id], (b[size_t(fpc) + 1] << 8) | b[size_t(fpc) + 2], fc, fn, fd);
        if (fd.empty() || fd[0] == 'J' || fd[0] == 'D') return -1; return fq.b; };
    if (b.size() == 5 && b[0] == 42 && b[1] == 180 && (b[4] == 172 || b[4] == 174 || b[4] == 176) && rt != 'V') {
        const int slot = field_ok(1); if (slot < 0) return ic; ic.kind = jitr::IC_GET; ic.slot = slot; ic.cost = 4; }
    else if (b.size() == 2 && b[0] >= 2 && b[0] <= 8 && b[1] == 172) { ic.kind = jitr::IC_CONST; ic.value = b[0] - 3; ic.cost = 3; }
    else if (b.size() == 3 && b[0] == 16 && b[2] == 172) { ic.kind = jitr::IC_CONST; ic.value = int8_t(b[1]); ic.cost = 3; }
    else if (b.size() == 4 && b[0] == 17 && b[3] == 172) { ic.kind = jitr::IC_CONST; ic.value = int16_t((b[1] << 8) | b[2]); ic.cost = 3; }
    else if (b.size() == 2 && b[0] == 1 && b[1] == 176) { ic.kind = jitr::IC_CONST; ic.value = 0; ic.cost = 3; }
    else if (b.size() == 1 && b[0] == 177 && rt == 'V') { ic.kind = jitr::IC_VOID; ic.cost = 2; }
    else if (b.size() == 6 && b[0] == 42 && (b[1] == 27 || b[1] == 35 || b[1] == 43) && b[2] == 181 && b[5] == 177 && rt == 'V' && q.argc == 1) {
        const int slot1 = field_ok(2); if (slot1 >= 0 && slot1 <= 32767) { ic.kind = jitr::IC_SETTER; ic.slot = slot1 | (0xffff << 16); ic.cost = 5; } }
    else if (b.size() == 11 && b[0] == 42 && (b[1] == 27 || b[1] == 35 || b[1] == 43) && b[2] == 181 &&
             b[5] == 42 && (b[6] == 28 || b[6] == 36 || b[6] == 44) && b[7] == 181 && b[10] == 177 && rt == 'V' && q.argc == 2) {
        const int slot1 = field_ok(2), slot2 = field_ok(7);
        if (slot1 >= 0 && slot1 <= 32767 && slot2 >= 0 && slot2 <= 32767) { ic.kind = jitr::IC_SETTER; ic.slot = slot1 | (slot2 << 16); ic.cost = 8; } }
    else if (b.size() == 2 && b[0] == 42 && b[1] == 176 && q.argc == 0) { ic.kind = jitr::IC_SELF; ic.cost = 3; }
    else if (jitr_init_layout() && (q.argc == 0 || q.argc == 1)) {
        // Generic 1-field wrapper (or 1-hop tail-call wrapper to one) delegating to java/util/Vector.size()/elementAt(I).
        auto match_vec_wrap = [&](const Method& wm, uint8_t ar, int& fslot_out, int& vcls_out, int32_t& slots_out, unsigned& ops_out) -> bool {
            const auto& wb = wm.code; const char wrt = wm.desc.back();
            if (!((ar == 0 && wb.size() == 8 && wb[0] == 42 && wb[1] == 180 && wb[4] == 182 && wb[7] == 172 && wrt == 'I') ||
                  (ar == 1 && wb.size() == 9 && wb[0] == 42 && wb[1] == 180 && wb[4] == 27 && wb[5] == 182 && wb[8] == 176 && wrt == ';'))) return false;
            if (1 >= wm.quick.size() || wm.quick[1].kind != 1 || wm.quick[1].b < 0) return false;
            const size_t inv_pc = ar ? 5 : 4;
            if (inv_pc >= wm.quick.size()) return false;
            const QuickSite& iq = wm.quick[inv_pc];
            const int lkind = iq.library_intrinsic;
            if (iq.kind != 4 || iq.vclass < 0 || iq.va != iq.vclass || iq.flags ||
                !((ar == 0 && lkind == LibVectorSize && iq.argc == 0) || (ar == 1 && lkind == LibVectorGet && iq.argc == 1))) return false;
            Method* vm = method_at((uint32_t(iq.va) << 16) | uint32_t(iq.vb));
            const auto& vcls = VMS_CL(g_classes)[size_t(iq.vclass)];
            if (!vm || library_intrinsic_kind(vm) != lkind || vcls.trusted_library != LibVector ||
                vcls.init_state != 2 || vcls.library_count_slot < 0 || vcls.library_keys_slot < 0 ||
                vcls.library_count_slot > 32767 || vcls.library_keys_slot > 32767) return false;
            fslot_out = wm.quick[1].b; vcls_out = iq.vclass;
            slots_out = vcls.library_count_slot | (vcls.library_keys_slot << 16);
            ops_out = (ar ? 5u : 4u) + library_intrinsic_ops(lkind);
            return true;
        };
        int fslot = -1, vcls_id = -1; int32_t vslots = 0; unsigned wops = 0;
        if (match_vec_wrap(*t, q.argc, fslot, vcls_id, vslots, wops)) {
            ic.kind = jitr::IC_VECTOR_WRAP; ic.slot = fslot; ic.fast_a = vcls_id; ic.value = vslots;
            ic.cost = uint8_t(1u + wops);
        } else if ((q.argc == 0 && b.size() == 5 && b[0] == 42 && (b[1] == 182 || b[1] == 183) && b[4] == 172 && rt == 'I') ||
                   (q.argc == 1 && b.size() == 6 && b[0] == 42 && b[1] == 27 && (b[2] == 182 || b[2] == 183) && b[5] == 176 && rt == ';')) {
            const size_t ipc = q.argc ? 2 : 1;
            if (ipc < t->quick.size()) {
                const QuickSite& iq = t->quick[ipc];
                Method* dm = nullptr;
                if (b[ipc] == 182 && iq.kind == 4 && iq.vclass == t->class_id && iq.argc == q.argc && !iq.flags)
                    dm = method_at((uint32_t(iq.va) << 16) | uint32_t(iq.vb));
                else if (b[ipc] == 183 && iq.kind == 3 && iq.argc == q.argc && !iq.flags)
                    dm = method_at((uint32_t(iq.a) << 16) | uint32_t(iq.b));
                if (dm && !dm->native && !(dm->flags & (0x0008 | 0x0020 | 0x0400 | 0x0100)) && dm->handlers.empty() &&
                    match_vec_wrap(*dm, q.argc, fslot, vcls_id, vslots, wops)) {
                    ic.kind = jitr::IC_VECTOR_WRAP; ic.slot = fslot; ic.fast_a = vcls_id; ic.value = vslots;
                    ic.cost = uint8_t(1u + (q.argc ? 4u : 3u) + wops);
                }
            }
        }
    }
    if (ic.kind != jitr::IC_NONE) return ic;
    if (q.argc==1 && classify_switch_field_leaf(*t)) {
        ic.kind=jitr::IC_READLEAF_ARGS;ic.slot=int32_t(loc);
        ic.cost=6;
        if (jitr_init_layout() && prepare_switch_field_cache(*t)) {
            ic.fast_subkind = jitr::FAST_SWITCH_FIELD;
            ic.fast_a = t->switch_field_cache.low;
            ic.fast_b = int32_t(t->switch_field_cache.slots.size());
            ic.ptr = t->switch_field_cache.slots.data();
        }
    }
    else if(q.argc==0 && is_reference_test_leaf(*t) && classify_read_leaf(*t)) {
        ic.kind=jitr::IC_READLEAF;ic.slot=int32_t(loc);
        ic.cost=6;
        const int rslot = field_ok(1);
        std::string rfc, rfn, rfd;
        if (rslot >= 0) resolve_member(VMS_CL(g_classes)[t->class_id], (b[2] << 8) | b[3], rfc, rfn, rfd);
        if (jitr_init_layout() && rslot >= 0 && !rfd.empty() && (rfd[0] == 'L' || rfd[0] == '[')) {
            const uint8_t on_null = b[b[4] == 198 ? 9 : 7] - 3;
            const uint8_t on_nonnull = b[b[4] == 198 ? 7 : 9] - 3;
            ic.fast_subkind = jitr::FAST_REF_TEST;
            ic.fast_a = rslot;
            ic.fast_b = int32_t(on_null | (on_nonnull << 1));
        }
    }
    else if (q.argc <= 7 && classify_read_leaf(*t)) {
        if(q.argc&&count_args(t->desc)!=q.argc)return ic;
        bool has_branch = false;
        auto count_ops = [&](const Method& lm, int depth, auto& self_fn) -> unsigned {
            unsigned ops = 0;
            for (size_t p = 0; p < lm.code.size();) {
                const int len = jvm_op_length(lm.code, p);
                if (len <= 0) return 0;
                const int ins = lm.code[p];
                if ((ins >= 153 && ins <= 167) || ins == 198 || ins == 199 ||
                    ((ins == 172 || ins == 176) && p + size_t(len) != lm.code.size())) {
                    has_branch = true;
                }
                if (ins == 183 || (!r4::state.active && (ins == 182 || ins == 184))) {
                    if (depth >= 2 || (r4::state.active && q.argc)) return 0;
                    const Method* sub = nullptr;
                    if (ins == 183) {
                        if (size_t(p) < lm.quick.size() && lm.quick[p].kind == 3 && lm.quick[p].argc == 0 && !(lm.quick[p].flags & 1)) {
                            sub = method_at((uint32_t(lm.quick[p].a) << 16) | uint32_t(lm.quick[p].b));
                        } else if (p + 2 < lm.code.size() && lm.class_id >= 0 && size_t(lm.class_id) < VMS_CL(g_classes).size()) {
                            std::string oc, mn, md;
                            resolve_member(VMS_CL(g_classes)[lm.class_id], (lm.code[p + 1] << 8) | lm.code[p + 2], oc, mn, md);
                            if (oc == VMS_CL(g_classes)[lm.class_id].name && md.size() >= 3 && md[0] == '(' && md[1] == ')' && md[2] != 'V')
                                sub = find_method(lm.class_id, mn, md, false);
                        }
                    } else if (ins == 182 && size_t(p) < lm.quick.size() && lm.quick[p].kind == 4 && !(lm.quick[p].flags & 1)) {
                        sub = method_at((uint32_t(lm.quick[p].va) << 16) | uint32_t(lm.quick[p].vb));
                    } else if (ins == 184 && size_t(p) < lm.quick.size() && lm.quick[p].kind == 3 && !(lm.quick[p].flags & 1)) {
                        sub = method_at((uint32_t(lm.quick[p].a) << 16) | uint32_t(lm.quick[p].b));
                    }
                    if (!sub || sub == &lm) return 0;
                    const unsigned sub_ops = self_fn(*sub, depth + 1, self_fn);
                    if (!sub_ops) return 0;
                    ops += 1 + sub_ops;
                } else {
                    ++ops;
                }
                p += size_t(len);
            }
            return ops;
        };
        const unsigned ops = count_ops(*t, 0, count_ops);
        if (!ops || ops > 120) return ic;
        ic.kind = q.argc?jitr::IC_READLEAF_ARGS:jitr::IC_READLEAF;
        ic.slot = int32_t(loc);
        if (has_branch) {
            ic.fast_subkind = jitr::FAST_DYN_COST;
            ic.cost = 2;
        } else {
            ic.cost = uint8_t(std::min<unsigned>(1 + ops, 255));
        }
        jitr_attach_readleaf_direct(ic, t);
    }
    else if (!r4::state.active && q.argc <= 7 && rt != 'V' && count_args(t->desc) == int(q.argc) &&
             !(t->read_leaf_jit_epoch == g_read_leaf_jit_gen && t->read_leaf_jit_state == 2) &&
             classify_extended_read_leaf(*t, false)) {
        ic.kind = q.argc ? jitr::IC_READLEAF_ARGS : jitr::IC_READLEAF;
        ic.slot = int32_t(loc);
        ic.fast_subkind = jitr::FAST_DYN_COST;
        ic.cost = 2;
        jitr_attach_readleaf_direct(ic, t);
    }
    else if (rt == 'V' && q.argc >= 1 && q.argc <= 8 && jitr_init_layout() && b.size() >= 5) {
        // Generic void early-return prologue guard: skips frame push + call on early-return no-ops.
        auto parse_iload = [&](size_t p, int& param, size_t& next) -> bool {
            if (p >= b.size()) return false;
            if (b[p] >= 27 && b[p] <= 29) { param = b[p] - 26; next = p + 1; return param <= int(q.argc); }
            if (b[p] == 21 && p + 1 < b.size()) { param = b[p + 1]; next = p + 2; return param >= 1 && param <= int(q.argc); }
            return false;
        };
        int pidx = -1; size_t p1 = 0;
        if (parse_iload(0, pidx, p1) && p1 < b.size()) {
            // Shape A2: iload_k; if<cc> -> ret+1; return
            if (b[p1] >= 153 && b[p1] <= 158 && p1 + 3 < b.size() && b[p1 + 3] == 177 &&
                int(p1) + jitr::s16(b.data() + p1 + 1) == int(p1 + 4)) {
                const unsigned cmpk = unsigned(b[p1] - 153) ^ 1u;
                ic.kind = jitr::IC_EARLY_VOID; ic.slot = pidx | int(cmpk << 8); ic.value = 0; ic.cost = 4;
            } else {
                // Shape A1: iload_k; iconst/bipush/sipush; if_icmp<cc> -> ret+1; return
                int32_t cval = 0; size_t p2 = 0; bool has_const = false;
                if (b[p1] >= 2 && b[p1] <= 8) { cval = b[p1] - 3; p2 = p1 + 1; has_const = true; }
                else if (b[p1] == 16 && p1 + 1 < b.size()) { cval = int8_t(b[p1 + 1]); p2 = p1 + 2; has_const = true; }
                else if (b[p1] == 17 && p1 + 2 < b.size()) { cval = jitr::s16(b.data() + p1 + 1); p2 = p1 + 3; has_const = true; }
                if (has_const && p2 + 3 < b.size() && b[p2] >= 159 && b[p2] <= 164 && b[p2 + 3] == 177 &&
                    int(p2) + jitr::s16(b.data() + p2 + 1) == int(p2 + 4)) {
                    const unsigned cmpk = unsigned(b[p2] - 159) ^ 1u;
                    ic.kind = jitr::IC_EARLY_VOID; ic.slot = pidx | int(cmpk << 8); ic.value = cval; ic.cost = 5;
                } else if (b[p1] == 42 && p1 + 7 < b.size() && b[p1 + 1] == 180 &&
                           b[p1 + 4] >= 159 && b[p1 + 4] <= 164 && b[p1 + 7] == 177 &&
                           int(p1 + 4) + jitr::s16(b.data() + p1 + 5) == int(p1 + 8)) {
                    // Shape B: iload_k; aload_0; getfield #f; if_icmp<cc> -> ret+1; return
                    const int fslot = field_ok(int(p1 + 1));
                    if (fslot >= 0) {
                        std::string fc, fn, fd;
                        resolve_member(VMS_CL(g_classes)[t->class_id], (b[p1 + 2] << 8) | b[p1 + 3], fc, fn, fd);
                        if (fd.size() == 1 && (fd[0] == 'I' || fd[0] == 'B' || fd[0] == 'C' || fd[0] == 'S' || fd[0] == 'Z')) {
                            const unsigned cmpk = unsigned(b[p1 + 4] - 159) ^ 1u;
                            ic.kind = jitr::IC_EARLY_VOID; ic.slot = pidx | int(cmpk << 8) | (1 << 12); ic.value = fslot; ic.cost = 6;
                        }
                    }
                }
            }
        }
    }
    const bool caller_invoke_hook = (op == 182 && caller->code.size() == 250 && (pc == 128 || pc == 160)) ||
                                    (op == 183 && (pc == 173 || pc == 441));
    if (ic.kind == jitr::IC_NONE && !caller_invoke_hook && !r4::state.active &&
        !VMS_EXEC(g_execution_profile).enabled && q.argc <= 7 &&
        jitr_method_jit_ready(t) && count_args(t->desc) == int(q.argc)) {
        ic.kind = jitr::IC_METHOD_JIT; ic.slot = int32_t(loc);
        ic.value = (rt == 'V') ? 0 : 1;
        ic.fast_subkind = jitr::FAST_DYN_COST; ic.cost = 3;
    }
    if (ic.kind == jitr::IC_NONE && !r4::state.active && q.argc <= 7 && count_args(t->desc) == int(q.argc)) {
        if (t->write_leaf_kind == 0 || t->write_leaf_kind == 3)
            t->write_leaf_kind = classify_write_leaf(*t, false) ? 1 : (write_leaf_has_cold_call(*t) ? 3 : 2);
        if (t->write_leaf_kind == 1) {
            ic.kind = jitr::IC_WRITELEAF; ic.slot = int32_t(loc);
            ic.value = (rt == 'V') ? 0 : 1;
            ic.fast_subkind = jitr::FAST_DYN_COST; ic.cost = 2;
        } else if (rt == 'V') {
            if (t->early_void_kind == 0) t->early_void_kind = classify_early_void_leaf(*t) ? 1 : 2;
            if (t->early_void_kind == 1) {
                ic.kind = jitr::IC_EARLY_VOID_LEAF; ic.slot = int32_t(loc); ic.cost = 16;
            }
        }
    }
    return ic;
}
struct JitRegionStatsT3 { uint64_t ic_sites = 0, cast_sites = 0, stack_entries = 0, recompiles = 0; };
static JitRegionStatsT3 g_jit_region_t3;
struct JitRegionEntry { int16_t entry_depth = -1; uint32_t hits = 0; uint8_t state = 0; uint32_t runs = 0; uint64_t run_ops = 0; jit236::Executable exe; std::vector<int8_t> depth; std::vector<uint8_t> stored; std::vector<uint8_t> ic_kind; std::vector<uint8_t> in_list; std::vector<uint8_t> out_list; std::vector<uint32_t> pc_offset; uint8_t recompiles = 0; bool stale = false; unsigned locals = 0; bool fresh_page = false; uint32_t stale_events = 0;
    bool resource_wait=false;uint64_t resource_generation=0;
    // A reached exit has a valid stack depth but no compiled operation.
    std::vector<jitr::OpCost> compiled_cost;
    void install_layout(jitr::Region& region) {
        depth = std::move(region.depth);
        compiled_cost.assign(depth.size(), 0);
        for (const auto& op : region.ins)
            if (op.kind == jitr::K_OP) compiled_cost[size_t(op.pc)] = op.cost;
        in_list.clear(); out_list.clear();
        for (unsigned k = 0; k < region.locals; ++k) {
            if (region.stored[k]) { in_list.push_back(uint8_t(k)); out_list.push_back(uint8_t(k)); }
            else if (k < region.loaded.size() && region.loaded[k]) in_list.push_back(uint8_t(k));
        }
    }
    int overlap_owner = -1; uint32_t overlap_id = 0; bool overlap_bailed = false;
    uint8_t short_skip = 0; // cooldown for unlinked invokestatic prefixes only
    uint32_t overlap_runs = 0, overlap_progress_id = 0; uint64_t overlap_ops = 0;
    bool writes = true;   // 0.2.114: region contains an op with effects outside the frame (int[] store / fillRect); set at install
    bool needs_monitors = false; // V1: true iff region contains IC_VECTOR_READ / IC_VECTOR_WRAP
    bool has_ic = false;         // V7/V8: true iff region contains at least one compiled IC op
    bool has_return_exit = false;// V8: true iff region reaches a compiled exit at a Java return opcode
    bool has_long = false;       // V8.4: true iff region uses stack-resident 64-bit long values
    bool has_lcmp = false;       // V8.4: true iff region compiled at least one lcmp (148)
    uint16_t zero_runs = 0;      // V8.1: count of done==0 runs within the 256-run measurement window
    std::vector<uint64_t> long_mask; // V8.4: per-pc bitmask of stack slots holding raw int64_t
    std::vector<int32_t> ic_cls; // V7: per-pc compiled IC class guard (enables 1-time 1-way -> 2-way PIC upgrade)
    int32_t maj_pc = -1; uint32_t maj_cnt = 0, inv_exits = 0; };   // P6.7: per-region exit statistics (majority exit pc, exits at non-IC invokes)
struct JitRegionMethod { uint64_t epoch = 0; bool scanned = false; bool has_waits = false; std::vector<uint8_t> banned; std::vector<uint8_t> dead; std::vector<uint8_t> loop_headers; std::unordered_map<int, JitRegionEntry> at;
    std::vector<int> compiled_entries; // primary entry PCs with active state==1 code for multi-entry reuse
    // All installed regions of this method share the guard learned at a BCI.
    std::unordered_map<int,int> cast_sites;
};
struct JitRegionStats { uint64_t skip_marked = 0, full_skipped = 0, retired_invoke = 0, retired_short = 0, compiled = 0, rejected = 0, banned_wait = 0, entries = 0, ops = 0, zero = 0, bytes = 0, resident = 0;
    uint64_t overlap_deferred = 0, overlap_hits = 0, overlap_reopened = 0;
    uint64_t short_fixed = 0, short_wait = 0, short_recheck = 0;
    uint64_t backedge_handoffs = 0; // Fast batches returning at eligible loop entries.
    uint64_t stale_id = 0, stale_exit = 0, stale_recompiles = 0;   // 0.2.113: caught stale / mismatched code events
    uint64_t stale_fatal = 0;   // 0.2.114: bad exits of regions with side effects (VM stopped, never re-run)
    uint64_t read_leaf_compiled = 0, read_leaf_runs = 0, read_leaf_bytes = 0;
    uint64_t method_jit_calls = 0, method_jit_deopts = 0; };
static std::unordered_map<const Method*, JitRegionMethod> g_jit_regions; static const Method* g_jit_region_last_m = nullptr; static JitRegionMethod* g_jit_region_last = nullptr; static JitRegionStats g_jit_region_stats; static uint64_t g_jit_region_epoch = 0;
static void jitr_read_leaf_reset();
// Only map nodes are cached. Rehash preserves their addresses, and an epoch
// reset clears every slot before releasing the maps. Installation, retirement
// and recovery mutate the original entry, including its executable and ID.
struct JitrDispatchSlot {
    const Method* method = nullptr;
    int pc = 0;
    JitRegionMethod* owner = nullptr;
    JitRegionEntry* entry = nullptr;
    uint32_t entry_offset = 0;
    uint32_t entry_id = 0;
};
static std::array<JitrDispatchSlot, 2048> g_jitr_dispatch{};
// 0.2.112 F3: the most recent compiled-region exit, reported only by the UNDERFLOW diagnostic line.
struct JitrLastExit { const Method* m = nullptr; int exit_pc = -1, exit_depth = -1, entry_depth = -1, done = -1; };
static JitrLastExit g_jitr_last_exit;
// The budget describes live executable memory, not lifetime compilation totals.
// A suite change or snapshot restore releases all regions; release its budget,
// receiver caches and diagnostics together before the next suite becomes hot.
static void jit_region_reset() {
    g_jitr_dispatch.fill({});
    g_poly_invoke_cache.fill({});
    g_jitr_poly_same_target.clear();
    jitr_read_leaf_reset();
    g_jit_regions.clear(); g_jitr_casts.clear(); g_jitr_anew_descs.clear();
    g_jit_region_last_m=nullptr; g_jit_region_last=nullptr;
    g_jit_region_stats={}; g_jit_region_t3={};
    g_jitr_gfx_ok=g_jitr_gfx_bail_cls=g_jitr_gfx_bail_slots=0;
    g_jitr_slots=nullptr; g_jitr_locals=0; g_jitr_frame=nullptr; g_jitr_method=nullptr;
    g_jitr_deopt_pending=false; g_jitr_deopt_ops=0; g_jitr_deopt_caller_base_depth=0; g_jitr_deopt_caller_next_pc=0;
    g_jitr_deopt_frames.clear(); g_jitr_method_depth=0; g_rl_eager_depth=0;
    g_jitr_rt={};
    g_jitr_rt.resver_clock=&resver::g_clock;
    g_jitr_rt.resver_array_content=&resver::g_stats.array_content;
    g_jit_region_epoch=VMS_NATIVE(g_native_jit).epoch();
    g_jitr_last_exit = {};      // 0.2.114: never report a Method* of an earlier session (launch / restore / exit reach here via stop_thread)
    jitstale_session_reset();   // 0.2.114: each session starts with full JITSTALE lines again
}
// P6.8: per-pc 'do not try' bit on the Method itself (cheap check before jit_region_try). Set for retired / dead /
// wait-loop pcs and, once the code budget is full, for every pc without compiled code. Bits are tied to the engine
// epoch (restore / clear bumps it), so a stale bit is never honoured; never serialized (not part of J2S5).
static inline void jitr_mark_skip(Method* m, int pc) {
    const uint64_t ep = VMS_NATIVE(g_native_jit).epoch();
    if (m->jitr_skip_epoch != ep) { m->jitr_skip.assign(m->code.size(), 0); m->jitr_skip_epoch = ep;
        m->jitr_resource_generation=VMS_NATIVE(g_native_jit).admission_generation(); }
    if (size_t(pc) < m->jitr_skip.size()) m->jitr_skip[size_t(pc)] = 1;
}
static inline void jitr_mark_resource_skip(Method* m,int pc) {
    const auto& eng=VMS_NATIVE(g_native_jit);
    if(m->jitr_skip_epoch!=eng.epoch()) {
        m->jitr_skip.assign(m->code.size(),0);m->jitr_skip_epoch=eng.epoch();
        m->jitr_resource_generation=eng.admission_generation();
    }
    if(size_t(pc)<m->jitr_skip.size()&&m->jitr_skip[size_t(pc)]!=1)m->jitr_skip[size_t(pc)]=2;
}
static inline bool jitr_skipped(const Frame& fr) {
    auto& eng=VMS_NATIVE(g_native_jit);Method* m=fr.method;
    if(m->jitr_skip_epoch!=eng.epoch()||size_t(fr.pc)>=m->jitr_skip.size())return false;
    const uint8_t flag=m->jitr_skip[size_t(fr.pc)];
    if(flag==0)return false;
    if(flag==2) {
        eng.refresh_admission();
        if(m->jitr_resource_generation!=eng.admission_generation()) {
            for(auto& f:m->jitr_skip)if(f==2)f=0;
            m->jitr_resource_generation=eng.admission_generation();
            return false;
        }
    }
    return true;
}
constexpr uint32_t JitRegionInvokeRetireOps = 8; constexpr uint32_t JitRegionHot = 64; constexpr size_t JitRegionMaxBytes = jit_budget::RegionBytes; constexpr size_t JitRegionMax = jit_budget::RegionEntries;
constexpr size_t JitOverlapPressureBytes = 1024*1024; // Preserve normal admission while live code is small.

// V8: 60fps pacing & M3G isolation helpers (compile-time + O(1) runtime guards).
static inline bool jitr_method_has_pacing_meta(const Method* m) {
    if (!m) return true;
    return !m->time_gates.empty() || m->has_rechecked_deadline || !m->cached_elapsed_gates.empty() ||
           m->counter_gate != nullptr || !m->cooperative_polls.empty() ||
           !m->compensated_sleep_patterns.empty() || !m->event_frame_sleep_patterns.empty() ||
           m->sync_canvas_poll_pattern.valid() || m->mmapi_stream_factory;
}
static inline bool jitr_lcmp_runtime_blocked(const Method* m) {
#if J2ME_OPT_PUBLISHED_CLOCK60
    if (VMS_EXEC(g_exec_ctx).published_paint_frame != nullptr) return true;
#endif
    const auto& cur = current_context();
    if (cur.buffer_frame.method == m || cur.local_sleep_gate.pattern.published_repaint() ||
        cur.sync_canvas_poll.method == m) return true;
    return false;
}
static inline bool jitr_method_jit_runtime_blocked(const Method* t) {
    if (!t) return true;
    const auto& cur = current_context();
    if (const auto* pso = VMS_EXEC(g_exec_ctx).paint_schedule_owner) {
        if (pso->paint_schedule.writer == t || pso->paint_schedule.loop == t) return true;
    }
    if (cur.paint_schedule.loop == t || cur.wait_frame.method == t ||
        cur.wait_frame.pattern.forwarded_flush.loop == t ||
        cur.buffer_frame.method == t || cur.repeated_frame_sleep.loop == t ||
        cur.elapsed_repaint_poll.method == t || cur.counted_repaint_poll.method == t ||
        cur.sync_canvas_poll.method == t || cur.fixed_tick_batch.method == t ||
        cur.array_ack.method == t || cur.delegated_repaint_poll.loop == t ||
        cur.board_frame_gate.method == t) return true;
    const auto& main_t = VMS_EXEC(g_main_thread);
    if (main_t.serial_midlet_clock.method == t || main_t.serial_canvas_poll.method == t) return true;
#if J2ME_OPT_LOADER_RETRY60
    if (cur.loader_retry60.failures && cur.loader_retry60.method != nullptr) return true;
#endif
    return false;
}

// ---- V1/V8: Native compiled read-leaf engine (reuses guarded jitr::build + emit_host) ----
struct ReadLeafJitEntry {
    jit236::Executable exe;
    std::vector<int8_t> depth;
    std::vector<uint8_t> ret_flags;
    jitr::ReadLeafDirectDesc direct;
    unsigned locals = 0;
    uint8_t recompiles = 0;
    bool stale = false;
    bool fresh_page = false;
    bool needs_monitors = false;
    bool has_lcmp = false;
};
static std::unordered_map<const Method*, ReadLeafJitEntry> g_read_leaf_jits;
static std::vector<Method*> g_pending_read_leaf_compiles;
constexpr uint32_t ReadLeafJitHot = 32;
constexpr size_t ReadLeafJitMaxEntries = 512;
constexpr size_t ReadLeafJitMaxBytes = 1024 * 1024;

static void jitr_read_leaf_reset() {
    ++g_read_leaf_jit_gen;
    if (!g_read_leaf_jit_gen) ++g_read_leaf_jit_gen;
    g_read_leaf_jits.clear();
    g_pending_read_leaf_compiles.clear();
}

// Generated frames have no C++ unwind metadata. Catch only our typed
// signal at each helper entrance; the ordinary Bail ABI returns through
// generated frames. Re-raise immediately on the C++ side, after restoring
// call bookkeeping but BEFORE exit processing or replaying any guest op.
#if defined(__cpp_exceptions)
static thread_local bool g_jitr_pending_fatal=false;
template<jitr::Helper F>
static uint64_t jitr_safe(int32_t a,int32_t b,int32_t c) {
    try {return F(a,b,c);}
    catch(const VmFatal&){g_jitr_pending_fatal=true;return jitr::Bail;}
}
static inline void jitr_check_fatal(){
    if(g_jitr_pending_fatal){g_jitr_pending_fatal=false;throw VmFatal{};}
}
#else
template<jitr::Helper F> static constexpr jitr::Helper jitr_safe=F;
static inline void jitr_check_fatal(){}
#endif
static jitr::Helpers jitr_vm_helpers(){
    return {
        jitr_safe<jitr_h_getfield>, jitr_safe<jitr_h_aload>, jitr_safe<jitr_h_alen>, jitr_safe<jitr_h_icget>, jitr_safe<jitr_h_icchk>, jitr_safe<jitr_h_cast>, jitr_safe<jitr_h_inst>, jitr_safe<jitr_h_icgfx>,
        jitr_safe<jitr_h_iastore>, jitr_safe<jitr_h_getstatic>, jitr_safe<jitr_h_narrow_store<84>>, jitr_safe<jitr_h_narrow_store<85>>, jitr_safe<jitr_h_narrow_store<86>>,
        jitr_safe<jitr_h_icreadleaf>, jitr_safe<jitr_h_icreadleaf_args>, jitr_safe<jitr_h_icvector_read>,
        jitr_safe<jitr_h_putfield>, jitr_safe<jitr_h_int_scratch>, jitr_safe<jitr_h_static_leaf>, jitr_safe<jitr_h_static_gfx>, jitr_safe<jitr_h_icsetter>,
        jitr_safe<jitr_h_fastore>, jitr_safe<jitr_h_m3g_native>,
        jitr_safe<jitr_h_putstatic>, jitr_safe<jitr_h_aastore>, jitr_safe<jitr_h_static_readleaf>, jitr_safe<jitr_h_early_void_leaf>, jitr_safe<jitr_h_anewarray>, jitr_safe<jitr_h_icwriteleaf>, jitr_safe<jitr_h_newobj>,
        &g_jitr_rt, jitr_init_layout(),
        jitr_safe<jitr_h_method_jit>
    };
}
static bool jitr_compile_read_leaf(Method* m) {
#ifdef J2ME_P61_PROF
    (void)m; return false;
#else
    auto& eng = VMS_NATIVE(g_native_jit);
    if (!m || !eng.enabled || !eng.available || jit236::active_code_calls() != 0) return false;
    if (r4::state.active && r4::state.cfg.profile != "optimized-v1") return false;
    eng.refresh_admission();
    if (eng.admission_closed) return false;
    const size_t max_code = r4::state.active ? 112u : 256u;
    const unsigned max_loc = r4::state.active ? 8u : 16u;
    const unsigned max_stk = r4::state.active ? 10u : 16u;
    if (m->native || !m->handlers.empty() || m->code.empty() || m->code.size() > max_code ||
        m->max_locals > max_loc || m->max_stack > max_stk || m->class_id < 0 || size_t(m->class_id) >= VMS_CL(g_classes).size()) {
        m->read_leaf_jit_state = 2; m->read_leaf_jit_epoch = g_read_leaf_jit_gen; m->read_leaf_jit_ptr = nullptr;
        return false;
    }
    auto it = g_read_leaf_jits.find(m);
    const size_t old_bytes = (it != g_read_leaf_jits.end()) ? it->second.exe.size : 0;
    if (!old_bytes && g_read_leaf_jits.size() >= ReadLeafJitMaxEntries) return false;
    const auto& cp = VMS_CL(g_classes)[size_t(m->class_id)].cp;
    const bool enable_long = !r4::state.active && jitr_init_layout() != nullptr;
    const bool allow_lcmp = enable_long && m->name != "run" && m->name != "paint" && !jitr_method_has_pacing_meta(m);
    std::vector<jit236::Constant> consts(cp.size());
    std::vector<int64_t> long_consts(cp.size(), 0);
    std::vector<uint8_t> long_const_valid(cp.size(), 0);
    const auto& lit_cache = VMS_CL(g_literal_cache);
    const bool lit_ready = !r4::state.active && lit_cache.epoch == resver::g_epoch && lit_cache.roots > 0;
    for (size_t i = 0; i < cp.size(); ++i) {
        if (cp[i].tag == 3 || cp[i].tag == 4) consts[i] = {true, int32_t(cp[i].a), false};
        else if (enable_long && cp[i].tag == 5) { long_consts[i] = cp[i].l; long_const_valid[i] = 1; }
        else if (lit_ready && cp[i].tag == 8) {
            const size_t u = size_t(cp[i].a);
            if (u < cp.size() && cp[u].tag == 1) {
                auto lit = lit_cache.refs.find(cp[u].utf);
                if (lit != lit_cache.refs.end() && lit->second > 0 && size_t(lit->second) < VMS_HEAP(g_heap).size() &&
                    VMS_HEAP(g_heap)[size_t(lit->second)].cls >= 0)
                    consts[i] = {false, lit->second, true};
            }
        }
    }
    std::vector<int> fslot(m->code.size(), -1);
    std::vector<int> long_fslot(m->code.size(), -1);
    std::vector<jitr::StaticSite> statics(m->code.size());
    std::vector<jitr::StaticSite> long_statics(m->code.size());
    for (size_t pc = 0; pc < m->quick.size() && pc < m->code.size(); ++pc) {
        const auto& q = m->quick[pc];
        if ((m->code[pc] == 178 || m->code[pc] == 180) && q.kind == 1 && q.a >= 0 &&
            size_t(q.a) < VMS_CL(g_classes).size() && q.b >= 0 && pc + 2 < m->code.size()) {
            std::string fc, fn, fd;
            resolve_member(VMS_CL(g_classes)[size_t(m->class_id)], (m->code[pc + 1] << 8) | m->code[pc + 2], fc, fn, fd);
            if (fd.empty() || fd[0] == 'D') continue;
            if (m->code[pc] == 178) {
                auto& sc = VMS_CL(g_classes)[size_t(q.a)];
                void* sptr = (sc.init_state == 2 && size_t(q.b) < sc.statics.size()) ? static_cast<void*>(&sc.statics[size_t(q.b)]) : nullptr;
                if (fd[0] == 'J') { if (enable_long && sptr) long_statics[pc] = {q.a, q.b, sptr}; }
                else statics[pc] = {q.a, q.b, sptr};
            } else {
                if (fd[0] == 'J') { if (enable_long) long_fslot[pc] = q.b; }
                else fslot[pc] = q.b;
            }
        }
    }
    std::vector<jitr::IcSite> ics(m->code.size());
    for (size_t pc = 0; pc < m->code.size(); ) {
        const int op = m->code[pc];
        const int len = jvm_op_length(m->code, pc);
        if (len <= 0) break;
        if ((op == 182 || op == 183 || op == 184) && pc + 2 < m->code.size()) ics[pc] = jitr_ic_for(m, int(pc));
        pc += size_t(len);
    }
    jitr::Spec s;
    s.code = m->code.data(); s.size = m->code.size(); s.entry = 0; s.entry_depth = 0;
    s.max_locals = m->max_locals; s.max_stack = m->max_stack;
    s.constants = &consts; s.field_slot = &fslot; s.static_site = &statics; s.ic = &ics;
    s.long_ops = enable_long; s.allow_lcmp = allow_lcmp;
    s.long_constants = &long_consts; s.long_const_valid = &long_const_valid;
    s.long_field_slot = &long_fslot; s.long_static_site = &long_statics;
    jitr::Region r;
    bool ok = jitr::build(s, r) && jitr::region_pure(r);
    bool has_return_exit = false;
    bool needs_mon = false;
    if (ok) {
        for (const auto& n : r.ins) {
            if (n.kind == jitr::K_EXIT && (n.op == 172 || n.op == 174 || n.op == 176) && n.depth == 1 &&
                (!r.has_long || (size_t(n.pc) < r.long_mask.size() && (r.long_mask[size_t(n.pc)] & 1ull) == 0)))
                has_return_exit = true;
            if (n.kind == jitr::K_OP && (n.op == jitr::OP_IC + jitr::IC_VECTOR_READ || n.op == jitr::OP_IC + jitr::IC_VECTOR_WRAP)) needs_mon = true;
        }
        if (!has_return_exit) ok = false;
    }
    if (!ok) {
        if (old_bytes == 0) {
            m->read_leaf_jit_state = 2; m->read_leaf_jit_epoch = g_read_leaf_jit_gen; m->read_leaf_jit_ptr = nullptr;
        }
        return false;
    }
    g_jitr_rt.resver_clock = &resver::g_clock;
    g_jitr_rt.resver_array_content = &resver::g_stats.array_content;
    const auto h=jitr_vm_helpers();
    const uint32_t code_id = jit236::next_install_id();
    auto bytes = jitr::emit_host(r, h, code_id);
    const size_t pages = (bytes.size() + 4095) & ~size_t(4095);
    if (bytes.empty() || pages > JitRegionMaxBytes - (g_jit_region_stats.bytes - old_bytes) ||
        pages > ReadLeafJitMaxBytes - (g_jit_region_stats.read_leaf_bytes - old_bytes)) {
        return false;
    }
    auto& entry = g_read_leaf_jits[m];
    entry.direct.fn = nullptr;
    entry.direct.id = 0;
    const auto mode = entry.fresh_page ? jit236::InstallMode::Fresh : jit236::InstallMode::Normal;
    if (!entry.exe.install(bytes, code_id, mode)) {
        eng.installation_failed(bytes.size(), mode);
        jit_install_failure_log(m, 0, "readleaf");
        return false;
    }
    g_jit_region_stats.bytes = g_jit_region_stats.bytes - old_bytes + entry.exe.size;
    g_jit_region_stats.read_leaf_bytes = g_jit_region_stats.read_leaf_bytes - old_bytes + entry.exe.size;
    if (!old_bytes) ++g_jit_region_stats.read_leaf_compiled;
    entry.fresh_page = false;
    entry.stale = false;
    entry.depth = std::move(r.depth);
    entry.locals = r.locals;
    entry.needs_monitors = needs_mon;
    entry.has_lcmp = r.has_lcmp;
    entry.ret_flags.clear();
    entry.direct = {};
    if (!r4::state.active && !needs_mon && !r.has_lcmp && jitr_init_layout() != nullptr &&
        r.locals <= 16 && m->max_stack <= 16 && jitr::region_inline_a64(r)) {
        entry.direct.fn = reinterpret_cast<void*>(entry.exe.fn);
        entry.direct.id = entry.exe.id;
        entry.direct.code_size = uint32_t(m->code.size());
        entry.direct.locals = uint16_t(r.locals);
        entry.direct.stack = uint16_t(m->max_stack);
        int rpcs[3] = {-1, -1, -1};
        unsigned nret = 0;
        for (const auto& n : r.ins) {
            if (n.kind == jitr::K_EXIT && (n.op == 172 || n.op == 174 || n.op == 176) && n.depth == 1 &&
                n.pc >= 0 && size_t(n.pc) < m->code.size() &&
                (!r.has_long || (size_t(n.pc) < r.long_mask.size() && (r.long_mask[size_t(n.pc)] & 1ull) == 0))) {
                if (nret < 3) rpcs[nret] = n.pc;
                ++nret;
            }
        }
        entry.direct.ret_pc0 = rpcs[0];
        entry.direct.ret_pc1 = rpcs[1];
        entry.direct.ret_pc2 = rpcs[2];
        if (nret > 3) {
            entry.ret_flags.assign(m->code.size(), 0);
            for (const auto& n : r.ins) {
                if (n.kind == jitr::K_EXIT && (n.op == 172 || n.op == 174 || n.op == 176) && n.depth == 1 &&
                    n.pc >= 0 && size_t(n.pc) < entry.ret_flags.size() &&
                    (!r.has_long || (size_t(n.pc) < r.long_mask.size() && (r.long_mask[size_t(n.pc)] & 1ull) == 0)))
                    entry.ret_flags[size_t(n.pc)] = 1;
            }
            entry.direct.ret_flags = entry.ret_flags.data();
        }
    }
    m->read_leaf_jit_state = 1;
    m->read_leaf_jit_epoch = g_read_leaf_jit_gen;
    m->read_leaf_jit_ptr = &entry;
    return true;
#endif
}

static void jitr_drain_pending_read_leaves() {
    if (g_pending_read_leaf_compiles.empty() || jit236::active_code_calls() != 0) return;
    std::vector<Method*> todo;
    todo.swap(g_pending_read_leaf_compiles);
    for (Method* m : todo) {
        if (m && m->read_leaf_jit_epoch == g_read_leaf_jit_gen && m->read_leaf_jit_state == 0) jitr_compile_read_leaf(m);
    }
}

static bool execute_read_leaf_native(Method* m, const Value* args, int count, unsigned budget,
                                     Value& result, unsigned& executed) {
#ifdef J2ME_P61_PROF
    (void)m; (void)args; (void)count; (void)budget; (void)result; (void)executed;
    return false;
#else
    auto& eng = VMS_NATIVE(g_native_jit);
    const unsigned max_loc = r4::state.active ? 8u : 16u;
    const unsigned max_stk = r4::state.active ? 10u : 16u;
    if (!m || !eng.enabled || !eng.available || budget < 2 || count < 0 || unsigned(count) > max_loc) return false;
    if (r4::state.active && r4::state.cfg.profile != "optimized-v1") return false;
    if (g_jit_region_epoch != eng.epoch()) jit_region_reset();
    if (m->read_leaf_jit_epoch != g_read_leaf_jit_gen) {
        m->read_leaf_jit_state = 0; m->read_leaf_jit_ptr = nullptr; m->read_leaf_jit_epoch = g_read_leaf_jit_gen;
    }
    if (m->read_leaf_jit_state == 2) return false;
    if (m->read_leaf_jit_state == 0) {
        if (m->read_leaf_calls + m->read_leaf_fallbacks < ReadLeafJitHot) return false;
        if (jit236::active_code_calls() == 0) {
            if (!jitr_compile_read_leaf(m)) return false;
        } else {
            if (g_pending_read_leaf_compiles.size() < 16 &&
                std::find(g_pending_read_leaf_compiles.begin(), g_pending_read_leaf_compiles.end(), m) == g_pending_read_leaf_compiles.end()) {
                g_pending_read_leaf_compiles.push_back(m);
            }
            return false;
        }
    }
    auto* entry = static_cast<ReadLeafJitEntry*>(m->read_leaf_jit_ptr);
    if (!entry || !entry->exe.executable()) return false;
    if (entry->stale && entry->recompiles < 2 && jit236::active_code_calls() == 0 && !eng.admission_closed) {
        ++entry->recompiles;
        if (!jitr_compile_read_leaf(m)) return false;
        entry = static_cast<ReadLeafJitEntry*>(m->read_leaf_jit_ptr);
        if (!entry || !entry->exe.executable()) return false;
    }
    if (unsigned(count) > entry->locals || entry->locals > max_loc || m->max_stack > max_stk) return false;
    if (entry->has_lcmp && jitr_lcmp_runtime_blocked(m)) return false;
    for (int i = 0; i < count; ++i) {
        if (args[i].is_long || args[i].l != 0 || args[i].ref < 0) return false;
    }
    int32_t leaf_slots[2 + 2 * (16 + 16 + 1)];
    leaf_slots[0] = 0;
    leaf_slots[1] = int32_t(entry->exe.id);
    for (int i = 0; i < count; ++i) {
        leaf_slots[2 + 2 * i] = args[i].i;
        leaf_slots[3 + 2 * i] = args[i].ref;
    }
    for (unsigned i = unsigned(count); i < entry->locals; ++i) {
        leaf_slots[2 + 2 * i] = 0;
        leaf_slots[3 + 2 * i] = 0;
    }
    int32_t* const prev_slots = g_jitr_slots;
    const unsigned prev_locals = g_jitr_locals;
    Frame* const prev_frame = g_jitr_frame;
    Method* const prev_method = g_jitr_method;
    const void* const prev_entry_target = g_jitr_rt.entry_target;
    const uint32_t prev_ic_budget = g_jitr_rt.ic_budget;
    const uint32_t prev_last_ic_ops = g_jitr_rt.last_ic_ops;
    if (!prev_slots) {
        heap_raw_ensure();
        g_jitr_rt.heap_data = reinterpret_cast<const void* const*>(g_heap_raw.data());
        g_jitr_rt.heap_size = g_heap_raw.size();
        g_jitr_rt.current_ctx = &current_context();
        g_jitr_rt.cast_sites_base = g_jitr_casts.data();
        g_jitr_rt.cast_sites_len = uint32_t(g_jitr_casts.size());
        g_jitr_rt.counter_gate_active = g_counter_gate_owner ? 1u : 0u;
    }
    if (entry->needs_monitors) monitors_fast_sync();
    g_jitr_slots = leaf_slots;
    g_jitr_locals = entry->locals;
    g_jitr_frame = nullptr;
    g_jitr_method = m;
    g_jitr_rt.entry_target = nullptr;
    g_jitr_rt.ic_budget = 0;
    g_jitr_rt.last_ic_ops = 0;
    uint64_t rc;
    { jit236::CodeCall active; rc = reinterpret_cast<jitr::Fn>(entry->exe.fn)(leaf_slots, uint32_t(budget - 1u)); }
    g_jitr_slots = prev_slots;
    g_jitr_locals = prev_locals;
    g_jitr_frame = prev_frame;
    g_jitr_method = prev_method;
    g_jitr_rt.entry_target = prev_entry_target;
    g_jitr_rt.ic_budget = prev_ic_budget;
    g_jitr_rt.last_ic_ops = prev_last_ic_ops;
    jitr_check_fatal();
    if (jitr::stale_result(rc)) {
        ++g_jit_region_stats.stale_id;
        jitstale_log("readleaf", "id_mismatch", m, 0, -1, 0, entry->exe.id, uint32_t(rc), "interpret_and_recompile_fresh_page");
        entry->stale = true; entry->fresh_page = true; entry->direct.fn = nullptr; entry->direct.id = 0;
        return false;
    }
    const int exit_pc = int(uint32_t(rc));
    const int done = int(rc >> 32);
    if (exit_pc < 0 || size_t(exit_pc) >= m->code.size() || size_t(exit_pc) >= entry->depth.size() ||
        done < 0 || unsigned(done) >= budget || entry->depth[size_t(exit_pc)] != 1) {
        if (exit_pc >= 0 && size_t(exit_pc) < m->code.size()) {
            const uint8_t xop = m->code[size_t(exit_pc)];
            if (xop == 178 || xop == 180 || (xop >= 182 && xop <= 184)) { entry->stale = true; entry->direct.fn = nullptr; entry->direct.id = 0; }
        }
        return false;
    }
    const uint8_t exit_op = m->code[size_t(exit_pc)];
    if (exit_op != 172 && exit_op != 174 && exit_op != 176) {
        if (exit_op == 178 || exit_op == 180 || (exit_op >= 182 && exit_op <= 184)) { entry->stale = true; entry->direct.fn = nullptr; entry->direct.id = 0; }
        return false;
    }
    const int32_t* const st = leaf_slots + 2 + 2 * entry->locals;
    Value v; v.i = st[0]; v.ref = st[1];
    result = v;
    executed = unsigned(done) + 1u;
    ++m->read_leaf_calls;
    ++g_jit_region_stats.read_leaf_runs;
    eng.stats.ops += executed;
    return true;
#endif
}
// V7.1: Streamlined direct ReadLeafJit trampoline for JITREGION IC helpers.
// Copies (i, ref) pairs straight from g_jitr_slots into leaf_slots and calls
// entry->exe.fn without Value args[] marshalling, redundant epoch checks, or
// inner CodeCall overhead (outer JITREGION already holds CodeCall and live rt).
static bool jitr_run_compiled_read_leaf_direct(Method* m, const int32_t* src_pairs, unsigned count,
                                               unsigned budget, uint64_t& out_packed, uint32_t& out_ops) {
#ifdef J2ME_P61_PROF
    (void)m; (void)src_pairs; (void)count; (void)budget; (void)out_packed; (void)out_ops;
    return false;
#else
    if (!g_jitr_slots || !m || m->read_leaf_jit_epoch != g_read_leaf_jit_gen || m->read_leaf_jit_state != 1 || budget < 2)
        return false;
    auto* entry = static_cast<ReadLeafJitEntry*>(m->read_leaf_jit_ptr);
    const unsigned max_loc = r4::state.active ? 8u : 16u;
    const unsigned max_stk = r4::state.active ? 10u : 16u;
    if (!entry || !entry->exe.executable() || count > entry->locals || entry->locals > max_loc || m->max_stack > max_stk)
        return false;
    if (entry->has_lcmp && jitr_lcmp_runtime_blocked(m)) return false;
    static thread_local unsigned g_direct_depth = 0;
    if (g_direct_depth >= 4u) return false;
    for (unsigned i = 0; i < count; ++i) {
        if (src_pairs[2 * i + 1] < 0) return false;
    }
    int32_t leaf_slots[2 + 2 * (16 + 16 + 1)];
    leaf_slots[0] = 0;
    leaf_slots[1] = int32_t(entry->exe.id);
    if (count) std::memcpy(leaf_slots + 2, src_pairs, size_t(count) * 8u);
    if (entry->locals > count) std::memset(leaf_slots + 2 + 2 * count, 0, size_t(entry->locals - count) * 8u);
    int32_t* const prev_slots = g_jitr_slots;
    const unsigned prev_locals = g_jitr_locals;
    Frame* const prev_frame = g_jitr_frame;
    Method* const prev_method = g_jitr_method;
    const void* const prev_entry_target = g_jitr_rt.entry_target;
    const uint32_t prev_ic_budget = g_jitr_rt.ic_budget;
    const uint32_t prev_last_ic_ops = g_jitr_rt.last_ic_ops;
    if (entry->needs_monitors) monitors_fast_sync();
    g_jitr_slots = leaf_slots;
    g_jitr_locals = entry->locals;
    g_jitr_frame = nullptr;
    g_jitr_method = m;
    g_jitr_rt.entry_target = nullptr;
    g_jitr_rt.ic_budget = 0;
    g_jitr_rt.last_ic_ops = 0;
    ++g_direct_depth;
    const uint64_t rc = reinterpret_cast<jitr::Fn>(entry->exe.fn)(leaf_slots, uint32_t(budget - 1u));
    --g_direct_depth;
    g_jitr_slots = prev_slots;
    g_jitr_locals = prev_locals;
    g_jitr_frame = prev_frame;
    g_jitr_method = prev_method;
    g_jitr_rt.entry_target = prev_entry_target;
    g_jitr_rt.ic_budget = prev_ic_budget;
    g_jitr_rt.last_ic_ops = prev_last_ic_ops;
    jitr_check_fatal();
    if (jitr::stale_result(rc)) {
        ++g_jit_region_stats.stale_id;
        jitstale_log("readleaf", "id_mismatch", m, 0, -1, 0, entry->exe.id, uint32_t(rc), "interpret_and_recompile_fresh_page");
        entry->stale = true; entry->fresh_page = true; entry->direct.fn = nullptr; entry->direct.id = 0;
        return false;
    }
    const int exit_pc = int(uint32_t(rc));
    const int done = int(rc >> 32);
    if (exit_pc < 0 || size_t(exit_pc) >= m->code.size() || size_t(exit_pc) >= entry->depth.size() ||
        done < 0 || unsigned(done) >= budget || entry->depth[size_t(exit_pc)] != 1) {
        if (exit_pc >= 0 && size_t(exit_pc) < m->code.size()) {
            const uint8_t xop = m->code[size_t(exit_pc)];
            if (xop == 178 || xop == 180 || (xop >= 182 && xop <= 184)) { entry->stale = true; entry->direct.fn = nullptr; entry->direct.id = 0; }
        }
        return false;
    }
    const uint8_t exit_op = m->code[size_t(exit_pc)];
    if (exit_op != 172 && exit_op != 174 && exit_op != 176) {
        if (exit_op == 178 || exit_op == 180 || (exit_op >= 182 && exit_op <= 184)) { entry->stale = true; entry->direct.fn = nullptr; entry->direct.id = 0; }
        return false;
    }
    const int32_t* const st = leaf_slots + 2 + 2 * entry->locals;
    if (st[1] < 0) return false;
    out_packed = jitr::pack(st[0], st[1]);
    out_ops = unsigned(done) + 1u;
    ++m->read_leaf_calls;
    ++g_jit_region_stats.read_leaf_runs;
    VMS_NATIVE(g_native_jit).stats.ops += out_ops;
    return true;
#endif
}
static void jitr_attach_readleaf_direct(jitr::IcSite& ic, Method* t) {
#ifdef J2ME_P61_PROF
    (void)ic; (void)t;
#else
    if (!t || r4::state.active || !jitr_init_layout()) return;
    if (t->read_leaf_jit_epoch != g_read_leaf_jit_gen) {
        t->read_leaf_jit_state = 0; t->read_leaf_jit_ptr = nullptr; t->read_leaf_jit_epoch = g_read_leaf_jit_gen;
    }
    if (t->read_leaf_jit_state == 0 && jit236::active_code_calls() == 0 && g_rl_eager_depth < 2) {
        ++g_rl_eager_depth;
        jitr_compile_read_leaf(t);
        --g_rl_eager_depth;
    }
    if (t->read_leaf_jit_state == 1 && t->read_leaf_jit_ptr) {
        auto* rle = static_cast<ReadLeafJitEntry*>(t->read_leaf_jit_ptr);
        if (!rle->stale && rle->direct.fn && rle->direct.id) {
            ic.ptr = &rle->direct;
            ic.fast_subkind = jitr::FAST_DYN_COST;
            ic.cost = 3;
            ic.fast_a = int32_t(rle->direct.locals);
            ic.fast_b = int32_t(rle->direct.stack);
        }
    }
#endif
}
static bool jitr_method_jit_eligible(const Method* t, const JitRegionMethod& rm, const JitRegionEntry& e) {
#ifdef J2ME_P61_PROF
    (void)t; (void)rm; (void)e;
    return false;
#else
    if (!t || r4::state.active || VMS_EXEC(g_execution_profile).enabled || VMS_DIAG(g_p1_profile).active) return false;
    if (t->native || (t->flags & (0x0020 | 0x0100 | 0x0400)) || !t->handlers.empty()) return false;
    if (t->name == "<init>" || t->name == "<clinit>" || t->name == "run") return false;
    if (t->name == "add" && t->desc == "(Ljava/util/TimerTask;)V") return false;
    if (t->code.empty() || t->code.size() == 328 || t->max_locals > 24 || t->max_stack > 24) return false;
    if (t->class_id < 0 || size_t(t->class_id) >= VMS_CL(g_classes).size()) return false;
    const auto& cls = VMS_CL(g_classes)[size_t(t->class_id)];
    if (cls.init_state != 2 || cls.trusted_m3g_gpu) return false;
    if (city_method_traced_name(t)) return false;
    if (t->desc.find('J') != std::string::npos || t->desc.find('D') != std::string::npos) return false;
    if (rm.has_waits || jitr_method_has_pacing_meta(t)) return false;
    return e.state == 1 && !e.stale && !e.fresh_page && e.entry_depth == 0 &&
           e.exe.executable() && e.has_return_exit;
#endif
}
static bool jitr_method_jit_ready(const Method* t) {
#ifdef J2ME_P61_PROF
    (void)t; return false;
#else
    if (!t || t->method_jit_epoch != g_jit_region_epoch || !t->method_jit_entry) return false;
    if (r4::state.active || VMS_EXEC(g_execution_profile).enabled || VMS_DIAG(g_p1_profile).active) return false;
    if (t->class_id < 0 || size_t(t->class_id) >= VMS_CL(g_classes).size()) return false;
    const auto& cls = VMS_CL(g_classes)[size_t(t->class_id)];
    if (cls.init_state != 2 || cls.trusted_m3g_gpu) return false;
    const auto* e = static_cast<const JitRegionEntry*>(t->method_jit_entry);
    return e->state == 1 && !e->stale && !e->fresh_page && e->entry_depth == 0 &&
           e->exe.executable() && e->has_return_exit;
#endif
}
// V8.3: Direct JIT-to-JIT non-leaf method call with exact frame-materializing deoptimization.
static uint64_t jitr_h_method_jit(int32_t packed, int32_t cls, int32_t loc) {
#ifdef J2ME_P61_PROF
    (void)packed; (void)cls; (void)loc; return jitr::Bail;
#else
    const uint32_t dyn_budget = g_jitr_rt.ic_budget;
    g_jitr_rt.ic_budget = 0;
    if (g_jitr_deopt_pending || !g_jitr_slots || !VMS_EXEC(g_active_stack) || dyn_budget < 3u || g_jitr_method_depth >= 6u)
        return jitr::Bail;
    if (r4::state.active || VMS_EXEC(g_execution_profile).enabled || VMS_DIAG(g_p1_profile).active || startup_live())
        return jitr::Bail;
    const unsigned argc = uint32_t(packed) & 255u;
    const unsigned depth = (uint32_t(packed) >> 8) & 0xffffu;
    const unsigned flags = uint32_t(packed) >> 24;
    const bool is_inst = (flags & 1u) != 0;
    const int invoke_len = (flags & 2u) ? 5 : 3;
    const unsigned need = argc + (is_inst ? 1u : 0u);
    if (need > 8u || depth < need || depth > jitr::MaxStack) return jitr::Bail;
    const int invoke_pc = g_jitr_slots[0];
    if (invoke_pc < 0) return jitr::Bail;
    Method* t = method_at(uint32_t(loc));
    if (!t || !jitr_method_jit_ready(t) || jitr_method_jit_runtime_blocked(t)) return jitr::Bail;
    auto* entry = static_cast<JitRegionEntry*>(t->method_jit_entry);
    if (entry->has_lcmp && jitr_lcmp_runtime_blocked(t)) return jitr::Bail;
    if (need > entry->locals || entry->locals > 24u || t->max_stack > 24u) return jitr::Bail;
    const unsigned base_depth = depth - need;
    const int32_t* const sp = g_jitr_slots + 2 + 2 * (g_jitr_locals + base_depth);
    if (is_inst && jitr_h_icchk(sp[1], cls, 0) == jitr::Bail) return jitr::Bail;
    for (unsigned i = 0; i < need; ++i) {
        if (sp[2 * i + 1] < 0) return jitr::Bail;
    }
    int32_t callee_slots[2 + 2 * (24 + 24 + 1)];
    callee_slots[0] = -1;
    callee_slots[1] = int32_t(entry->exe.id);
    if (need) std::memcpy(callee_slots + 2, sp, size_t(need) * 8u);
    if (entry->locals > need) std::memset(callee_slots + 2 + 2 * need, 0, size_t(entry->locals - need) * 8u);
    if (entry->needs_monitors) monitors_fast_sync();
    int32_t* const prev_slots = g_jitr_slots;
    const unsigned prev_locals = g_jitr_locals;
    Frame* const prev_frame = g_jitr_frame;
    Method* const prev_method = g_jitr_method;
    const void* const prev_entry_target = g_jitr_rt.entry_target;
    const uint32_t prev_ic_budget = g_jitr_rt.ic_budget;
    const uint32_t prev_last_ic_ops = g_jitr_rt.last_ic_ops;
    g_jitr_slots = callee_slots;
    g_jitr_locals = entry->locals;
    g_jitr_frame = nullptr;
    g_jitr_method = t;
    g_jitr_rt.entry_target = nullptr;
    g_jitr_rt.ic_budget = 0;
    g_jitr_rt.last_ic_ops = 0;
    ++g_jitr_method_depth;
    const uint64_t rc = reinterpret_cast<jitr::Fn>(entry->exe.fn)(callee_slots, dyn_budget - 2u);
    --g_jitr_method_depth;
    g_jitr_slots = prev_slots;
    g_jitr_locals = prev_locals;
    g_jitr_frame = prev_frame;
    g_jitr_method = prev_method;
    g_jitr_rt.entry_target = prev_entry_target;
    g_jitr_rt.ic_budget = prev_ic_budget;
    g_jitr_rt.last_ic_ops = prev_last_ic_ops;
    jitr_check_fatal();
    if (jitr::stale_result(rc)) {
        ++g_jit_region_stats.stale_id;
        jitstale_log("region", "id_mismatch", t, 0, -1, 0, entry->exe.id, uint32_t(rc), "interpret_and_recompile_fresh_page");
        entry->stale = true; entry->fresh_page = true; t->method_jit_entry = nullptr;
        return jitr::Bail;
    }
    const int exit_pc = int(uint32_t(rc));
    const int done = int(rc >> 32);
    if (g_jitr_deopt_pending) {
        const unsigned bd = g_jitr_deopt_caller_base_depth;
        JitrDeoptFrame df;
        df.method = t;
        df.op_pc = exit_pc;
        df.pc = g_jitr_deopt_caller_next_pc;
        const size_t lc = std::max<size_t>(t->max_locals, need + 2);
        df.locals.assign(lc, Value{});
        for (unsigned k = 0; k < entry->locals; ++k) {
            Value v; v.i = callee_slots[2 + 2 * k]; v.ref = callee_slots[3 + 2 * k];
            df.locals[k] = v;
        }
        df.stack.resize(size_t(bd));
        const int32_t* const st = callee_slots + 2 + 2 * entry->locals;
        const uint64_t lmask = (entry->has_long && exit_pc >= 0 && size_t(exit_pc) < entry->long_mask.size())
            ? entry->long_mask[size_t(exit_pc)] : 0ull;
        for (unsigned d = 0; d < bd; ++d) {
            if (lmask & (1ull << d)) {
                int64_t lv = 0; std::memcpy(&lv, st + 2 * d, 8);
                df.stack[size_t(d)] = Value::of_l(lv);
            } else {
                Value v; v.i = st[2 * d]; v.ref = st[2 * d + 1];
                df.stack[size_t(d)] = v;
            }
        }
        g_jitr_deopt_frames.push_back(std::move(df));
        g_jitr_deopt_ops += 1u + uint32_t(done > 0 ? done : 0);
        g_jitr_deopt_caller_base_depth = base_depth;
        g_jitr_deopt_caller_next_pc = invoke_pc + invoke_len;
        return jitr::Bail;
    }
    if (exit_pc < 0 || size_t(exit_pc) >= entry->depth.size() || size_t(exit_pc) >= t->code.size() ||
        done < 0 || uint32_t(done) > dyn_budget - 2u || (done > 0 && entry->depth[size_t(exit_pc)] < 0)) {
        if (jitr::bad_exit_must_fail(!entry->writes, done)) {
            ++g_jit_region_stats.stale_fatal;
            jitstale_log("region", "bad_exit", t, 0, exit_pc, done, entry->exe.id, entry->exe.id, "fail_vm_side_effects", true);
            die("jit method_jit bad_exit after side effects in " + VMS_CL(g_classes)[t->class_id].name + "." + t->name + t->desc +
                " exit_pc=" + std::to_string(exit_pc) + " done=" + std::to_string(done));
        }
        entry->stale = true; entry->fresh_page = true; t->method_jit_entry = nullptr;
        return jitr::Bail;
    }
    const uint8_t exit_op = t->code[size_t(exit_pc)];
    const bool is_void = !t->desc.empty() && t->desc.back() == 'V';
    const int edepth = entry->depth[size_t(exit_pc)];
    if (is_void && exit_op == 177) {
        g_jitr_rt.last_ic_ops = uint32_t(done) + 2u;
        ++g_jit_region_stats.method_jit_calls;
        return 0;
    }
    if (!is_void && (exit_op == 172 || exit_op == 174 || exit_op == 176) && edepth >= 1 &&
        (!entry->has_long || size_t(exit_pc) >= entry->long_mask.size() ||
         (entry->long_mask[size_t(exit_pc)] & (1ull << (edepth - 1))) == 0)) {
        const int32_t* const st = callee_slots + 2 + 2 * entry->locals;
        const int32_t ri = st[2 * (edepth - 1)], rr = st[2 * (edepth - 1) + 1];
        if (rr >= 0) {
            g_jitr_rt.last_ic_ops = uint32_t(done) + 2u;
            ++g_jit_region_stats.method_jit_calls;
            return jitr::pack(ri, rr);
        }
    }
    if (done == 0) return jitr::Bail;
    // Callee executed >=1 ops (potentially with side effects) and exited mid-method:
    // materialize callee Frame so the interpreter resumes cleanly at exit_pc.
    JitrDeoptFrame df;
    df.method = t;
    df.pc = exit_pc;
    df.op_pc = callee_slots[0];
    const size_t lc = std::max<size_t>(t->max_locals, need + 2);
    df.locals.assign(lc, Value{});
    for (unsigned k = 0; k < entry->locals; ++k) {
        Value v; v.i = callee_slots[2 + 2 * k]; v.ref = callee_slots[3 + 2 * k];
        df.locals[k] = v;
    }
    df.stack.resize(size_t(edepth));
    const int32_t* const st = callee_slots + 2 + 2 * entry->locals;
    const uint64_t lmask = (entry->has_long && size_t(exit_pc) < entry->long_mask.size())
        ? entry->long_mask[size_t(exit_pc)] : 0ull;
    for (int d = 0; d < edepth; ++d) {
        if (lmask & (1ull << d)) {
            int64_t lv = 0; std::memcpy(&lv, st + 2 * d, 8);
            df.stack[size_t(d)] = Value::of_l(lv);
        } else {
            Value v; v.i = st[2 * d]; v.ref = st[2 * d + 1];
            df.stack[size_t(d)] = v;
        }
    }
    g_jitr_deopt_frames.clear();
    g_jitr_deopt_frames.push_back(std::move(df));
    g_jitr_deopt_pending = true;
    g_jitr_deopt_ops = 1u + uint32_t(done);
    g_jitr_deopt_caller_base_depth = base_depth;
    g_jitr_deopt_caller_next_pc = invoke_pc + invoke_len;
    ++g_jit_region_stats.method_jit_deopts;
    if (!entry->stale && entry->recompiles < 5 && size_t(exit_pc) < entry->ic_kind.size() &&
        entry->ic_kind[size_t(exit_pc)] == 0 && (exit_op >= 182 && exit_op <= 185) &&
        jitr_ic_for(t, exit_pc).kind != jitr::IC_NONE) {
        entry->stale = true;
        t->method_jit_entry = nullptr;
    }
    return jitr::Bail;
#endif
}
static int jvm_op_length(const std::vector<uint8_t>& c, size_t pc) {
    static const int8_t len[256] = {
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 2,3,2,3,3,2,2,2,2,2,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,2,2,2,2,2,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,3,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,3,3,3,3,3,3,3, 3,3,3,3,3,3,3,3,3,2,0,0,1,1,1,1, 1,1,3,3,3,3,3,3,3,5,5,3,2,3,1,1,
        3,3,1,1,0,4,3,3,5,5,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    const int op = c[pc];
    auto u32at = [&](size_t q) -> int64_t { if (q + 3 >= c.size()) return -1; return int32_t((uint32_t(c[q]) << 24) | (uint32_t(c[q + 1]) << 16) | (uint32_t(c[q + 2]) << 8) | c[q + 3]); };
    if (op == 170 || op == 171) { size_t q = (pc + 4) & ~size_t(3);
        if (op == 170) { int64_t lo = u32at(q + 4), hi = u32at(q + 8); if (lo < 0 && hi < lo) return -1; if (q + 12 > c.size() || hi < lo) return -1; return int(q + 12 + size_t(hi - lo + 1) * 4 - pc); }
        int64_t n = u32at(q + 4); if (n < 0) return -1; return int(q + 8 + size_t(n) * 8 - pc); }
    if (op == 196) { if (pc + 1 >= c.size()) return -1; return c[pc + 1] == 132 ? 6 : 4; }
    return len[op];
}
// Wait loops are never compiled: every pc inside a loop (backward-branch range) that calls a clock / yield / sleep /
// wait is banned, and methods with poll/time-gate patterns are banned entirely.
static void jit_region_scan(const Method* m, JitRegionMethod& rm) {
    rm.scanned = true; rm.has_waits = false; rm.banned.assign(m->code.size(), 0); rm.dead.assign(m->code.size(), 0);
    rm.loop_headers.assign(m->code.size(), 0);
    if (!m->time_gates.empty()) { rm.has_waits = true; std::fill(rm.banned.begin(), rm.banned.end(), 1); return; }
    const Class& owner = VMS_CL(g_classes)[m->class_id]; const auto& c = m->code;
    std::vector<int> waits;
    for (size_t pc = 0; pc < c.size(); ) {
        const int op = c[pc]; const int len = jvm_op_length(c, pc); if (len <= 0 || size_t(len) > c.size()-pc) { rm.has_waits = true; std::fill(rm.banned.begin(), rm.banned.end(), 1); return; }
        auto backward = [&](int64_t target) { if (target >= 0 && uint64_t(target) <= pc) rm.loop_headers[size_t(target)] = 1; };
        if ((op >= 153 && op <= 168) || op == 198 || op == 199) backward(int64_t(pc) + jitr::s16(c.data()+pc+1));
        else if (op == 200 || op == 201) backward(int64_t(pc) + jitr::s32(c.data()+pc+1));
        else if (op == 170 || op == 171) {
            const size_t base = (pc+4)&~size_t(3); backward(int64_t(pc)+jitr::s32(c.data()+base));
            const size_t first = base+12, stride = op == 170 ? 4 : 8;
            for (size_t q = first; q+4 <= pc+size_t(len); q += stride) backward(int64_t(pc)+jitr::s32(c.data()+q));
        }
        if (op >= 182 && op <= 185) { std::string cls, name, desc; resolve_member(owner, (c[pc + 1] << 8) | c[pc + 2], cls, name, desc);
            if ((cls == "java/lang/System" && (name == "currentTimeMillis" || name == "nanoTime")) || (cls == "java/lang/Thread" && (name == "yield" || name == "sleep")) || name == "wait")
                waits.push_back(int(pc)); }
        pc += size_t(len);
    }
    rm.has_waits = !waits.empty();
    if (waits.empty()) return;
    for (size_t pc = 0; pc < c.size(); ) {
        const int op = c[pc]; const int len = jvm_op_length(c, pc); if (len <= 0) break;
        if (((op >= 153 && op <= 168) || op == 198 || op == 199) && pc + 2 < c.size()) {
            const int t = int(pc) + int(int16_t((c[pc + 1] << 8) | c[pc + 2]));
            if (t >= 0 && size_t(t) <= pc) for (int w : waits) if (w >= t && size_t(w) <= pc) { for (size_t q = size_t(t); q <= pc; ++q) rm.banned[q] = 1; break; }
        } else if ((op == 200 || op == 201) && pc + 4 < c.size()) {
            const int t = int(pc) + jitr::s32(c.data() + pc + 1);
            if (t >= 0 && size_t(t) <= pc) for (int w : waits) if (w >= t && size_t(w) <= pc) { for (size_t q = size_t(t); q <= pc; ++q) rm.banned[q] = 1; break; }
        }
        pc += size_t(len);
    }
}
// A guard/helper exit at a compiled op is evidence that structural coverage did
// not provide progress there. Never use that install as an overlap owner again.
static unsigned jitr_overlap_cost(const JitRegionEntry& e, int pc) {
    return size_t(pc) < e.compiled_cost.size() ? e.compiled_cost[size_t(pc)] : 0;
}
static bool jitr_overlap_healthy(const JitRegionEntry& e) {
    return e.state == 1 && e.exe.id && e.exe.executable() && !e.stale && !e.fresh_page &&
           !e.overlap_bailed && e.overlap_progress_id == e.exe.id && e.overlap_runs >= 8 && e.overlap_ops >= uint64_t(e.overlap_runs)*8;
}
static bool jitr_overlap_new(const JitRegionEntry& e) {
    return !e.exe.size && !e.stale && !e.fresh_page && !e.stale_events && !e.recompiles;
}
// Preflight before allocating CP/method-sized analysis arrays. Mirror the
// existing 256-run retirement cutoffs, but only on a cheap straight-line
// prefix understood by execute_fast_batch. Never cross a branch, call,
// field, allocation or exception edge. These are admission hints only;
// not a bytecode executor and not an alternate method resolver.
enum class JitrPrefix { Normal, FixedExit, WaitForIC };
static JitrPrefix jitr_prefix_policy(const Method* m, size_t pc) {
    const auto& c = m->code;
    for (unsigned ops = 0; ops < JitRegionInvokeRetireOps && pc < c.size(); ++ops) {
        const int op = c[pc];
        if (ops < 4 && (op == 109 || op == 113 || op == 115)) // ldiv/lrem/drem
            return JitrPrefix::FixedExit;
        if (op == 184 && pc + 2 < c.size() && pc < m->quick.size() &&
            m->quick[pc].kind == 3 && jitr_ic_for(m, int(pc)).kind == jitr::IC_NONE)
            return JitrPrefix::WaitForIC;
        if (!(jitr::iload_op(op) || jitr::istore_op(op) || jitr::pure_binop(op) ||
              (op >= 2 && op <= 10) || (op >= 16 && op <= 20) ||
              op == 116 || op == 132 || op == 133 || op == 136)) break;
        const int len = jvm_op_length(c, pc);
        if (len <= 0 || size_t(len) > c.size() - pc) break;
        if (op >= 18 && op <= 20) {
            const auto& cp = VMS_CL(g_classes)[size_t(m->class_id)].cp;
            const unsigned idx = op == 18 ? c[pc+1] : unsigned((c[pc+1] << 8) | c[pc+2]);
            if (idx >= cp.size() || cp[idx].tag != (op == 20 ? 5 : 3)) break;
        }
        pc += size_t(len);
    }
    return JitrPrefix::Normal;
}
static bool jitr_overlap_defer(JitRegionMethod& rm, int entry, JitRegionEntry& e, const jitr::Region& r) {
    if (jit236::code_pool_stats().used_bytes < JitOverlapPressureBytes || !jitr_overlap_new(e) || rm.loop_headers[size_t(entry)]) return false;
    for (const auto& item : rm.at) {
        const auto& owner = item.second;
        if (!jitr_overlap_healthy(owner)) continue;
        bool covered = true;
        for (const auto& n : r.ins) if (n.kind == jitr::K_OP &&
            (size_t(n.pc) >= owner.depth.size() || owner.depth[size_t(n.pc)] != n.depth ||
             !jitr_overlap_cost(owner, n.pc))) { covered = false; break; }
        if (covered) { e.overlap_owner = item.first; e.overlap_id = owner.exe.id; return true; }
    }
    return false;
}
// 0.2.112 F3: one line written just before an operand-stack underflow aborts the VM (no switch, no recovery).
static void underflow_log(const char* kind, const Frame& fr, int need, const std::string& callee) {
    const std::string who = fr.method ? VMS_CL(g_classes)[fr.method->class_id].name + "." + fr.method->name + fr.method->desc : std::string("-");
    const int op = fr.method && fr.op_pc >= 0 && size_t(fr.op_pc) < fr.method->code.size() ? int(fr.method->code[size_t(fr.op_pc)]) : -1;
    const auto* frames = VMS_EXEC(g_active_stack);
    const JitrLastExit& x = g_jitr_last_exit;
    log_line(std::string("UNDERFLOW kind=") + kind + " method=" + who + " op_pc=" + std::to_string(fr.op_pc) + " op=" + std::to_string(op) +
             " callee=" + (callee.empty() ? std::string("-") : callee) + " stack=" + std::to_string(fr.stack.size()) + " need=" + std::to_string(need) +
             " frames=" + std::to_string(frames ? frames->size() : 0) + " paint_depth=" + std::to_string(VMS_RS(g_paint_depth)) +
             " lastjit=" + (x.m ? VMS_CL(g_classes)[x.m->class_id].name + "." + x.m->name + x.m->desc : std::string("-")) +
             " exit_pc=" + std::to_string(x.exit_pc) + " exit_depth=" + std::to_string(x.exit_depth) +
             " entry_depth=" + std::to_string(x.entry_depth) + " done=" + std::to_string(x.done));
}
// 0.2.113: one JITSTALE line per caught stale or mismatched compiled-code event (region and leaf code alike).
// reason=id_mismatch: the code at the called address carries another install id (it never ran an op);
// reason=bad_exit: guarded code returned an exit pc this region cannot produce (results discarded, stack untouched).
// 0.2.114 rate limit (log volume only; interception and recompilation are unchanged): per session the first
// JitStaleFullLines events are written in full, then one JITSTALE_SUMMARY line per JitStaleSummaryEvery events.
// force=true lines (the fatal bad_exit line) are always written. g_jitstale_lines counts every event (n=).
static uint64_t g_jitstale_lines = 0;
constexpr uint64_t JitStaleFullLines = 20, JitStaleSummaryEvery = 100;
struct JitStaleLimit { uint64_t session = 0, pending = 0, region_id = 0, region_bad = 0, leaf_id = 0, leaf_failed = 0, other = 0, shown = 0, suppressed = 0, summaries = 0; std::string last; };
static JitStaleLimit g_jitstale_limit;
static void jitstale_summary(bool partial) {
    auto& L = g_jitstale_limit;
    log_line("JITSTALE_SUMMARY events=" + std::to_string(L.session) + " suppressed=" + std::to_string(L.pending) +
             " region_id_mismatch=" + std::to_string(L.region_id) + " region_bad_exit=" + std::to_string(L.region_bad) +
             " leaf_id_mismatch=" + std::to_string(L.leaf_id) + " leaf_reinstall_failed=" + std::to_string(L.leaf_failed) + " other=" + std::to_string(L.other) +
             " last=" + (L.last.empty() ? std::string("-") : L.last) + " jit_type=" + jit236::jit_type_name() + " partial=" + (partial ? "1" : "0") + " n=" + std::to_string(g_jitstale_lines));
    ++L.summaries; L.pending = L.region_id = L.region_bad = L.leaf_id = L.leaf_failed = L.other = 0;
}
static void jitstale_session_reset() {
    if (g_jitstale_limit.pending) jitstale_summary(true);   // the remainder is never lost
    g_jitstale_limit = {};
}
static void jitstale_log(const char* kind, const char* reason, const Method* m, int entry_pc, int exit_pc, int done, uint32_t expected, uint32_t got, const char* action, bool force) {
    ++g_jitstale_lines; auto& L = g_jitstale_limit; ++L.session;
    const std::string who = m ? VMS_CL(g_classes)[m->class_id].name + "." + m->name + m->desc : std::string("-");
    if (force || L.session <= JitStaleFullLines) {
        ++L.shown;
        char ids[64]; std::snprintf(ids, sizeof ids, "expected_id=%08x got_id=%08x", expected, got);
        log_line(std::string("JITSTALE kind=") + kind + " reason=" + reason + " method=" + who +
                 " entry_pc=" + std::to_string(entry_pc) + " exit_pc=" + (exit_pc < 0 ? std::string("-") : std::to_string(exit_pc)) + " done=" + std::to_string(done) + " " + ids +
                 " action=" + action + " jit_type=" + jit236::jit_type_name() + " n=" + std::to_string(g_jitstale_lines) + " s=" + std::to_string(L.session));
        return;
    }
    const bool region = std::strcmp(kind, "region") == 0;
    if (region && std::strcmp(reason, "id_mismatch") == 0) ++L.region_id;
    else if (region && std::strcmp(reason, "bad_exit") == 0) ++L.region_bad;
    else if (!region && std::strcmp(action, "interpret_reinstall_failed") == 0) ++L.leaf_failed;
    else if (!region) ++L.leaf_id;
    else ++L.other;
    L.last = who + "@" + std::to_string(entry_pc) + ":" + reason;
    ++L.suppressed;
    if (++L.pending >= JitStaleSummaryEvery) jitstale_summary(false);
}
// Runs a compiled region from fr.pc (operand stack must be empty). Returns ops executed (0 = nothing done).
static int jit_region_try(Frame& fr, int budget, bool* overlap_deferred = nullptr) {
    if(overlap_deferred)*overlap_deferred=false;
    auto& eng = VMS_NATIVE(g_native_jit); if (!eng.enabled || !eng.available || budget <= 0) return 0;
    if (fr.stack.size() > fr.method->max_stack) return 0;
    for (const Value& v : fr.stack) if (v.is_long || v.l != 0 || v.ref < 0) return 0;   // only plain (i,ref) stack values
    if (g_jit_region_epoch != eng.epoch()) jit_region_reset();
    Method* m = fr.method; if (m->native || fr.pc < 0 || size_t(fr.pc) >= m->code.size()) return 0;
    const size_t bucket = (reinterpret_cast<uintptr_t>(m) >> 4) ^ size_t(fr.pc);
    auto& slot = g_jitr_dispatch[bucket % g_jitr_dispatch.size()];
    const bool cached = slot.method == m && slot.pc == fr.pc && slot.entry &&
                        (slot.entry_offset == 0 ||
                         (slot.entry->state == 1 && !slot.entry->stale && slot.entry->exe.id == slot.entry_id &&
                          size_t(fr.pc) < slot.entry->depth.size() && slot.entry->depth[size_t(fr.pc)] == int(fr.stack.size())));
    const bool fast_hit = cached && slot.entry->state == 1 && !slot.entry->stale &&
                          !slot.entry->resource_wait && slot.entry->overlap_id == 0 &&
                          (slot.entry_offset != 0 || size_t(slot.entry->entry_depth) == fr.stack.size());
    if (!cached && m != g_jit_region_last_m) {
        g_jit_region_last = &g_jit_regions[m];
        g_jit_region_last_m = m;
    }
    auto& rm = *(cached ? slot.owner : g_jit_region_last);
    JitRegionEntry* entry = cached ? slot.entry : nullptr;
    uint32_t entry_offset = cached ? slot.entry_offset : 0;
    if (!fast_hit) {
        if (!rm.scanned) jit_region_scan(m, rm);
        if (rm.banned[size_t(fr.pc)] || rm.dead[size_t(fr.pc)]) { jitr_mark_skip(m, fr.pc); ++g_jit_region_stats.skip_marked; return 0; }
        eng.refresh_admission();
        const bool region_limit=g_jit_region_stats.resident>=JitRegionMax||g_jit_region_stats.bytes>=JitRegionMaxBytes;
        const bool budget_full = eng.admission_closed || region_limit;
        if (!cached) {
            // Multi-entry region reuse: if an already-compiled healthy region of this method covers fr.pc
            // at the exact same operand stack depth, jump straight to its compiled label instead of compiling a duplicate.
            auto own_it = rm.at.find(fr.pc);
            if (own_it != rm.at.end() && own_it->second.state == 1) {
                entry = &own_it->second;
                entry_offset = 0;
            } else {
                for (int epc : rm.compiled_entries) {
                    auto oit = rm.at.find(epc);
                    if (oit == rm.at.end()) continue;
                    auto& cand = oit->second;
                    if (cand.state != 1 || cand.stale || cand.fresh_page || !cand.exe.id || !cand.exe.executable()) continue;
                    if (cand.has_long && (size_t(fr.pc) >= cand.long_mask.size() || cand.long_mask[size_t(fr.pc)] != 0)) continue;
                    if (size_t(fr.pc) < cand.depth.size() && cand.depth[size_t(fr.pc)] == int(fr.stack.size()) &&
                        size_t(fr.pc) < cand.pc_offset.size() && cand.pc_offset[size_t(fr.pc)] != 0 &&
                        cand.pc_offset[size_t(fr.pc)] < cand.exe.size) {
                        entry = &cand;
                        entry_offset = cand.pc_offset[size_t(fr.pc)];
                        break;
                    }
                }
                if (!entry) {
                    if (own_it != rm.at.end()) entry = &own_it->second;
                    else if (!budget_full) entry = &rm.at[fr.pc];
                }
            }
            if (entry) slot = {m, fr.pc, &rm, entry, entry_offset, entry_offset ? entry->exe.id : 0u};
        }
        if (budget_full && (!entry || entry->state != 1)) {
            if(eng.resource_paused()&&!region_limit)jitr_mark_resource_skip(m,fr.pc);else jitr_mark_skip(m,fr.pc);
            ++g_jit_region_stats.full_skipped; return 0;
        }
    }
    auto& e = *entry;
    if(!fast_hit && entry_offset==0) {
        if(e.resource_wait&&!eng.admission_closed&&e.resource_generation!=eng.admission_generation()) {
            e.resource_wait=false;e.state=0;e.hits=JitRegionHot-1;
        }
        if (e.state == 2) { rm.dead[size_t(fr.pc)] = 1; jitr_mark_skip(m, fr.pc); return 0; }
        if (e.entry_depth < 0) e.entry_depth = int16_t(fr.stack.size());
        if (size_t(e.entry_depth) != fr.stack.size()) { e.state = 2; rm.dead[size_t(fr.pc)] = 1; jitr_mark_skip(m, fr.pc); return 0; }
        if (e.overlap_id) {
            const auto owner = rm.at.find(e.overlap_owner);
            if (jit236::code_pool_stats().used_bytes >= JitOverlapPressureBytes && jitr_overlap_new(e) && !rm.loop_headers[size_t(fr.pc)] && owner != rm.at.end() &&
                owner->second.exe.id == e.overlap_id && jitr_overlap_healthy(owner->second)) {
                ++g_jit_region_stats.overlap_hits;
                if(overlap_deferred)*overlap_deferred=true;
                return 0;
            }
            ++g_jit_region_stats.overlap_reopened;
            e.overlap_id = 0; e.overlap_owner = -1; e.hits = JitRegionHot-1;
        }
        if (e.state == 1 && e.stale && e.recompiles < 5 && !eng.admission_closed) {
            if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
            e.state = 0; e.stale = false; ++e.recompiles; e.hits = JitRegionHot - 1;
            e.runs = 0; e.run_ops = 0; e.zero_runs = 0; e.maj_pc = -1; e.maj_cnt = 0; e.inv_exits = 0;
            ++g_jit_region_t3.recompiles;
        }
    }
    if (e.state == 0) {
        if (++e.hits < JitRegionHot) return 0;
        if (e.short_skip && --e.short_skip) return 0;
        if (!r4::state.active && !rm.has_waits && !rm.loop_headers[size_t(fr.pc)] &&
            m->handlers.empty() && !jitr_method_has_pacing_meta(m) && jitr_overlap_new(e)) {
            const auto policy = jitr_prefix_policy(m, size_t(fr.pc));
            if (policy == JitrPrefix::FixedExit) {
                e.state = 2;
                rm.dead[size_t(fr.pc)] = 1;
                jitr_mark_skip(m, fr.pc);
                ++g_jit_region_stats.short_fixed;
                return 0;
            }
            if (policy == JitrPrefix::WaitForIC) {
                // Recheck real linkage every 128 visits. Never install merely
                // because a timeout elapsed. No skip bit: a later link is valid.
                if (e.hits == JitRegionHot) ++g_jit_region_stats.short_wait;
                else ++g_jit_region_stats.short_recheck;
                e.short_skip = 128;
                return 0;
            }
        }
        e.state = 2;
        const size_t old_bytes=e.exe.size;
        if ((!old_bytes && g_jit_region_stats.resident >= JitRegionMax) || g_jit_region_stats.bytes-old_bytes >= JitRegionMaxBytes) { ++g_jit_region_stats.rejected; return 0; }
        const auto& cp = VMS_CL(g_classes)[m->class_id].cp;
        const bool enable_long = !r4::state.active && jitr_init_layout() != nullptr;
        const bool allow_lcmp = enable_long && !rm.has_waits && m->name != "run" && m->name != "paint" && !jitr_method_has_pacing_meta(m);
        std::vector<jit236::Constant> consts(cp.size());
        std::vector<int64_t> long_consts(cp.size(), 0);
        std::vector<uint8_t> long_const_valid(cp.size(), 0);
        const auto& lit_cache = VMS_CL(g_literal_cache);
        const bool lit_ready = !r4::state.active && lit_cache.epoch == resver::g_epoch && lit_cache.roots > 0;
        for (size_t i = 0; i < cp.size(); ++i) {
            if (cp[i].tag == 3 || cp[i].tag == 4) consts[i] = {true, int32_t(cp[i].a), false};
            else if (enable_long && cp[i].tag == 5) { long_consts[i] = cp[i].l; long_const_valid[i] = 1; }
            else if (lit_ready && cp[i].tag == 8) {
                const size_t u = size_t(cp[i].a);
                if (u < cp.size() && cp[u].tag == 1) {
                    auto lit = lit_cache.refs.find(cp[u].utf);
                    if (lit != lit_cache.refs.end() && lit->second > 0 && size_t(lit->second) < VMS_HEAP(g_heap).size() &&
                        VMS_HEAP(g_heap)[size_t(lit->second)].cls >= 0)
                        consts[i] = {false, lit->second, true};
                }
            }
        }
        std::vector<int> fslot(m->code.size(), -1);
        std::vector<int> long_fslot(m->code.size(), -1);
        std::vector<int> pfslot(m->code.size(), -1);
        std::vector<jitr::StaticSite> statics(m->code.size());
        std::vector<jitr::StaticSite> long_statics(m->code.size());
        std::vector<jitr::StaticSite> putstatics(m->code.size());
        std::vector<jitr::IntScratchSite> iscratches(m->code.size());
        for (size_t pc = 0; pc < m->quick.size() && pc < m->code.size(); ++pc) { const auto& q = m->quick[pc];
            if (m->code[pc] == 178 && q.kind == 1 && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() && q.b >= 0 && pc + 2 < m->code.size()) {
                std::string fc, fn, fd;
                resolve_member(VMS_CL(g_classes)[m->class_id], (m->code[pc + 1] << 8) | m->code[pc + 2], fc, fn, fd);
                if (!fd.empty() && fd[0] != 'D') {
                    auto& sc = VMS_CL(g_classes)[size_t(q.a)];
                    void* sptr = (sc.init_state == 2 && size_t(q.b) < sc.statics.size()) ? static_cast<void*>(&sc.statics[size_t(q.b)]) : nullptr;
                    if (fd[0] == 'J') { if (enable_long && sptr) long_statics[pc] = {q.a, q.b, sptr}; }
                    else statics[pc] = {q.a, q.b, sptr};
                }
            }
            if (m->code[pc] == 179 && q.kind == 1 && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() && q.b >= 0 && pc + 2 < m->code.size()) {
                std::string fc, fn, fd;
                resolve_member(VMS_CL(g_classes)[m->class_id], (m->code[pc + 1] << 8) | m->code[pc + 2], fc, fn, fd);
                if (!fd.empty() && fd[0] != 'J' && fd[0] != 'D') {
                    auto& sc = VMS_CL(g_classes)[size_t(q.a)];
                    void* sptr = (sc.init_state == 2 && size_t(q.b) < sc.statics.size()) ? static_cast<void*>(&sc.statics[size_t(q.b)]) : nullptr;
                    putstatics[pc] = {q.a, q.b, sptr};
                }
            }
            if (m->code[pc] == 180 && q.kind == 1 && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() && q.b >= 0 && pc + 2 < m->code.size()) {
                std::string fc, fn, fd;
                resolve_member(VMS_CL(g_classes)[m->class_id], (m->code[pc + 1] << 8) | m->code[pc + 2], fc, fn, fd);
                if (!fd.empty() && fd[0] != 'D') {
                    if (fd[0] == 'J') { if (enable_long) long_fslot[pc] = q.b; }
                    else fslot[pc] = q.b;
                }
            }
            if (m->code[pc] == 181 && q.kind == 1 && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() && q.b >= 0 && pc + 2 < m->code.size() &&
                (!VMS_EXEC(g_exec_ctx).paint_schedule_owner || pc != 63)) {
                std::string fc, fn, fd;
                resolve_member(VMS_CL(g_classes)[m->class_id], (m->code[pc + 1] << 8) | m->code[pc + 2], fc, fn, fd);
                if (!fd.empty() && fd[0] != 'J' && fd[0] != 'D') pfslot[pc] = q.b;
            }
        }
        std::vector<jitr::IcSite> ics(m->code.size()); std::vector<int> casts(m->code.size(), -1);
        std::vector<int> anews(m->code.size(), -1);
        std::vector<int> newobjs(m->code.size(), -1);
        const bool allow_alloc_jit = !r4::state.active && !VMS_EXEC(g_execution_profile).enabled;
        int thread_cls_id = -1;
        if (allow_alloc_jit) {
            auto tit = VMS_CL(g_class_index).find("java/lang/Thread");
            if (tit != VMS_CL(g_class_index).end()) thread_cls_id = tit->second;
        }
        for (size_t pc = 0; pc < m->code.size(); ) { const int op = m->code[pc]; const int len = jvm_op_length(m->code, pc); if (len <= 0) break;
            if (op >= 182 && op <= 185 && pc + 2 < m->code.size()) { ics[pc] = jitr_ic_for(m, int(pc)); if (ics[pc].kind) ++g_jit_region_t3.ic_sites; }
            if (op == 187 && allow_alloc_jit && pc + 2 < m->code.size()) {
                const size_t index = (m->code[pc+1] << 8) | m->code[pc+2];
                if (index < cp.size() && cp[index].tag == 7) {
                    const size_t name = size_t(cp[index].a);
                    if (name < cp.size() && cp[name].tag == 1 && !cp[name].utf.empty() && cp[name].utf[0] != '[') {
                        auto cit = VMS_CL(g_class_index).find(cp[name].utf);
                        if (cit != VMS_CL(g_class_index).end() && cit->second >= 0 && size_t(cit->second) < VMS_CL(g_classes).size()) {
                            const Class& tc = VMS_CL(g_classes)[size_t(cit->second)];
                            const bool is_thr = (thread_cls_id >= 0 && (cit->second == thread_cls_id || class_assignable(cit->second, thread_cls_id)));
                            if (tc.init_state == 2 && !(tc.flags & (0x0200 | 0x0400)) && !is_thr) newobjs[pc] = cit->second;
                        }
                    }
                }
            }
            if (op == 189 && allow_alloc_jit && pc + 2 < m->code.size()) {
                const size_t index = (m->code[pc+1] << 8) | m->code[pc+2];
                if (index < cp.size() && cp[index].tag == 7) {
                    const size_t name = size_t(cp[index].a);
                    if (name < cp.size() && cp[name].tag == 1 && !cp[name].utf.empty()) {
                        const std::string& raw = cp[name].utf;
                        const std::string desc = raw[0] == '[' ? "[" + raw : "[L" + raw + ";";
                        int found_idx = -1;
                        for (size_t di = 0; di < g_jitr_anew_descs.size(); ++di) {
                            if (g_jitr_anew_descs[di] == desc) { found_idx = int(di); break; }
                        }
                        if (found_idx < 0 && g_jitr_anew_descs.size() < 256) {
                            found_idx = int(g_jitr_anew_descs.size());
                            g_jitr_anew_descs.push_back(desc);
                        }
                        anews[pc] = found_idx;
                    }
                }
            }
            if ((op == 192 || op == 193) && pc + 2 < m->code.size()) {
                const size_t index = (m->code[pc+1] << 8) | m->code[pc+2];
                if (index < cp.size() && cp[index].tag == 7) {
                    const size_t name = size_t(cp[index].a);
                    if (name < cp.size() && cp[name].tag == 1 && !cp[name].utf.empty() && cp[name].utf[0] != '[')
                        casts[pc] = int(name);
                }
            }
#if J2ME_OPT_FAST_DISPATCH && !defined(J2ME_P61_PROF)
            if (op == 188 && !r4::state.active && pc + 2 < m->code.size() && m->code[pc + 1] == 10 && m->code[pc + 2] == 89 && m->handlers.empty()) {
                auto& sites = m->int_scratch_sites;
                auto sit = std::find_if(sites.begin(), sites.end(), [&](const auto& p) { return p.site == int(pc); });
                if (sit == sites.end() && sites.size() < 8) {
                    private_int_scratch::Plan p; p.site = int(pc);
                    private_int_scratch::prove(m->code, int(pc), m->max_locals, p);
                    sites.push_back(p); sit = sites.end() - 1;
                }
                if (sit != sites.end() && sit->size > 0 && sit->local >= 0 && 1 + sit->extra_ops() <= 255) {
                    iscratches[pc] = {int32_t(sit - sites.begin()), sit->local, sit->size, sit->store_pc, sit->end, jitr::OpCost(1 + sit->extra_ops())};
                }
            }
#endif
            pc += size_t(len); }
        jitr::Spec s; s.code = m->code.data(); s.size = m->code.size(); s.entry = fr.pc; s.max_locals = m->max_locals; s.max_stack = m->max_stack; s.constants = &consts; s.field_slot = &fslot;
        s.entry_depth = unsigned(e.entry_depth); s.ic = &ics; s.cast_site = &casts; s.int_array_stores = true; s.static_site = &statics;
        s.putfield_slot = &pfslot; s.int_scratch = &iscratches; s.putstatic_site = &putstatics; s.object_array_stores = true;
        s.anewarray_site = allow_alloc_jit ? &anews : nullptr; s.newarray_enable = allow_alloc_jit;
        s.newobj_site = allow_alloc_jit ? &newobjs : nullptr;
        s.long_ops = enable_long; s.allow_lcmp = allow_lcmp;
        s.long_constants = &long_consts; s.long_const_valid = &long_const_valid;
        s.long_field_slot = &long_fslot; s.long_static_site = &long_statics;
        jitr::Region r;
        bool ok = jitr::build(s, r);
        if (ok) for (const auto& n : r.ins) if (n.kind == jitr::K_OP && rm.banned[size_t(n.pc)]) { ok = false; ++g_jit_region_stats.banned_wait; break; }
        if (ok && jitr_overlap_defer(rm, fr.pc, e, r)) {
            ++g_jit_region_stats.overlap_deferred; e.state = 0;
            if(overlap_deferred)*overlap_deferred=true;
            return 0;
        }
        std::vector<uint32_t> pc_offsets;
        if (ok) {
            const auto h=jitr_vm_helpers();
            std::vector<std::pair<int,int>> added_casts;
            for (auto& op : r.ins) if (op.kind == jitr::K_OP && (op.op == 192 || op.op == 193)) {
                auto site = rm.cast_sites.find(op.pc);
                if (site != rm.cast_sites.end()) {
                    op.index = site->second;
                    if (size_t(op.index) < g_jitr_casts.size()) {
                        op.aux = g_jitr_casts[size_t(op.index)].ok_cls;
                        op.value = g_jitr_casts[size_t(op.index)].no_cls;
                    }
                } else {
                    const int name = op.index;
                    op.index = int(g_jitr_casts.size() + added_casts.size());
                    op.aux = -1; op.value = -1;
                    added_casts.emplace_back(op.pc, name);
                }
            }
            const uint32_t code_id = jit236::next_install_id();
            g_jitr_rt.resver_clock = &resver::g_clock;
            g_jitr_rt.resver_array_content = &resver::g_stats.array_content;
            auto bytes = jitr::emit_host(r, h, code_id, &pc_offsets);
            const size_t pages=(bytes.size()+4095)&~size_t(4095);
            if(bytes.empty() || pages>JitRegionMaxBytes-(g_jit_region_stats.bytes-old_bytes)) {++g_jit_region_stats.rejected;return 0;}
            ok=e.exe.install(bytes,code_id,e.fresh_page?jit236::InstallMode::Fresh:jit236::InstallMode::Normal);
            if(ok) {
                e.fresh_page=false;
                for(const auto& site:added_casts) {
                    rm.cast_sites.emplace(site.first,int(g_jitr_casts.size()));
                    g_jitr_casts.push_back({cp[size_t(site.second)].utf,-1,-1});
                }
                g_jit_region_t3.cast_sites+=added_casts.size();
            }
            g_jit_region_stats.bytes-=old_bytes;
            if(old_bytes)--g_jit_region_stats.resident;
            if(!ok){eng.installation_failed(bytes.size(),e.fresh_page?jit236::InstallMode::Fresh:jit236::InstallMode::Normal);
                jit_install_failure_log(m,fr.pc,"region");
                if(eng.resource_paused()) {e.resource_wait=true;e.resource_generation=eng.admission_generation();e.state=0;jitr_mark_resource_skip(m,fr.pc);}
            }
        }
        if (!ok) { ++g_jit_region_stats.rejected; return 0; }
        e.writes = !jitr::region_pure(r);
        e.needs_monitors = false;
        e.has_ic = false;
        e.has_return_exit = false;
        e.has_long = r.has_long;
        e.has_lcmp = r.has_lcmp;
        e.long_mask = std::move(r.long_mask);
        e.zero_runs = 0;
        for (const auto& op : r.ins) {
            if (op.kind == jitr::K_OP) {
                if (op.op >= jitr::OP_IC) e.has_ic = true;
                if (op.op == jitr::OP_IC + jitr::IC_VECTOR_READ || op.op == jitr::OP_IC + jitr::IC_VECTOR_WRAP)
                    e.needs_monitors = true;
            } else if (op.kind == jitr::K_EXIT) {
                if (op.op == 172 || op.op == 174 || op.op == 176 || op.op == 177) e.has_return_exit = true;
            }
        }
        e.install_layout(r); e.overlap_bailed = false;
        e.overlap_runs = 0; e.overlap_ops = 0; e.overlap_progress_id = 0;
        e.pc_offset = std::move(pc_offsets);
        e.stored = std::move(r.stored);
        e.ic_kind.assign(m->code.size(), 0);
        e.ic_cls.assign(m->code.size(), -1);
        for (size_t q = 0; q < ics.size(); ++q) { e.ic_kind[q] = ics[q].kind; e.ic_cls[q] = ics[q].cls; }
        e.locals = r.locals; e.state = 1;
        if (fr.pc == 0 && jitr_method_jit_eligible(m, rm, e)) {
            m->method_jit_entry = &e;
            m->method_jit_epoch = g_jit_region_epoch;
        } else if (m->method_jit_entry == &e) {
            m->method_jit_entry = nullptr;
        }
        if (std::find(rm.compiled_entries.begin(), rm.compiled_entries.end(), fr.pc) == rm.compiled_entries.end())
            rm.compiled_entries.push_back(fr.pc);
        ++g_jit_region_stats.compiled; ++g_jit_region_stats.resident; g_jit_region_stats.bytes += e.exe.size;
    }
    if (e.has_lcmp && jitr_lcmp_runtime_blocked(m)) return 0;
    // Skip copying locals/stack and entering JIT when remaining budget cannot execute even the entry op/IC.
    const unsigned min_cost = jitr_overlap_cost(e, fr.pc);
    if (min_cost && unsigned(budget) < min_cost) return 0;
    if (fr.locals.size() < e.locals) { if (!entry_offset) e.overlap_bailed = true; return 0; }
    for (uint8_t k : e.out_list) if (fr.locals[k].is_long || fr.locals[k].l != 0) { if (!entry_offset) e.overlap_bailed = true; return 0; }
    heap_raw_ensure();
    if (e.needs_monitors) monitors_fast_sync();
    static thread_local std::vector<int32_t> slots; const size_t need = 2 + 2 * (size_t(e.locals) + m->max_stack + 1); if (slots.size() < need) slots.resize(need);
    int32_t* const sp_slots = slots.data();
    const Value* const loc_ptr = fr.locals.data();
    for (uint8_t k : e.in_list) { sp_slots[2 + 2 * unsigned(k)] = loc_ptr[k].i; sp_slots[3 + 2 * unsigned(k)] = loc_ptr[k].ref; }
    const size_t entry_sd = fr.stack.size();
    const Value* const st_in = fr.stack.data();
    int32_t* const st_slots = sp_slots + 2 + 2 * e.locals;
    for (size_t d = 0; d < entry_sd; ++d) { st_slots[2 * d] = st_in[d].i; st_slots[2 * d + 1] = st_in[d].ref; }
    g_jitr_slots = sp_slots; g_jitr_locals = e.locals; g_jitr_frame = &fr; g_jitr_method = m;
    if (!e.exe.executable()) { g_jitr_slots = nullptr; g_jitr_frame = nullptr; g_jitr_method = nullptr; return 0; }
    g_jitr_rt.heap_data = reinterpret_cast<const void* const*>(g_heap_raw.data());
    g_jitr_rt.heap_size = g_heap_raw.size();
    g_jitr_rt.entry_target = entry_offset ? (reinterpret_cast<const uint8_t*>(e.exe.fn) + entry_offset) : nullptr;
    g_jitr_rt.current_ctx = &current_context();
    g_jitr_rt.cast_sites_base = g_jitr_casts.data();
    g_jitr_rt.cast_sites_len = uint32_t(g_jitr_casts.size());
    g_jitr_rt.counter_gate_active = g_counter_gate_owner ? 1u : 0u;
    sp_slots[1] = int32_t(e.exe.id);
    uint64_t rc;
    {jit236::CodeCall active; rc = reinterpret_cast<jitr::Fn>(e.exe.fn)(sp_slots, uint32_t(budget));}
    g_jitr_rt.entry_target = nullptr;
    g_jitr_slots = nullptr; g_jitr_frame = nullptr; g_jitr_method = nullptr;
    jitr_check_fatal();
    if (!g_pending_read_leaf_compiles.empty()) jitr_drain_pending_read_leaves();
    if (g_jitr_deopt_pending) {
        g_jitr_deopt_pending = false;
        const uint32_t deopt_ops = g_jitr_deopt_ops;
        const unsigned bd = g_jitr_deopt_caller_base_depth;
        const int next_pc = g_jitr_deopt_caller_next_pc;
        std::vector<JitrDeoptFrame> pending_frames;
        pending_frames.swap(g_jitr_deopt_frames);
        g_jitr_deopt_ops = 0;
        g_jitr_deopt_caller_base_depth = 0;
        g_jitr_deopt_caller_next_pc = 0;
        const int exit_pc = int(uint32_t(rc));
        const int done = int(rc >> 32);
        Value* const loc_out = fr.locals.data();
        for (uint8_t k : e.out_list) {
            Value v; v.i = sp_slots[2 + 2 * unsigned(k)]; v.ref = sp_slots[3 + 2 * unsigned(k)];
            loc_out[k] = v;
        }
        if (entry_sd > 0) ++g_jit_region_t3.stack_entries;
        fr.stack.resize(size_t(bd));
        Value* const st_out = fr.stack.data();
        const uint64_t lmask = (e.has_long && exit_pc >= 0 && size_t(exit_pc) < e.long_mask.size()) ? e.long_mask[size_t(exit_pc)] : 0ull;
        for (unsigned d = 0; d < bd; ++d) {
            if (lmask & (1ull << d)) {
                int64_t lv = 0; std::memcpy(&lv, st_slots + 2 * d, 8);
                st_out[d] = Value::of_l(lv);
            } else {
                Value v; v.i = st_slots[2 * d]; v.ref = st_slots[2 * d + 1];
                st_out[d] = v;
            }
        }
        fr.op_pc = exit_pc;
        fr.pc = next_pc;
        if (auto* active_st = VMS_EXEC(g_active_stack)) {
            for (auto it = pending_frames.rbegin(); it != pending_frames.rend(); ++it) {
                const auto& df = *it;
                active_st->emplace_back();
                Frame& nf = active_st->back();
                nf.method = df.method;
                nf.pc = df.pc;
                nf.op_pc = df.op_pc;
                nf.entry_checked = true;
#if J2ME_OPT_FRAME_POOL
                VMS_HEAP(g_frame_buffer_pool).acquire(nf.locals, df.locals.size());
                VMS_HEAP(g_frame_buffer_pool).acquire(nf.stack, std::max<size_t>(df.stack.size(), df.method->max_stack > 0 ? size_t(df.method->max_stack) : 8u));
#else
                if (df.method->max_stack > int(Frame::ValueVec::inline_capacity()))
                    nf.stack.reserve(size_t(df.method->max_stack));
#endif
                nf.locals.assign(df.locals.begin(), df.locals.end());
                nf.stack.assign(df.stack.begin(), df.stack.end());
            }
        }
        const int total_ops = std::max(1, (done > 0 ? done : 0) + int(deopt_ops));
        g_jitr_last_exit.m = m; g_jitr_last_exit.exit_pc = exit_pc; g_jitr_last_exit.exit_depth = int(bd);
        g_jitr_last_exit.entry_depth = int(entry_sd); g_jitr_last_exit.done = total_ops;
        ++g_jit_region_stats.entries;
        g_jit_region_stats.ops += uint64_t(total_ops);
        eng.stats.ops += uint64_t(total_ops);
        return total_ops;
    }
    auto remove_compiled = [&]() {
        if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
        e.pc_offset.clear();
        for (auto it = rm.compiled_entries.begin(); it != rm.compiled_entries.end(); ) {
            auto ait = rm.at.find(*it);
            if (ait == rm.at.end() || &ait->second == &e) it = rm.compiled_entries.erase(it);
            else ++it;
        }
        g_jitr_dispatch.fill({});
    };
    auto stale_recompile = [&](const char* reason, int xpc, int xdone, uint32_t got) {
        ++e.stale_events; if (std::strcmp(reason, "id_mismatch") == 0) ++g_jit_region_stats.stale_id; else ++g_jit_region_stats.stale_exit;
        jitstale_log("region", reason, m, fr.pc, xpc, xdone, e.exe.id, got, "interpret_and_recompile_fresh_page");
        g_jit_region_stats.bytes -= e.exe.size; --g_jit_region_stats.resident; e.exe.close(); remove_compiled();
        e.state = 0; e.hits = JitRegionHot - 1; e.fresh_page = true; e.runs = 0; e.run_ops = 0; e.zero_runs = 0; e.maj_pc = -1; e.maj_cnt = 0; e.inv_exits = 0;
        ++g_jit_region_stats.stale_recompiles;
        return 0; };
    if (jitr::stale_result(rc)) return stale_recompile("id_mismatch", -1, 0, uint32_t(rc));
    const int exit_pc = int(uint32_t(rc)), done = int(rc >> 32);
    if (exit_pc < 0 || size_t(exit_pc) >= e.depth.size() || done < 0 || done > budget || (done > 0 && e.depth[size_t(exit_pc)] < 0)) {
        if (jitr::bad_exit_must_fail(!e.writes, done)) {
            ++g_jit_region_stats.stale_fatal;
            jitstale_log("region", "bad_exit", m, fr.pc, exit_pc, done, e.exe.id, e.exe.id, "fail_vm_side_effects", true);
            die("jit region bad_exit after side effects in " + VMS_CL(g_classes)[m->class_id].name + "." + m->name + m->desc +
                " entry_pc=" + std::to_string(fr.pc) + " exit_pc=" + std::to_string(exit_pc) + " done=" + std::to_string(done));
        }
        return stale_recompile("bad_exit", exit_pc, done, e.exe.id);
    }
    unsigned exit_cost = jitr_overlap_cost(e, exit_pc);
    if(exit_cost&&size_t(exit_pc)<e.ic_kind.size()&&e.ic_kind[exit_pc]==jitr::IC_STATIC_ABS&&e.depth[exit_pc]>0){
        const size_t operand=2+2*(e.locals+unsigned(e.depth[exit_pc]-1));
        if(sp_slots[operand+1]==0&&sp_slots[operand]<0)exit_cost=jitr::AbsNegativeCost;
    }
    if (!entry_offset) {
        if ((!done && !exit_cost) || (exit_cost && unsigned(budget-done) >= exit_cost)) e.overlap_bailed = true;
        ++e.overlap_runs; e.overlap_ops += uint64_t(done); e.overlap_progress_id = e.exe.id;
    }
#if defined(J2ME_JITR_EXITS)
    jitr_exit_hook(m, exit_pc, done, budget, sp_slots, e.locals, e.depth, e.ic_kind);
#endif
    ++g_jit_region_stats.entries;
    if (!entry_offset) {
        ++e.runs; e.run_ops += uint64_t(done > 0 ? done : 0);
        if (done <= 0) ++e.zero_runs;
        if (e.runs <= 256) {
            if (exit_pc == e.maj_pc) ++e.maj_cnt; else if (e.maj_cnt == 0) { e.maj_pc = exit_pc; e.maj_cnt = 1; } else --e.maj_cnt;
            if (size_t(exit_pc) < m->code.size() && size_t(exit_pc) < e.ic_kind.size() && !e.ic_kind[size_t(exit_pc)]) {
                const int xo = m->code[size_t(exit_pc)]; if (xo >= 182 && xo <= 185) ++e.inv_exits; } }
        if (e.runs == 256) {
            if (e.zero_runs >= 128u) {
                if (!e.stale && e.recompiles < 5 && !eng.admission_closed &&
                    e.maj_pc >= 0 && size_t(e.maj_pc) < e.ic_kind.size() && e.ic_kind[size_t(e.maj_pc)] != 0 &&
                    size_t(e.maj_pc) < e.ic_cls.size() && e.ic_cls[size_t(e.maj_pc)] >= 0 &&
                    (e.ic_cls[size_t(e.maj_pc)] >> 16) == 0 && jitr_poly_has_pair(m, e.maj_pc)) {
                    e.stale = true;
                    if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
                    e.runs = 0; e.run_ops = 0; e.zero_runs = 0; e.maj_pc = -1; e.maj_cnt = 0; e.inv_exits = 0;
                } else {
                    e.state = 2; rm.dead[size_t(fr.pc)] = 1; jitr_mark_skip(m, fr.pc); ++g_jit_region_stats.retired_short;
                }
            } else if (e.run_ops < 2u * 256u || (!e.has_ic && !e.has_return_exit && e.run_ops < 4u * 256u)) {
                e.state = 2; rm.dead[size_t(fr.pc)] = 1; jitr_mark_skip(m, fr.pc); ++g_jit_region_stats.retired_short;
            } else if (!e.stale && e.inv_exits >= 192u && e.maj_pc >= 0 && size_t(e.maj_pc) < m->code.size() &&
                       m->code[size_t(e.maj_pc)] >= 182 && m->code[size_t(e.maj_pc)] <= 185 &&
                       e.run_ops < uint64_t(JitRegionInvokeRetireOps) * 256u) {
                if (e.recompiles < 5 && !eng.admission_closed && jitr_ic_for(m, e.maj_pc).kind != jitr::IC_NONE) {
                    e.stale = true;
                    if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
                    e.runs = 0; e.run_ops = 0; e.zero_runs = 0; e.maj_pc = -1; e.maj_cnt = 0; e.inv_exits = 0;
                } else {
                    e.state = 2; rm.dead[size_t(fr.pc)] = 1; jitr_mark_skip(m, fr.pc); ++g_jit_region_stats.retired_invoke;
                }
            } }
        if (e.state == 2 && e.exe.size) { g_jit_region_stats.bytes -= e.exe.size; --g_jit_region_stats.resident; e.exe.close(); remove_compiled(); }
    }
    if (done <= 0) {
        if (!e.stale && e.recompiles < 5 && size_t(exit_pc) < e.ic_kind.size() && e.ic_kind[size_t(exit_pc)] != 0) {
            if (size_t(exit_pc) < e.ic_cls.size() && e.ic_cls[size_t(exit_pc)] >= 0 &&
                (e.ic_cls[size_t(exit_pc)] >> 16) == 0 && jitr_poly_has_pair(m, exit_pc)) {
                e.stale = true;
                if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
            } else if (e.ic_kind[size_t(exit_pc)] == jitr::IC_EARLY_VOID_LEAF &&
                       jitr_ic_for(m, exit_pc).kind != jitr::IC_EARLY_VOID_LEAF) {
                e.stale = true;
                if (m->method_jit_entry == &e) m->method_jit_entry = nullptr;
            }
        }
        ++g_jit_region_stats.zero;
        return 0;
    }
    Value* const loc_out = fr.locals.data();
    for (uint8_t k : e.out_list) { Value v; v.i = sp_slots[2 + 2 * unsigned(k)]; v.ref = sp_slots[3 + 2 * unsigned(k)]; loc_out[k] = v; }
    if (entry_sd > 0) ++g_jit_region_t3.stack_entries;
    const int depth = e.depth[size_t(exit_pc)];
    fr.stack.resize(size_t(depth));
    Value* const st_out = fr.stack.data();
    const uint64_t exit_lmask = (e.has_long && size_t(exit_pc) < e.long_mask.size()) ? e.long_mask[size_t(exit_pc)] : 0ull;
    for (int d = 0; d < depth; ++d) {
        if (exit_lmask & (1ull << d)) {
            int64_t lv = 0; std::memcpy(&lv, st_slots + 2 * d, 8);
            st_out[d] = Value::of_l(lv);
        } else {
            Value v; v.i = st_slots[2 * d]; v.ref = st_slots[2 * d + 1]; st_out[d] = v;
        }
    }
    fr.op_pc = sp_slots[0]; fr.pc = exit_pc;
    g_jitr_last_exit.m = m; g_jitr_last_exit.exit_pc = exit_pc; g_jitr_last_exit.exit_depth = depth; g_jitr_last_exit.entry_depth = int(entry_sd); g_jitr_last_exit.done = done;
    if (!e.stale && e.recompiles < 5 && size_t(exit_pc) < e.ic_kind.size()) {
        if (e.ic_kind[size_t(exit_pc)] != 0) {
            if (size_t(exit_pc) < e.ic_cls.size() && e.ic_cls[size_t(exit_pc)] >= 0 &&
                (e.ic_cls[size_t(exit_pc)] >> 16) == 0 && jitr_poly_has_pair(m, exit_pc)) {
                e.stale = true;
            } else if (e.ic_kind[size_t(exit_pc)] == jitr::IC_EARLY_VOID_LEAF &&
                       jitr_ic_for(m, exit_pc).kind != jitr::IC_EARLY_VOID_LEAF) {
                e.stale = true;
            }
        } else {
            const int xo = m->code[size_t(exit_pc)];
            if (xo >= 182 && xo <= 185 && jitr_ic_for(m, exit_pc).kind != jitr::IC_NONE) e.stale = true;
            else if ((xo == 18 || xo == 19) && !jitr_overlap_cost(e, exit_pc) && !r4::state.active &&
                     VMS_CL(g_literal_cache).epoch == resver::g_epoch && VMS_CL(g_literal_cache).roots > 0 &&
                     size_t(exit_pc + (xo == 18 ? 1 : 2)) < m->code.size()) {
                const auto& cp = VMS_CL(g_classes)[size_t(m->class_id)].cp;
                const size_t x = xo == 18 ? m->code[size_t(exit_pc + 1)] : size_t((m->code[size_t(exit_pc + 1)] << 8) | m->code[size_t(exit_pc + 2)]);
                if (x < cp.size() && cp[x].tag == 8 && size_t(cp[x].a) < cp.size() && cp[size_t(cp[x].a)].tag == 1 &&
                    VMS_CL(g_literal_cache).refs.count(cp[size_t(cp[x].a)].utf))
                    e.stale = true;
            }
            else if (xo == 187 && !jitr_overlap_cost(e, exit_pc) && !r4::state.active && !VMS_EXEC(g_execution_profile).enabled &&
                     exit_pc + 2 < int(m->code.size())) {
                const auto& cp = VMS_CL(g_classes)[size_t(m->class_id)].cp;
                const size_t x = size_t((m->code[size_t(exit_pc + 1)] << 8) | m->code[size_t(exit_pc + 2)]);
                if (x < cp.size() && cp[x].tag == 7 && size_t(cp[x].a) < cp.size() && cp[size_t(cp[x].a)].tag == 1) {
                    auto cit = VMS_CL(g_class_index).find(cp[size_t(cp[x].a)].utf);
                    if (cit != VMS_CL(g_class_index).end() && cit->second >= 0 && size_t(cit->second) < VMS_CL(g_classes).size() &&
                        VMS_CL(g_classes)[size_t(cit->second)].init_state == 2)
                        e.stale = true;
                }
            }
            else if ((xo == 178 || xo == 179 || xo == 180 || xo == 181) && !jitr_overlap_cost(e, exit_pc) &&
                     size_t(exit_pc) < m->quick.size() && m->quick[size_t(exit_pc)].kind == 1 &&
                     exit_pc + 2 < int(m->code.size())) {
                std::string fc, fn, fd;
                resolve_member(VMS_CL(g_classes)[m->class_id], (m->code[size_t(exit_pc) + 1] << 8) | m->code[size_t(exit_pc) + 2], fc, fn, fd);
                if (xo == 178 || xo == 180) {
                    if (!fd.empty() && fd[0] != 'D' && (fd[0] != 'J' || (!r4::state.active && jitr_init_layout() != nullptr)))
                        e.stale = true;
                } else if (xo == 179 || (!VMS_EXEC(g_exec_ctx).paint_schedule_owner || exit_pc != 63)) {
                    if (!fd.empty() && fd[0] != 'J' && fd[0] != 'D') e.stale = true;
                }
            }
        }
        if (e.stale && m->method_jit_entry == &e) m->method_jit_entry = nullptr;
    }
    if (depth > 0 && (m->code[size_t(exit_pc)] == 192 || m->code[size_t(exit_pc)] == 193)) {
        const auto site = rm.cast_sites.find(exit_pc);
        if (site != rm.cast_sites.end()) jitr_learn_cast(site->second, st_slots[2 * (depth - 1) + 1]);
    }
    g_jit_region_stats.ops += uint64_t(done); eng.stats.ops += uint64_t(done);
    return done;
}

// ---------------- P6.5: region JIT startup self-test (real compile + execute, known results) ----------------
// Returns true when the region backend compiled and executed two known programs with exact results:
//  (1) counted loop sum 0..n-1 (back-edge, iinc, iadd, if_icmpge) and a budget-limited run of the same code;
//  (2) aconst_null; getfield -> must bail at the getfield pc without executing it (exception stays in interpreter).
static int g_jit_region_selftest_fault = 0;   // desktop fault injection only (J2ME_JIT_FAULT=region)
static bool jit_region_self_test(std::string& why) {
    if (g_jit_region_selftest_fault) { why = "fault_injected_region"; return false; }
    const std::vector<uint8_t> code = {3, 60, 3, 61, 28, 26, 162, 0, 13, 27, 28, 96, 60, 132, 2, 1, 167, 0xff, 0xf4, 27, 172};
    std::vector<jit236::Constant> consts; std::vector<int> fslot(code.size(), -1);
    jitr::Spec s; s.code = code.data(); s.size = code.size(); s.entry = 0; s.max_locals = 3; s.max_stack = 2; s.constants = &consts; s.field_slot = &fslot;
    jitr::Region r; if (!jitr::build(s, r)) { why = "region_build_failed"; return false; }
    const jitr::Helpers h{jitr_h_getfield, jitr_h_aload, jitr_h_alen, jitr_h_icget, jitr_h_icchk, jitr_h_cast, jitr_h_inst, jitr_h_icgfx, nullptr, nullptr, nullptr, nullptr, nullptr, jitr_h_icreadleaf};
    // 0.2.113: self-test code is guarded and lives in a dedicated block whose pages never hold game code.
    const uint32_t id1 = jit236::next_install_id();
    auto bytes = jitr::emit_host(r, h, id1); if (bytes.empty()) { why = "region_emit_failed"; return false; }
    jit236::Executable exe; if (!exe.install(bytes, id1, jit236::InstallMode::Dedicated)) { why = std::string("region_install_failed:") + jit236::Executable::last_error(); return false; }
    auto run = [&](int32_t n, uint32_t budget, std::vector<int32_t>& slots, uint32_t id) { slots.assign(2 + 2 * (3 + 2 + 1), 0); slots[1] = int32_t(id); slots[2] = n; return reinterpret_cast<jitr::Fn>(exe.fn)(slots.data(), budget); };
    std::vector<int32_t> sl;
    uint64_t rc = run(10, 1000, sl, id1);
    if (uint32_t(rc) != 20 || sl[2 + 2 * 1] != 45 || sl[2 + 2 * 2] != 10 || sl[2 + 2 * 3] != 45) { why = "region_loop_result_mismatch"; return false; }
    rc = run(10, 5, sl, id1);
    if (uint32_t(rc >> 32) != 5) { why = "region_budget_mismatch"; return false; }
    {   // 0.2.113: the guard must bail with the stale mark and the code's own id, before touching any slot
        rc = run(10, 1000, sl, id1 ^ 0x5a5a5a5au); bool untouched = sl[0] == 0 && sl[2] == 10;
        for (size_t k = 3; k < sl.size(); ++k) if (k != 1 && sl[k] != 0) untouched = false;
        if (!jitr::stale_result(rc) || uint32_t(rc) != id1 || !untouched) { why = "region_guard_mismatch"; return false; } }
    const std::vector<uint8_t> code2 = {1, 180, 0, 1, 172}; std::vector<int> fs2(code2.size(), -1); fs2[1] = 0;
    jitr::Spec s2; s2.code = code2.data(); s2.size = code2.size(); s2.entry = 0; s2.max_locals = 1; s2.max_stack = 1; s2.constants = &consts; s2.field_slot = &fs2;
    jitr::Region r2; if (!jitr::build(s2, r2)) { why = "region_build2_failed"; return false; }
    const uint32_t id2 = jit236::next_install_id();
    auto b2 = jitr::emit_host(r2, h, id2); jit236::Executable e2; if (b2.empty() || !e2.install(b2, id2, jit236::InstallMode::Dedicated)) { why = std::string("region_install2_failed:") + jit236::Executable::last_error(); return false; }
    heap_raw_ensure();
    std::vector<int32_t> s3(2 + 2 * 3, 0); s3[1] = int32_t(id2); rc = reinterpret_cast<jitr::Fn>(e2.fn)(s3.data(), 100);
    if (uint32_t(rc) != 1 || uint32_t(rc >> 32) != 1) { why = "region_null_bail_mismatch"; return false; }
    why = "ok"; return true;
}
