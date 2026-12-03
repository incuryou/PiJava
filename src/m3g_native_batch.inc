#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Whole-method native batchers for trusted bundled JSR-184 (M3G) classes.
// Invoked only when the declaring class is SHA-256 verified (trusted_m3g_gpu),
// initialized, and reference-fallback mode is off. Preserves exact binary32
// arithmetic (no FMA contraction), exact field mutations, monitor safety, and
// zero-partial-write rollback on any unsupported edge case.

namespace m3g_native_batch {
using m3g_gpu_bridge::trusted_class;

// O(1) cached trusted-class exact check & field accessors (using Class::m3g_field_slots31).
static inline bool exact(int ref, const char* name) {
    if (ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return false;
    const Obj& o = VMS_HEAP(g_heap)[ref];
    if (o.is_array || o.cls < 0 || size_t(o.cls) >= VMS_CL(g_classes).size()) return false;
    const Class& c = VMS_CL(g_classes)[o.cls];
    return c.trusted_m3g_gpu && c.name == name;
}
static inline Value* field(int ref, const char* name, const char* desc) {
    if (ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return nullptr;
    const Obj& o = VMS_HEAP(g_heap)[ref];
    if (o.is_array || o.cls < 0 || size_t(o.cls) >= VMS_CL(g_classes).size()) return nullptr;
    if (!VMS_CL(g_classes)[o.cls].trusted_m3g_gpu) return nullptr;
    return m3g_field(ref, name, desc);
}
static inline bool integer(int ref, const char* n, const char* d, int& out) {
    Value* f = field(ref, n, d);
    if (!f) return false;
    out = f->i;
    return true;
}
static inline bool real(int ref, const char* n, float& out) {
    int bits = 0;
    if (!integer(ref, n, "F", bits)) return false;
    out = bits_f(bits);
    return std::isfinite(out);
}
static inline int reference(int ref, const char* n, const char* d) {
    Value* f = field(ref, n, d);
    return f ? f->ref : 0;
}
using m3g_gpu_bridge::monitor_available;
using m3g_gpu_bridge::post_translate;
using m3g_gpu_bridge::post_scale;
using m3g_mesh242::add;
using m3g_mesh242::sub;
using m3g_mesh242::mul;
using m3g_mesh242::divf;
using m3g_mesh242::dot;
using m3g_mesh242::invsqrt;
using m3g_mesh242::reciprocal;
using m3g_mesh242::imin;
using m3g_mesh242::imax;
using m3g_mesh242::identity_core;
using m3g_mesh242::multiply_core;
using m3g_mesh242::inverse_core;
using m3g_mesh242::composite_core;
using m3g_mesh242::standard_transformable;
using m3g_mesh242::xform_matrix_ref;

enum HookKind : uint8_t {
    HookUnchecked = 0,
    HookNone = 1,
    HookApplySkinning = 2,
    HookAnimate = 3,
    HookRenderSubmesh = 4,
    HookFromVertAndTris = 5,
    HookTriTransform = 6,
    HookFlushOnly = 7,
};

struct Stats {
    uint64_t skin_ok = 0, skin_decline = 0, skin_us = 0;
    uint64_t anim_ok = 0, anim_decline = 0, anim_nodes = 0, anim_tracks = 0, anim_us = 0;
    uint64_t submesh_ok = 0, submesh_decline = 0, submesh_tris = 0, submesh_rows = 0, submesh_us = 0;
    uint64_t async_batches = 0, async_tris = 0, flush_us = 0;
};
static Stats stats;
static bool enabled = true;
static bool async_enabled = true;


// Epoch-cached direct slot & class-id table: zero string compares or FNV hashing on hot paths.
struct BatchSlots {
    uint32_t epoch = 0;
    int cid_M3GVector = -1, cid_Vector = -1, cid_Transform = -1;
    int cid_AnimTrack = -1, cid_AnimCtrl = -1, cid_KfSeq = -1;
    int cid_SkinnedMesh = -1, cid_BoneData = -1, cid_VertexBuffer = -1;
    int cid_Graphics3D = -1, cid_Camera = -1, cid_Appearance = -1;
    int cid_TriStrip = -1, cid_CompMode = -1, cid_PolyMode = -1;
    int cid_Material = -1, cid_Fog = -1, cid_Texture2D = -1, cid_Image2D = -1, cid_Light = -1;

    // M3GVector / Vector
    int m3gvec_elements = -1;
    int vec_count = -1, vec_data = -1;
    // Object3D
    int obj_refs = -1, obj_tracks = -1;
    // AnimationTrack
    int trk_seq = -1, trk_ctrl = -1, trk_prop = -1;
    // AnimationController
    int ctrl_act = -1, ctrl_deact = -1, ctrl_spd = -1, ctrl_rwt = -1, ctrl_rst = -1, ctrl_w = -1;
    // KeyframeSequence
    int seq_comp = -1, seq_kfs = -1, seq_rf = -1, seq_rl = -1, seq_itype = -1, seq_rep = -1, seq_dur = -1, seq_next = -1;
    int seq_times = -1, seq_frames = -1, seq_in_t = -1, seq_out_t = -1, seq_a = -1, seq_b = -1;
    // Transformable / Node
    int xf_trans = -1, xf_rot = -1, xf_scale = -1;
    int node_parent = -1, node_dirty = -1, node_hasR = -1, node_hasB = -1;
    int node_alpha = -1, node_pick = -1, node_ren = -1;
    // BoneData
    int bd_bone = -1, bd_first = -1, bd_num = -1, bd_weight = -1, bd_init = -1;

    static int find_trusted_cid(const char* name) {
        auto it = VMS_CL(g_class_index).find(name);
        if (it == VMS_CL(g_class_index).end()) return -1;
        int cid = it->second;
        if (cid < 0 || size_t(cid) >= VMS_CL(g_classes).size()) return -1;
        return VMS_CL(g_classes)[cid].trusted_m3g_gpu ? cid : -1;
    }
    static int fslot(int cid, const char* name, const char* desc) {
        if (cid < 0) return -1;
        auto* f = find_field(cid, name, desc);
        return (f && !f->is_static) ? f->slot : -1;
    }
    void refresh() {
        if (epoch != resver::g_epoch) {
            *this = BatchSlots{};
            epoch = resver::g_epoch;
        }
        if (cid_M3GVector < 0) {
            cid_M3GVector = find_trusted_cid("javax/microedition/m3g/M3GVector");
            m3gvec_elements = fslot(cid_M3GVector, "elements", "Ljava/util/Vector;");
        }
        if (cid_Vector < 0) {
            cid_Vector = find_trusted_cid("java/util/Vector");
            vec_count = fslot(cid_Vector, "elementCount", "I");
            vec_data = fslot(cid_Vector, "elementData", "[Ljava/lang/Object;");
        }
        if (cid_Transform < 0) cid_Transform = find_trusted_cid("javax/microedition/m3g/Transform");
        if (cid_AnimTrack < 0) {
            cid_AnimTrack = find_trusted_cid("javax/microedition/m3g/AnimationTrack");
            trk_seq = fslot(cid_AnimTrack, "sequence", "Ljavax/microedition/m3g/KeyframeSequence;");
            trk_ctrl = fslot(cid_AnimTrack, "controller", "Ljavax/microedition/m3g/AnimationController;");
            trk_prop = fslot(cid_AnimTrack, "property", "I");
        }
        if (cid_AnimCtrl < 0) {
            cid_AnimCtrl = find_trusted_cid("javax/microedition/m3g/AnimationController");
            ctrl_act = fslot(cid_AnimCtrl, "activationTime", "I");
            ctrl_deact = fslot(cid_AnimCtrl, "deactivationTime", "I");
            ctrl_spd = fslot(cid_AnimCtrl, "speed", "F");
            ctrl_rwt = fslot(cid_AnimCtrl, "refWorldTime", "I");
            ctrl_rst = fslot(cid_AnimCtrl, "refSequenceTime", "F");
            ctrl_w = fslot(cid_AnimCtrl, "weight", "F");
        }
        if (cid_KfSeq < 0) {
            cid_KfSeq = find_trusted_cid("javax/microedition/m3g/KeyframeSequence");
            seq_comp = fslot(cid_KfSeq, "componentCount", "I");
            seq_kfs = fslot(cid_KfSeq, "keyframes", "I");
            seq_rf = fslot(cid_KfSeq, "rangeFirst", "I");
            seq_rl = fslot(cid_KfSeq, "rangeLast", "I");
            seq_itype = fslot(cid_KfSeq, "intType", "I");
            seq_rep = fslot(cid_KfSeq, "repeat", "I");
            seq_dur = fslot(cid_KfSeq, "duration", "I");
            seq_next = fslot(cid_KfSeq, "nextKeyframe", "I");
            seq_times = fslot(cid_KfSeq, "keyFrameTimes", "[I");
            seq_frames = fslot(cid_KfSeq, "keyFrames", "[[F");
            seq_in_t = fslot(cid_KfSeq, "inTangents", "[[F");
            seq_out_t = fslot(cid_KfSeq, "outTangents", "[[F");
            seq_a = fslot(cid_KfSeq, "a", "[[F");
            seq_b = fslot(cid_KfSeq, "b", "[[F");
        }
        if (obj_refs < 0) {
            int o3d = find_trusted_cid("javax/microedition/m3g/Object3D");
            obj_refs = fslot(o3d, "curReferences", "Ljavax/microedition/m3g/M3GVector;");
            obj_tracks = fslot(o3d, "animationTracks", "Ljavax/microedition/m3g/M3GVector;");
        }
        if (xf_trans < 0) {
            int xf = find_trusted_cid("javax/microedition/m3g/Transformable");
            xf_trans = fslot(xf, "translate", "Ljavax/microedition/m3g/Transform;");
            xf_rot = fslot(xf, "rotate", "Ljavax/microedition/m3g/Transform;");
            xf_scale = fslot(xf, "scale", "Ljavax/microedition/m3g/Transform;");
        }
        if (node_parent < 0) {
            int nd = find_trusted_cid("javax/microedition/m3g/Node");
            node_parent = fslot(nd, "parent", "Ljavax/microedition/m3g/Node;");
            node_dirty = fslot(nd, "dirtyBits", "[Z");
            node_hasR = fslot(nd, "hasRenderables", "Z");
            node_hasB = fslot(nd, "hasBones", "Z");
            node_alpha = fslot(nd, "alphaFactor", "F");
            node_pick = fslot(nd, "picking", "Z");
            node_ren = fslot(nd, "rendering", "Z");
        }
        if (cid_BoneData < 0) {
            cid_BoneData = find_trusted_cid("javax/microedition/m3g/SkinnedMesh$BoneData");
            bd_bone = fslot(cid_BoneData, "bone", "Ljavax/microedition/m3g/Node;");
            bd_first = fslot(cid_BoneData, "firstVertex", "I");
            bd_num = fslot(cid_BoneData, "numVertices", "I");
            bd_weight = fslot(cid_BoneData, "weight", "I");
            bd_init = fslot(cid_BoneData, "initialTransform", "Ljavax/microedition/m3g/Transform;");
        }
    }
};
static BatchSlots g_bs;

static inline bool fast_monitor_ok(int ref) {
    if (VMS_EXEC(g_monitors).empty()) return true;
    return monitor_available(ref);
}

static inline ArrayStorage* fast_m3g_vec(int wrap_ref, int& count) {
    count = 0;
    if (wrap_ref <= 0 || size_t(wrap_ref) >= VMS_HEAP(g_heap).size()) return nullptr;
    const Obj& wo = VMS_HEAP(g_heap)[wrap_ref];
    if (wo.is_array || wo.cls != g_bs.cid_M3GVector || g_bs.m3gvec_elements < 0) return nullptr;
    const int vec = wo.fields[size_t(g_bs.m3gvec_elements)].ref;
    if (vec <= 0 || size_t(vec) >= VMS_HEAP(g_heap).size()) return nullptr;
    const Obj& vo = VMS_HEAP(g_heap)[vec];
    if (vo.is_array || vo.cls != g_bs.cid_Vector || g_bs.vec_count < 0 || g_bs.vec_data < 0) return nullptr;
    if (!fast_monitor_ok(vec)) return nullptr;
    count = vo.fields[size_t(g_bs.vec_count)].i;
    if (count < 0) return nullptr;
    const int dref = vo.fields[size_t(g_bs.vec_data)].ref;
    if (dref <= 0 || size_t(dref) >= VMS_HEAP(g_heap).size()) return nullptr;
    Obj& ao = VMS_HEAP(g_heap)[dref];
    if (!ao.is_array || ao.elems.size() < size_t(count) || ao.array_desc != "[Ljava/lang/Object;") return nullptr;
    return &ao.elems;
}

static inline bool read_f32_array(int ref, size_t count, float* out) {
    ArrayStorage* a = m3g_array(ref, "[F", count);
    if (!a) return false;
    const uint8_t* p = a->float_bytes_for_read();
    if (!p) return false;
    for (size_t i = 0; i < count; ++i) {
        out[i] = ArrayStorage::load_f32(p, i);
        if (!std::isfinite(out[i])) return false;
    }
    return true;
}

static inline bool read_matrix_fast(int tr_ref, float out[16]) {
    if (!m3g_texture238::exact_tag(tr_ref, m3g_texture238::TagTransform)) return false;
    int mref = xform_matrix_ref(tr_ref);
    return read_f32_array(mref, 16, out);
}

static inline ArrayStorage* read_m3g_vector(int wrap_ref, int& count, int& vec_out) {
    vec_out = 0;
    count = 0;
    if (!m3g_texture238::exact_tag(wrap_ref, m3g_texture238::TagM3GVector)) return nullptr;
    int vec = m3g_ref(wrap_ref, "elements", "Ljava/util/Vector;");
    if (!m3g_texture238::exact_tag(vec, m3g_texture238::TagVector)) return nullptr;
    if (!fast_monitor_ok(vec)) return nullptr;
    if (!m3g_int(vec, "elementCount", "I", count) || count < 0) return nullptr;
    vec_out = vec;
    if (count == 0) return m3g_array(m3g_ref(vec, "elementData", "[Ljava/lang/Object;"), "[Ljava/lang/Object;", 0);
    return m3g_array(m3g_ref(vec, "elementData", "[Ljava/lang/Object;"), "[Ljava/lang/Object;", size_t(count));
}

// ---------------------------------------------------------------------------
// M3G-1: SkinnedMesh.applySkinning(Ljavax/microedition/m3g/VertexBuffer;)V
// ---------------------------------------------------------------------------
static bool try_apply_skinning(const Value* a, int n) {
    if (n != 2) return false;
    const int64_t t0_skin = paint_clock_us();
    g_bs.refresh();
    const int mesh = a[0].ref, base = a[1].ref;
    if (!exact(mesh, "javax/microedition/m3g/SkinnedMesh") ||
        !exact(base, "javax/microedition/m3g/VertexBuffer")) {
        ++stats.skin_decline;
        return false;
    }
    const int posed = reference(mesh, "skinnedVertices", "Ljavax/microedition/m3g/VertexBuffer;");
    if (!exact(posed, "javax/microedition/m3g/VertexBuffer") || posed == base) {
        ++stats.skin_decline;
        return false;
    }
    const int base_pos = reference(base, "positions", "Ljavax/microedition/m3g/VertexArray;");
    const int dst_pos = reference(posed, "positions", "Ljavax/microedition/m3g/VertexArray;");
    if (!base_pos || !dst_pos || base_pos == dst_pos) {
        ++stats.skin_decline;
        return false;
    }
    const int base_norm = reference(base, "normals", "Ljavax/microedition/m3g/VertexArray;");
    const int dst_norm = base_norm ? reference(posed, "normals", "Ljavax/microedition/m3g/VertexArray;") : 0;
    const bool has_normals = (base_norm != 0 && dst_norm != 0);
    if (has_normals && base_norm == dst_norm) {
        ++stats.skin_decline;
        return false;
    }

    ArrayStorage *pos_arr = nullptr, *dst_arr = nullptr, *norm_arr = nullptr, *dnorm_arr = nullptr;
    int nv = 0, nc = 0, type = 0, dnv = 0, dnc = 0, dtype = 0;
    int nnv = 0, nnc = 0, ntype = 0, dnnv = 0, dnnc = 0, dntype = 0;
    if (!m3g_mesh242::vertex(base_pos, pos_arr, nv, nc, type) || nc != 3 ||
        !m3g_mesh242::vertex(dst_pos, dst_arr, dnv, dnc, dtype) ||
        dnv != nv || dnc != 3 || dtype != type || pos_arr == dst_arr) {
        ++stats.skin_decline;
        return false;
    }
    if (has_normals) {
        if (!m3g_mesh242::vertex(base_norm, norm_arr, nnv, nnc, ntype) || nnv != nv || nnc != 3 ||
            !m3g_mesh242::vertex(dst_norm, dnorm_arr, dnnv, dnnc, dntype) || dnnv != nv || dnnc != 3 ||
            norm_arr == dnorm_arr || dnorm_arr == pos_arr || dnorm_arr == dst_arr || dst_arr == norm_arr) {
            ++stats.skin_decline;
            return false;
        }
    }

    int fixed = 0, plen = 0;
    if (!integer(posed, "fixed", "Z", fixed) || !fixed ||
        !integer(posed, "length", "I", plen) || plen != nv) {
        ++stats.skin_decline;
        return false;
    }
    float base_scale = 0.0f, base_bias[3] = {};
    const int base_bias_ref = reference(base, "positionBias", "[F");
    const int posed_bias_ref = reference(posed, "positionBias", "[F");
    ArrayStorage* posed_bias_arr = m3g_array(posed_bias_ref, "[F", 3);
    if (!real(base, "positionScale", base_scale) || !read_f32_array(base_bias_ref, 3, base_bias) ||
        !posed_bias_arr || base_bias_ref == posed_bias_ref) {
        ++stats.skin_decline;
        return false;
    }
    Value* posed_scale_field = field(posed, "positionScale", "F");
    if (!posed_scale_field) { ++stats.skin_decline; return false; }

    // Validate posed.curReferences so VertexBuffer.setPositions tail-move is exact and alloc-free.
    int ref_count = 0, refs_vec = 0;
    ArrayStorage* ref_arr = read_m3g_vector(reference(posed, "curReferences", "Ljavax/microedition/m3g/M3GVector;"), ref_count, refs_vec);
    if (!ref_arr || ref_count < 1 || ref_count > 64) { ++stats.skin_decline; return false; }
    int occ = 0, ref_index = -1;
    for (int i = 0; i < ref_count; ++i) {
        if (ref_arr->get_ref_fast(size_t(i)) == dst_pos) { ++occ; ref_index = i; }
    }
    if (occ != 1) { ++stats.skin_decline; return false; }

    // Read SkinnedMesh.bones
    int num_bones = 0, bones_vec = 0;
    ArrayStorage* bones_arr = read_m3g_vector(reference(mesh, "bones", "Ljavax/microedition/m3g/M3GVector;"), num_bones, bones_vec);
    if (!bones_arr || num_bones < 1 || num_bones > 256) { ++stats.skin_decline; return false; }

    struct BoneSpec {
        int node;
        int start, end;
        float w;
        float init_m[16];
        float skin_m[16];
    };
    thread_local std::vector<BoneSpec> tl_bones;
    tl_bones.resize(size_t(num_bones));

    if (g_bs.cid_BoneData < 0 || g_bs.node_parent < 0) { ++stats.skin_decline; return false; }
    for (int b = 0; b < num_bones; ++b) {
        const int bd = bones_arr->get_ref_fast(size_t(b));
        if (bd <= 0 || size_t(bd) >= VMS_HEAP(g_heap).size()) { ++stats.skin_decline; return false; }
        const Obj& bdo = VMS_HEAP(g_heap)[bd];
        if (bdo.is_array || bdo.cls != g_bs.cid_BoneData) { ++stats.skin_decline; return false; }
        auto& bs = tl_bones[size_t(b)];
        bs.node = bdo.fields[size_t(g_bs.bd_bone)].ref;
        const int first = bdo.fields[size_t(g_bs.bd_first)].i;
        const int count = bdo.fields[size_t(g_bs.bd_num)].i;
        const int weight = bdo.fields[size_t(g_bs.bd_weight)].i;
        // Deferred JSR-184 range validation must throw IllegalStateException in Java if out of range.
        if (!bs.node || first < 0 || count < 1 || first > nv - count || weight <= 0) {
            ++stats.skin_decline;
            return false;
        }
        const int init_tr = bdo.fields[size_t(g_bs.bd_init)].ref;
        if (!read_matrix_fast(init_tr, bs.init_m)) { ++stats.skin_decline; return false; }
        bs.start = first;
        bs.end = first + count;
        bs.w = float(weight);
    }

    // Build mesh ancestor path once.
    int mesh_path[128];
    int mesh_len = 0;
    {
        int r = mesh;
        while (r) {
            if (mesh_len >= 128 || !standard_transformable(r)) { ++stats.skin_decline; return false; }
            const Obj& ro = VMS_HEAP(g_heap)[r];
            if (!VMS_CL(g_classes)[ro.cls].trusted_m3g_gpu || size_t(g_bs.node_parent) >= ro.fields.size()) {
                ++stats.skin_decline;
                return false;
            }
            for (int k = 0; k < mesh_len; ++k) if (mesh_path[k] == r) { ++stats.skin_decline; return false; }
            mesh_path[mesh_len++] = r;
            r = ro.fields[size_t(g_bs.node_parent)].ref;
        }
    }

    // Exact top-down ancestor cache for bones that are descendants of `mesh`
    // (the standard JSR-184 skeleton layout: LCA == mesh, zero reassociation).
    struct MemoEntry { int node; float m[16]; };
    thread_local std::vector<MemoEntry> tl_memo;
    tl_memo.clear();
    float inv_id[16];
    {
        float id[16];
        identity_core(id);
        if (!inverse_core(id, inv_id)) { ++stats.skin_decline; return false; }
    }
    auto find_memo = [&](int node) -> const float* {
        for (const auto& e : tl_memo) if (e.node == node) return e.m;
        return nullptr;
    };

    uint64_t total_nodes = 0;
    for (int b = 0; b < num_bones; ++b) {
        auto& bs = tl_bones[size_t(b)];
        float bone_to_mesh[16];
        if (bs.node == mesh) {
            identity_core(bone_to_mesh);
        } else {
            int bpath[128];
            int blen = 0;
            bool under_mesh = false;
            int r = bs.node;
            while (r) {
                if (r == mesh) { under_mesh = true; break; }
                if (blen >= 128 || !standard_transformable(r)) { ++stats.skin_decline; return false; }
                const Obj& ro = VMS_HEAP(g_heap)[r];
                if (!VMS_CL(g_classes)[ro.cls].trusted_m3g_gpu || size_t(g_bs.node_parent) >= ro.fields.size()) {
                    ++stats.skin_decline;
                    return false;
                }
                for (int k = 0; k < blen; ++k) if (bpath[k] == r) { ++stats.skin_decline; return false; }
                bpath[blen++] = r;
                r = ro.fields[size_t(g_bs.node_parent)].ref;
            }
            if (under_mesh) {
                // Path from mesh down to bs.node is bpath[blen-1] .. bpath[0].
                // Matrix accumulation is strictly left-to-right from bpath[blen-1] down to bpath[0].
                float acc[16];
                int k = blen - 1;
                int deepest_cached = -1;
                for (int c = 0; c < blen; ++c) {
                    if (const float* hit = find_memo(bpath[c])) {
                        std::memcpy(acc, hit, 64);
                        deepest_cached = c;
                        break;
                    }
                }
                if (deepest_cached >= 0) {
                    k = deepest_cached - 1;
                } else {
                    identity_core(acc);
                }
                for (; k >= 0; --k) {
                    float comp[16];
                    if (!composite_core(bpath[k], comp)) { ++stats.skin_decline; return false; }
                    multiply_core(acc, comp, acc);
                    ++total_nodes;
                    if (tl_memo.size() < 512) {
                        tl_memo.push_back({bpath[k], {}});
                        std::memcpy(tl_memo.back().m, acc, 64);
                    }
                }
                // Match transform_to's final multiply_core(inv(I), acc, result) for bit-exact -0.0f.
                multiply_core(inv_id, acc, bone_to_mesh);
            } else {
                // General LCA fallback (bone not under mesh).
                if (blen == 0 || bpath[blen - 1] != mesh_path[mesh_len - 1]) {
                    identity_core(bone_to_mesh);
                } else {
                    int i = blen - 1, j = mesh_len - 1;
                    while (i >= 0 && j >= 0 && bpath[i] == mesh_path[j]) { --i; --j; }
                    float acc0[16], acc1[16], temp[16], inv1[16];
                    identity_core(acc0); identity_core(acc1);
                    for (int k = i; k >= 0; --k) {
                        if (!composite_core(bpath[k], temp)) { ++stats.skin_decline; return false; }
                        multiply_core(acc0, temp, acc0);
                        ++total_nodes;
                    }
                    for (int k = j; k >= 0; --k) {
                        if (!composite_core(mesh_path[k], temp)) { ++stats.skin_decline; return false; }
                        multiply_core(acc1, temp, acc1);
                        ++total_nodes;
                    }
                    if (!inverse_core(acc1, inv1)) { ++stats.skin_decline; return false; }
                    multiply_core(inv1, acc0, bone_to_mesh);
                }
            }
        }
        multiply_core(bone_to_mesh, bs.init_m, bs.skin_m);
        for (int j = 0; j < 16; ++j) {
            if (!std::isfinite(bs.skin_m[j])) { ++stats.skin_decline; return false; }
        }
    }

    // Skin all vertices in exact bone-outer accumulation order (O(sum(bone.count)) instead of O(nv * num_bones)).
    const size_t total_elems = size_t(nv) * 3;
    thread_local std::vector<float> tl_fp, tl_fn, tl_srcp, tl_srcn, tl_ws;
    tl_fp.assign(total_elems, 0.0f);
    tl_srcp.resize(total_elems);
    tl_ws.assign(size_t(nv), 0.0f);
    if (has_normals) {
        tl_fn.assign(total_elems, 0.0f);
        tl_srcn.resize(total_elems);
    }

    const uint8_t* pos_in = pos_arr->fast_data();
    const uint8_t* norm_in = has_normals ? norm_arr->fast_data() : nullptr;
    if (type == 1) {
        for (int v = 0; v < nv; ++v) {
            const size_t off = size_t(v) * 3;
            tl_srcp[off + 0] = add(mul(float(ArrayStorage::load_i8(pos_in, off + 0)), base_scale), base_bias[0]);
            tl_srcp[off + 1] = add(mul(float(ArrayStorage::load_i8(pos_in, off + 1)), base_scale), base_bias[1]);
            tl_srcp[off + 2] = add(mul(float(ArrayStorage::load_i8(pos_in, off + 2)), base_scale), base_bias[2]);
        }
    } else {
        for (int v = 0; v < nv; ++v) {
            const size_t off = size_t(v) * 3;
            tl_srcp[off + 0] = add(mul(float(ArrayStorage::load_i16(pos_in, off + 0)), base_scale), base_bias[0]);
            tl_srcp[off + 1] = add(mul(float(ArrayStorage::load_i16(pos_in, off + 1)), base_scale), base_bias[1]);
            tl_srcp[off + 2] = add(mul(float(ArrayStorage::load_i16(pos_in, off + 2)), base_scale), base_bias[2]);
        }
    }
    if (has_normals) {
        if (ntype == 1) {
            for (size_t i = 0; i < total_elems; ++i) tl_srcn[i] = float(ArrayStorage::load_i8(norm_in, i));
        } else {
            for (size_t i = 0; i < total_elems; ++i) tl_srcn[i] = float(ArrayStorage::load_i16(norm_in, i));
        }
    }

    uint64_t total_weights = 0;
    for (int b = 0; b < num_bones; ++b) {
        const auto& bone = tl_bones[size_t(b)];
        const float* m = bone.skin_m;
        const float w = bone.w;
        const int vs = bone.start, ve = bone.end;
        total_weights += uint64_t(ve - vs);
        if (has_normals) {
            for (int v = vs; v < ve; ++v) {
                const size_t off = size_t(v) * 3;
                const float x = tl_srcp[off], y = tl_srcp[off + 1], z = tl_srcp[off + 2];
                const float on0 = tl_srcn[off], on1 = tl_srcn[off + 1], on2 = tl_srcn[off + 2];
                for (int j = 0; j < 3; ++j) {
                    const int r = j * 4;
                    tl_fp[off + j] = add(tl_fp[off + j], mul(add(dot(m[r], x, m[r + 1], y, m[r + 2], z), m[r + 3]), w));
                    tl_fn[off + j] = add(tl_fn[off + j], mul(dot(m[r], on0, m[r + 1], on1, m[r + 2], on2), w));
                }
                tl_ws[size_t(v)] = add(tl_ws[size_t(v)], w);
            }
        } else {
            for (int v = vs; v < ve; ++v) {
                const size_t off = size_t(v) * 3;
                const float x = tl_srcp[off], y = tl_srcp[off + 1], z = tl_srcp[off + 2];
                for (int j = 0; j < 3; ++j) {
                    const int r = j * 4;
                    tl_fp[off + j] = add(tl_fp[off + j], mul(add(dot(m[r], x, m[r + 1], y, m[r + 2], z), m[r + 3]), w));
                }
                tl_ws[size_t(v)] = add(tl_ws[size_t(v)], w);
            }
        }
    }

    float bb[6] = { 3.4028235e38f, -3.4028235e38f, 3.4028235e38f, -3.4028235e38f, 3.4028235e38f, -3.4028235e38f };
    for (int v = 0; v < nv; ++v) {
        const size_t off = size_t(v) * 3;
        const float ws = tl_ws[size_t(v)];
        float f[3];
        if (ws > 0.0001f) {
            const float iw = divf(1.0f, ws);
            for (int j = 0; j < 3; ++j) f[j] = mul(tl_fp[off + j], iw);
        } else {
            f[0] = tl_srcp[off]; f[1] = tl_srcp[off + 1]; f[2] = tl_srcp[off + 2];
        }
        for (int j = 0; j < 3; ++j) {
            if (!std::isfinite(f[j])) { ++stats.skin_decline; return false; }
            tl_fp[off + j] = f[j];
            bb[2 * j] = bb[2 * j] < f[j] ? bb[2 * j] : f[j];
            bb[2 * j + 1] = bb[2 * j + 1] > f[j] ? bb[2 * j + 1] : f[j];
        }
        if (has_normals) {
            const float an0 = tl_fn[off], an1 = tl_fn[off + 1], an2 = tl_fn[off + 2];
            const float on0 = tl_srcn[off], on1 = tl_srcn[off + 1], on2 = tl_srcn[off + 2];
            const float len = dot(an0, an0, an1, an1, an2, an2);
            const float orig = dot(on0, on0, on1, on1, on2, on2);
            if (ws > 0.0001f && len > 0.0001f) {
                const float inv_l = invsqrt(len), orig_l = mul(orig, invsqrt(orig));
                for (int j = 0; j < 3; ++j) {
                    const float nf = mul(mul(tl_fn[off + j], inv_l), orig_l);
                    if (!std::isfinite(nf)) { ++stats.skin_decline; return false; }
                    tl_fn[off + j] = nf;
                }
            } else {
                tl_fn[off] = on0; tl_fn[off + 1] = on1; tl_fn[off + 2] = on2;
            }
        }
    }

    const float hx = mul(sub(bb[1], bb[0]), 0.5f);
    const float hy = mul(sub(bb[3], bb[2]), 0.5f);
    const float hz = mul(sub(bb[5], bb[4]), 0.5f);
    const float hyz = hy > hz ? hy : hz;
    const float max_half = hx > hyz ? hx : hyz;
    float new_scale = max_half > 0.0f ? divf(max_half, type == 1 ? 127.0f : 32767.0f) : base_scale;
    if (new_scale == 0.0f) new_scale = 1.0f;
    const float bx = mul(add(bb[0], bb[1]), 0.5f);
    const float by = mul(add(bb[2], bb[3]), 0.5f);
    const float bz = mul(add(bb[4], bb[5]), 0.5f);
    const float inv_scale = divf(1.0f, new_scale);
    if (!std::isfinite(new_scale) || !std::isfinite(inv_scale) ||
        !std::isfinite(bx) || !std::isfinite(by) || !std::isfinite(bz)) {
        ++stats.skin_decline;
        return false;
    }

    // All checks passed; commit atomically with zero Java allocations (unrolled by 3, no % 3).
    const float* fp_ptr = tl_fp.data();
    if (type == 1) {
        uint8_t* dst = dst_arr->byte_data();
        for (int v = 0; v < nv; ++v) {
            const size_t o = size_t(v) * 3;
            const float v0 = mul(sub(fp_ptr[o + 0], bx), inv_scale);
            const float v1 = mul(sub(fp_ptr[o + 1], by), inv_scale);
            const float v2 = mul(sub(fp_ptr[o + 2], bz), inv_scale);
            const int r0 = java_fp_integer<int32_t>(v0 > 0.0f ? add(v0, 0.5f) : sub(v0, 0.5f));
            const int r1 = java_fp_integer<int32_t>(v1 > 0.0f ? add(v1, 0.5f) : sub(v1, 0.5f));
            const int r2 = java_fp_integer<int32_t>(v2 > 0.0f ? add(v2, 0.5f) : sub(v2, 0.5f));
            ArrayStorage::store_i8(dst, o + 0, int8_t(imax(-128, imin(127, r0))));
            ArrayStorage::store_i8(dst, o + 1, int8_t(imax(-128, imin(127, r1))));
            ArrayStorage::store_i8(dst, o + 2, int8_t(imax(-128, imin(127, r2))));
        }
    } else {
        uint8_t* dst = dst_arr->short_bytes_for_write();
        for (int v = 0; v < nv; ++v) {
            const size_t o = size_t(v) * 3;
            const float v0 = mul(sub(fp_ptr[o + 0], bx), inv_scale);
            const float v1 = mul(sub(fp_ptr[o + 1], by), inv_scale);
            const float v2 = mul(sub(fp_ptr[o + 2], bz), inv_scale);
            const int r0 = java_fp_integer<int32_t>(v0 > 0.0f ? add(v0, 0.5f) : sub(v0, 0.5f));
            const int r1 = java_fp_integer<int32_t>(v1 > 0.0f ? add(v1, 0.5f) : sub(v1, 0.5f));
            const int r2 = java_fp_integer<int32_t>(v2 > 0.0f ? add(v2, 0.5f) : sub(v2, 0.5f));
            ArrayStorage::store_i16(dst, o + 0, int16_t(imax(-32768, imin(32767, r0))));
            ArrayStorage::store_i16(dst, o + 1, int16_t(imax(-32768, imin(32767, r1))));
            ArrayStorage::store_i16(dst, o + 2, int16_t(imax(-32768, imin(32767, r2))));
        }
    }

    // Exact VertexBuffer.setPositions reference tail-move + scale/bias write.
    for (int i = ref_index; i + 1 < ref_count; ++i) {
        ref_arr->set(size_t(i), ref_arr->get(size_t(i + 1)));
    }
    ref_arr->set(size_t(ref_count - 1), Value::of_ref(dst_pos));
    *posed_scale_field = Value::of_i(f_bits(new_scale));
    uint8_t* pb_out = posed_bias_arr->float_bytes_for_write();
    ArrayStorage::store_f32(pb_out, 0, bx);
    ArrayStorage::store_f32(pb_out, 1, by);
    ArrayStorage::store_f32(pb_out, 2, bz);

    if (has_normals) {
        if (dntype == 1) {
            uint8_t* dst = dnorm_arr->byte_data();
            for (size_t i = 0; i < total_elems; ++i) {
                const float v = tl_fn[i];
                const int r = java_fp_integer<int32_t>(v > 0.0f ? add(v, 0.5f) : sub(v, 0.5f));
                ArrayStorage::store_i8(dst, i, int8_t(imax(-128, imin(127, r))));
            }
        } else {
            uint8_t* dst = dnorm_arr->short_bytes_for_write();
            for (size_t i = 0; i < total_elems; ++i) {
                const float v = tl_fn[i];
                const int r = java_fp_integer<int32_t>(v > 0.0f ? add(v, 0.5f) : sub(v, 0.5f));
                ArrayStorage::store_i16(dst, i, int16_t(imax(-32768, imin(32767, r))));
            }
        }
    }

    // Keep existing telemetry counters consistent.
    ++m3g_mesh242::stats.skin_calls;
    m3g_mesh242::stats.skin_vertices += uint64_t(nv);
    m3g_mesh242::stats.skin_weights += total_weights;
    m3g_mesh242::stats.quantize_calls += uint64_t((total_elems + 1023) / 1024) * (has_normals ? 2u : 1u);
    m3g_mesh242::stats.quantize_values += total_elems * (has_normals ? 2u : 1u);
    m3g_mesh242::transform_to_calls += uint64_t(num_bones);
    m3g_mesh242::transform_to_nodes += total_nodes;
    ++stats.skin_ok;
    stats.skin_us += uint64_t(paint_clock_us() - t0_skin);
    return true;
}

// ---------------------------------------------------------------------------
// M3G-4: Object3D.animate(I)I
// ---------------------------------------------------------------------------
static inline float m3g_acos(float a) {
    const float a2 = mul(a, a);
    const float a3 = mul(a2, a);
    const float a4 = mul(a2, a2);
    const float num = add(mul(-0.939115566f, a), mul(0.921784152f, a3));
    const float den = add(add(1.0f, mul(-1.284590624f, a2)), mul(0.295624144f, a4));
    return add(float(3.141592653589793 * 0.5), divf(num, den));
}

static inline void m3g_slerp_quat(float out[4], float s, const float q0[4], const float q1[4]) {
    float cos_t = add(add(add(mul(q0[0], q1[0]), mul(q0[1], q1[1])), mul(q0[2], q1[2])), mul(q0[3], q1[3]));
    float q1x = q1[0], q1y = q1[1], q1z = q1[2], q1w = q1[3];
    if (cos_t < 0.0f) {
        cos_t = -cos_t;
        q1x = -q1x; q1y = -q1y; q1z = -q1z; q1w = -q1w;
    }
    const float one_minus_s = sub(1.0f, s);
    float s0, s1;
    if (cos_t < sub(1.0f, 0.0001f)) {
        const float theta = m3g_acos(cos_t);
        const float inv_sin = reciprocal(float(std::sin(double(theta))));
        s0 = mul(float(std::sin(double(mul(one_minus_s, theta)))), inv_sin);
        s1 = mul(float(std::sin(double(mul(s, theta)))), inv_sin);
    } else {
        s0 = one_minus_s;
        s1 = s;
    }
    out[0] = add(mul(s0, q0[0]), mul(s1, q1x));
    out[1] = add(mul(s0, q0[1]), mul(s1, q1y));
    out[2] = add(mul(s0, q0[2]), mul(s1, q1z));
    out[3] = add(mul(s0, q0[3]), mul(s1, q1w));
}

enum AnimObjKind : uint8_t {
    AnimOther = 0,
    AnimNode = 1,        // Group, World, Mesh, SkinnedMesh
    AnimCamera = 2,      // Camera (extends Node; sets dirtyMatrix)
    AnimLight = 3,       // Light (extends Node)
    AnimTexture2D = 4,   // Texture2D (extends Transformable, NOT Node)
    AnimMaterial = 5,
    AnimCompositing = 6,
    AnimFog = 7,
    AnimVertexBuffer = 8,
    AnimUnsupported = 9, // MorphingMesh, Sprite3D, Background (have custom updateProperty)
};

static inline AnimObjKind classify_anim_class(int cid) {
    if (cid < 0 || size_t(cid) >= VMS_CL(g_classes).size()) return AnimUnsupported;
    static uint32_t s_epoch = 0;
    static std::vector<uint8_t> s_cache;
    if (s_epoch != resver::g_epoch) { s_cache.clear(); s_epoch = resver::g_epoch; }
    if (size_t(cid) < s_cache.size() && s_cache[size_t(cid)] != 0) {
        return AnimObjKind(s_cache[size_t(cid)] - 1);
    }
    const Class& c = VMS_CL(g_classes)[cid];
    AnimObjKind k = AnimOther;
    if (!c.trusted_m3g_gpu) {
        k = AnimUnsupported;
    } else {
        const std::string& n = c.name;
        if (n == "javax/microedition/m3g/Group" || n == "javax/microedition/m3g/World" ||
            n == "javax/microedition/m3g/Mesh" || n == "javax/microedition/m3g/SkinnedMesh") k = AnimNode;
        else if (n == "javax/microedition/m3g/Camera") k = AnimCamera;
        else if (n == "javax/microedition/m3g/Light") k = AnimLight;
        else if (n == "javax/microedition/m3g/Texture2D") k = AnimTexture2D;
        else if (n == "javax/microedition/m3g/Material") k = AnimMaterial;
        else if (n == "javax/microedition/m3g/CompositingMode") k = AnimCompositing;
        else if (n == "javax/microedition/m3g/Fog") k = AnimFog;
        else if (n == "javax/microedition/m3g/VertexBuffer") k = AnimVertexBuffer;
        else if (n == "javax/microedition/m3g/MorphingMesh" || n == "javax/microedition/m3g/Sprite3D" ||
                 n == "javax/microedition/m3g/Background") k = AnimUnsupported;
    }
    if (s_cache.size() <= size_t(cid)) s_cache.resize(size_t(cid) + 32, 0);
    s_cache[size_t(cid)] = uint8_t(k) + 1;
    return k;
}

struct VerifiedSeqEntry {
    int seq_ref = 0;
    int comp = 0, kfs = 0, itype = 0;
    m3g_gpu_bridge::Stamp kf_stamp, t0_stamp, t1_stamp;
};
struct VerifiedSeqCache {
    struct Slot {
        int seq_ref = 0, comp = 0, kfs = 0, itype = 0;
        int kf_ref = 0, t0_ref = 0, t1_ref = 0;
        uint32_t kf_gen = 0, t0_gen = 0, t1_gen = 0;
        uint64_t kf_lay = 0, kf_con = 0, t0_lay = 0, t0_con = 0, t1_lay = 0, t1_con = 0;
    };
    uint32_t epoch = 0;
    std::array<Slot, 256> table{};
    static inline bool arr_unchanged(int ref, uint32_t gen, uint64_t lay, uint64_t con) {
        if (!ref) return gen == 0;
        if (ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return false;
        const Obj& o = VMS_HEAP(g_heap)[ref];
        return o.is_array && o.generation == gen && o.elems.layout_version() == lay && o.elems.content_version() == con;
    }
    bool check(int seq, int comp, int kfs, int itype, int kf_ref, int t0_ref, int t1_ref) {
        if (epoch != resver::g_epoch) { table = {}; epoch = resver::g_epoch; return false; }
        const Slot& e = table[size_t(uint32_t(seq) * 2654435761u >> 24)];
        return e.seq_ref == seq && e.comp == comp && e.kfs == kfs && e.itype == itype &&
               e.kf_ref == kf_ref && e.t0_ref == t0_ref && e.t1_ref == t1_ref &&
               arr_unchanged(kf_ref, e.kf_gen, e.kf_lay, e.kf_con) &&
               (!t0_ref || arr_unchanged(t0_ref, e.t0_gen, e.t0_lay, e.t0_con)) &&
               (!t1_ref || arr_unchanged(t1_ref, e.t1_gen, e.t1_lay, e.t1_con));
    }
    void record(int seq, int comp, int kfs, int itype, int kf_ref, int t0_ref, int t1_ref) {
        if (epoch != resver::g_epoch) { table = {}; epoch = resver::g_epoch; }
        Slot& e = table[size_t(uint32_t(seq) * 2654435761u >> 24)];
        e = {};
        e.seq_ref = seq; e.comp = comp; e.kfs = kfs; e.itype = itype;
        e.kf_ref = kf_ref; e.t0_ref = t0_ref; e.t1_ref = t1_ref;
        const Obj& ko = VMS_HEAP(g_heap)[kf_ref];
        e.kf_gen = ko.generation; e.kf_lay = ko.elems.layout_version(); e.kf_con = ko.elems.content_version();
        if (t0_ref) { const Obj& o = VMS_HEAP(g_heap)[t0_ref]; e.t0_gen = o.generation; e.t0_lay = o.elems.layout_version(); e.t0_con = o.elems.content_version(); }
        if (t1_ref) { const Obj& o = VMS_HEAP(g_heap)[t1_ref]; e.t1_gen = o.generation; e.t1_lay = o.elems.layout_version(); e.t1_con = o.elems.content_version(); }
    }
};
static VerifiedSeqCache g_seq_cache;

static inline bool anim_property_supported(AnimObjKind kind, int prop, int comp) {
    if (kind == AnimUnsupported) return false;
    const bool is_xform = (kind == AnimNode || kind == AnimCamera || kind == AnimLight || kind == AnimTexture2D);
    const bool is_node = (kind == AnimNode || kind == AnimCamera || kind == AnimLight);
    if (is_xform && (prop == 268 || prop == 275 || prop == 270)) {
        if (prop == 268) return comp == 4;
        if (prop == 275) return comp == 3;
        return comp == 1 || comp == 3;
    }
    if (is_node && (prop == 256 || prop == 269 || prop == 276)) return comp == 1;
    if (kind == AnimCamera && (prop == 263 || prop == 264 || prop == 267)) return comp == 1;
    if (kind == AnimLight) {
        if (prop == 258) return comp == 3;
        if (prop == 265 || prop == 273 || prop == 274) return comp == 1;
    }
    if (kind == AnimTexture2D && prop == 258) return comp == 3;
    if (kind == AnimMaterial) {
        if (prop == 256 || prop == 271) return comp == 1;
        if (prop == 257 || prop == 261 || prop == 262 || prop == 272) return comp == 3;
    }
    if (kind == AnimCompositing && prop == 256) return comp == 1;
    if (kind == AnimFog) {
        if (prop == 258) return comp == 3;
        if (prop == 260 || prop == 263 || prop == 267) return comp == 1;
    }
    if (kind == AnimVertexBuffer) {
        if (prop == 256) return comp == 1;
        if (prop == 258) return comp == 3;
    }
    return false;
}

static inline bool fast_xform_ok(int tr) {
    if (tr <= 0 || size_t(tr) >= VMS_HEAP(g_heap).size()) return false;
    const Obj& o = VMS_HEAP(g_heap)[tr];
    if (o.is_array || o.cls != g_bs.cid_Transform) return false;
    const int mref = xform_matrix_ref(tr);
    if (mref <= 0 || size_t(mref) >= VMS_HEAP(g_heap).size()) return false;
    const Obj& mo = VMS_HEAP(g_heap)[mref];
    return mo.is_array && mo.elems.size() >= 16 && mo.array_desc == "[F";
}

static inline bool fast_array_ok(int ref, const char* desc, size_t min_len, ArrayStorage** out = nullptr) {
    if (ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return false;
    Obj& o = VMS_HEAP(g_heap)[ref];
    if (!o.is_array || o.elems.size() < min_len || o.array_desc != desc) return false;
    if (out) *out = &o.elems;
    return true;
}

static inline bool validate_xform_fields(const std::vector<Value>& f) {
    if (g_bs.xf_trans < 0 || g_bs.xf_rot < 0 || g_bs.xf_scale < 0) return false;
    if (size_t(g_bs.xf_trans) >= f.size() || size_t(g_bs.xf_rot) >= f.size() || size_t(g_bs.xf_scale) >= f.size()) return false;
    return fast_xform_ok(f[size_t(g_bs.xf_trans)].ref) &&
           fast_xform_ok(f[size_t(g_bs.xf_rot)].ref) &&
           fast_xform_ok(f[size_t(g_bs.xf_scale)].ref);
}

static bool preflight_anim_node(int ref, int depth, std::vector<int>& active_stack,
                                std::vector<uint32_t>& vis_gen, std::vector<uint32_t>& par_gen,
                                uint32_t cur_gen, int& total_visits) {
    if (depth > 64 || ++total_visits > 4096) return false;
    if (ref <= 0 || size_t(ref) >= VMS_HEAP(g_heap).size()) return false;
    for (int a : active_stack) if (a == ref) return false; // cycle guard
    if (size_t(ref) < vis_gen.size() && vis_gen[size_t(ref)] == cur_gen) return true;
    const Obj& obj = VMS_HEAP(g_heap)[ref];
    if (obj.is_array) return false;
    const int cid = obj.cls;
    if (cid < 0 || size_t(cid) >= VMS_CL(g_classes).size() || !VMS_CL(g_classes)[cid].trusted_m3g_gpu) return false;

    const auto& of = obj.fields;
    if (size_t(g_bs.obj_refs) >= of.size() || size_t(g_bs.obj_tracks) >= of.size()) return false;
    int ref_cnt = 0, trk_cnt = 0;
    ArrayStorage* refs = fast_m3g_vec(of[size_t(g_bs.obj_refs)].ref, ref_cnt);
    if (!refs) return false;
    ArrayStorage* trks = fast_m3g_vec(of[size_t(g_bs.obj_tracks)].ref, trk_cnt);
    if (!trks) return false;

    if (trk_cnt > 0) {
        const AnimObjKind kind = classify_anim_class(cid);
        if (kind == AnimUnsupported) return false;
        const bool is_xform = (kind == AnimNode || kind == AnimCamera || kind == AnimLight || kind == AnimTexture2D);
        const bool is_node = (kind == AnimNode || kind == AnimCamera || kind == AnimLight);
        if (is_xform && !validate_xform_fields(of)) return false;
        if (is_node) {
            if (g_bs.node_dirty < 0 || g_bs.node_parent < 0 ||
                size_t(g_bs.node_dirty) >= of.size() || size_t(g_bs.node_parent) >= of.size()) return false;
            if (!fast_array_ok(of[size_t(g_bs.node_dirty)].ref, "[Z", 2)) return false;
            // Verify parent chain dirtyBits arrays (memoized per ancestor for cur_gen).
            int p = of[size_t(g_bs.node_parent)].ref;
            int guard = 0;
            while (p) {
                if (size_t(p) < par_gen.size() && par_gen[size_t(p)] == cur_gen) break;
                if (++guard > 128) return false;
                if (p <= 0 || size_t(p) >= VMS_HEAP(g_heap).size()) return false;
                const Obj& po = VMS_HEAP(g_heap)[p];
                if (po.is_array || !VMS_CL(g_classes)[po.cls].trusted_m3g_gpu ||
                    size_t(g_bs.node_dirty) >= po.fields.size() || size_t(g_bs.node_parent) >= po.fields.size()) return false;
                if (!fast_array_ok(po.fields[size_t(g_bs.node_dirty)].ref, "[Z", 2)) return false;
                if (size_t(p) >= par_gen.size()) par_gen.resize(size_t(p) + 256, 0);
                par_gen[size_t(p)] = cur_gen;
                p = po.fields[size_t(g_bs.node_parent)].ref;
            }
        }
        if (kind == AnimCamera && !m3g_array(reference(ref, "params", "[F"), "[F", 4)) return false;
        if (g_bs.cid_AnimTrack < 0 || g_bs.cid_KfSeq < 0) return false;

        int prev_prop = -1, prev_comp = -1;
        for (int i = 0; i < trk_cnt; ++i) {
            const int trk = trks->get_ref_fast(size_t(i));
            if (trk <= 0 || size_t(trk) >= VMS_HEAP(g_heap).size()) return false;
            const Obj& to = VMS_HEAP(g_heap)[trk];
            if (to.is_array || to.cls != g_bs.cid_AnimTrack) return false;
            const int seq = to.fields[size_t(g_bs.trk_seq)].ref;
            const int ctrl = to.fields[size_t(g_bs.trk_ctrl)].ref;
            const int prop = to.fields[size_t(g_bs.trk_prop)].i;
            if (seq <= 0 || size_t(seq) >= VMS_HEAP(g_heap).size()) return false;
            const Obj& so = VMS_HEAP(g_heap)[seq];
            if (so.is_array || so.cls != g_bs.cid_KfSeq) return false;
            if (ctrl) {
                if (ctrl <= 0 || size_t(ctrl) >= VMS_HEAP(g_heap).size() ||
                    VMS_HEAP(g_heap)[ctrl].is_array || VMS_HEAP(g_heap)[ctrl].cls != g_bs.cid_AnimCtrl) return false;
            }

            const auto& sf = so.fields;
            const int comp = sf[size_t(g_bs.seq_comp)].i;
            const int kfs = sf[size_t(g_bs.seq_kfs)].i;
            const int rf = sf[size_t(g_bs.seq_rf)].i;
            const int rl = sf[size_t(g_bs.seq_rl)].i;
            const int itype = sf[size_t(g_bs.seq_itype)].i;
            const int next_kf = sf[size_t(g_bs.seq_next)].i;
            if (comp < 1 || comp > 4 || kfs < 1 || rf < 0 || rf > rl || rl >= kfs || next_kf < 0 || next_kf >= kfs) return false;

            if (!anim_property_supported(kind, prop, comp)) return false;
            if (prop == prev_prop && comp != prev_comp) return false;
            prev_prop = prop; prev_comp = comp;

            if (!fast_array_ok(sf[size_t(g_bs.seq_times)].ref, "[I", size_t(kfs))) return false;
            const int kf_ref = sf[size_t(g_bs.seq_frames)].ref;
            ArrayStorage* kf_arr = nullptr;
            if (!fast_array_ok(kf_ref, "[[F", size_t(kfs), &kf_arr)) return false;
            int t0_ref = 0, t1_ref = 0;
            if (itype == 178) { // SPLINE
                t0_ref = sf[size_t(g_bs.seq_in_t)].ref;
                t1_ref = sf[size_t(g_bs.seq_out_t)].ref;
                if (!fast_array_ok(t0_ref, "[[F", size_t(kfs)) || !fast_array_ok(t1_ref, "[[F", size_t(kfs))) return false;
            } else if (itype == 179) { // SQUAD
                t0_ref = sf[size_t(g_bs.seq_a)].ref;
                t1_ref = sf[size_t(g_bs.seq_b)].ref;
                if (comp != 4 || !fast_array_ok(t0_ref, "[[F", size_t(kfs)) || !fast_array_ok(t1_ref, "[[F", size_t(kfs))) return false;
            } else if (itype != 176 && itype != 177 && itype != 180) {
                return false;
            }
            if (itype == 177 && comp != 4) return false;
            if (!g_seq_cache.check(seq, comp, kfs, itype, kf_ref, t0_ref, t1_ref)) {
                for (int k = 0; k < kfs; ++k) {
                    if (!fast_array_ok(kf_arr->get_ref_fast(size_t(k)), "[F", size_t(comp))) return false;
                }
                if (itype == 178) {
                    ArrayStorage* in_t = &VMS_HEAP(g_heap)[t0_ref].elems;
                    ArrayStorage* out_t = &VMS_HEAP(g_heap)[t1_ref].elems;
                    for (int k = 0; k < kfs; ++k) {
                        if (!fast_array_ok(in_t->get_ref_fast(size_t(k)), "[F", size_t(comp)) ||
                            !fast_array_ok(out_t->get_ref_fast(size_t(k)), "[F", size_t(comp))) return false;
                    }
                } else if (itype == 179) {
                    ArrayStorage* aa = &VMS_HEAP(g_heap)[t0_ref].elems;
                    ArrayStorage* bb = &VMS_HEAP(g_heap)[t1_ref].elems;
                    for (int k = 0; k < kfs; ++k) {
                        if (!fast_array_ok(aa->get_ref_fast(size_t(k)), "[F", 4) ||
                            !fast_array_ok(bb->get_ref_fast(size_t(k)), "[F", 4)) return false;
                    }
                }
                g_seq_cache.record(seq, comp, kfs, itype, kf_ref, t0_ref, t1_ref);
            }
        }
    }

    active_stack.push_back(ref);
    for (int i = 0; i < ref_cnt; ++i) {
        const int child = refs->get_ref_fast(size_t(i));
        if (child && !preflight_anim_node(child, depth + 1, active_stack, vis_gen, par_gen, cur_gen, total_visits)) {
            active_stack.pop_back();
            return false;
        }
    }
    active_stack.pop_back();
    if (size_t(ref) >= vis_gen.size()) vis_gen.resize(size_t(ref) + 256, 0);
    vis_gen[size_t(ref)] = cur_gen;
    return true;
}

static inline void invalidate_transformable_fast(int obj, AnimObjKind kind) {
    if (kind == AnimTexture2D) return;
    const auto& of = VMS_HEAP(g_heap)[obj].fields;
    if (!of[size_t(g_bs.node_hasR)].i && !of[size_t(g_bs.node_hasB)].i) return;
    int p = of[size_t(g_bs.node_parent)].ref;
    while (p) {
        const auto& pf = VMS_HEAP(g_heap)[p].fields;
        ArrayStorage* db = &VMS_HEAP(g_heap)[pf[size_t(g_bs.node_dirty)].ref].elems;
        if (db->get_byte_fast(0) == 0 && db->get_byte_fast(1) == 0) break;
        uint8_t* b = db->byte_data();
        b[0] = 0; b[1] = 0;
        p = pf[size_t(g_bs.node_parent)].ref;
    }
}

static inline int clamp_color_255_scaled(float v) {
    const float x = v <= 1.0f ? mul(v, 255.0f) : v;
    return imax(0, imin(255, java_fp_integer<int32_t>(x)));
}

static void apply_anim_property(int obj, AnimObjKind kind, int prop, const float val[4], int comp) {
    auto apply_transformable = [&]() {
        const auto& of = VMS_HEAP(g_heap)[obj].fields;
        if (prop == 268) { // ORIENTATION
            const int tr = of[size_t(g_bs.xf_rot)].ref;
            ArrayStorage* ma = &VMS_HEAP(g_heap)[xform_matrix_ref(tr)].elems;
            float out[16];
            if (val[0] == 0.0f && val[1] == 0.0f && val[2] == 0.0f && val[3] == 0.0f) {
                identity_core(out);
            } else {
                const float q2 = add(add(add(mul(val[0], val[0]), mul(val[1], val[1])), mul(val[2], val[2])), mul(val[3], val[3]));
                const float qlen = mul(q2, invsqrt(q2, false));
                const float inv_l = reciprocal(qlen);
                const float x = mul(val[0], inv_l), y = mul(val[1], inv_l), z = mul(val[2], inv_l), w = mul(val[3], inv_l);
                float manip[16];
                identity_core(manip);
                manip[0]  = sub(sub(1.0f, mul(mul(2.0f, y), y)), mul(mul(2.0f, z), z));
                manip[1]  = sub(mul(mul(2.0f, x), y), mul(mul(2.0f, z), w));
                manip[2]  = add(mul(mul(2.0f, x), z), mul(mul(2.0f, y), w));
                manip[4]  = add(mul(mul(2.0f, x), y), mul(mul(2.0f, z), w));
                manip[5]  = sub(sub(1.0f, mul(mul(2.0f, x), x)), mul(mul(2.0f, z), z));
                manip[6]  = sub(mul(mul(2.0f, y), z), mul(mul(2.0f, x), w));
                manip[8]  = sub(mul(mul(2.0f, x), z), mul(mul(2.0f, y), w));
                manip[9]  = add(mul(mul(2.0f, y), z), mul(mul(2.0f, x), w));
                manip[10] = sub(sub(1.0f, mul(mul(2.0f, x), x)), mul(mul(2.0f, y), y));
                float id[16];
                identity_core(id);
                multiply_core(manip, id, out);
            }
            std::memcpy(ma->float_bytes_for_write(), out, 64);
            invalidate_transformable_fast(obj, kind);
        } else if (prop == 275) { // TRANSLATION
            const int tr = of[size_t(g_bs.xf_trans)].ref;
            ArrayStorage* ma = &VMS_HEAP(g_heap)[xform_matrix_ref(tr)].elems;
            float out[16];
            identity_core(out);
            const float b[3] = { val[0], val[1], val[2] };
            post_translate(out, b);
            std::memcpy(ma->float_bytes_for_write(), out, 64);
            invalidate_transformable_fast(obj, kind);
        } else if (prop == 270) { // SCALE
            const int tr = of[size_t(g_bs.xf_scale)].ref;
            ArrayStorage* ma = &VMS_HEAP(g_heap)[xform_matrix_ref(tr)].elems;
            float out[16];
            identity_core(out);
            const float sx = val[0], sy = comp == 1 ? val[0] : val[1], sz = comp == 1 ? val[0] : val[2];
            post_scale(out, sx, sy, sz);
            std::memcpy(ma->float_bytes_for_write(), out, 64);
            invalidate_transformable_fast(obj, kind);
        }
    };

    auto apply_node = [&]() {
        auto& of = VMS_HEAP(g_heap)[obj].fields;
        if (prop == 256) { // ALPHA
            float v = val[0] < 1.0f ? val[0] : 1.0f;
            v = v > 0.0f ? v : 0.0f;
            of[size_t(g_bs.node_alpha)] = Value::of_i(f_bits(v));
        } else if (prop == 269) { // PICKABILITY
            of[size_t(g_bs.node_pick)] = Value::of_i(val[0] >= 0.5f ? 1 : 0);
        } else if (prop == 276) { // VISIBILITY
            of[size_t(g_bs.node_ren)] = Value::of_i(val[0] >= 0.5f ? 1 : 0);
            ArrayStorage* db = &VMS_HEAP(g_heap)[of[size_t(g_bs.node_dirty)].ref].elems;
            db->byte_data()[0] = 1;
        } else {
            apply_transformable();
        }
    };

    switch (kind) {
        case AnimNode:
            apply_node();
            break;
        case AnimCamera: {
            int pmode = 48;
            integer(obj, "projMode", "I", pmode);
            ArrayStorage* params = m3g_array(reference(obj, "params", "[F"), "[F", 4);
            if (prop == 263) { // FAR_DISTANCE
                const float v = (pmode == 50) ? (val[0] > 0.0001f ? val[0] : 0.0001f) : val[0];
                ArrayStorage::store_f32(params->float_bytes_for_write(), 3, v);
            } else if (prop == 264) { // FIELD_OF_VIEW
                float v = (pmode == 50) ? (val[0] < 179.999f ? val[0] : 179.999f) : val[0];
                v = v > 0.0001f ? v : 0.0001f;
                ArrayStorage::store_f32(params->float_bytes_for_write(), 0, v);
            } else if (prop == 267) { // NEAR_DISTANCE
                const float v = (pmode == 50) ? (val[0] > 0.0001f ? val[0] : 0.0001f) : val[0];
                ArrayStorage::store_f32(params->float_bytes_for_write(), 2, v);
            } else {
                apply_node();
            }
            if (pmode != 48) *field(obj, "dirtyMatrix", "Z") = Value::of_i(1);
            break;
        }
        case AnimLight: {
            if (prop == 258) { // COLOR
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                *field(obj, "color", "I") = Value::of_i(rgb);
            } else if (prop == 265) { // INTENSITY
                *field(obj, "intensity", "F") = Value::of_i(f_bits(val[0]));
            } else if (prop == 273) { // SPOT_ANGLE
                float v = val[0] < 90.0f ? val[0] : 90.0f; v = v > 0.0f ? v : 0.0f;
                *field(obj, "angle", "F") = Value::of_i(f_bits(v));
            } else if (prop == 274) { // SPOT_EXPONENT
                float v = val[0] < 128.0f ? val[0] : 128.0f; v = v > 0.0f ? v : 0.0f;
                *field(obj, "exponent", "F") = Value::of_i(f_bits(v));
            } else {
                apply_node();
            }
            break;
        }
        case AnimTexture2D: {
            if (prop == 258) { // COLOR
                int r = std::max(0, std::min(255, java_fp_integer<int32_t>(mul(val[0], 255.0f))));
                int g = std::max(0, std::min(255, java_fp_integer<int32_t>(mul(val[1], 255.0f))));
                int b = std::max(0, std::min(255, java_fp_integer<int32_t>(mul(val[2], 255.0f))));
                *field(obj, "blendColor", "I") = Value::of_i((r << 16) | (g << 8) | b);
            } else {
                apply_transformable();
            }
            break;
        }
        case AnimMaterial: {
            if (prop == 256) {
                int a = clamp_color_255_scaled(val[0]);
                Value* dc = field(obj, "diffuseColor", "I");
                dc->i = int_bits((uint32_t(a) << 24) | (uint32_t(dc->i) & 0x00FFFFFFu));
            } else if (prop == 257) {
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                *field(obj, "ambientColor", "I") = Value::of_i(rgb);
            } else if (prop == 261) {
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                Value* dc = field(obj, "diffuseColor", "I");
                dc->i = int_bits((uint32_t(dc->i) & 0xFF000000u) | uint32_t(rgb));
            } else if (prop == 262) {
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                *field(obj, "emissiveColor", "I") = Value::of_i(rgb);
            } else if (prop == 272) {
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                *field(obj, "specularColor", "I") = Value::of_i(rgb);
            } else if (prop == 271) {
                float v = val[0] < 128.0f ? val[0] : 128.0f; v = v > 0.0f ? v : 0.0f;
                *field(obj, "shininess", "F") = Value::of_i(f_bits(v));
            }
            break;
        }
        case AnimCompositing: {
            if (prop == 256) {
                float v = val[0] < 1.0f ? val[0] : 1.0f; v = v > 0.0f ? v : 0.0f;
                *field(obj, "alphaThreshold", "F") = Value::of_i(f_bits(v));
            }
            break;
        }
        case AnimFog: {
            if (prop == 258) {
                int rgb = (clamp_color_255_scaled(val[0]) << 16) | (clamp_color_255_scaled(val[1]) << 8) | clamp_color_255_scaled(val[2]);
                *field(obj, "color", "I") = Value::of_i(rgb);
            } else if (prop == 260) {
                float v = val[0] > 0.0f ? val[0] : 0.0f;
                *field(obj, "density", "F") = Value::of_i(f_bits(v));
            } else if (prop == 263) {
                *field(obj, "far", "F") = Value::of_i(f_bits(val[0]));
            } else if (prop == 267) {
                *field(obj, "near", "F") = Value::of_i(f_bits(val[0]));
            }
            break;
        }
        case AnimVertexBuffer: {
            if (prop == 256) {
                int al = imin(255, imax(0, java_fp_integer<int32_t>(add(mul(val[0], 255.0f), 0.5f))));
                Value* dc = field(obj, "defaultColor", "I");
                dc->i = int_bits((uint32_t(dc->i) & 0x00FFFFFFu) | (uint32_t(al) << 24));
            } else if (prop == 258) {
                int r = imin(255, imax(0, java_fp_integer<int32_t>(add(mul(val[0], 255.0f), 0.5f))));
                int g = imin(255, imax(0, java_fp_integer<int32_t>(add(mul(val[1], 255.0f), 0.5f))));
                int b = imin(255, imax(0, java_fp_integer<int32_t>(add(mul(val[2], 255.0f), 0.5f))));
                Value* dc = field(obj, "defaultColor", "I");
                dc->i = int_bits((uint32_t(dc->i) & 0xFF000000u) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b));
            }
            break;
        }
        default: break;
    }
}

static int sample_keyframe_sequence(int seq, float time, float sample[4]) {
    auto& sf = VMS_HEAP(g_heap)[seq].fields;
    const int comp = sf[size_t(g_bs.seq_comp)].i;
    const int rf = sf[size_t(g_bs.seq_rf)].i;
    const int rl = sf[size_t(g_bs.seq_rl)].i;
    const int itype = sf[size_t(g_bs.seq_itype)].i;
    const int rep = sf[size_t(g_bs.seq_rep)].i;
    const int dur = sf[size_t(g_bs.seq_dur)].i;
    Value* next_kf_field = &sf[size_t(g_bs.seq_next)];

    if (rep == 193 && dur > 0) { // LOOP
        const float fdur = float(dur);
        time = std::fmod(time, fdur);
        if (time < 0.0f) time = add(time, fdur);
    }

    ArrayStorage* times_arr = &VMS_HEAP(g_heap)[sf[size_t(g_bs.seq_times)].ref].elems;
    ArrayStorage* kf_arr = &VMS_HEAP(g_heap)[sf[size_t(g_bs.seq_frames)].ref].elems;
    const uint8_t* times_b = times_arr->int_bytes_for_read();

    auto load_row = [&](ArrayStorage* arr2d, int idx, float dst[4]) {
        ArrayStorage* row = &VMS_HEAP(g_heap)[arr2d->get_ref_fast(size_t(idx))].elems;
        const uint8_t* rb = row->float_bytes_for_read();
        for (int i = 0; i < comp; ++i) dst[i] = ArrayStorage::load_f32(rb, size_t(i));
    };

    const int t_first = ArrayStorage::load_i32(times_b, size_t(rf));
    if (time < float(t_first)) {
        load_row(kf_arr, rf, sample);
        return java_fp_integer<int32_t>(add(sub(float(t_first), time), 0.5f));
    }
    const int t_last = ArrayStorage::load_i32(times_b, size_t(rl));
    if (time >= float(t_last)) {
        load_row(kf_arr, rl, sample);
        return INT32_MAX;
    }

    int start = next_kf_field->i;
    if (float(ArrayStorage::load_i32(times_b, size_t(start))) > time || start < rf || start >= rl) {
        start = rf;
    }
    while (start < rl && float(ArrayStorage::load_i32(times_b, size_t(start + 1))) <= time) {
        ++start;
    }
    next_kf_field->i = start;
    const int end = start + 1;
    const int t_start = ArrayStorage::load_i32(times_b, size_t(start));
    const int t_end = ArrayStorage::load_i32(times_b, size_t(end));
    const int dt = int_bits(uint32_t(t_end) - uint32_t(t_start));
    if (dt == 0 || time == float(t_start) || itype == 180) { // STEP
        load_row(kf_arr, start, sample);
        return (itype == 180) ? java_fp_integer<int32_t>(add(sub(float(t_end), time), 0.5f)) : 1;
    }

    const float s = divf(sub(time, float(t_start)), float(dt));
    float p0[4] = {}, p1[4] = {};
    load_row(kf_arr, start, p0);
    load_row(kf_arr, end, p1);

    if (itype == 176) { // LINEAR
        const float sc = sub(1.0f, s);
        for (int i = 0; i < comp; ++i) sample[i] = add(mul(sc, p0[i]), mul(s, p1[i]));
    } else if (itype == 177) { // SLERP
        m3g_slerp_quat(sample, s, p0, p1);
    } else if (itype == 178) { // SPLINE
        const float s2 = mul(s, s);
        const float s3 = mul(s2, s);
        const float h00 = add(sub(mul(2.0f, s3), mul(3.0f, s2)), 1.0f);
        const float h10 = add(sub(s3, mul(2.0f, s2)), s);
        const float h01 = add(mul(-2.0f, s3), mul(3.0f, s2));
        const float h11 = sub(s3, s2);
        float t0[4] = {}, t1[4] = {};
        load_row(m3g_array(reference(seq, "outTangents", "[[F"), "[[F", size_t(rl + 1)), start, t0);
        load_row(m3g_array(reference(seq, "inTangents", "[[F"), "[[F", size_t(rl + 1)), end, t1);
        for (int i = 0; i < comp; ++i) {
            sample[i] = add(add(add(mul(h00, p0[i]), mul(h10, t0[i])), mul(h01, p1[i])), mul(h11, t1[i]));
        }
    } else if (itype == 179) { // SQUAD
        float q0[4], q1[4], qa[4], qb[4];
        load_row(m3g_array(reference(seq, "a", "[[F"), "[[F", size_t(rl + 1)), start, qa);
        load_row(m3g_array(reference(seq, "b", "[[F"), "[[F", size_t(rl + 1)), end, qb);
        m3g_slerp_quat(q0, s, p0, p1);
        m3g_slerp_quat(q1, s, qa, qb);
        m3g_slerp_quat(sample, mul(mul(2.0f, s), sub(1.0f, s)), q0, q1);
    }
    return 1;
}

static int run_anim_node(int ref, int time) {
    ++stats.anim_nodes;
    int validity = INT32_MAX;

    const auto& of = VMS_HEAP(g_heap)[ref].fields;
    int ref_cnt = 0, trk_cnt = 0;
    ArrayStorage* refs = fast_m3g_vec(of[size_t(g_bs.obj_refs)].ref, ref_cnt);
    for (int i = 0; i < ref_cnt; ++i) {
        const int child = refs->get_ref_fast(size_t(i));
        if (child) {
            const int cv = run_anim_node(child, time);
            if (cv < validity) validity = cv;
        }
    }

    ArrayStorage* trks = fast_m3g_vec(of[size_t(g_bs.obj_tracks)].ref, trk_cnt);
    if (trk_cnt == 0) return validity;

    const AnimObjKind kind = classify_anim_class(VMS_HEAP(g_heap)[ref].cls);
    for (int ti = 0; ti < trk_cnt; ) {
        int trk = trks->get_ref_fast(size_t(ti));
        int seq = VMS_HEAP(g_heap)[trk].fields[size_t(g_bs.trk_seq)].ref;
        const int comp = VMS_HEAP(g_heap)[seq].fields[size_t(g_bs.seq_comp)].i;
        const int prop = VMS_HEAP(g_heap)[trk].fields[size_t(g_bs.trk_prop)].i;

        float sum_w = 0.0f;
        float sum_v[4] = {};
        int next_prop = prop;

        do {
            ++stats.anim_tracks;
            float temp_v[4] = {};
            float w = 0.0f;
            int trk_val = INT32_MAX;

            const int ctrl = VMS_HEAP(g_heap)[trk].fields[size_t(g_bs.trk_ctrl)].ref;
            bool active = false;
            int act_t = 0, deact_t = 0;
            if (ctrl) {
                const auto& cf = VMS_HEAP(g_heap)[ctrl].fields;
                act_t = cf[size_t(g_bs.ctrl_act)].i;
                deact_t = cf[size_t(g_bs.ctrl_deact)].i;
                active = (act_t == deact_t) || (time >= act_t && time < deact_t);
            }
            if (!ctrl || !active) {
                w = 0.0f;
                int t_act = INT32_MAX;
                if (ctrl) {
                    if (time < act_t) t_act = int_bits(uint32_t(act_t) - uint32_t(time));
                    else if (time <= deact_t) t_act = 0;
                }
                trk_val = imax(1, t_act);
            } else {
                const auto& cf = VMS_HEAP(g_heap)[ctrl].fields;
                w = bits_f(cf[size_t(g_bs.ctrl_w)].i);
                if (w <= 0.0f) {
                    trk_val = INT32_MAX;
                } else {
                    const float speed = bits_f(cf[size_t(g_bs.ctrl_spd)].i);
                    const int ref_wt = cf[size_t(g_bs.ctrl_rwt)].i;
                    const float ref_st = bits_f(cf[size_t(g_bs.ctrl_rst)].i);
                    const float sample_time = add(ref_st, mul(speed, float(int_bits(uint32_t(time) - uint32_t(ref_wt)))));
                    float smp[4] = {};
                    const int seq_val = sample_keyframe_sequence(seq, sample_time, smp);
                    int world_val = INT32_MAX;
                    if (speed != 0.0f) {
                        const float abs_spd = speed < 0.0f ? -speed : speed;
                        world_val = java_fp_integer<int32_t>(add(divf(float(seq_val), abs_spd), 0.5f));
                    }
                    const int t_deact = (time < deact_t) ? int_bits(uint32_t(deact_t) - uint32_t(time)) : INT32_MAX;
                    trk_val = imax(1, imin(world_val, t_deact));
                    for (int c = 0; c < comp; ++c) temp_v[c] = add(temp_v[c], smp[c]);
                }
            }

            if (trk_val > 0 && w > 0.0f) {
                sum_w = add(sum_w, w);
                for (int c = 0; c < comp; ++c) sum_v[c] = add(sum_v[c], mul(temp_v[c], w));
            }
            if (trk_val < validity) validity = trk_val;

            if (++ti == trk_cnt) break;
            trk = trks->get_ref_fast(size_t(ti));
            seq = VMS_HEAP(g_heap)[trk].fields[size_t(g_bs.trk_seq)].ref;
            next_prop = VMS_HEAP(g_heap)[trk].fields[size_t(g_bs.trk_prop)].i;
        } while (next_prop == prop);

        if (sum_w > 0.0f) {
            const float inv_w = divf(1.0f, sum_w);
            for (int c = 0; c < comp; ++c) sum_v[c] = mul(sum_v[c], inv_w);
            apply_anim_property(ref, kind, prop, sum_v, comp);
        }
    }
    return validity;
}

static bool try_animate(const Value* a, int n, Value& result) {
    if (n != 2) return false;
    const int root = a[0].ref;
    const int time = a[1].i;
    if (!root) return false;
    const int64_t t0 = paint_clock_us();
    g_bs.refresh();
    if (g_bs.obj_refs < 0 || g_bs.obj_tracks < 0 || g_bs.cid_M3GVector < 0 || g_bs.cid_Vector < 0) {
        ++stats.anim_decline;
        return false;
    }
    thread_local std::vector<int> tl_active;
    thread_local std::vector<uint32_t> tl_vis_gen, tl_par_gen;
    thread_local uint32_t tl_gen = 0;
    tl_active.clear();
    if (++tl_gen == 0) {
        tl_vis_gen.assign(tl_vis_gen.size(), 0);
        tl_par_gen.assign(tl_par_gen.size(), 0);
        tl_gen = 1;
    }
    int total_visits = 0;
    if (!preflight_anim_node(root, 0, tl_active, tl_vis_gen, tl_par_gen, tl_gen, total_visits)) {
        ++stats.anim_decline;
        return false;
    }
    const int validity = run_anim_node(root, time);
    result = Value::of_i(validity);
    ++stats.anim_ok;
    stats.anim_us += uint64_t(paint_clock_us() - t0);
    return true;
}


// ---------------------------------------------------------------------------
// M3G-2 + M3G-3: Whole-submesh native pipeline (Graphics3D.renderSubmesh)
// Fuses camera/texture/light/clip transforms, Triangle.fromVertAndTris,
// calculateLighting, clipNearPlane, sortFrontToBack, Triangle.transform, and
// both fast (_drawTriangle) and scanline (mipmap/fog/dither) rasterization.
// ---------------------------------------------------------------------------
static inline int map_comp_blender(int blend) {
    switch (blend) {
        case 68: return 0; // REPLACE
        case 64: return 1; // ALPHA
        case 65: return 2; // ALPHA_ADD
        case 66: return 3; // MODULATE
        case 67: return 4; // MODULATE_X2
        default: return 5; // PASSTHROUGH
    }
}

static inline int map_tex_blender(int blending, int format) {
    const int key = ((blending & 7) << 3) | (format & 7);
    switch (key) {
        case ((228 & 7) << 3) | (99 & 7):
        case ((226 & 7) << 3) | (99 & 7):
        case ((228 & 7) << 3) | (97 & 7):
        case ((228 & 7) << 3) | (100 & 7):
        case ((228 & 7) << 3) | (98 & 7):
            return 0; // REPLACE_FG
        case ((228 & 7) << 3) | (96 & 7):
            return 2; // REPLACE_ALPHA
        case ((224 & 7) << 3) | (99 & 7):
        case ((224 & 7) << 3) | (97 & 7):
            return 3; // ADD_RGB
        case ((224 & 7) << 3) | (100 & 7):
        case ((224 & 7) << 3) | (98 & 7):
            return 4; // ADD_RGBA
        case ((224 & 7) << 3) | (96 & 7):
        case ((225 & 7) << 3) | (96 & 7):
        case ((227 & 7) << 3) | (96 & 7):
            return 5; // ALPHA_MUL
        case ((225 & 7) << 3) | (100 & 7):
        case ((225 & 7) << 3) | (98 & 7):
            return 6; // BLEND_RGBA
        case ((225 & 7) << 3) | (99 & 7):
        case ((225 & 7) << 3) | (97 & 7):
            return 7; // BLEND_RGB
        case ((226 & 7) << 3) | (100 & 7):
            return 8; // DECAL_RGBA
        case ((227 & 7) << 3) | (100 & 7):
        case ((227 & 7) << 3) | (98 & 7):
            return 9; // MODULATE_RGBA
        case ((227 & 7) << 3) | (99 & 7):
        case ((227 & 7) << 3) | (97 & 7):
            return 10; // MODULATE_RGB
        default:
            return 1; // PASSTHROUGH
    }
}

struct CompactTri {
    float v[12];
    float invW[3];
    float t[4][6];
    float sortZ;
    int32_t colors[3];
};

static inline void xform_vertex_array_to_vec(const ArrayStorage* in, int nv, int d, int type,
                                             const float m[16], float wv, std::vector<float>& out) {
    out.resize(size_t(nv) * 4);
    const uint8_t* inb = in->fast_data();
    float* dst = out.data();
    if (type == 1) {
        for (int i = 0; i < nv; ++i) {
            const size_t s = size_t(i) * d;
            const float x = float(ArrayStorage::load_i8(inb, s));
            const float y = float(ArrayStorage::load_i8(inb, s + 1));
            const float z = d == 3 ? float(ArrayStorage::load_i8(inb, s + 2)) : 0.0f;
            float* o = dst + size_t(i) * 4;
            for (int r = 0; r < 4; ++r) o[r] = m3g_float::dot4(m[4 * r], x, m[4 * r + 1], y, m[4 * r + 2], z, m[4 * r + 3], wv);
        }
    } else {
        for (int i = 0; i < nv; ++i) {
            const size_t s = size_t(i) * d;
            const float x = float(ArrayStorage::load_i16(inb, s));
            const float y = float(ArrayStorage::load_i16(inb, s + 1));
            const float z = d == 3 ? float(ArrayStorage::load_i16(inb, s + 2)) : 0.0f;
            float* o = dst + size_t(i) * 4;
            for (int r = 0; r < 4; ++r) o[r] = m3g_float::dot4(m[4 * r], x, m[4 * r + 1], y, m[4 * r + 2], z, m[4 * r + 3], wv);
        }
    }
}

static inline uint32_t sample_tex_total(const m3g_texture238::Unit& u) {
    int32_t sx, sy;
    int fx = 0, fy = 0;
    if (u.linear) {
        sx = int_bits(uint32_t(m3g_row240::java_f2i(mul(u.s, 256.0f))) - 128u);
        sy = int_bits(uint32_t(m3g_row240::java_f2i(mul(u.t, 256.0f))) - 128u);
        fx = int(uint32_t(sx) & 255u);
        fy = int(uint32_t(sy) & 255u);
        sx = m3g_texture238::sar(uint32_t(sx), 8);
        sy = m3g_texture238::sar(uint32_t(sy), 8);
    } else {
        sx = int_bits(uint32_t(m3g_row240::java_f2i(add(u.s, 32768.0f))) - 32768u);
        sy = int_bits(uint32_t(m3g_row240::java_f2i(add(u.t, 32768.0f))) - 32768u);
    }
    const int x0 = m3g_texture238::wrap(sx, u.w, u.wrapper);
    const int y0 = m3g_texture238::wrap(sy, u.h, u.wrapper);
    const uint8_t* pb = u.pix_bytes;
    auto pix = [&](int x, int y) { return ArrayStorage::load_u32(pb, size_t(y) * u.w + x); };
    const uint32_t a = pix(x0, y0);
    if (!u.linear) return a;
    const int x1 = x0 + 1 < u.w ? x0 + 1 : (u.rs ? 0 : x0);
    const int y1 = y0 + 1 < u.h ? y0 + 1 : (u.rt ? 0 : y0);
    const uint32_t b = pix(x1, y0), c = pix(x0, y1), d = pix(x1, y1);
    const uint32_t mask = 0x00ff00ffu, ix = uint32_t(256 - fx), iy = uint32_t(256 - fy);
    const uint32_t rb0 = (((a & mask) * ix + (b & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t ag0 = ((((a >> 8) & mask) * ix + ((b >> 8) & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t rb1 = (((c & mask) * ix + (d & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t ag1 = ((((c >> 8) & mask) * ix + ((d >> 8) & mask) * uint32_t(fx)) >> 8) & mask;
    return ((((ag0 * iy + ag1 * uint32_t(fy)) >> 8) & mask) << 8) | (((rb0 * iy + rb1 * uint32_t(fy)) >> 8) & mask);
}

static inline void sample_unit_total(const m3g_span239::TextureUnit& u, float wx, float wy,
                                     float cur_s, float cur_t, float inv, int x, int y, uint32_t& paint) {
    auto s = u.sampler;
    s.s = mul(cur_s, inv);
    s.t = mul(cur_t, inv);
    const m3g_span239::Level* img = &u.base;
    if (u.mip) {
        const float dx = mul(sub(u.sx, mul(s.s, wx)), inv);
        const float tx = mul(sub(u.tx, mul(s.t, wx)), inv);
        const float dy = mul(sub(u.sy, mul(s.s, wy)), inv);
        const float ty = mul(sub(u.ty, mul(s.t, wy)), inv);
        float measure;
        if (u.mip == 1) {
            const float xx = add(mul(dx, dx), mul(tx, tx));
            const float yy = add(mul(dy, dy), mul(ty, ty));
            measure = xx > yy ? xx : yy;
        } else {
            measure = sub(mul(dx, ty), mul(tx, dy));
        }
        uint32_t raw = uint32_t(f_bits(measure));
        if (u.mip == 2) raw &= 0x7fffffffu;
        raw -= 0x3f800000u;
        int lod = int((raw & ~uint32_t(m3g_texture238::sar(raw, 31))) >> 24);
        if (u.mip == 2) {
            const int frac = int((raw >> 16) & 255u) & ~m3g_texture238::sar(raw, 31);
            const int threshold = int((uint32_t(x) * 131u + uint32_t(y) * 197u) & 255u);
            lod -= m3g_texture238::sar(uint32_t(threshold - frac), 31);
        }
        if (lod < 0) lod = 0;
        img = &u.levels[std::min(lod, u.level_count - 1)];
        const unsigned shift = unsigned(u.base.shift - img->shift);
        s.s = float(m3g_texture238::sar(uint32_t(m3g_row240::java_f2i(s.s)), shift));
        s.t = float(m3g_texture238::sar(uint32_t(m3g_row240::java_f2i(s.t)), shift));
    }
    s.w = img->w;
    s.h = img->h;
    s.pix_bytes = img->pix_bytes;
    paint = m3g_texture238::blend(paint, sample_tex_total(s), s);
}


// ---------------------------------------------------------------------------
// M3G-5: Core 2 parallel submesh rasterization (strict FIFO on p7 worker 1)
// Main thread owns Java heap & stamps; Core 2 touches ONLY owned Surface,
// CompactTri packets, and immutable Stamp-cached texture pixel copies.
// ---------------------------------------------------------------------------
struct AsyncTexEntry {
    m3g_gpu_bridge::Stamp key;
    std::shared_ptr<const std::vector<uint32_t>> pixels;
};

struct AsyncTexCache {
    uint32_t epoch = 0;
    size_t bytes = 0;
    static constexpr size_t MaxBytes = 4 * 1024 * 1024;
    static constexpr size_t MaxEntries = 64;
    std::vector<AsyncTexEntry> entries;

    std::shared_ptr<const std::vector<uint32_t>> get_or_copy(int pix_ref, const ArrayStorage* arr, size_t n) {
        if (epoch != resver::g_epoch) {
            entries.clear();
            bytes = 0;
            epoch = resver::g_epoch;
        }
        const auto key = m3g_gpu_bridge::stamp(pix_ref);
        for (const auto& e : entries) {
            if (e.key.slot == key.slot && e.key.generation == key.generation &&
                e.key.layout == key.layout && e.key.content == key.content && e.key.size == key.size) {
                return e.pixels;
            }
        }
        const size_t need = n * sizeof(uint32_t);
        if (need > MaxBytes) return {};
        if (need > MaxBytes - bytes || entries.size() >= MaxEntries) {
            entries.clear();
            bytes = 0;
        }
        const uint8_t* raw = arr->int_bytes_for_read();
        if (!raw) return {};
        auto copy = std::make_shared<std::vector<uint32_t>>(n);
        std::memcpy(copy->data(), raw, need);
        entries.push_back({ key, copy });
        bytes += need;
        return copy;
    }
};
static AsyncTexCache g_async_tex_cache;

struct AsyncSurface {
    m3g_raster::Surface surf;
    uint64_t done_tris = 0;
    uint64_t done_pixels = 0;
    uint64_t done_rows = 0;
    uint64_t done_row_pixels = 0;
};

struct AsyncState {
    bool open = false;
    int g_ref = 0, w = 0, h = 0;
    m3g_gpu_bridge::Stamp g_stamp, target_stamp, backing_stamp, color_stamp, depth_stamp;
    std::shared_ptr<AsyncSurface> surface;
    uint64_t last_ticket = 0;
    uint32_t pending_jobs = 0;
};
static AsyncState g_async;

struct OwnedScanLevel {
    std::shared_ptr<const std::vector<uint32_t>> pixels;
    int w = 0, h = 0, shift = 0;
};

struct OwnedScanUnit {
    int wrapper = 0, blend = 0, mip = 0, level_count = 0;
    bool linear = false, rs = false, rt = false;
    uint32_t blendColor = 0;
    OwnedScanLevel base;
    OwnedScanLevel levels[m3g_span239::MaxLevels];
};

static inline uint32_t sample_owned_tex(const OwnedScanUnit& u, const OwnedScanLevel& img, float s, float t) {
    int32_t sx, sy;
    int fx = 0, fy = 0;
    if (u.linear) {
        sx = int_bits(uint32_t(m3g_row240::java_f2i(mul(s, 256.0f))) - 128u);
        sy = int_bits(uint32_t(m3g_row240::java_f2i(mul(t, 256.0f))) - 128u);
        fx = int(uint32_t(sx) & 255u);
        fy = int(uint32_t(sy) & 255u);
        sx = m3g_texture238::sar(uint32_t(sx), 8);
        sy = m3g_texture238::sar(uint32_t(sy), 8);
    } else {
        sx = int_bits(uint32_t(m3g_row240::java_f2i(add(s, 32768.0f))) - 32768u);
        sy = int_bits(uint32_t(m3g_row240::java_f2i(add(t, 32768.0f))) - 32768u);
    }
    const int x0 = m3g_texture238::wrap(sx, img.w, u.wrapper);
    const int y0 = m3g_texture238::wrap(sy, img.h, u.wrapper);
    const uint32_t* pb = img.pixels->data();
    const uint32_t a = pb[size_t(y0) * img.w + x0];
    if (!u.linear) return a;
    const int x1 = x0 + 1 < img.w ? x0 + 1 : (u.rs ? 0 : x0);
    const int y1 = y0 + 1 < img.h ? y0 + 1 : (u.rt ? 0 : y0);
    const uint32_t b = pb[size_t(y0) * img.w + x1];
    const uint32_t c = pb[size_t(y1) * img.w + x0];
    const uint32_t d = pb[size_t(y1) * img.w + x1];
    const uint32_t mask = 0x00ff00ffu, ix = uint32_t(256 - fx), iy = uint32_t(256 - fy);
    const uint32_t rb0 = (((a & mask) * ix + (b & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t ag0 = ((((a >> 8) & mask) * ix + ((b >> 8) & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t rb1 = (((c & mask) * ix + (d & mask) * uint32_t(fx)) >> 8) & mask;
    const uint32_t ag1 = ((((c >> 8) & mask) * ix + ((d >> 8) & mask) * uint32_t(fx)) >> 8) & mask;
    return ((((ag0 * iy + ag1 * uint32_t(fy)) >> 8) & mask) << 8) | (((rb0 * iy + rb1 * uint32_t(fy)) >> 8) & mask);
}

static inline void sample_owned_unit(const OwnedScanUnit& u, float sx_d, float tx_d, float sy_d, float ty_d,
                                     float wx, float wy, float cur_s, float cur_t, float inv, int x, int y, uint32_t& paint) {
    float s = mul(cur_s, inv);
    float t = mul(cur_t, inv);
    const OwnedScanLevel* img = &u.base;
    if (u.mip) {
        const float dx = mul(sub(sx_d, mul(s, wx)), inv);
        const float tx = mul(sub(tx_d, mul(t, wx)), inv);
        const float dy = mul(sub(sy_d, mul(s, wy)), inv);
        const float ty = mul(sub(ty_d, mul(t, wy)), inv);
        float measure;
        if (u.mip == 1) {
            const float xx = add(mul(dx, dx), mul(tx, tx));
            const float yy = add(mul(dy, dy), mul(ty, ty));
            measure = xx > yy ? xx : yy;
        } else {
            measure = sub(mul(dx, ty), mul(tx, dy));
        }
        uint32_t raw = uint32_t(f_bits(measure));
        if (u.mip == 2) raw &= 0x7fffffffu;
        raw -= 0x3f800000u;
        int lod = int((raw & ~uint32_t(m3g_texture238::sar(raw, 31))) >> 24);
        if (u.mip == 2) {
            const int frac = int((raw >> 16) & 255u) & ~m3g_texture238::sar(raw, 31);
            const int threshold = int((uint32_t(x) * 131u + uint32_t(y) * 197u) & 255u);
            lod -= m3g_texture238::sar(uint32_t(threshold - frac), 31);
        }
        if (lod < 0) lod = 0;
        img = &u.levels[std::min(lod, u.level_count - 1)];
        const unsigned shift = unsigned(u.base.shift - img->shift);
        s = float(m3g_texture238::sar(uint32_t(m3g_row240::java_f2i(s)), shift));
        t = float(m3g_texture238::sar(uint32_t(m3g_row240::java_f2i(t)), shift));
    }
    m3g_texture238::Unit bu;
    bu.blend = u.blend;
    bu.blendColor = u.blendColor;
    paint = m3g_texture238::blend(paint, sample_owned_tex(u, *img, s, t), bu);
}

struct FastSubmeshJob {
    std::shared_ptr<AsyncSurface> surface;
    m3g_raster::Command tmpl;
    std::vector<CompactTri> tris;
    void run() {
        auto cmd = tmpl;
        uint64_t r_tris = 0, r_px = 0;
        for (const auto& tri : tris) {
            for (int k = 0; k < 3; ++k) {
                cmd.x[k] = tri.v[k * 4 + 0];
                cmd.y[k] = tri.v[k * 4 + 1];
                cmd.z[k] = tri.v[k * 4 + 2];
                cmd.iw[k] = cmd.perspective ? double(tri.invW[k]) : 1.0;
                cmd.co[k] = cmd.hasColors ? uint32_t(tri.colors[k]) : cmd.defColor;
            }
            for (int u = 0; u < cmd.count; ++u) {
                std::memcpy(cmd.textures[size_t(u)].uv, tri.t[u], 24);
            }
            const auto res = m3g_raster::draw_owned(cmd, surface->surf);
            r_tris += res.triangles;
            r_px += res.pixels;
        }
        surface->done_tris += r_tris;
        surface->done_pixels += r_px;
    }
};

struct ScanlineSubmeshJob {
    std::shared_ptr<AsyncSurface> surface;
    int w = 0, h = 0, ox = 0, oy = 0, vx = 0, vy = 0, cl = 0, ct = 0, cr = 0, cb = 0;
    int alpha_factor = 256, alpha_thresh = 0, comp_idx = 0;
    int fog_mode = 0, fog_rb = 0, fog_g = 0, def_color = 0, active_units = 0;
    float depth_factor = 0, depth_units = 0, inv_fog_div = 0, fog_far_norm = 0, fog_density = 0;
    float inv_span[9] = {};
    bool uses_depth = false, uses_depth_write = false, has_depth_offset = false;
    bool color_en = true, do_dither = false, has_fog = false;
    bool has_colors = false, has_tex = false, perspective = false;
    OwnedScanUnit units[4];
    std::vector<CompactTri> tris;

    void run() {
        uint32_t* pix = surface->surf.colors.data();
        int16_t* dep_buf = surface->surf.depth.data();
        uint64_t rows_drawn = 0, px_drawn = 0;
        float depth_offset = 0.0f;
        uint32_t paint_px = 0;

        for (const auto& tri : tris) {
            const float xA = tri.v[0], xB = tri.v[4], xC = tri.v[8];
            const float yA = tri.v[1], yB = tri.v[5], yC = tri.v[9];
            const float dxB = sub(xB, xA), dyB = sub(yB, yA);
            const float dxC = sub(xC, xA), dyC = sub(yC, yA);
            const float denom = sub(mul(dxB, dyC), mul(dxC, dyB));
            if (denom > -1e-6f && denom < 1e-6f) continue;

            int top = 0, mid = 1, bot = 2;
            float yTop = yA, yMid = yB, yBot = yC;
            if (yMid < yTop) { std::swap(top, mid); std::swap(yTop, yMid); }
            if (yBot < yTop) { std::swap(top, bot); std::swap(yTop, yBot); }
            if (yBot < yMid) { std::swap(mid, bot); std::swap(yMid, yBot); }
            if (sub(yBot, yTop) < 1e-6f || yBot < float(ct) || yTop > float(cb)) continue;

            const float coX[3] = { xA, xB, xC };
            const float coZ[3] = { tri.v[2], tri.v[6], tri.v[10] };
            const float coW[3] = { tri.invW[0], tri.invW[1], tri.invW[2] };
            const float inv_det = reciprocal(denom);

            if (has_depth_offset) {
                const float dz10 = sub(coZ[1], coZ[0]), dz20 = sub(coZ[2], coZ[0]);
                const float dzdx = mul(sub(mul(dz10, dyC), mul(dz20, dyB)), inv_det);
                const float dzdy = mul(sub(mul(dxB, dz20), mul(dxC, dz10)), inv_det);
                const float d2 = add(mul(dzdx, dzdx), mul(dzdy, dzdy));
                const float m_sl = mul(d2, invsqrt(d2, false));
                depth_offset = add(mul(depth_factor, m_sl), mul(depth_units, 1e-7f));
            }

            float dwdx = 0.0f, dwdy = 0.0f;
            float u_sx[4] = {}, u_tx[4] = {}, u_sy[4] = {}, u_ty[4] = {};
            float sTop[4] = {}, sMidL[4] = {}, sMidR[4] = {}, sBot[4] = {};
            float tTop[4] = {}, tMidL[4] = {}, tMidR[4] = {}, tBot[4] = {};
            if (has_tex) {
                if (perspective) {
                    const float dwB = sub(coW[1], coW[0]), dwC = sub(coW[2], coW[0]);
                    dwdx = mul(sub(mul(dwB, dyC), mul(dwC, dyB)), inv_det);
                    dwdy = mul(sub(mul(dwC, dxB), mul(dwB, dxC)), inv_det);
                    const float wA = tri.v[3], wB = tri.v[7], wC = tri.v[11];
                    for (int u = 0; u < active_units; ++u) {
                        const float swA = mul(tri.t[u][0], wA), swB = mul(tri.t[u][2], wB), swC = mul(tri.t[u][4], wC);
                        const float twA = mul(tri.t[u][1], wA), twB = mul(tri.t[u][3], wB), twC = mul(tri.t[u][5], wC);
                        const float dswB = sub(swB, swA), dswC = sub(swC, swA);
                        const float dtwB = sub(twB, twA), dtwC = sub(twC, twA);
                        u_sx[u] = mul(sub(mul(dswB, dyC), mul(dswC, dyB)), inv_det);
                        u_tx[u] = mul(sub(mul(dtwB, dyC), mul(dtwC, dyB)), inv_det);
                        u_sy[u] = mul(sub(mul(dswC, dxB), mul(dswB, dxC)), inv_det);
                        u_ty[u] = mul(sub(mul(dtwC, dxB), mul(dtwB, dxC)), inv_det);
                    }
                } else {
                    for (int u = 0; u < active_units; ++u) {
                        const float dsB = sub(tri.t[u][2], tri.t[u][0]), dsC = sub(tri.t[u][4], tri.t[u][0]);
                        const float dtB = sub(tri.t[u][3], tri.t[u][1]), dtC = sub(tri.t[u][5], tri.t[u][1]);
                        u_sx[u] = mul(sub(mul(dsB, dyC), mul(dsC, dyB)), inv_det);
                        u_tx[u] = mul(sub(mul(dtB, dyC), mul(dtC, dyB)), inv_det);
                        u_sy[u] = mul(sub(mul(dsC, dxB), mul(dsB, dxC)), inv_det);
                        u_ty[u] = mul(sub(mul(dtC, dxB), mul(dtB, dxC)), inv_det);
                    }
                }
                for (int u = 0; u < active_units; ++u) {
                    sTop[u] = tri.t[u][top * 2]; sMidL[u] = tri.t[u][mid * 2]; sBot[u] = tri.t[u][bot * 2];
                    tTop[u] = tri.t[u][top * 2 + 1]; tMidL[u] = tri.t[u][mid * 2 + 1]; tBot[u] = tri.t[u][bot * 2 + 1];
                }
            }

            float aStepX = 0, rStepX = 0, gStepX = 0, bStepX = 0;
            float aStepY = 0, rStepY = 0, gStepY = 0, bStepY = 0;
            uint32_t stepC[4] = {};
            const uint32_t cA = uint32_t(tri.colors[0]), cB = uint32_t(tri.colors[1]), cC = uint32_t(tri.colors[2]);
            if (has_colors) {
                const float dR_B = float(int((cB >> 16) & 255u) - int((cA >> 16) & 255u));
                const float dR_C = float(int((cC >> 16) & 255u) - int((cA >> 16) & 255u));
                const float dG_B = float(int((cB >> 8) & 255u) - int((cA >> 8) & 255u));
                const float dG_C = float(int((cC >> 8) & 255u) - int((cA >> 8) & 255u));
                const float dB_B = float(int(cB & 255u) - int(cA & 255u));
                const float dB_C = float(int(cC & 255u) - int(cA & 255u));
                const float dA_B = float(int((cB >> 24) & 255u) - int((cA >> 24) & 255u));
                const float dA_C = float(int((cC >> 24) & 255u) - int((cA >> 24) & 255u));
                rStepX = mul(sub(mul(dR_B, dyC), mul(dR_C, dyB)), inv_det);
                gStepX = mul(sub(mul(dG_B, dyC), mul(dG_C, dyB)), inv_det);
                bStepX = mul(sub(mul(dB_B, dyC), mul(dB_C, dyB)), inv_det);
                aStepX = mul(sub(mul(dA_B, dyC), mul(dA_C, dyB)), inv_det);
                rStepY = mul(sub(mul(dR_C, dxB), mul(dR_B, dxC)), inv_det);
                gStepY = mul(sub(mul(dG_C, dxB), mul(dG_B, dxC)), inv_det);
                bStepY = mul(sub(mul(dB_C, dxB), mul(dB_B, dxC)), inv_det);
                aStepY = mul(sub(mul(dA_C, dxB), mul(dA_B, dxC)), inv_det);
                stepC[0] = uint32_t(m3g_row240::java_f2i(mul(aStepX, 65536.0f)));
                stepC[1] = uint32_t(m3g_row240::java_f2i(mul(rStepX, 65536.0f)));
                stepC[2] = uint32_t(m3g_row240::java_f2i(mul(gStepX, 65536.0f)));
                stepC[3] = uint32_t(m3g_row240::java_f2i(mul(bStepX, 65536.0f)));
            }

            float xTop = coX[top], xMidL = coX[mid], xBot = coX[bot];
            float zTop = coZ[top], zMidL = coZ[mid], zBot = coZ[bot];
            float pwTop = coW[top], pwMidL = coW[mid], pwBot = coW[bot];
            const float rHor = mul(sub(yMid, yTop), reciprocal(sub(yBot, yTop)));
            float xMidR = add(xTop, mul(rHor, sub(xBot, xTop)));
            float zMidR = add(zTop, mul(rHor, sub(zBot, zTop)));
            float pwMidR = add(pwTop, mul(rHor, sub(pwBot, pwTop)));
            if (has_tex) {
                for (int u = 0; u < active_units; ++u) {
                    sMidR[u] = add(sTop[u], mul(rHor, sub(sBot[u], sTop[u])));
                    tMidR[u] = add(tTop[u], mul(rHor, sub(tBot[u], tTop[u])));
                }
            }
            if (xMidL > xMidR) {
                std::swap(xMidL, xMidR); std::swap(zMidL, zMidR); std::swap(pwMidL, pwMidR);
                if (has_tex) for (int u = 0; u < active_units; ++u) { std::swap(sMidL[u], sMidR[u]); std::swap(tMidL[u], tMidR[u]); }
            }
            if (sub(xMidR, xMidL) < 0.0001f) continue;
            const float inv_mid_span = reciprocal(sub(xMidR, xMidL));

            auto draw_half = [&](int half, int yS, int yE) {
                uint32_t fog_f = 65535u;
                int fog_step = 0;
                const float zStep = uses_depth ? mul(sub(zMidR, zMidL), inv_mid_span) : 0.0f;
                const float pwStep = perspective ? mul(sub(pwMidR, pwMidL), inv_mid_span) : 0.0f;
                const float yDiv = half == 0 ? reciprocal(sub(yMid, yTop)) : reciprocal(sub(yBot, yMid));
                const float subY = sub(float(yS), half == 0 ? yTop : yMid);
                const float dxL_dy = mul(half == 0 ? sub(xMidL, xTop) : sub(xBot, xMidL), yDiv);
                const float dxR_dy = mul(half == 0 ? sub(xMidR, xTop) : sub(xBot, xMidR), yDiv);
                const float dzL_dy = mul(half == 0 ? sub(zMidL, zTop) : sub(zBot, zMidL), yDiv);
                const float dpwL_dy = mul(half == 0 ? sub(pwMidL, pwTop) : sub(pwBot, pwMidL), yDiv);
                float stS[4] = {}, stT[4] = {}, dsL[4] = {}, dtL[4] = {}, sL[4] = {}, tL[4] = {};
                if (has_tex) {
                    for (int u = 0; u < active_units; ++u) {
                        stS[u] = mul(sub(sMidR[u], sMidL[u]), inv_mid_span);
                        stT[u] = mul(sub(tMidR[u], tMidL[u]), inv_mid_span);
                        dsL[u] = mul(half == 0 ? sub(sMidL[u], sTop[u]) : sub(sBot[u], sMidL[u]), yDiv);
                        dtL[u] = mul(half == 0 ? sub(tMidL[u], tTop[u]) : sub(tBot[u], tMidL[u]), yDiv);
                        sL[u] = add(half == 0 ? sTop[u] : sMidL[u], mul(subY, dsL[u]));
                        tL[u] = add(half == 0 ? tTop[u] : tMidL[u], mul(subY, dtL[u]));
                    }
                }
                float xL = add(half == 0 ? xTop : xMidL, mul(subY, dxL_dy));
                float xR = add(half == 0 ? xTop : xMidR, mul(subY, dxR_dy));
                float zL = add(half == 0 ? zTop : zMidL, mul(subY, dzL_dy));
                float pwL = add(half == 0 ? pwTop : pwMidL, mul(subY, dpwL_dy));
                int row_idx = (oy + vy + yS) * w + ox + vx;

                for (int y = yS; y < yE; ++y, xL = add(xL, dxL_dy), xR = add(xR, dxR_dy), zL = add(zL, dzL_dy), pwL = add(pwL, dpwL_dy), row_idx += w) {
                    int ixL = m3g_row240::java_f2i(add(xL, 0.999999f));
                    int ixR = m3g_row240::java_f2i(add(xR, 0.999999f));
                    if (ixL < cl) ixL = cl;
                    if (ixR > cr) ixR = cr;
                    if (ixL >= ixR) {
                        if (has_tex) for (int u = 0; u < active_units; ++u) { sL[u] = add(sL[u], dsL[u]); tL[u] = add(tL[u], dtL[u]); }
                        continue;
                    }
                    uint32_t dC[4] = {};
                    if (has_colors) {
                        const float dx = sub(float(ixL), xA), dy = sub(float(y), yA);
                        dC[0] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 24) & 255u), mul(dx, aStepX)), mul(dy, aStepY)), 65536.0f)));
                        dC[1] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 16) & 255u), mul(dx, rStepX)), mul(dy, rStepY)), 65536.0f)));
                        dC[2] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 8) & 255u), mul(dx, gStepX)), mul(dy, gStepY)), 65536.0f)));
                        dC[3] = uint32_t(m3g_row240::java_f2i(mul(add(add(float(cA & 255u), mul(dx, bStepX)), mul(dy, bStepY)), 65536.0f)));
                    }
                    const int r_base = row_idx + ixL;
                    const int cnt = ixR - ixL;
                    const float diffX = sub(float(ixL), xL);
                    float pw = perspective ? add(pwL, mul(diffX, pwStep)) : 0.0f;
                    float inv_pw = perspective ? reciprocal(pw) : 1.0f;
                    float step_inv_pw = 0.0f;
                    float z = uses_depth ? add(add(zL, mul(diffX, zStep)), depth_offset) : -32768.0f;
                    float curS[4] = {}, curT[4] = {};
                    if (has_tex) {
                        for (int u = 0; u < active_units; ++u) {
                            curS[u] = add(sL[u], mul(diffX, stS[u]));
                            curT[u] = add(tL[u], mul(diffX, stT[u]));
                            sL[u] = add(sL[u], dsL[u]);
                            tL[u] = add(tL[u], dtL[u]);
                        }
                    }

                    int next_p = 0;
                    for (int k = 0; k < cnt; ++k) {
                        if (k) {
                            z = add(z, zStep); pw = add(pw, pwStep); inv_pw = add(inv_pw, step_inv_pw);
                            fog_f += uint32_t(fog_step);
                        }
                        if (perspective && k == next_p) {
                            const int len = std::min(cnt - k, 8 - ((ixL + k) & 7));
                            const float pden = mul(pw, add(pw, mul(pwStep, float(len))));
                            float inv_pden = bits_f(int_bits(0x7ef127eau - uint32_t(f_bits(pden))));
                            inv_pden = mul(inv_pden, sub(2.0f, mul(pden, inv_pden)));
                            step_inv_pw = mul(-pwStep, inv_pden);
                            if (has_fog) {
                                const float end_z = add(inv_pw, mul(step_inv_pw, float(len)));
                                float fs, fe;
                                if (fog_mode == 81) {
                                    fs = mul(sub(fog_far_norm, mul(inv_pw, inv_fog_div)), 256.0f);
                                    fe = mul(sub(fog_far_norm, mul(end_z, inv_fog_div)), 256.0f);
                                } else {
                                    fs = mul(m3g_row240::java_exp(mul(-fog_density, inv_pw)), 256.0f);
                                    fe = mul(m3g_row240::java_exp(mul(-fog_density, end_z)), 256.0f);
                                }
                                fog_f = uint32_t(m3g_row240::java_f2i(mul(m3g_row240::clamp_fog(fs), 256.0f)));
                                fog_step = m3g_row240::java_f2i(mul(mul(sub(m3g_row240::clamp_fog(fe), mul(float(int_bits(fog_f)), 0.00390625f)), inv_span[len]), 256.0f));
                            }
                            next_p += len;
                        }
                        const size_t idx_px = size_t(r_base + k);
                        const int dep = m3g_span239::depth_short(z);
                        const bool rej = int(dep_buf[idx_px]) < dep;
                        if (has_colors) {
                            if (!rej) {
                                paint_px = 0;
                                for (int c = 0; c < 4; ++c) paint_px |= ((dC[c] >> 16) & 255u) << (24 - c * 8);
                            }
                            for (int c = 0; c < 4; ++c) dC[c] += stepC[c];
                        } else if (!rej) {
                            paint_px = uint32_t(def_color);
                        }
                        if (has_tex) {
                            for (int u = 0; u < active_units; ++u) {
                                if (!rej) sample_owned_unit(units[u], u_sx[u], u_tx[u], u_sy[u], u_ty[u], dwdx, dwdy, curS[u], curT[u], inv_pw, ixL + k, y, paint_px);
                                curS[u] = add(curS[u], stS[u]);
                                curT[u] = add(curT[u], stT[u]);
                            }
                        }
                        if (rej) continue;
                        const int al = int(((paint_px >> 24) * uint32_t(alpha_factor)) >> 8);
                        if (al < alpha_thresh) continue;
                        if (al == 0) paint_px |= 0xff000000u;
                        if (uses_depth_write) dep_buf[idx_px] = int16_t(dep);
                        if (!color_en) continue;
                        if (has_fog) {
                            const uint32_t amt = uint32_t(m3g_texture238::sar(fog_f, 8));
                            const uint32_t rb = (uint32_t(fog_rb) + uint32_t(m3g_texture238::sar(((paint_px & 0x00ff00ffu) - uint32_t(fog_rb)) * amt, 8))) & 0x00ff00ffu;
                            const uint32_t gg = uint32_t(fog_g) + uint32_t(m3g_texture238::sar((((paint_px >> 8) & 255u) - uint32_t(fog_g)) * amt, 8));
                            paint_px = (paint_px & 0xff000000u) | rb | (gg << 8);
                        }
                        if (do_dither) {
                            const uint32_t px_x = uint32_t(ixL + k), px_y = uint32_t(y);
                            const int dth = int((((px_x ^ px_y) & 1u) << 3) | ((px_y & 1u) << 2) | (((px_x ^ px_y) & 2u) << 1) | ((px_y & 2u) >> 1));
                            uint32_t outp = paint_px & 0xff000000u;
                            for (unsigned sh : { 16u, 8u, 0u }) {
                                int vv = int((paint_px >> sh) & 255u) + dth;
                                vv = (vv | m3g_texture238::sar(uint32_t(255 - vv), 31)) & 255;
                                outp |= uint32_t(vv) << sh;
                            }
                            paint_px = outp;
                        }
                        pix[idx_px] = comp_idx == 0 ? paint_px : m3g_span239::composite(pix[idx_px], paint_px, al, comp_idx);
                    }
                    fog_f += uint32_t(fog_step);
                    ++rows_drawn;
                    px_drawn += uint64_t(cnt);
                }
            };

            int yS = imax(m3g_row240::java_f2i(add(yTop, 0.999999f)), ct);
            int yE = imin(m3g_row240::java_f2i(add(yMid, 0.999999f)), cb);
            if (yS < yE) draw_half(0, yS, yE);
            yS = imax(m3g_row240::java_f2i(add(yMid, 0.999999f)), ct);
            yE = imin(m3g_row240::java_f2i(add(yBot, 0.999999f)), cb);
            if (yS < yE) draw_half(1, yS, yE);
        }
        surface->done_rows += rows_drawn;
        surface->done_row_pixels += px_drawn;
    }
};

static bool flush_async(m3g_raster_scope::Boundary) {
    if (!g_async.open) return true;
    const int64_t t0_fl = paint_clock_us();
    const uint64_t ticket = g_async.last_ticket;
    auto surface = g_async.surface;
    if (ticket && p7::pool().enabled()) {
        p7::pool().wait(ticket);
    }
    const auto g_st = g_async.g_stamp;
    const auto t_st = g_async.target_stamp;
    const auto b_st = g_async.backing_stamp;
    const auto c_st = g_async.color_stamp;
    const auto d_st = g_async.depth_stamp;
    const int w = g_async.w, h = g_async.h;
    const uint32_t jobs = g_async.pending_jobs;
    g_async.open = false;
    g_async.last_ticket = 0;
    g_async.pending_jobs = 0;
    m3g_raster_scope::has_pending = !m3g_cpu_raster_bridge::contexts.empty();
    if (!jobs || !surface) return true;
    if (g_st.epoch != resver::g_epoch) return true;
    if (!m3g_gpu_bridge::current(g_st) || !m3g_gpu_bridge::current(c_st) ||
        !m3g_gpu_bridge::current(d_st) || !m3g_gpu_bridge::current(t_st) ||
        (b_st.slot && !m3g_gpu_bridge::current(b_st))) {
        return true;
    }
    const size_t area = size_t(w) * size_t(h);
    auto& colors = VMS_HEAP(g_heap)[c_st.slot].elems;
    auto& depths = VMS_HEAP(g_heap)[d_st.slot].elems;
    if (colors.size() < area || depths.size() < area) return true;
    uint8_t* cv = colors.int_bytes_for_write();
    uint8_t* dv = depths.short_bytes_for_write();
    if (!cv || !dv) return false;
    std::memcpy(cv, surface->surf.colors.data(), area * sizeof(uint32_t));
    std::memcpy(dv, surface->surf.depth.data(), area * sizeof(int16_t));
    VMS_RS(g_m3g_native_triangles) += surface->done_tris;
    VMS_RS(g_m3g_native_pixels) += surface->done_pixels;
    m3g_row240::stats.calls += surface->done_rows;
    m3g_row240::stats.pixels += surface->done_row_pixels;
    stats.submesh_tris += surface->done_tris;
    stats.submesh_rows += surface->done_rows;
    ++stats.async_batches;
    stats.async_tris += surface->done_tris;
    stats.flush_us += uint64_t(paint_clock_us() - t0_fl);
    return true;
}

// Only publish batches that depend on this backing image or own this raster plane.
static void flush_for_resource(int ref) {
    using m3g_raster_scope::Boundary;
    if (g_async.open && (g_async.backing_stamp.slot == ref || g_async.color_stamp.slot == ref ||
                         g_async.depth_stamp.slot == ref)) {
        if (!flush_async(Boundary::Fallback)) die("M3G async target flush failed");
    }
    auto& contexts = m3g_cpu_raster_bridge::contexts;
    for (auto it = contexts.begin(); it != contexts.end();) {
        const auto& c = it->second;
        const auto token = it++->first;
        if (c.backing.slot == ref || c.color.slot == ref || c.depth.slot == ref) {
            if (!m3g_cpu_raster_bridge::flush_one(token, Boundary::Fallback)) die("CPU_RASTER target flush failed");
        }
    }
    if (g_async.open) m3g_raster_scope::has_pending = true;
}

static bool (*prev_scope_flush_all)(m3g_raster_scope::Boundary) = nullptr;
static bool (*prev_scope_flush_one)(uint64_t, m3g_raster_scope::Boundary) = nullptr;
static bool combined_scope_flush_all(m3g_raster_scope::Boundary reason) {
    bool ok = flush_async(reason);
    if (prev_scope_flush_all) ok = prev_scope_flush_all(reason) && ok;
    return ok;
}
static bool combined_scope_flush_one(uint64_t token, m3g_raster_scope::Boundary reason) {
    bool ok = true;
    if (prev_scope_flush_one) ok = prev_scope_flush_one(token, reason);
    if (!token) ok = flush_async(reason) && ok;
    if (g_async.open) m3g_raster_scope::has_pending = true;
    return ok;
}
static const bool async_barriers_installed = []() {
    prev_scope_flush_all = m3g_raster_scope::flush_all_callback;
    prev_scope_flush_one = m3g_raster_scope::flush_callback;
    m3g_raster_scope::flush_all_callback = combined_scope_flush_all;
    m3g_raster_scope::flush_callback = combined_scope_flush_one;
    return true;
}();

static bool open_async_surface(int g, int target, int raster_ref, int depth_ref, int w, int h,
                               const ArrayStorage* raster_arr, const ArrayStorage* depth_arr) {
    if (!async_enabled || !p7::pool().enabled() || VMS_DIAG(g_p1_profile).active || r4::state.active) return false;
    if (w <= 0 || h <= 0 || w > 800 || h > 800 || uint64_t(w) * h > 409600) return false;
    if (!exact(target, "javax/microedition/lcdui/Graphics")) return false;
    auto mapping = VMS_RS(g_gfx_target).find(target);
    if (mapping == VMS_RS(g_gfx_target).end()) return false;
    const int backing = mapping->second;
    if (backing) {
        if (!exact(backing, "javax/microedition/lcdui/Image")) return false;
        const auto& im = VMS_HEAP(g_heap)[backing];
        if (im.width != w || im.height != h) return false;
    } else if (w != VMS_RS(g_screen_w) || h != VMS_RS(g_screen_h)) {
        return false;
    }
    if (g_async.open) {
        if (g_async.g_ref == g && g_async.w == w && g_async.h == h &&
            g_async.color_stamp.slot == raster_ref && g_async.depth_stamp.slot == depth_ref &&
            g_async.target_stamp.slot == target && g_async.backing_stamp.slot == backing &&
            m3g_gpu_bridge::current(g_async.g_stamp) && m3g_gpu_bridge::current(g_async.color_stamp) &&
            m3g_gpu_bridge::current(g_async.depth_stamp) && m3g_gpu_bridge::current(g_async.target_stamp) &&
            (!backing || m3g_gpu_bridge::current(g_async.backing_stamp))) {
            return true;
        }
        if (!flush_async(m3g_raster_scope::Boundary::Fallback)) return false;
    }
    const size_t area = size_t(w) * size_t(h);
    const uint8_t* cb = raster_arr->int_bytes_for_read();
    const uint8_t* db = depth_arr->short_bytes_for_read();
    if (!cb || !db) return false;
    if (!g_async.surface || g_async.surface.use_count() > 1) {
        g_async.surface = std::make_shared<AsyncSurface>();
    }
    auto& as = *g_async.surface;
    as.surf.width = w;
    as.surf.height = h;
    as.surf.colors.resize(area);
    as.surf.depth.resize(area);
    std::memcpy(as.surf.colors.data(), cb, area * sizeof(uint32_t));
    std::memcpy(as.surf.depth.data(), db, area * sizeof(int16_t));
    as.done_tris = 0; as.done_pixels = 0; as.done_rows = 0; as.done_row_pixels = 0;

    g_async.g_ref = g; g_async.w = w; g_async.h = h;
    g_async.g_stamp = m3g_gpu_bridge::stamp(g);
    g_async.target_stamp = m3g_gpu_bridge::stamp(target);
    g_async.backing_stamp = backing ? m3g_gpu_bridge::stamp(backing) : m3g_gpu_bridge::Stamp{};
    g_async.color_stamp = m3g_gpu_bridge::stamp(raster_ref);
    g_async.depth_stamp = m3g_gpu_bridge::stamp(depth_ref);
    g_async.last_ticket = 0;
    g_async.pending_jobs = 0;
    g_async.open = true;
    m3g_raster_scope::has_pending = true;
    return true;
}

static bool try_render_submesh(const Value* a, int n) {
    if (n != 7) return false;
    const int64_t t0_sub = paint_clock_us();
    const int g = a[0].ref, vb = a[1].ref, ib = a[2].ref, app = a[3].ref, tr_arg = a[4].ref;
    const int scope = a[5].i, alpha_factor = a[6].i;
    if (!exact(g, "javax/microedition/m3g/Graphics3D")) { ++stats.submesh_decline; return false; }
    if (!vb || !ib || !app) { ++stats.submesh_decline; return false; } // preserve Java NPE

    const int target = reference(g, "target", "Ljava/lang/Object;");
    const int cam = reference(g, "currCam", "Ljavax/microedition/m3g/Camera;");
    if (!target || !cam) {
        if (Value* af = field(g, "currAlphaFactor", "I")) *af = Value::of_i(alpha_factor);
        ++stats.submesh_ok;
        return true;
    }
    if (!exact(vb, "javax/microedition/m3g/VertexBuffer") ||
        !exact(ib, "javax/microedition/m3g/TriangleStripArray") ||
        !exact(app, "javax/microedition/m3g/Appearance") ||
        !exact(cam, "javax/microedition/m3g/Camera") ||
        (tr_arg && !exact(tr_arg, "javax/microedition/m3g/Transform"))) {
        ++stats.submesh_decline;
        return false;
    }

    int cam_scope = 0;
    if (!integer(cam, "scope", "I", cam_scope)) { ++stats.submesh_decline; return false; }
    if ((scope & cam_scope) == 0) {
        if (Value* af = field(g, "currAlphaFactor", "I")) *af = Value::of_i(alpha_factor);
        ++stats.submesh_ok;
        return true;
    }

    int hints = 0;
    if (!integer(g, "hints", "I", hints) || (hints & 2) != 0) { // ANTIALIAS stays Java
        ++stats.submesh_decline;
        return false;
    }
    if (alpha_factor < 0 || alpha_factor > 256) { ++stats.submesh_decline; return false; }

    // Target surface & viewport/clip state.
    const int g_cid = VMS_HEAP(g_heap)[g].cls;
    int w = 0, h = 0;
    if (!m3g_gpu_bridge::static_integer(g_cid, "canvasWidth", w) ||
        !m3g_gpu_bridge::static_integer(g_cid, "canvasHeight", h) ||
        w <= 0 || h <= 0 || w > 1024 || h > 1024 || int64_t(w) * h > INT32_MAX) {
        ++stats.submesh_decline;
        return false;
    }
    int ox = 0, oy = 0, vx = 0, vy = 0, vw = 0, vh = 0, cl = 0, ct = 0, cr = 0, cb = 0, depth_en = 0;
    float near_d = 0.0f, far_d = 1.0f;
    if (!integer(g, "originX", "I", ox) || !integer(g, "originY", "I", oy) ||
        !integer(g, "viewx", "I", vx) || !integer(g, "viewy", "I", vy) ||
        !integer(g, "vieww", "I", vw) || !integer(g, "viewh", "I", vh) ||
        !integer(g, "viewClipL", "I", cl) || !integer(g, "viewClipT", "I", ct) ||
        !integer(g, "viewClipR", "I", cr) || !integer(g, "viewClipB", "I", cb) ||
        !integer(g, "depthEnabled", "Z", depth_en) ||
        !real(g, "near", near_d) || !real(g, "far", far_d)) {
        ++stats.submesh_decline;
        return false;
    }
    if (vw <= 0 || vh <= 0 || cl < 0 || ct < 0 || cr < cl || cb < ct || cr > vw || cb > vh) {
        ++stats.submesh_decline;
        return false;
    }
    if (cl < cr && ct < cb) {
        const int64_t x0 = int64_t(ox) + vx + cl, y0 = int64_t(oy) + vy + ct;
        const int64_t x1 = int64_t(ox) + vx + cr, y1 = int64_t(oy) + vy + cb;
        if (x0 < 0 || y0 < 0 || x1 > w || y1 > h) { ++stats.submesh_decline; return false; }
    }

    const int raster_ref = reference(g, "rasterData", "[I");
    const int depth_ref = reference(g, "depthBuffer", "[S");
    const size_t area = size_t(w) * size_t(h);
    ArrayStorage* raster_arr = m3g_array(raster_ref, "[I", area);
    ArrayStorage* depth_arr = m3g_array(depth_ref, "[S", area);
    if (!raster_arr || !depth_arr || raster_ref == depth_ref) { ++stats.submesh_decline; return false; }

    // CompositingMode, PolygonMode, Material, Fog.
    int comp = reference(app, "compositingMode", "Ljavax/microedition/m3g/CompositingMode;");
    if (!comp) comp = reference(g, "defaultCompositing", "Ljavax/microedition/m3g/CompositingMode;");
    if (!exact(comp, "javax/microedition/m3g/CompositingMode")) { ++stats.submesh_decline; return false; }
    int comp_blend = 68, cw = 1, aw = 1, dt = 1, dw = 1;
    float alpha_thresh_f = 0.0f, depth_factor = 0.0f, depth_units = 0.0f;
    if (!integer(comp, "blending", "I", comp_blend) || comp_blend < 64 || comp_blend > 68 ||
        !integer(comp, "colorWrite", "Z", cw) || !integer(comp, "alphaWrite", "Z", aw) ||
        !integer(comp, "depthTest", "Z", dt) || !integer(comp, "depthWrite", "Z", dw) ||
        !real(comp, "alphaThreshold", alpha_thresh_f) ||
        !real(comp, "depthOffsetFactor", depth_factor) ||
        !real(comp, "depthOffsetUnits", depth_units)) {
        ++stats.submesh_decline;
        return false;
    }

    const int mat = reference(app, "material", "Ljavax/microedition/m3g/Material;");
    if (mat && !exact(mat, "javax/microedition/m3g/Material")) { ++stats.submesh_decline; return false; }
    const int pm = reference(app, "polygonMode", "Ljavax/microedition/m3g/PolygonMode;");
    int shading_mode = 165, cull_mode = 160, winding = 168, two_sided = 0, local_cam = 0, persp_pm = 0;
    if (pm) {
        if (!exact(pm, "javax/microedition/m3g/PolygonMode") ||
            !integer(pm, "shading", "I", shading_mode) ||
            !integer(pm, "culling", "I", cull_mode) ||
            !integer(pm, "winding", "I", winding) ||
            !integer(pm, "twoSidedLighting", "Z", two_sided) ||
            !integer(pm, "localCameraLighting", "Z", local_cam) ||
            !integer(pm, "perspectiveCorrection", "Z", persp_pm)) {
            ++stats.submesh_decline;
            return false;
        }
    }

    const int fog = reference(app, "fog", "Ljavax/microedition/m3g/Fog;");
    int fog_mode = 0, fog_color = 0;
    float fog_near = 0.0f, fog_far = 1.0f, fog_density = 0.0f;
    if (fog) {
        if (!exact(fog, "javax/microedition/m3g/Fog") ||
            !integer(fog, "mode", "I", fog_mode) || (fog_mode != 80 && fog_mode != 81) ||
            !integer(fog, "color", "I", fog_color) ||
            !real(fog, "near", fog_near) || !real(fog, "far", fog_far) || !real(fog, "density", fog_density)) {
            ++stats.submesh_decline;
            return false;
        }
    }

    // Camera projection (exact Camera.computeMatrix).
    int proj_mode = 48, cam_dirty = 0;
    if (!integer(cam, "projMode", "I", proj_mode) || (proj_mode != 48 && proj_mode != 49 && proj_mode != 50) ||
        !integer(cam, "dirtyMatrix", "Z", cam_dirty)) {
        ++stats.submesh_decline;
        return false;
    }
    const int cam_params_ref = reference(cam, "params", "[F");
    const int cam_proj_ref = reference(cam, "projMatrix", "[F");
    const int g_proj_tr = reference(g, "projectionMatrix", "Ljavax/microedition/m3g/Transform;");
    if (!exact(g_proj_tr, "javax/microedition/m3g/Transform")) { ++stats.submesh_decline; return false; }
    const int g_proj_ref = xform_matrix_ref(g_proj_tr);
    ArrayStorage* cam_proj_arr = m3g_array(cam_proj_ref, "[F", 16);
    ArrayStorage* g_proj_arr = m3g_array(g_proj_ref, "[F", 16);
    if (!cam_proj_arr || !g_proj_arr || cam_params_ref == cam_proj_ref || cam_params_ref == g_proj_ref || cam_proj_ref == g_proj_ref) {
        ++stats.submesh_decline;
        return false;
    }
    float proj_m[16] = {};
    if (proj_mode != 48) {
        float cp[4];
        if (!read_f32_array(cam_params_ref, 4, cp) || cp[2] == cp[3]) { ++stats.submesh_decline; return false; }
        if (cam_dirty) {
            float ch = cp[0];
            if (proj_mode == 50) {
                const float angle = divf(mul(cp[0], 0.017453292f), 2.0f);
                const float cosine = float(std::cos(double(angle)));
                if (cosine == 0.0f) { ++stats.submesh_decline; return false; }
                ch = divf(float(std::sin(double(angle))), cosine);
            }
            const float cw_p = mul(cp[1], ch), cd = sub(cp[3], cp[2]), cb_p = add(cp[2], cp[3]);
            if (!std::isfinite(ch) || !std::isfinite(cw_p) || !std::isfinite(cd) || !std::isfinite(cb_p) ||
                ch == 0.0f || cw_p == 0.0f || cd == 0.0f) {
                ++stats.submesh_decline;
                return false;
            }
            if (proj_mode == 49) {
                proj_m[0] = divf(2.0f, cw_p); proj_m[5] = divf(2.0f, ch);
                proj_m[10] = divf(-2.0f, cd); proj_m[11] = divf(-cb_p, cd); proj_m[15] = 1.0f;
            } else {
                proj_m[0] = divf(1.0f, cw_p); proj_m[5] = divf(1.0f, ch);
                proj_m[10] = divf(-cb_p, cd); proj_m[11] = divf(mul(mul(-2.0f, cp[2]), cp[3]), cd); proj_m[14] = -1.0f;
            }
            for (float f : proj_m) if (!std::isfinite(f)) { ++stats.submesh_decline; return false; }
        } else {
            if (!read_f32_array(cam_proj_ref, 16, proj_m)) { ++stats.submesh_decline; return false; }
        }
    } else {
        if (!read_f32_array(cam_proj_ref, 16, proj_m)) { ++stats.submesh_decline; return false; }
    }

    const bool perspective = (fog != 0) || (persp_pm != 0 && proj_mode != 49);

    // Positions, indices, colors.
    const int pos_va = reference(vb, "positions", "Ljavax/microedition/m3g/VertexArray;");
    ArrayStorage* pos_arr = nullptr;
    int nv = 0, pos_c = 0, pos_t = 0;
    if (!m3g_mesh242::vertex(pos_va, pos_arr, nv, pos_c, pos_t) || (pos_c != 2 && pos_c != 3)) {
        ++stats.submesh_decline;
        return false;
    }
    float pos_scale = 0.0f, pos_bias[3] = {};
    if (!real(vb, "positionScale", pos_scale) || !read_f32_array(reference(vb, "positionBias", "[F"), 3, pos_bias)) {
        ++stats.submesh_decline;
        return false;
    }
    ArrayStorage* indices_arr = m3g_array(reference(ib, "indices", "[I"), "[I", 0);
    if (!indices_arr) { ++stats.submesh_decline; return false; }
    const int total_tris = int(indices_arr->size() / 3);
    const uint8_t* idx_in = indices_arr->int_bytes_for_read();
    if (!idx_in) { ++stats.submesh_decline; return false; }
    for (int i = 0; i < total_tris * 3; ++i) {
        const int vi = ArrayStorage::load_i32(idx_in, size_t(i));
        if (vi < 0 || vi >= nv) { ++stats.submesh_decline; return false; }
    }

    const int colors_va = reference(vb, "colors", "Ljavax/microedition/m3g/VertexArray;");
    ArrayStorage* col_arr = nullptr;
    int col_nv = 0, col_nc = 0, col_nt = 0;
    if (colors_va) {
        if (!m3g_mesh242::vertex(colors_va, col_arr, col_nv, col_nc, col_nt) ||
            col_nt != 1 || (col_nc != 3 && col_nc != 4) || col_nv < nv) {
            ++stats.submesh_decline;
            return false;
        }
    }
    int def_color = 0;
    if (!integer(vb, "defaultColor", "I", def_color)) { ++stats.submesh_decline; return false; }

    // Texture units.
    ArrayStorage* app_tex = m3g_array(reference(app, "textures", "[Ljavax/microedition/m3g/Texture2D;"), "[Ljavax/microedition/m3g/Texture2D;", 4);
    ArrayStorage* vb_tc = m3g_array(reference(vb, "texCoords", "[Ljavax/microedition/m3g/VertexArray;"), "[Ljavax/microedition/m3g/VertexArray;", 4);
    ArrayStorage* vb_tsc = m3g_array(reference(vb, "texCoordScale", "[F"), "[F", 4);
    ArrayStorage* vb_tbi = m3g_array(reference(vb, "texCoordBias", "[[F"), "[[F", 4);
    const int g_tsb_ref = reference(g, "texScaleBias", "[F");
    ArrayStorage* g_tsb_arr = m3g_array(g_tsb_ref, "[F", 4);
    if (!app_tex || !vb_tc || !vb_tsc || !vb_tbi || !g_tsb_arr) { ++stats.submesh_decline; return false; }
    float tsb[4] = {};
    if (!read_f32_array(g_tsb_ref, 4, tsb)) { ++stats.submesh_decline; return false; }

    struct UnitSetup {
        int tex_ref = 0;
        int base_pix_ref = 0;
        int mip_pix_refs[m3g_span239::MaxLevels] = {};
        m3g_raster::Texture fast_tex;
        ArrayStorage* fast_pixels = nullptr;
        const uint8_t* fast_pix_in = nullptr;
        m3g_span239::TextureUnit scan_unit;
    };
    UnitSetup units[4];
    thread_local std::vector<float> tl_tex_verts[4];
    int active_units = 0;
    bool all_level_208 = true;
    const uint8_t* vb_tsc_b = vb_tsc->float_bytes_for_read();

    for (int i = 0; i < 4; ++i) {
        const int tref = app_tex->get_ref_fast(size_t(i));
        const int tcref = tref ? vb_tc->get_ref_fast(size_t(i)) : 0;
        if (!tref || !tcref) continue;
        if (!exact(tref, "javax/microedition/m3g/Texture2D")) { ++stats.submesh_decline; return false; }
        const int iref = reference(tref, "texImage", "Ljavax/microedition/m3g/Image2D;");
        if (!exact(iref, "javax/microedition/m3g/Image2D")) { ++stats.submesh_decline; return false; }

        ArrayStorage* tc_arr = nullptr;
        int tc_nv = 0, tc_c = 0, tc_t = 0;
        if (!m3g_mesh242::vertex(tcref, tc_arr, tc_nv, tc_c, tc_t) || tc_nv != nv || (tc_c != 2 && tc_c != 3)) {
            ++stats.submesh_decline;
            return false;
        }
        tsb[0] = ArrayStorage::load_f32(vb_tsc_b, size_t(i));
        if (!std::isfinite(tsb[0])) { ++stats.submesh_decline; return false; }
        const int bi_ref = vb_tbi->get_ref_fast(size_t(i));
        if (bi_ref) {
            if (!read_f32_array(bi_ref, size_t(tc_c), &tsb[1])) { ++stats.submesh_decline; return false; }
        }

        int ws = 0, wt = 0, tblend = 0, tbcol = 0, ifilt = 0, lfilt = 0, npot = 0;
        int iw = 0, ih = 0, ifmt = 0, ipot = 0, ishift = 0;
        if (!integer(tref, "wraps", "I", ws) || (ws != 240 && ws != 241) ||
            !integer(tref, "wrapt", "I", wt) || (wt != 240 && wt != 241) ||
            !integer(tref, "blending", "I", tblend) || tblend < 224 || tblend > 228 ||
            !integer(tref, "blendColor", "I", tbcol) ||
            !integer(tref, "imageFilter", "I", ifilt) || (ifilt != 209 && ifilt != 210) ||
            !integer(tref, "levelFilter", "I", lfilt) || (lfilt != 208 && lfilt != 209 && lfilt != 210) ||
            !integer(tref, "isNPOT", "Z", npot) ||
            !integer(iref, "width", "I", iw) || !integer(iref, "height", "I", ih) ||
            !integer(iref, "format", "I", ifmt) || ifmt < 96 || ifmt > 100 ||
            !integer(iref, "isPOT", "Z", ipot) || !integer(iref, "widthShift", "I", ishift) ||
            iw <= 0 || ih <= 0 || iw > 1024 || ih > 1024) {
            ++stats.submesh_decline;
            return false;
        }
        if (ipot && (ishift < 0 || ishift > 10 || (1 << ishift) != iw)) { ++stats.submesh_decline; return false; }
        const int pix_ref = reference(iref, "image", "[I");
        if (pix_ref == raster_ref) { ++stats.submesh_decline; return false; }
        ArrayStorage* pix_arr = m3g_array(pix_ref, "[I", size_t(iw) * size_t(ih));
        if (!pix_arr) { ++stats.submesh_decline; return false; }
        const uint8_t* pix_in = pix_arr->int_bytes_for_read();
        if (!pix_in) { ++stats.submesh_decline; return false; }

        auto& u = units[active_units];
        u.tex_ref = tref;
        u.base_pix_ref = pix_ref;
        u.fast_tex.width = iw; u.fast_tex.height = ih; u.fast_tex.format = ifmt;
        u.fast_tex.mode = tblend; u.fast_tex.color = tbcol;
        u.fast_tex.linear = (ifilt == 209); u.fast_tex.repeatS = (ws == 241); u.fast_tex.repeatT = (wt == 241);
        u.fast_pixels = pix_arr;
        u.fast_pix_in = pix_in;

        u.scan_unit.base.pixels = pix_arr;
        u.scan_unit.base.pix_bytes = pix_in;
        u.scan_unit.base.w = iw; u.scan_unit.base.h = ih; u.scan_unit.base.shift = ishift;
        u.scan_unit.sampler.w = iw; u.scan_unit.sampler.h = ih; u.scan_unit.sampler.shift = ishift;
        u.scan_unit.sampler.linear = (ifilt == 209);
        u.scan_unit.sampler.rs = (ws == 241); u.scan_unit.sampler.rt = (wt == 241);
        u.scan_unit.sampler.wrapper = (!u.scan_unit.sampler.rs && !u.scan_unit.sampler.rt) ? 2 : (!npot ? 1 : 3);
        u.scan_unit.sampler.blend = map_tex_blender(tblend, ifmt);
        u.scan_unit.sampler.blendColor = uint32_t(tbcol);
        u.scan_unit.mip = (lfilt == 208) ? 0 : (lfilt == 210 ? 1 : 2);
        u.scan_unit.level_count = 0;

        if (lfilt != 208) {
            all_level_208 = false;
            ArrayStorage* mips = m3g_array(reference(tref, "mipmaps", "[Ljavax/microedition/m3g/Image2D;"), "[Ljavax/microedition/m3g/Image2D;", 1);
            if (!mips || mips->size() > m3g_span239::MaxLevels) { ++stats.submesh_decline; return false; }
            u.scan_unit.level_count = int(mips->size());
            for (int lv = 0; lv < u.scan_unit.level_count; ++lv) {
                const int lref = mips->get_ref_fast(size_t(lv));
                int lw = 0, lh = 0, lpot = 0, lsh = 0;
                if (!exact(lref, "javax/microedition/m3g/Image2D") ||
                    !integer(lref, "width", "I", lw) || !integer(lref, "height", "I", lh) ||
                    !integer(lref, "isPOT", "Z", lpot) || !integer(lref, "widthShift", "I", lsh) ||
                    lw < 1 || lh < 1 || lw > 1024 || lh > 1024) {
                    ++stats.submesh_decline;
                    return false;
                }
                const int dsh = ishift - lsh;
                if (dsh < 0 || dsh > 30) { ++stats.submesh_decline; return false; }
                const int lp_ref = reference(lref, "image", "[I");
                if (lp_ref == raster_ref) { ++stats.submesh_decline; return false; }
                ArrayStorage* lp_arr = m3g_array(lp_ref, "[I", size_t(lw) * size_t(lh));
                if (!lp_arr || !lp_arr->int_bytes_for_read()) { ++stats.submesh_decline; return false; }
                u.mip_pix_refs[lv] = lp_ref;
                u.scan_unit.levels[lv].pixels = lp_arr;
                u.scan_unit.levels[lv].pix_bytes = lp_arr->int_bytes_for_read();
                u.scan_unit.levels[lv].w = lw; u.scan_unit.levels[lv].h = lh; u.scan_unit.levels[lv].shift = lsh;
            }
        }

        float tm[16], tcomp[16];
        identity_core(tm);
        post_scale(tm, float(iw), float(ih), 1.0f);
        if (!composite_core(tref, tcomp)) { ++stats.submesh_decline; return false; }
        multiply_core(tm, tcomp, tm);
        post_translate(tm, &tsb[1]);
        post_scale(tm, tsb[0], tsb[0], tsb[0]);
        xform_vertex_array_to_vec(tc_arr, nv, tc_c, tc_t, tm, 1.0f, tl_tex_verts[active_units]);
        ++active_units;
    }

    const bool has_tex = active_units > 0;
    const bool use_fast_raster = (!fog && !(hints & 4) && all_level_208);
    float inv_span[9] = {};
    if (!use_fast_raster) {
        if (!VMS_RS(g_m3g_row240_enabled) || !VMS_RS(g_m3g_texture238_enabled)) {
            ++stats.submesh_decline;
            return false;
        }
        if (perspective) {
            Value* tbl = m3g_texture238::stat(g_cid, 19, "INV_SPAN_TABLE", "[F");
            ArrayStorage* tv = tbl ? m3g_array(tbl->ref, "[F", 9) : nullptr;
            if (!tv || !tv->float_bytes_for_read()) { ++stats.submesh_decline; return false; }
            const uint8_t* tb = tv->float_bytes_for_read();
            for (int i = 1; i <= 8; ++i) inv_span[i] = ArrayStorage::load_f32(tb, size_t(i));
        }
    }

    // Model-view matrix.
    float mv[16], cam_inv_m[16];
    identity_core(mv);
    const int cam_inv_ref = reference(g, "currCamTransInv", "Ljavax/microedition/m3g/Transform;");
    const bool has_cam_inv = (cam_inv_ref != 0);
    if (has_cam_inv) {
        if (!read_matrix_fast(cam_inv_ref, cam_inv_m)) { ++stats.submesh_decline; return false; }
        multiply_core(mv, cam_inv_m, mv);
    }
    if (tr_arg) {
        float tr_m[16];
        if (!read_matrix_fast(tr_arg, tr_m)) { ++stats.submesh_decline; return false; }
        multiply_core(mv, tr_m, mv);
    }

    // Normals & eye-space positions.
    const int norm_va = reference(vb, "normals", "Ljavax/microedition/m3g/VertexArray;");
    ArrayStorage* norm_arr = nullptr;
    int norm_nv = 0, norm_nc = 0, norm_nt = 0;
    float normal_m[16];
    thread_local std::vector<float> tl_eye_pos;
    if (norm_va && mat) {
        if (!m3g_mesh242::vertex(norm_va, norm_arr, norm_nv, norm_nc, norm_nt) || norm_nv < nv || norm_nc != 3) {
            ++stats.submesh_decline;
            return false;
        }
        if (!inverse_core(mv, normal_m)) {
            identity_core(normal_m);
        } else {
            std::swap(normal_m[1], normal_m[4]); std::swap(normal_m[2], normal_m[8]);
            std::swap(normal_m[3], normal_m[12]); std::swap(normal_m[6], normal_m[9]);
            std::swap(normal_m[7], normal_m[13]); std::swap(normal_m[11], normal_m[14]);
        }
        float eye_m[16];
        std::memcpy(eye_m, mv, 64);
        post_translate(eye_m, pos_bias);
        post_scale(eye_m, pos_scale, pos_scale, pos_scale);
        xform_vertex_array_to_vec(pos_arr, nv, pos_c, pos_t, eye_m, 1.0f, tl_eye_pos);
    }

    // Lights.
    int num_lights = 0, lights_vec = 0, num_ltrans = 0, ltrans_vec = 0;
    const int lights_wrap = reference(g, "currLights", "Ljavax/microedition/m3g/M3GVector;");
    const int ltrans_wrap = reference(g, "currLightTrans", "Ljavax/microedition/m3g/M3GVector;");
    ArrayStorage* lights_arr = nullptr;
    ArrayStorage* ltrans_arr = nullptr;
    if (lights_wrap) {
        lights_arr = read_m3g_vector(lights_wrap, num_lights, lights_vec);
        if (!lights_arr || num_lights > 32) { ++stats.submesh_decline; return false; }
        if (num_lights > 0) {
            ltrans_arr = read_m3g_vector(ltrans_wrap, num_ltrans, ltrans_vec);
            if (!ltrans_arr || num_ltrans < num_lights) { ++stats.submesh_decline; return false; }
        }
    }

    const bool has_lighting = (norm_va != 0 && mat != 0 && num_lights > 0);
    const bool has_colors = has_lighting || (colors_va != 0);

    struct LightInfo {
        int mode;
        bool enabled;
        float r, g, b, pos[3], dir[3], constant, linear, quadratic, cutoff, exponent;
    };
    LightInfo light_info[32];
    float mat_c[13] = {};
    int mat_alpha = 255;
    int mat_tracking = 0;

    if (has_lighting) {
        int m_amb = 0, m_dif = 0, m_spe = 0, m_emi = 0;
        float m_shi = 0.0f;
        if (!integer(mat, "ambientColor", "I", m_amb) || !integer(mat, "diffuseColor", "I", m_dif) ||
            !integer(mat, "specularColor", "I", m_spe) || !integer(mat, "emissiveColor", "I", m_emi) ||
            !real(mat, "shininess", m_shi) || !integer(mat, "tracking", "Z", mat_tracking)) {
            ++stats.submesh_decline;
            return false;
        }
        constexpr float kInv255 = 0.003921569f;
        mat_c[0] = mul(float((uint32_t(m_amb) >> 16) & 255u), kInv255);
        mat_c[1] = mul(float((uint32_t(m_dif) >> 16) & 255u), kInv255);
        mat_c[2] = mul(float((uint32_t(m_spe) >> 16) & 255u), kInv255);
        mat_c[3] = mul(float((uint32_t(m_emi) >> 16) & 255u), kInv255);
        mat_c[4] = mul(float((uint32_t(m_amb) >> 8) & 255u), kInv255);
        mat_c[5] = mul(float((uint32_t(m_dif) >> 8) & 255u), kInv255);
        mat_c[6] = mul(float((uint32_t(m_spe) >> 8) & 255u), kInv255);
        mat_c[7] = mul(float((uint32_t(m_emi) >> 8) & 255u), kInv255);
        mat_c[8] = mul(float(uint32_t(m_amb) & 255u), kInv255);
        mat_c[9] = mul(float(uint32_t(m_dif) & 255u), kInv255);
        mat_c[10] = mul(float(uint32_t(m_spe) & 255u), kInv255);
        mat_c[11] = mul(float(uint32_t(m_emi) & 255u), kInv255);
        mat_c[12] = m_shi;
        mat_alpha = int(uint32_t(m_dif) >> 24);

        for (int l = 0; l < num_lights; ++l) {
            const int lref = lights_arr->get_ref_fast(size_t(l));
            const int ltref = ltrans_arr->get_ref_fast(size_t(l));
            auto& d = light_info[l];
            if (!lref) { d.enabled = false; continue; }
            if (!exact(lref, "javax/microedition/m3g/Light")) { ++stats.submesh_decline; return false; }
            int lren = 0, lscope = 0;
            if (!integer(lref, "rendering", "Z", lren) || !integer(lref, "scope", "I", lscope)) {
                ++stats.submesh_decline;
                return false;
            }
            d.enabled = (lren != 0) && ((lscope & scope) != 0);
            if (!d.enabled) continue;
            int lcol = 0; float lint = 0.0f;
            if (!integer(lref, "mode", "I", d.mode) || !integer(lref, "color", "I", lcol) ||
                !real(lref, "intensity", lint) || !real(lref, "constant", d.constant) ||
                !real(lref, "linear", d.linear) || !real(lref, "quadratic", d.quadratic) ||
                !real(lref, "cutoffCos", d.cutoff) || !real(lref, "exponent", d.exponent)) {
                ++stats.submesh_decline;
                return false;
            }
            d.r = mul(mul(float((uint32_t(lcol) >> 16) & 255u), kInv255), lint);
            d.g = mul(mul(float((uint32_t(lcol) >> 8) & 255u), kInv255), lint);
            d.b = mul(mul(float(uint32_t(lcol) & 255u), kInv255), lint);

            float ltr[16];
            identity_core(ltr);
            if (has_cam_inv) multiply_core(ltr, cam_inv_m, ltr);
            if (ltref) {
                float lm[16];
                if (!read_matrix_fast(ltref, lm)) { ++stats.submesh_decline; return false; }
                multiply_core(ltr, lm, ltr);
            }
            for (int j = 0; j < 3; ++j) {
                d.pos[j] = m3g_float::dot4(ltr[4 * j], 0.0f, ltr[4 * j + 1], 0.0f, ltr[4 * j + 2], 0.0f, ltr[4 * j + 3], 1.0f);
                d.dir[j] = m3g_float::dot4(ltr[4 * j], 0.0f, ltr[4 * j + 1], 0.0f, ltr[4 * j + 2], -1.0f, ltr[4 * j + 3], 0.0f);
            }
            const float dl = invsqrt(dot(d.dir[0], d.dir[0], d.dir[1], d.dir[1], d.dir[2], d.dir[2]), true);
            if (dl > 0.0f) {
                for (int j = 0; j < 3; ++j) d.dir[j] = mul(d.dir[j], dl);
            }
        }
    }

    // Clip-space vertex transform.
    float clip_m[16];
    identity_core(clip_m);
    multiply_core(clip_m, proj_m, clip_m);
    multiply_core(clip_m, mv, clip_m);
    post_translate(clip_m, pos_bias);
    post_scale(clip_m, pos_scale, pos_scale, pos_scale);
    thread_local std::vector<float> tl_vert_clip;
    xform_vertex_array_to_vec(pos_arr, nv, pos_c, pos_t, clip_m, 1.0f, tl_vert_clip);

    // Viewport transform matrix.
    float vp_tr[16];
    identity_core(vp_tr);
    const float z_scale = mul(mul(0.5f, sub(far_d, near_d)), 32200.0f);
    if (z_scale != 0.0f) {
        post_scale(vp_tr, mul(float(vw), 0.5f), mul(float(-vh), 0.5f), z_scale);
        const float vt[3] = { 1.0f, -1.0f, add(1.0f, divf(mul(near_d, 32200.0f), z_scale)) };
        post_translate(vp_tr, vt);
    } else {
        const float vt0[3] = { 0.0f, 0.0f, mul(near_d, 32200.0f) };
        post_translate(vp_tr, vt0);
        post_scale(vp_tr, mul(float(vw), 0.5f), mul(float(-vh), 0.5f), 0.0f);
        const float vt1[3] = { 1.0f, -1.0f, 0.0f };
        post_translate(vp_tr, vt1);
    }

    // Fused assembly + lighting + near-plane clip + fan emit.
    thread_local std::vector<CompactTri> tl_tris;
    tl_tris.clear();
    if (tl_tris.capacity() < size_t(total_tris) * 2) tl_tris.reserve(size_t(total_tris) * 2);

    const float* vc = tl_vert_clip.data();
    const float* ep = has_lighting ? tl_eye_pos.data() : nullptr;
    const uint8_t* norm_in = has_lighting ? norm_arr->fast_data() : nullptr;
    const uint8_t* col_in = colors_va ? col_arr->read_bytes() : nullptr;
    const bool clockwise = (winding == 169);

    int last_i0 = -1, last_i1 = -1, last_i2 = -1;
    int32_t last_c0 = 0, last_c1 = 0, last_c2 = 0;
    uint64_t gathered_n = 0, culled_n = 0, lit_calls = 0, lit_verts = 0, lit_visits = 0;

    for (int tri_id = 0; tri_id < total_tris; ++tri_id) {
        const int tri_off = tri_id * 3;
        const int i0 = ArrayStorage::load_i32(idx_in, size_t(tri_off));
        const int i1 = ArrayStorage::load_i32(idx_in, size_t(tri_off + 1));
        const int i2 = ArrayStorage::load_i32(idx_in, size_t(tri_off + 2));
        const int idxs[3] = { i0, i1, i2 };

        float inV[12];
        std::memcpy(&inV[0], vc + size_t(i0) * 4, 16);
        std::memcpy(&inV[4], vc + size_t(i1) * 4, 16);
        std::memcpy(&inV[8], vc + size_t(i2) * 4, 16);

        const float ea = sub(mul(inV[0], inV[5]), mul(inV[1], inV[4]));
        const float eb = sub(mul(inV[4], inV[9]), mul(inV[5], inV[8]));
        const float ec = sub(mul(inV[8], inV[1]), mul(inV[9], inV[0]));
        const bool ccw = add(add(mul(ea, inV[11]), mul(eb, inV[3])), mul(ec, inV[7])) > 0.0f;
        const bool is_front = clockwise ^ ccw;
        if ((cull_mode == 160 && !is_front) || (cull_mode == 161 && is_front)) { ++culled_n; continue; }
        bool outside = false;
        for (int axis = 0; axis < 3; ++axis) {
            if ((inV[axis] < -inV[3] && inV[4 + axis] < -inV[7] && inV[8 + axis] < -inV[11]) ||
                (inV[axis] > inV[3] && inV[4 + axis] > inV[7] && inV[8 + axis] > inV[11])) {
                outside = true;
                break;
            }
        }
        if (outside) { ++culled_n; continue; }
        ++gathered_n;

        float inT[4][12];
        if (has_tex) {
            for (int u = 0; u < active_units; ++u) {
                const float* tv = tl_tex_verts[u].data();
                std::memcpy(&inT[u][0], tv + size_t(i0) * 4, 16);
                std::memcpy(&inT[u][4], tv + size_t(i1) * 4, 16);
                std::memcpy(&inT[u][8], tv + size_t(i2) * 4, 16);
            }
        }

        int32_t inC[3];
        if (col_in) {
            for (int j = 0; j < 3; ++j) {
                const size_t off = size_t(idxs[j]) * size_t(col_nc);
                uint32_t pk = col_nc == 3 ? 0xff000000u : (uint32_t(col_in[off + 3]) << 24);
                pk |= (uint32_t(col_in[off]) << 16) | (uint32_t(col_in[off + 1]) << 8) | uint32_t(col_in[off + 2]);
                inC[j] = int_bits(pk);
            }
        } else {
            inC[0] = inC[1] = inC[2] = def_color;
        }

        if (has_lighting) {
            ++lit_calls;
            const bool flip_n = (two_sided != 0) && !is_front;
            const int prev_i[3] = { last_i0, last_i1, last_i2 };
            const int32_t prev_c[3] = { last_c0, last_c1, last_c2 };
            for (int v = (shading_mode == 164 ? 2 : 0); v <= 2; ++v) {
                if (shading_mode != 164) {
                    bool reused = false;
                    for (int j = 0; j < 3; ++j) {
                        if (idxs[v] == prev_i[j]) { inC[v] = prev_c[j]; reused = true; break; }
                    }
                    if (reused) continue;
                }
                if (mat_tracking) {
                    const uint32_t col = uint32_t(inC[v]);
                    mat_alpha = int(col >> 24);
                    for (int j = 0; j < 3; ++j) {
                        const float cc = mul(float((col >> (16 - 8 * j)) & 255u), 0.003921569f);
                        mat_c[4 * j] = mat_c[4 * j + 1] = cc;
                    }
                }
                float srcn[3];
                const size_t noff = size_t(idxs[v]) * 3;
                if (norm_nt == 1) {
                    for (int j = 0; j < 3; ++j) srcn[j] = mul(float(ArrayStorage::load_i8(norm_in, noff + j)), 0.007874016f);
                } else {
                    for (int j = 0; j < 3; ++j) srcn[j] = mul(float(ArrayStorage::load_i16(norm_in, noff + j)), 3.051851E-5f);
                }
                float nrm[3];
                for (int j = 0; j < 3; ++j) nrm[j] = dot(normal_m[j * 4], srcn[0], normal_m[j * 4 + 1], srcn[1], normal_m[j * 4 + 2], srcn[2]);
                const float nlen = dot(nrm[0], nrm[0], nrm[1], nrm[1], nrm[2], nrm[2]);
                if (nlen > 1.0e-30f) {
                    const float inv_n = invsqrt(nlen, true);
                    for (int j = 0; j < 3; ++j) nrm[j] = mul(nrm[j], inv_n);
                } else {
                    nrm[0] = 0.0f; nrm[1] = 0.0f; nrm[2] = 1.0f;
                }
                if (flip_n) for (float& x : nrm) x = -x;
                const float* ve = ep + size_t(idxs[v]) * 4;
                float rgb[3] = { mat_c[3], mat_c[7], mat_c[11] };
                float view[3] = { 0.0f, 0.0f, 1.0f };
                if (local_cam) {
                    for (int j = 0; j < 3; ++j) view[j] = -ve[j];
                    const float vl = invsqrt(dot(view[0], view[0], view[1], view[1], view[2], view[2]), true);
                    if (vl > 0.0001f) for (float& x : view) x = mul(x, vl);
                }
                for (int l = 0; l < num_lights; ++l) {
                    const auto& lg = light_info[l];
                    if (!lg.enabled) continue;
                    ++lit_visits;
                    const float lc[3] = { lg.r, lg.g, lg.b };
                    if (lg.mode == 128) {
                        for (int j = 0; j < 3; ++j) rgb[j] = add(rgb[j], mul(mat_c[4 * j], lc[j]));
                        continue;
                    }
                    float ldir[3], att = 1.0f;
                    if (lg.mode == 129) {
                        for (int j = 0; j < 3; ++j) ldir[j] = -lg.dir[j];
                    } else {
                        float dl[3];
                        for (int j = 0; j < 3; ++j) dl[j] = sub(lg.pos[j], ve[j]);
                        const float d2 = dot(dl[0], dl[0], dl[1], dl[1], dl[2], dl[2]);
                        const float invd = invsqrt(d2, true);
                        if (invd > 0.0001f) {
                            for (int j = 0; j < 3; ++j) ldir[j] = mul(dl[j], invd);
                            const float dist = mul(d2, invd);
                            att = reciprocal(add(add(lg.constant, mul(lg.linear, dist)), mul(lg.quadratic, d2)));
                        } else {
                            ldir[0] = 0.0f; ldir[1] = 0.0f; ldir[2] = 1.0f;
                            att = reciprocal(lg.constant);
                        }
                        if (lg.mode == 131) {
                            const float sp = dot(-ldir[0], lg.dir[0], -ldir[1], lg.dir[1], -ldir[2], lg.dir[2]);
                            if (sp >= lg.cutoff) att = mul(att, float(std::pow(double(sp), double(lg.exponent))));
                            else att = 0.0f;
                        }
                    }
                    if (att <= 0.0f) continue;
                    const float ndl = dot(nrm[0], ldir[0], nrm[1], ldir[1], nrm[2], ldir[2]);
                    if (ndl > 0.0f) {
                        const float diff = mul(ndl, att);
                        for (int j = 0; j < 3; ++j) rgb[j] = add(rgb[j], mul(mul(mat_c[4 * j + 1], lc[j]), diff));
                        const bool need_spec = (mat_c[2] != 0.0f || mat_c[6] != 0.0f || mat_c[10] != 0.0f ||
                                                !std::isfinite(mat_c[12]) || mat_c[12] < 0.0f ||
                                                lc[0] < 0.0f || lc[1] < 0.0f || lc[2] < 0.0f ||
                                                rgb[0] < 0.0f || rgb[1] < 0.0f || rgb[2] < 0.0f);
                        if (need_spec) {
                            float hv[3];
                            for (int j = 0; j < 3; ++j) hv[j] = add(ldir[j], view[j]);
                            const float hl = invsqrt(dot(hv[0], hv[0], hv[1], hv[1], hv[2], hv[2]), true);
                            if (hl > 0.0001f) {
                                for (float& x : hv) x = mul(x, hl);
                                const float ndh = dot(nrm[0], hv[0], nrm[1], hv[1], nrm[2], hv[2]);
                                if (ndh > 0.0f) {
                                    const float pw_v = mat_c[12] == 0.0f ? 1.0f : float(std::pow(double(ndh), double(mat_c[12])));
                                    const float sf = mul(pw_v, att);
                                    for (int j = 0; j < 3; ++j) rgb[j] = add(rgb[j], mul(mul(mat_c[4 * j + 2], lc[j]), sf));
                                }
                            }
                        }
                    }
                }
                uint32_t pk = (uint32_t(mat_alpha) & 255u) << 24;
                for (int j = 0; j < 3; ++j) {
                    int ci = java_fp_integer<int32_t>(mul(rgb[j], 255.0f));
                    ci = ci < 0 ? 0 : (ci > 255 ? 255 : ci);
                    pk |= uint32_t(ci) << (16 - j * 8);
                }
                inC[v] = int_bits(pk);
                ++lit_verts;
                if (shading_mode == 164) { inC[0] = inC[1] = inC[v]; break; }
            }
            last_i0 = i0; last_i1 = i1; last_i2 = i2;
            last_c0 = inC[0]; last_c1 = inC[1]; last_c2 = inC[2];
        }

        // Near-plane clipping (z >= -w).
        float outV[16];
        float outT[4][16];
        int32_t outC[4];
        int out_count = 3;
        const float* srcV = inV;
        const float (*srcT)[12] = inT;
        const int32_t* srcC = inC;
        bool clipped = false;

        if ((inV[2] < -inV[3]) || (inV[6] < -inV[7]) || (inV[10] < -inV[11])) {
            clipped = true;
            out_count = 0;
            for (int i = 0; i < 3; ++i) {
                const int j = (i + 1) % 3;
                const float di = add(inV[4 * i + 2], inV[4 * i + 3]);
                const float dj = add(inV[4 * j + 2], inV[4 * j + 3]);
                const bool ins_i = di >= 0.0f, ins_j = dj >= 0.0f;
                if (ins_i) {
                    for (int c = 0; c < 4; ++c) outV[4 * out_count + c] = inV[4 * i + c];
                    if (has_tex) for (int u = 0; u < active_units; ++u)
                        for (int c = 0; c < 4; ++c) outT[u][4 * out_count + c] = inT[u][4 * i + c];
                    outC[out_count] = inC[i];
                    ++out_count;
                }
                if (ins_i != ins_j) {
                    const float amt = divf(di, sub(di, dj));
                    for (int c = 0; c < 4; ++c) {
                        outV[4 * out_count + c] = add(inV[4 * i + c], mul(amt, sub(inV[4 * j + c], inV[4 * i + c])));
                        if (has_tex) for (int u = 0; u < active_units; ++u)
                            outT[u][4 * out_count + c] = add(inT[u][4 * i + c], mul(amt, sub(inT[u][4 * j + c], inT[u][4 * i + c])));
                    }
                    const uint32_t cA = uint32_t(inC[i]), cB = uint32_t(inC[j]);
                    const int32_t al = java_fp_integer<int32_t>(mul(amt, 256.0f));
                    const uint32_t rbA = cA & 0x00FF00FFu, rbB = cB & 0x00FF00FFu;
                    const uint32_t agA = (cA >> 8) & 0x00FF00FFu, agB = (cB >> 8) & 0x00FF00FFu;
                    const uint32_t rb = (rbA + uint32_t(m3g_texture238::sar(uint32_t(int32_t(rbB - rbA) * al), 8))) & 0x00FF00FFu;
                    const uint32_t ag = (agA + uint32_t(m3g_texture238::sar(uint32_t(int32_t(agB - agA) * al), 8))) & 0x00FF00FFu;
                    outC[out_count] = int_bits(rb | (ag << 8));
                    ++out_count;
                }
            }
            if (out_count < 3) continue;
            srcV = outV;
            srcC = outC;
        }

        // Fan emit + perspective divide.
        for (int fan = 0; fan + 2 < out_count; ++fan) {
            CompactTri ct_tri;
            const int offs[3] = { 0, (fan + 1) * 4, (fan + 2) * 4 };
            for (int k = 0; k < 3; ++k) {
                const int o = offs[k];
                const float iw = divf(1.0f, srcV[o + 3]);
                ct_tri.invW[k] = iw;
                ct_tri.v[k * 4 + 0] = mul(srcV[o + 0], iw);
                ct_tri.v[k * 4 + 1] = mul(srcV[o + 1], iw);
                ct_tri.v[k * 4 + 2] = mul(srcV[o + 2], iw);
                ct_tri.v[k * 4 + 3] = 1.0f;
            }
            if (has_tex) {
                for (int u = 0; u < active_units; ++u) {
                    const float* st = clipped ? outT[u] : srcT[u];
                    for (int k = 0; k < 3; ++k) {
                        const int o = offs[k];
                        const float s0 = perspective ? mul(st[o], ct_tri.invW[k]) : st[o];
                        const float t0 = perspective ? mul(st[o + 1], ct_tri.invW[k]) : st[o + 1];
                        // Match identity textr[u].transformTexCoords exact -0.0f normalization.
                        ct_tri.t[u][2 * k + 0] = add(add(mul(1.0f, s0), mul(0.0f, t0)), 0.0f);
                        ct_tri.t[u][2 * k + 1] = add(add(mul(0.0f, s0), mul(1.0f, t0)), 0.0f);
                    }
                }
            }
            ct_tri.sortZ = mul(add(add(ct_tri.v[2], ct_tri.v[6]), ct_tri.v[10]), 0.33333334f);
            if (has_colors) {
                ct_tri.colors[0] = srcC[0];
                ct_tri.colors[1] = srcC[fan + 1];
                ct_tri.colors[2] = srcC[fan + 2];
            } else {
                ct_tri.colors[0] = ct_tri.colors[1] = ct_tri.colors[2] = def_color;
            }
            tl_tris.push_back(ct_tri);
        }
    }

    const size_t vis_tris = tl_tris.size();
    struct SortKey { float z; uint32_t idx; };
    thread_local std::vector<SortKey> tl_order;
    tl_order.resize(vis_tris);
    bool any_nan = false;
    for (size_t i = 0; i < vis_tris; ++i) {
        const float z = tl_tris[i].sortZ;
        if (!(z == z)) any_nan = true;
        tl_order[i] = { z, uint32_t(i) };
    }
    // Exact stable sort front-to-back (Triangle.sortFrontToBack) on 8-byte keys (O(N log N)).
    if (!any_nan) {
        std::stable_sort(tl_order.begin(), tl_order.end(),
                         [](const SortKey& a, const SortKey& b) { return a.z > b.z; });
    } else {
        for (size_t i = 1; i < vis_tris; ++i) {
            if (tl_order[i - 1].z < tl_order[i].z) {
                SortKey key = tl_order[i];
                size_t j = i;
                while (j > 0 && tl_order[j - 1].z < key.z) {
                    tl_order[j] = tl_order[j - 1];
                    --j;
                }
                tl_order[j] = key;
            }
        }
    }

    // Viewport transform (Triangle.transform).
    for (size_t i = 0; i < vis_tris; ++i) {
        auto& tri = tl_tris[i];
        for (int k = 0; k < 3; ++k) {
            const float x = tri.v[k * 4 + 0], y = tri.v[k * 4 + 1], z = tri.v[k * 4 + 2], wv = tri.v[k * 4 + 3];
            for (int r = 0; r < 4; ++r) {
                tri.v[k * 4 + r] = m3g_float::dot4(vp_tr[4 * r], x, vp_tr[4 * r + 1], y, vp_tr[4 * r + 2], z, vp_tr[4 * r + 3], wv);
            }
        }
        if (use_fast_raster) {
            for (int k = 0; k < 3; ++k) {
                if (!std::isfinite(tri.v[k * 4 + 0]) || !std::isfinite(tri.v[k * 4 + 1]) || !std::isfinite(tri.v[k * 4 + 2]) ||
                    (perspective && !std::isfinite(tri.invW[k]))) {
                    ++stats.submesh_decline;
                    return false;
                }
            }
            if (has_tex) {
                for (int u = 0; u < active_units; ++u)
                    for (int k = 0; k < 6; ++k)
                        if (!std::isfinite(tri.t[u][k])) { ++stats.submesh_decline; return false; }
            }
        }
    }

    // All validation complete! Publish camera & observable Graphics3D scalars before rasterizing.
    if (cam_dirty) {
        if (proj_mode != 48) std::memcpy(cam_proj_arr->float_bytes_for_write(), proj_m, 64);
        *field(cam, "dirtyMatrix", "Z") = Value::of_i(0);
    }
    std::memcpy(g_proj_arr->float_bytes_for_write(), proj_m, 64);
    if (Value* af = field(g, "currAlphaFactor", "I")) *af = Value::of_i(alpha_factor);
    {
        uint8_t* tsb_out = g_tsb_arr->float_bytes_for_write();
        for (int j = 0; j < 4; ++j) ArrayStorage::store_f32(tsb_out, size_t(j), tsb[j]);
    }

    m3g_assembly242::gathered += gathered_n;
    m3g_assembly242::culled += culled_n;
    m3g_assembly242::emitted += vis_tris;
    m3g_lighting242::calls += lit_calls;
    m3g_lighting242::vertices += lit_verts;
    m3g_lighting242::light_visits += lit_visits;

    if (vis_tris == 0) {
        ++stats.submesh_ok;
        return true;
    }

    // M3G-5: Try non-blocking Core 2 async raster submission on Graphics target!
    if (open_async_surface(g, target, raster_ref, depth_ref, w, h, raster_arr, depth_arr)) {
        if (use_fast_raster) {
            auto job = std::make_shared<FastSubmeshJob>();
            job->surface = g_async.surface;
            auto& cmd = job->tmpl;
            cmd.w = w; cmd.h = h; cmd.ox = ox; cmd.oy = oy; cmd.vx = vx; cmd.vy = vy;
            cmd.l = cl; cmd.t = ct; cmd.r = cr; cmd.b = cb;
            cmd.depthEnabled = depth_en; cmd.alphaFactor = alpha_factor;
            cmd.mode = comp_blend; cmd.test = dt; cmd.write = dw; cmd.colorWrite = cw; cmd.alphaWrite = aw;
            cmd.threshold = alpha_thresh_f; cmd.factor = depth_factor; cmd.units = depth_units;
            cmd.hasColors = has_colors; cmd.perspective = perspective; cmd.defColor = uint32_t(def_color);
            cmd.count = active_units;
            bool tex_ok = true;
            for (int u = 0; u < active_units; ++u) {
                cmd.textures[size_t(u)] = units[u].fast_tex;
                const size_t n_px = size_t(units[u].fast_tex.width) * size_t(units[u].fast_tex.height);
                cmd.textures[size_t(u)].pixels = g_async_tex_cache.get_or_copy(units[u].base_pix_ref, units[u].fast_pixels, n_px);
                if (!cmd.textures[size_t(u)].pixels) { tex_ok = false; break; }
            }
            if (tex_ok) {
                job->tris.resize(vis_tris);
                for (size_t i = 0; i < vis_tris; ++i) job->tris[i] = tl_tris[tl_order[i].idx];
                g_async.last_ticket = p7::pool().submit([job]() { job->run(); }, 1);
                ++g_async.pending_jobs;
                ++stats.submesh_ok;
                stats.submesh_us += uint64_t(paint_clock_us() - t0_sub);
                return true;
            }
        } else {
            auto job = std::make_shared<ScanlineSubmeshJob>();
            job->surface = g_async.surface;
            job->w = w; job->h = h; job->ox = ox; job->oy = oy; job->vx = vx; job->vy = vy;
            job->cl = cl; job->ct = ct; job->cr = cr; job->cb = cb;
            job->alpha_factor = alpha_factor;
            job->alpha_thresh = java_fp_integer<int32_t>(mul(alpha_thresh_f, 255.0f));
            job->comp_idx = map_comp_blender(comp_blend);
            job->uses_depth = (depth_en != 0) && (dt != 0);
            job->uses_depth_write = job->uses_depth && (dw != 0);
            job->has_depth_offset = job->uses_depth && (depth_factor != 0.0f || depth_units != 0.0f);
            job->depth_factor = depth_factor; job->depth_units = depth_units;
            job->color_en = (cw != 0); job->do_dither = (hints & 4) != 0; job->has_fog = (fog != 0);
            job->fog_mode = fog_mode;
            job->inv_fog_div = job->has_fog ? reciprocal(sub(fog_far, fog_near)) : 0.0f;
            job->fog_far_norm = job->has_fog ? mul(fog_far, job->inv_fog_div) : 0.0f;
            job->fog_density = fog_density;
            job->fog_rb = job->has_fog ? (fog_color & 0x00FF00FF) : 0;
            job->fog_g = job->has_fog ? ((fog_color >> 8) & 0xFF) : 0;
            job->has_colors = has_colors; job->has_tex = has_tex; job->perspective = perspective;
            job->def_color = def_color; job->active_units = active_units;
            std::memcpy(job->inv_span, inv_span, sizeof(inv_span));
            bool tex_ok = true;
            for (int u = 0; u < active_units; ++u) {
                auto& dst_u = job->units[u];
                const auto& src_u = units[u].scan_unit;
                dst_u.wrapper = src_u.sampler.wrapper; dst_u.blend = src_u.sampler.blend;
                dst_u.mip = src_u.mip; dst_u.level_count = src_u.level_count;
                dst_u.linear = src_u.sampler.linear; dst_u.rs = src_u.sampler.rs; dst_u.rt = src_u.sampler.rt;
                dst_u.blendColor = src_u.sampler.blendColor;
                dst_u.base.w = src_u.base.w; dst_u.base.h = src_u.base.h; dst_u.base.shift = src_u.base.shift;
                dst_u.base.pixels = g_async_tex_cache.get_or_copy(units[u].base_pix_ref, src_u.base.pixels, size_t(src_u.base.w) * size_t(src_u.base.h));
                if (!dst_u.base.pixels) { tex_ok = false; break; }
                for (int lv = 0; lv < src_u.level_count; ++lv) {
                    dst_u.levels[lv].w = src_u.levels[lv].w;
                    dst_u.levels[lv].h = src_u.levels[lv].h;
                    dst_u.levels[lv].shift = src_u.levels[lv].shift;
                    dst_u.levels[lv].pixels = g_async_tex_cache.get_or_copy(units[u].mip_pix_refs[lv], src_u.levels[lv].pixels, size_t(src_u.levels[lv].w) * size_t(src_u.levels[lv].h));
                    if (!dst_u.levels[lv].pixels) { tex_ok = false; break; }
                }
                if (!tex_ok) break;
            }
            if (tex_ok) {
                job->tris.resize(vis_tris);
                for (size_t i = 0; i < vis_tris; ++i) job->tris[i] = tl_tris[tl_order[i].idx];
                g_async.last_ticket = p7::pool().submit([job]() { job->run(); }, 1);
                ++g_async.pending_jobs;
                ++stats.submesh_ok;
                stats.submesh_us += uint64_t(paint_clock_us() - t0_sub);
                return true;
            }
        }
        // If texture cache declined (e.g., giant texture), flush before sync fallback.
        flush_async(m3g_raster_scope::Boundary::Fallback);
    } else if (g_async.open) {
        flush_async(m3g_raster_scope::Boundary::Fallback);
    }

    const uint8_t* pix_in = raster_arr->int_bytes_for_read();
    const uint8_t* dep_in = depth_arr->short_bytes_for_read();
    uint8_t* pix_out = nullptr;
    uint8_t* dep_out = nullptr;

    if (use_fast_raster) {
        // Path 1: Fast hoisted _drawTriangle path (m3g_raster::draw).
        m3g_raster::Command cmd;
        cmd.w = w; cmd.h = h; cmd.ox = ox; cmd.oy = oy; cmd.vx = vx; cmd.vy = vy;
        cmd.l = cl; cmd.t = ct; cmd.r = cr; cmd.b = cb;
        cmd.depthEnabled = depth_en; cmd.alphaFactor = alpha_factor;
        cmd.mode = comp_blend; cmd.test = dt; cmd.write = dw; cmd.colorWrite = cw; cmd.alphaWrite = aw;
        cmd.threshold = alpha_thresh_f; cmd.factor = depth_factor; cmd.units = depth_units;
        cmd.hasColors = has_colors; cmd.perspective = perspective; cmd.defColor = uint32_t(def_color);
        cmd.count = active_units;
        std::array<const uint8_t*, 4> tex_in{};
        for (int u = 0; u < active_units; ++u) {
            cmd.textures[size_t(u)] = units[u].fast_tex;
            tex_in[size_t(u)] = units[u].fast_pix_in;
        }
        struct HoistedIO {
            ArrayStorage *pixels, *depths;
            const uint8_t *pix_in, *dep_in;
            uint8_t *pix_out, *dep_out;
            std::array<const uint8_t*, 4> tex_in;
            uint32_t color(size_t i) const { return ArrayStorage::load_u32(pix_in, i); }
            void color(size_t i, uint32_t v) {
                if (!pix_out) { pix_out = pixels->int_bytes_for_write(); pix_in = pix_out; }
                ArrayStorage::store_u32(pix_out, i, v);
            }
            int depth(size_t i) const { return int(ArrayStorage::load_i16(dep_in, i)); }
            void depth(size_t i, int v) {
                if (!dep_out) { dep_out = depths->short_bytes_for_write(); dep_in = dep_out; }
                ArrayStorage::store_i16(dep_out, i, int16_t(v));
            }
            uint32_t texture(int unit, size_t i) const { return ArrayStorage::load_u32(tex_in[size_t(unit)], i); }
        } io{ raster_arr, depth_arr, pix_in, dep_in, nullptr, nullptr, tex_in };

        uint64_t r_tris = 0, r_px = 0;
        for (size_t i = 0; i < vis_tris; ++i) {
            const auto& tri = tl_tris[tl_order[i].idx];
            for (int k = 0; k < 3; ++k) {
                cmd.x[k] = tri.v[k * 4 + 0];
                cmd.y[k] = tri.v[k * 4 + 1];
                cmd.z[k] = tri.v[k * 4 + 2];
                cmd.iw[k] = perspective ? double(tri.invW[k]) : 1.0;
                cmd.co[k] = has_colors ? uint32_t(tri.colors[k]) : uint32_t(def_color);
            }
            for (int u = 0; u < active_units; ++u) {
                std::memcpy(cmd.textures[size_t(u)].uv, tri.t[u], 24);
            }
            const auto res = m3g_raster::draw(cmd, io);
            r_tris += res.triangles;
            r_px += res.pixels;
        }
        VMS_RS(g_m3g_native_triangles) += r_tris;
        VMS_RS(g_m3g_native_pixels) += r_px;
        stats.submesh_tris += r_tris;
    } else {
        // Path 2: Exact scanline rasterizer for mipmaps / fog / dithering.
        const bool uses_depth = (depth_en != 0) && (dt != 0);
        const bool uses_depth_write = uses_depth && (dw != 0);
        const bool has_depth_offset = uses_depth && (depth_factor != 0.0f || depth_units != 0.0f);
        const bool color_en = (cw != 0);
        const bool do_dither = (hints & 4) != 0;
        const bool has_fog = (fog != 0);
        const int alpha_thresh = java_fp_integer<int32_t>(mul(alpha_thresh_f, 255.0f));
        const int comp_idx = map_comp_blender(comp_blend);
        const float inv_fog_div = has_fog ? reciprocal(sub(fog_far, fog_near)) : 0.0f;
        const float fog_far_norm = has_fog ? mul(fog_far, inv_fog_div) : 0.0f;
        const int fog_rb = has_fog ? (fog_color & 0x00FF00FF) : 0;
        const int fog_g = has_fog ? ((fog_color >> 8) & 0xFF) : 0;

        uint64_t rows_drawn = 0, px_drawn = 0;
        float depth_offset = 0.0f;
        uint32_t paint_px = 0;
        if (Value* pp = m3g_texture238::stat(g_cid, 1, "paintPixel", "I")) paint_px = uint32_t(pp->i);

        for (size_t ti = 0; ti < vis_tris; ++ti) {
            const auto& tri = tl_tris[tl_order[ti].idx];
            const float xA = tri.v[0], xB = tri.v[4], xC = tri.v[8];
            const float yA = tri.v[1], yB = tri.v[5], yC = tri.v[9];
            const float dxB = sub(xB, xA), dyB = sub(yB, yA);
            const float dxC = sub(xC, xA), dyC = sub(yC, yA);
            const float denom = sub(mul(dxB, dyC), mul(dxC, dyB));
            if (denom > -1e-6f && denom < 1e-6f) continue;

            int top = 0, mid = 1, bot = 2;
            float yTop = yA, yMid = yB, yBot = yC;
            if (yMid < yTop) { std::swap(top, mid); std::swap(yTop, yMid); }
            if (yBot < yTop) { std::swap(top, bot); std::swap(yTop, yBot); }
            if (yBot < yMid) { std::swap(mid, bot); std::swap(yMid, yBot); }
            if (sub(yBot, yTop) < 1e-6f || yBot < float(ct) || yTop > float(cb)) continue;

            const float coX[3] = { xA, xB, xC };
            const float coZ[3] = { tri.v[2], tri.v[6], tri.v[10] };
            const float coW[3] = { tri.invW[0], tri.invW[1], tri.invW[2] };
            const float inv_det = reciprocal(denom);

            if (has_depth_offset) {
                const float dz10 = sub(coZ[1], coZ[0]), dz20 = sub(coZ[2], coZ[0]);
                const float dzdx = mul(sub(mul(dz10, dyC), mul(dz20, dyB)), inv_det);
                const float dzdy = mul(sub(mul(dxB, dz20), mul(dxC, dz10)), inv_det);
                const float d2 = add(mul(dzdx, dzdx), mul(dzdy, dzdy));
                const float m_sl = mul(d2, invsqrt(d2, false));
                depth_offset = add(mul(depth_factor, m_sl), mul(depth_units, 1e-7f));
            }

            float dwdx = 0.0f, dwdy = 0.0f;
            float sTop[4] = {}, sMidL[4] = {}, sMidR[4] = {}, sBot[4] = {};
            float tTop[4] = {}, tMidL[4] = {}, tMidR[4] = {}, tBot[4] = {};
            if (has_tex) {
                if (perspective) {
                    const float dwB = sub(coW[1], coW[0]), dwC = sub(coW[2], coW[0]);
                    dwdx = mul(sub(mul(dwB, dyC), mul(dwC, dyB)), inv_det);
                    dwdy = mul(sub(mul(dwC, dxB), mul(dwB, dxC)), inv_det);
                    const float wA = tri.v[3], wB = tri.v[7], wC = tri.v[11];
                    for (int u = 0; u < active_units; ++u) {
                        const float swA = mul(tri.t[u][0], wA), swB = mul(tri.t[u][2], wB), swC = mul(tri.t[u][4], wC);
                        const float twA = mul(tri.t[u][1], wA), twB = mul(tri.t[u][3], wB), twC = mul(tri.t[u][5], wC);
                        const float dswB = sub(swB, swA), dswC = sub(swC, swA);
                        const float dtwB = sub(twB, twA), dtwC = sub(twC, twA);
                        units[u].scan_unit.sx = mul(sub(mul(dswB, dyC), mul(dswC, dyB)), inv_det);
                        units[u].scan_unit.tx = mul(sub(mul(dtwB, dyC), mul(dtwC, dyB)), inv_det);
                        units[u].scan_unit.sy = mul(sub(mul(dswC, dxB), mul(dswB, dxC)), inv_det);
                        units[u].scan_unit.ty = mul(sub(mul(dtwC, dxB), mul(dtwB, dxC)), inv_det);
                    }
                } else {
                    for (int u = 0; u < active_units; ++u) {
                        const float dsB = sub(tri.t[u][2], tri.t[u][0]), dsC = sub(tri.t[u][4], tri.t[u][0]);
                        const float dtB = sub(tri.t[u][3], tri.t[u][1]), dtC = sub(tri.t[u][5], tri.t[u][1]);
                        units[u].scan_unit.sx = mul(sub(mul(dsB, dyC), mul(dsC, dyB)), inv_det);
                        units[u].scan_unit.tx = mul(sub(mul(dtB, dyC), mul(dtC, dyB)), inv_det);
                        units[u].scan_unit.sy = mul(sub(mul(dsC, dxB), mul(dsB, dxC)), inv_det);
                        units[u].scan_unit.ty = mul(sub(mul(dtC, dxB), mul(dtB, dxC)), inv_det);
                    }
                }
                for (int u = 0; u < active_units; ++u) {
                    sTop[u] = tri.t[u][top * 2]; sMidL[u] = tri.t[u][mid * 2]; sBot[u] = tri.t[u][bot * 2];
                    tTop[u] = tri.t[u][top * 2 + 1]; tMidL[u] = tri.t[u][mid * 2 + 1]; tBot[u] = tri.t[u][bot * 2 + 1];
                }
            }

            float aStepX = 0, rStepX = 0, gStepX = 0, bStepX = 0;
            float aStepY = 0, rStepY = 0, gStepY = 0, bStepY = 0;
            uint32_t stepC[4] = {};
            const uint32_t cA = uint32_t(tri.colors[0]), cB = uint32_t(tri.colors[1]), cC = uint32_t(tri.colors[2]);
            if (has_colors) {
                const float dR_B = float(int((cB >> 16) & 255u) - int((cA >> 16) & 255u));
                const float dR_C = float(int((cC >> 16) & 255u) - int((cA >> 16) & 255u));
                const float dG_B = float(int((cB >> 8) & 255u) - int((cA >> 8) & 255u));
                const float dG_C = float(int((cC >> 8) & 255u) - int((cA >> 8) & 255u));
                const float dB_B = float(int(cB & 255u) - int(cA & 255u));
                const float dB_C = float(int(cC & 255u) - int(cA & 255u));
                const float dA_B = float(int((cB >> 24) & 255u) - int((cA >> 24) & 255u));
                const float dA_C = float(int((cC >> 24) & 255u) - int((cA >> 24) & 255u));
                rStepX = mul(sub(mul(dR_B, dyC), mul(dR_C, dyB)), inv_det);
                gStepX = mul(sub(mul(dG_B, dyC), mul(dG_C, dyB)), inv_det);
                bStepX = mul(sub(mul(dB_B, dyC), mul(dB_C, dyB)), inv_det);
                aStepX = mul(sub(mul(dA_B, dyC), mul(dA_C, dyB)), inv_det);
                rStepY = mul(sub(mul(dR_C, dxB), mul(dR_B, dxC)), inv_det);
                gStepY = mul(sub(mul(dG_C, dxB), mul(dG_B, dxC)), inv_det);
                bStepY = mul(sub(mul(dB_C, dxB), mul(dB_B, dxC)), inv_det);
                aStepY = mul(sub(mul(dA_C, dxB), mul(dA_B, dxC)), inv_det);
                stepC[0] = uint32_t(m3g_row240::java_f2i(mul(aStepX, 65536.0f)));
                stepC[1] = uint32_t(m3g_row240::java_f2i(mul(rStepX, 65536.0f)));
                stepC[2] = uint32_t(m3g_row240::java_f2i(mul(gStepX, 65536.0f)));
                stepC[3] = uint32_t(m3g_row240::java_f2i(mul(bStepX, 65536.0f)));
            }

            float xTop = coX[top], xMidL = coX[mid], xBot = coX[bot];
            float zTop = coZ[top], zMidL = coZ[mid], zBot = coZ[bot];
            float pwTop = coW[top], pwMidL = coW[mid], pwBot = coW[bot];
            const float rHor = mul(sub(yMid, yTop), reciprocal(sub(yBot, yTop)));
            float xMidR = add(xTop, mul(rHor, sub(xBot, xTop)));
            float zMidR = add(zTop, mul(rHor, sub(zBot, zTop)));
            float pwMidR = add(pwTop, mul(rHor, sub(pwBot, pwTop)));
            if (has_tex) {
                for (int u = 0; u < active_units; ++u) {
                    sMidR[u] = add(sTop[u], mul(rHor, sub(sBot[u], sTop[u])));
                    tMidR[u] = add(tTop[u], mul(rHor, sub(tBot[u], tTop[u])));
                }
            }
            if (xMidL > xMidR) {
                std::swap(xMidL, xMidR); std::swap(zMidL, zMidR); std::swap(pwMidL, pwMidR);
                if (has_tex) for (int u = 0; u < active_units; ++u) { std::swap(sMidL[u], sMidR[u]); std::swap(tMidL[u], tMidR[u]); }
            }
            if (sub(xMidR, xMidL) < 0.0001f) continue;
            const float inv_mid_span = reciprocal(sub(xMidR, xMidL));

            auto draw_half = [&](int half, int yS, int yE) {
                uint32_t fog_f = 65535u;
                int fog_step = 0;
                const float zStep = uses_depth ? mul(sub(zMidR, zMidL), inv_mid_span) : 0.0f;
                const float pwStep = perspective ? mul(sub(pwMidR, pwMidL), inv_mid_span) : 0.0f;
                const float yDiv = half == 0 ? reciprocal(sub(yMid, yTop)) : reciprocal(sub(yBot, yMid));
                const float subY = sub(float(yS), half == 0 ? yTop : yMid);
                const float dxL_dy = mul(half == 0 ? sub(xMidL, xTop) : sub(xBot, xMidL), yDiv);
                const float dxR_dy = mul(half == 0 ? sub(xMidR, xTop) : sub(xBot, xMidR), yDiv);
                const float dzL_dy = mul(half == 0 ? sub(zMidL, zTop) : sub(zBot, zMidL), yDiv);
                const float dpwL_dy = mul(half == 0 ? sub(pwMidL, pwTop) : sub(pwBot, pwMidL), yDiv);
                float stS[4] = {}, stT[4] = {}, dsL[4] = {}, dtL[4] = {}, sL[4] = {}, tL[4] = {};
                if (has_tex) {
                    for (int u = 0; u < active_units; ++u) {
                        stS[u] = mul(sub(sMidR[u], sMidL[u]), inv_mid_span);
                        stT[u] = mul(sub(tMidR[u], tMidL[u]), inv_mid_span);
                        dsL[u] = mul(half == 0 ? sub(sMidL[u], sTop[u]) : sub(sBot[u], sMidL[u]), yDiv);
                        dtL[u] = mul(half == 0 ? sub(tMidL[u], tTop[u]) : sub(tBot[u], tMidL[u]), yDiv);
                        sL[u] = add(half == 0 ? sTop[u] : sMidL[u], mul(subY, dsL[u]));
                        tL[u] = add(half == 0 ? tTop[u] : tMidL[u], mul(subY, dtL[u]));
                    }
                }
                float xL = add(half == 0 ? xTop : xMidL, mul(subY, dxL_dy));
                float xR = add(half == 0 ? xTop : xMidR, mul(subY, dxR_dy));
                float zL = add(half == 0 ? zTop : zMidL, mul(subY, dzL_dy));
                float pwL = add(half == 0 ? pwTop : pwMidL, mul(subY, dpwL_dy));
                int row_idx = (oy + vy + yS) * w + ox + vx;

                for (int y = yS; y < yE; ++y, xL = add(xL, dxL_dy), xR = add(xR, dxR_dy), zL = add(zL, dzL_dy), pwL = add(pwL, dpwL_dy), row_idx += w) {
                    int ixL = m3g_row240::java_f2i(add(xL, 0.999999f));
                    int ixR = m3g_row240::java_f2i(add(xR, 0.999999f));
                    if (ixL < cl) ixL = cl;
                    if (ixR > cr) ixR = cr;
                    if (ixL >= ixR) {
                        if (has_tex) for (int u = 0; u < active_units; ++u) { sL[u] = add(sL[u], dsL[u]); tL[u] = add(tL[u], dtL[u]); }
                        continue;
                    }
                    uint32_t dC[4] = {};
                    if (has_colors) {
                        const float dx = sub(float(ixL), xA), dy = sub(float(y), yA);
                        dC[0] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 24) & 255u), mul(dx, aStepX)), mul(dy, aStepY)), 65536.0f)));
                        dC[1] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 16) & 255u), mul(dx, rStepX)), mul(dy, rStepY)), 65536.0f)));
                        dC[2] = uint32_t(m3g_row240::java_f2i(mul(add(add(float((cA >> 8) & 255u), mul(dx, gStepX)), mul(dy, gStepY)), 65536.0f)));
                        dC[3] = uint32_t(m3g_row240::java_f2i(mul(add(add(float(cA & 255u), mul(dx, bStepX)), mul(dy, bStepY)), 65536.0f)));
                    }
                    const int r_base = row_idx + ixL;
                    const int cnt = ixR - ixL;
                    const float diffX = sub(float(ixL), xL);
                    float pw = perspective ? add(pwL, mul(diffX, pwStep)) : 0.0f;
                    float inv_pw = perspective ? reciprocal(pw) : 1.0f;
                    float step_inv_pw = 0.0f;
                    float z = uses_depth ? add(add(zL, mul(diffX, zStep)), depth_offset) : -32768.0f;
                    float curS[4] = {}, curT[4] = {};
                    if (has_tex) {
                        for (int u = 0; u < active_units; ++u) {
                            curS[u] = add(sL[u], mul(diffX, stS[u]));
                            curT[u] = add(tL[u], mul(diffX, stT[u]));
                            sL[u] = add(sL[u], dsL[u]);
                            tL[u] = add(tL[u], dtL[u]);
                        }
                    }

                    int next_p = 0;
                    for (int k = 0; k < cnt; ++k) {
                        if (k) {
                            z = add(z, zStep); pw = add(pw, pwStep); inv_pw = add(inv_pw, step_inv_pw);
                            fog_f += uint32_t(fog_step);
                        }
                        if (perspective && k == next_p) {
                            const int len = std::min(cnt - k, 8 - ((ixL + k) & 7));
                            const float pden = mul(pw, add(pw, mul(pwStep, float(len))));
                            float inv_pden = bits_f(int_bits(0x7ef127eau - uint32_t(f_bits(pden))));
                            inv_pden = mul(inv_pden, sub(2.0f, mul(pden, inv_pden)));
                            step_inv_pw = mul(-pwStep, inv_pden);
                            if (has_fog) {
                                const float end_z = add(inv_pw, mul(step_inv_pw, float(len)));
                                float fs, fe;
                                if (fog_mode == 81) {
                                    fs = mul(sub(fog_far_norm, mul(inv_pw, inv_fog_div)), 256.0f);
                                    fe = mul(sub(fog_far_norm, mul(end_z, inv_fog_div)), 256.0f);
                                } else {
                                    fs = mul(m3g_row240::java_exp(mul(-fog_density, inv_pw)), 256.0f);
                                    fe = mul(m3g_row240::java_exp(mul(-fog_density, end_z)), 256.0f);
                                }
                                fog_f = uint32_t(m3g_row240::java_f2i(mul(m3g_row240::clamp_fog(fs), 256.0f)));
                                fog_step = m3g_row240::java_f2i(mul(mul(sub(m3g_row240::clamp_fog(fe), mul(float(int_bits(fog_f)), 0.00390625f)), inv_span[len]), 256.0f));
                            }
                            next_p += len;
                        }
                        const size_t idx_px = size_t(r_base + k);
                        const int dep = m3g_span239::depth_short(z);
                        const bool rej = int(ArrayStorage::load_i16(dep_in, idx_px)) < dep;
                        if (has_colors) {
                            if (!rej) {
                                paint_px = 0;
                                for (int c = 0; c < 4; ++c) paint_px |= ((dC[c] >> 16) & 255u) << (24 - c * 8);
                            }
                            for (int c = 0; c < 4; ++c) dC[c] += stepC[c];
                        } else if (!rej) {
                            paint_px = uint32_t(def_color);
                        }
                        if (has_tex) {
                            for (int u = 0; u < active_units; ++u) {
                                if (!rej) sample_unit_total(units[u].scan_unit, dwdx, dwdy, curS[u], curT[u], inv_pw, ixL + k, y, paint_px);
                                curS[u] = add(curS[u], stS[u]);
                                curT[u] = add(curT[u], stT[u]);
                            }
                        }
                        if (rej) continue;
                        const int al = int(((paint_px >> 24) * uint32_t(alpha_factor)) >> 8);
                        if (al < alpha_thresh) continue;
                        if (al == 0) paint_px |= 0xff000000u;
                        if (uses_depth_write) {
                            if (!dep_out) { dep_out = depth_arr->short_bytes_for_write(); dep_in = dep_out; }
                            ArrayStorage::store_i16(dep_out, idx_px, int16_t(dep));
                        }
                        if (!color_en) continue;
                        if (has_fog) {
                            const uint32_t amt = uint32_t(m3g_texture238::sar(fog_f, 8));
                            const uint32_t rb = (uint32_t(fog_rb) + uint32_t(m3g_texture238::sar(((paint_px & 0x00ff00ffu) - uint32_t(fog_rb)) * amt, 8))) & 0x00ff00ffu;
                            const uint32_t gg = uint32_t(fog_g) + uint32_t(m3g_texture238::sar((((paint_px >> 8) & 255u) - uint32_t(fog_g)) * amt, 8));
                            paint_px = (paint_px & 0xff000000u) | rb | (gg << 8);
                        }
                        if (do_dither) {
                            const uint32_t px_x = uint32_t(ixL + k), px_y = uint32_t(y);
                            const int dth = int((((px_x ^ px_y) & 1u) << 3) | ((px_y & 1u) << 2) | (((px_x ^ px_y) & 2u) << 1) | ((px_y & 2u) >> 1));
                            uint32_t outp = paint_px & 0xff000000u;
                            for (unsigned sh : { 16u, 8u, 0u }) {
                                int vv = int((paint_px >> sh) & 255u) + dth;
                                vv = (vv | m3g_texture238::sar(uint32_t(255 - vv), 31)) & 255;
                                outp |= uint32_t(vv) << sh;
                            }
                            paint_px = outp;
                        }
                        if (!pix_out) { pix_out = raster_arr->int_bytes_for_write(); pix_in = pix_out; }
                        const uint32_t outc = comp_idx == 0 ? paint_px : m3g_span239::composite(ArrayStorage::load_u32(pix_in, idx_px), paint_px, al, comp_idx);
                        ArrayStorage::store_u32(pix_out, idx_px, outc);
                    }
                    fog_f += uint32_t(fog_step);
                    ++rows_drawn;
                    px_drawn += uint64_t(cnt);
                }
            };

            int yS = imax(m3g_row240::java_f2i(add(yTop, 0.999999f)), ct);
            int yE = imin(m3g_row240::java_f2i(add(yMid, 0.999999f)), cb);
            if (yS < yE) draw_half(0, yS, yE);
            yS = imax(m3g_row240::java_f2i(add(yMid, 0.999999f)), ct);
            yE = imin(m3g_row240::java_f2i(add(yBot, 0.999999f)), cb);
            if (yS < yE) draw_half(1, yS, yE);
        }
        m3g_row240::stats.calls += rows_drawn;
        m3g_row240::stats.pixels += px_drawn;
        stats.submesh_rows += rows_drawn;
    }

    ++stats.submesh_ok;
    stats.submesh_us += uint64_t(paint_clock_us() - t0_sub);
    return true;
}

// ---------------------------------------------------------------------------
// Fast method classification & dispatcher
// ---------------------------------------------------------------------------
static uint8_t classify_hook(Method* mm) {
    if (!m3g_gpu_bridge::reviewed_api_sources || !mm || mm->native || (mm->flags & 0x0020) ||
        mm->class_id < 0 || size_t(mm->class_id) >= VMS_CL(g_classes).size()) return HookNone;
    const Class& owner = VMS_CL(g_classes)[mm->class_id];
    if (owner.init_state != 2) return HookUnchecked; // wait until initialized
    if (!owner.trusted_m3g_gpu) return HookNone;
    const bool is_static = (mm->flags & 0x0008) != 0;
    if (!is_static && owner.name == "javax/microedition/m3g/SkinnedMesh" &&
        mm->name == "applySkinning" && mm->desc == "(Ljavax/microedition/m3g/VertexBuffer;)V")
        return HookApplySkinning;
    if (!is_static && owner.name == "javax/microedition/m3g/Object3D" &&
        mm->name == "animate" && mm->desc == "(I)I")
        return HookAnimate;
    if (!is_static && owner.name == "javax/microedition/m3g/Graphics3D") {
        if (mm->name == "renderSubmesh" && mm->desc == m3g_gpu_bridge::render_descriptor)
            return HookRenderSubmesh;
        if (mm->name == "clear" || mm->name == "releaseTarget" || mm->name == "bindTarget" || mm->name == "renderSprite")
            return HookFlushOnly;
    }
    return HookNone;
}

static inline bool try_invoke(Method* mm, const Value* a, int n, Value& result) {
    uint8_t kind = mm->m3g_batch_hook;
    if (kind == HookNone) return false;
    if (kind == HookUnchecked) {
        kind = classify_hook(mm);
        if (kind != HookUnchecked) mm->m3g_batch_hook = kind;
        if (kind <= HookNone) return false;
    }
    if (kind == HookFlushOnly) {
        if (g_async.open) flush_async(m3g_raster_scope::Boundary::Fallback);
        return false;
    }
    if (!enabled || !VMS_RS(g_m3g_mesh242_enabled) || r4::state.active) return false;
    switch (kind) {
        case HookApplySkinning: return try_apply_skinning(a, n);
        case HookAnimate:       return try_animate(a, n, result);
        case HookRenderSubmesh: {
            if (try_render_submesh(a, n)) return true;
            if (g_async.open) flush_async(m3g_raster_scope::Boundary::Fallback);
            return false;
        }
        case HookFlushOnly:
            if (g_async.open) flush_async(m3g_raster_scope::Boundary::Fallback);
            return false;
        default:                return false;
    }
}

static void reset() {
    if (g_async.open) flush_async(m3g_raster_scope::Boundary::Shutdown);
    g_async.surface.reset();
    g_async_tex_cache.entries.clear();
    g_async_tex_cache.bytes = 0;
    stats = {};
}

static void report() {
    if (!stats.skin_ok && !stats.skin_decline && !stats.anim_ok && !stats.anim_decline &&
        !stats.submesh_ok && !stats.submesh_decline) return;
    log_line("M3GBATCH schema=1 enabled=" + std::to_string(enabled) +
        " async=" + std::to_string(async_enabled) +
        " skin_ok=" + std::to_string(stats.skin_ok) + " skin_dec=" + std::to_string(stats.skin_decline) +
        " anim_ok=" + std::to_string(stats.anim_ok) + " anim_dec=" + std::to_string(stats.anim_decline) +
        " anim_nodes=" + std::to_string(stats.anim_nodes) + " anim_tracks=" + std::to_string(stats.anim_tracks) +
        " submesh_ok=" + std::to_string(stats.submesh_ok) + " submesh_dec=" + std::to_string(stats.submesh_decline) +
        " submesh_tris=" + std::to_string(stats.submesh_tris) + " submesh_rows=" + std::to_string(stats.submesh_rows) +
        " async_batches=" + std::to_string(stats.async_batches) + " async_tris=" + std::to_string(stats.async_tris) +
        " skin_us=" + std::to_string(stats.skin_us) + " anim_us=" + std::to_string(stats.anim_us) +
        " submesh_us=" + std::to_string(stats.submesh_us) + " flush_us=" + std::to_string(stats.flush_us));
}
} // namespace m3g_native_batch
