// Java handles, packed values, class/method layout and cooperative call frames.
// Included once by the runtime composition unit; not a standalone TU.
struct Monitor;
struct Clip;
struct GfxFastCache {
    int target = 0, color = 0, tx = 0, ty = 0;
    int clip_x = 0, clip_y = 0, clip_w = 10000, clip_h = 10000;
    int* color_slot = nullptr;
    int* tx_slot = nullptr;
    int* ty_slot = nullptr;
    Clip* clip_slot = nullptr;
    bool clip_on = false, valid = false;
};
struct Obj {
    bool indexed_key = false; // Native derived indexes never become Java roots.
    bool is_array = false;
    bool is_object_array = false; // Derived fast flag for "[Ljava/lang/Object;"
    int cls = -1;
    int32_t array_elem_cls = -1; // Derived cache: -2=Object[], >=0 exact element class_id, -1=unresolved/other; never serialized
    std::vector<Value> fields;
    Value* fast_fields = nullptr;
    uint32_t fast_fields_len = 0;
    ArrayStorage elems;
    std::string text, array_desc;
    std::vector<uint8_t> pixels, alpha;
    int width = 0, height = 0;
    // P2.5 (never serialized): slot generation survives Obj{} resets; image versions are clock stamps.
    uint32_t generation = 0;
    uint64_t image_layout_version = 0, image_content_version = 0;
    // Derived runtime caches (never serialized; reset on Obj{} / GC / restore / copy).
    Monitor* fast_monitor = nullptr;
    GfxFastCache gfx_fast;
    inline void sync_fields_fast() {
        fast_fields = fields.data();
        fast_fields_len = uint32_t(fields.size());
    }
    Obj() = default;
    Obj(const Obj& o)
        : indexed_key(o.indexed_key), is_array(o.is_array), is_object_array(o.is_object_array),
          cls(o.cls), array_elem_cls(o.array_elem_cls), fields(o.fields), fast_fields(fields.data()), fast_fields_len(uint32_t(fields.size())),
          elems(o.elems), text(o.text), array_desc(o.array_desc), pixels(o.pixels), alpha(o.alpha),
          width(o.width), height(o.height), generation(o.generation),
          image_layout_version(o.image_layout_version), image_content_version(o.image_content_version),
          fast_monitor(nullptr), gfx_fast{} {}
    Obj& operator=(const Obj& o) {
        if (this != &o) {
            indexed_key = o.indexed_key; is_array = o.is_array; is_object_array = o.is_object_array;
            cls = o.cls; array_elem_cls = o.array_elem_cls; fields = o.fields; sync_fields_fast();
            elems = o.elems; text = o.text; array_desc = o.array_desc; pixels = o.pixels; alpha = o.alpha;
            width = o.width; height = o.height; generation = o.generation;
            image_layout_version = o.image_layout_version; image_content_version = o.image_content_version;
            fast_monitor = nullptr; gfx_fast = GfxFastCache{};
        }
        return *this;
    }
    Obj(Obj&& o) noexcept
        : indexed_key(o.indexed_key), is_array(o.is_array), is_object_array(o.is_object_array),
          cls(o.cls), array_elem_cls(o.array_elem_cls), fields(std::move(o.fields)), fast_fields(fields.data()), fast_fields_len(uint32_t(fields.size())),
          elems(std::move(o.elems)), text(std::move(o.text)), array_desc(std::move(o.array_desc)),
          pixels(std::move(o.pixels)), alpha(std::move(o.alpha)),
          width(o.width), height(o.height), generation(o.generation),
          image_layout_version(o.image_layout_version), image_content_version(o.image_content_version),
          fast_monitor(o.fast_monitor), gfx_fast(o.gfx_fast) {
        o.fast_fields = nullptr; o.fast_fields_len = 0; o.fast_monitor = nullptr; o.gfx_fast = GfxFastCache{};
    }
    Obj& operator=(Obj&& o) noexcept {
        if (this != &o) {
            indexed_key = o.indexed_key; is_array = o.is_array; is_object_array = o.is_object_array;
            cls = o.cls; array_elem_cls = o.array_elem_cls; fields = std::move(o.fields); sync_fields_fast();
            elems = std::move(o.elems); text = std::move(o.text); array_desc = std::move(o.array_desc);
            pixels = std::move(o.pixels); alpha = std::move(o.alpha);
            width = o.width; height = o.height; generation = o.generation;
            image_layout_version = o.image_layout_version; image_content_version = o.image_content_version;
            fast_monitor = o.fast_monitor; gfx_fast = o.gfx_fast;
            o.fast_fields = nullptr; o.fast_fields_len = 0; o.fast_monitor = nullptr; o.gfx_fast = GfxFastCache{};
        }
        return *this;
    }
};
// All interpreter and Region JIT array stores arrive here after their own checks.
static inline void store_array_element(Obj& array, size_t index, int opcode, Value value) {
    if (opcode == 79 && array.elems.kind() == 'I') {
        array.elems.set_int_fast(index, value.i);
        return;
    }
    const uint32_t bits = uint32_t(value.i);
    switch (opcode) {
    case 84: // bastore takes an int for both byte[] and boolean[].
        value.i = array.elems.kind() == 'Z' ? int32_t(bits & 1u)
                  : int32_t(bits & 0x7fu) - int32_t(bits & 0x80u);
        break;
    case 85: value.i = int32_t(bits & 0xffffu); break;
    case 86: value.i = int32_t(bits & 0x7fffu) - int32_t(bits & 0x8000u); break;
    }
    array.elems.set(index, value);
}
struct Handler { int start = 0, end = 0, pc = 0, catch_cp = 0; };
struct Field { std::string name, desc; uint16_t flags = 0; int slot = -1, owner = -1; bool is_static = false; int const_idx = 0; };
// One slot per bytecode. The first execution resolves the constant pool;
// later executions at this pc use the stored field or method.
struct QuickSite {
    uint8_t kind = 0;      // 1 field, 3 invokestatic/special, 4 invokevirtual/interface
    uint8_t argc = 0;
    uint8_t flags = 0;     // bit 0: returns void; bits 1..4: stream intrinsic
    uint8_t intrinsic = 0; // 1 drawImage, 2 drawRegion, 3 fillRect
    uint8_t library_intrinsic = 0; // Verified bundled class-library leaf methods.
    uint8_t residual_sleep = 0; // 0 unchecked, 1 rejected, 2 clock in remainder sleep.
    uint8_t frame_wait = 0; // 0 unchecked/eligible, 1 rejected, 2 waiting for class metadata.
    uint8_t bounded_deadline = 0; // 0 unchecked, 1 rejected, 2 pure helper anchor, 3 pure helper poll.
    uint32_t frame_wait_class_count = 0; // Derived retry key; class loading appends metadata.
    int a = 0, b = 0;
    int rechecked_deadline = -1; // structural cache, 0 rejected, >0 pattern index
    int compensated_sleep = -1;
    int event_frame_sleep = -1;
    int cached_elapsed = -1; // -1 unchecked, 0 rejected, >0 pattern index
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60 && J2ME_OPT_ARRAY_PERIOD_POLL60 && \
    (J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60)
    // Both CFG states use values 0, 1 and 2. Keep all three optional
    // recognizer caches in the existing space in this per-bytecode entry.
    uint8_t pure_cfg_shape : 2;
    uint8_t pure_cfg_risk : 2;
    QuickSite() : pure_cfg_shape(0), pure_cfg_risk(0) {}
#else
    uint8_t pure_cfg_shape = 0; // 0 unchecked, 1 possible read-only cycle, 2 structural refusal
    uint8_t pure_cfg_risk = 0; // 0 unknown, 1 old single-clock/no-store, 2 requires live CFG guard
#endif
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
    // In existing alignment padding. A native clock and a Java getter call
    // cannot occupy the same bytecode. Both roles cache their result here.
    uint8_t guarded_yield = 0; // unchecked / rejected / positive site
#endif
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60
    uint8_t canvas_yield_first = 0; // 0 untested, 1 rejected, else long local + 2
#endif
#if J2ME_OPT_ARRAY_PERIOD_POLL60
    uint8_t array_period = 0; // Unchecked, rejected, or index into private wait proofs.
#endif
    int cooperative_poll = -1; // CPU-idle only; never frame/time-gate evidence
    int time_gate = -1; // -1 unchecked, 0 ordinary, >0 paced index, <=-2 native deadline local
    int vclass = -1, va = 0, vb = 0;
};
#if J2ME_OPT_CANVAS_DEADLINE_WAIT60 && J2ME_OPT_ARRAY_PERIOD_POLL60 && \
    (J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60)
static_assert(sizeof(QuickSite)==60,"optional wait caches must fit in the existing QuickSite layout");
#endif
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
struct GuardedYieldSite {
    CooperativePollPattern pattern;
#if J2ME_OPT_GUARDED_CLOCK_YIELD && J2ME_OPT_GUARDED_CLOCK_YIELD60
    CooperativePollPattern paced_fuse;
#endif
};
#endif
struct Method {
    uint64_t native_gesture_epoch=0; // Derived from loaded code, never a Java field.
#if J2ME_OPT_PALETTE_LOOKUP60
    struct PaletteLookup {
        struct Slot { int owner=-1, index=-1; } source, output, table;
        int pc=-1, limit=0, column=-1, index=-1, scratch=-1, math_class=-1;
    } palette_lookup;
#endif
    std::string name, desc;
    uint32_t diagnostic_id = 0; // Immutable host label only; never a Java/save field.
    uint16_t flags = 0, max_locals = 0, max_stack = 0;
    std::vector<uint8_t> code;
    std::vector<Handler> handlers;
    std::vector<QuickSite> quick;
    std::vector<private_int_scratch::Plan> int_scratch_sites;
    bool mmapi_stream_factory=false;
    bool long_frame_scanned=false;
    bool local_sleep_scanned=false;
    bool sync_canvas_poll_scanned=false;
    FixedStepBinding fixed_step;
    LocalSleepGatePattern local_sleep_pattern;
    SyncCanvasPollPattern sync_canvas_poll_pattern;
    LongFrameSleepPattern long_frame_pattern;
    bool counter_gate_scanned=false;
    std::shared_ptr<const CounterGatePattern> counter_gate;
    std::vector<TimeGatePattern> time_gates;
    std::vector<RecheckedDeadlinePattern> rechecked_deadlines;
    bool has_rechecked_deadline=false;
    std::vector<CachedElapsedPattern> cached_elapsed_gates;
    std::vector<CooperativePollPattern> cooperative_polls;
    std::vector<CompensatedSleepPattern> compensated_sleep_patterns;
    int carried_anchor_slot=-1; // -1: unscanned; -2: not a closed scheduling field
    std::size_t carried_anchor_classes=0;
    uint64_t carried_anchor_epoch=0;
    std::vector<EventFrameSleepPattern> event_frame_sleep_patterns;
    int event_frame_bridge=-1; // -1 unchecked, 0 rejected, >0 native sleep BCI + 1
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
    std::vector<GuardedYieldSite> guarded_yields;
#endif
    bool native = false;
    int class_id = -1;
    MethodCpuCounters cpu_profile;
    uint8_t read_leaf_kind=0; // derived eligibility; never serialized
    // 4 | result_for_null | (result_for_nonnull << 1) for a verified ()Z body.
    uint8_t read_leaf_ref_results=0;
    // Derived caches for read-leaf fast paths; rebuilt on class reload, never serialized.
    struct SwitchFieldCache {
        int32_t low = 0, high = -1;
        std::vector<int16_t> slots; // -1 = default/unrecognized/unresolved arm
    } switch_field_cache;
    struct FusedLeafCache {
        uint8_t kind = 0; // 0=unchecked, 1=field_int, 2=field_ref, 3=short_mask, 4=none
        int16_t slot = -1;
    } fused_leaf_cache;
    struct StaticGfxPlan {
        uint8_t state = 0; // 0=unchecked, 1=rejected, 2=valid
        uint8_t intrinsic = 0, gfx_argc = 0, callee_ops = 0;
        uint8_t second_intrinsic = 0;
        bool returns_int = false;
        bool cond_invert = false;
        int32_t gfx_vclass = -1;
        int32_t cond_cls = -1, cond_slot = -1;
        uint32_t query_loc = 0;
        int8_t src_param[12] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1}; // >=0 param, -1 const, -2 getstatic, -3 null
        int32_t src_const[12] = {};
        int32_t src_static_cls[12] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
    } static_gfx_plan;
    uint8_t early_void_kind = 0; // 0=unchecked, 1=eligible, 2=rejected
    uint8_t write_leaf_kind = 0; // 0=unchecked, 1=eligible, 2=rejected; never serialized
    uint8_t m3g_batch_hook = 0; // 0=unchecked, 1=none, 2..=trusted M3G batch hook
    uint16_t early_void_ok = 0, early_void_fail = 0;
    uint8_t cached_argc = 255;
    uint8_t read_leaf_jit_state = 0; // 0=cold/unchecked, 1=compiled, 2=rejected; never serialized
    uint64_t read_leaf_jit_epoch = 0;
    void* read_leaf_jit_ptr = nullptr; // non-owning pointer into g_read_leaf_jits (valid iff epoch matches)
    void* method_jit_entry = nullptr;  // V8.3: non-owning pointer into g_jit_regions[m].at[0] (valid iff epoch matches)
    uint64_t method_jit_epoch = 0;
    uint64_t read_leaf_calls=0,read_leaf_fallbacks=0;
    uint64_t write_leaf_calls=0,write_leaf_fallbacks=0;
    jit236::Site jit_site; // nonserialized, epoch-checked native code cache ticket
    std::vector<uint8_t> jitr_skip; uint64_t jitr_skip_epoch = 0; // 1 permanent, 2 waiting for resource progress; never serialized
    uint64_t jitr_resource_generation = 0;
    // Static bytecode proof only; rebuilt with the method on class reload.
    struct ByteFold { int16_t invoke=-1, seed=0, multiplier=0; } byte_fold;
};
struct CpEntry { uint8_t tag = 0; int a = 0, b = 0; std::string utf; int64_t l = 0; };
// Derived lookup only. Strong ownership is the ordinary Java static array in
// j2me/internal/StringLiterals, so J2S5 needs no new fields or record layout.
#include "type_relation.h"
#include "string_positions.h"
struct LiteralCache {
    StringPositions positions;
    uint64_t epoch = 0;
    int roots = 0;
    std::unordered_map<std::string, int> refs;
};
struct Class {
    uint8_t native_gesture_reported=0; // One diagnostic per outcome for this loaded Canvas.
#if J2ME_OPT_DEADLINE_YIELD60
    bool deadline_console_api=false;
#endif
    // Private M3G metadata only: no Java roots, never serialized.
    std::vector<std::pair<int,int>> m3g_slots238;
    // Bounded field lookup cache: declaring class and field index only.
    // Class reconstruction on launch/restore discards this derived metadata.
    std::vector<std::pair<int,int>> m3g_field_slots31;
    // Derived from exact M3G classes on first preparation.
    // Only field offsets / class IDs survive a call. Class reconstruction discards them.
    struct {
        int width, height, shift, pot, pixels;
        int last = -2; // -2 unresolved, -1 unsupported layout
    } m3g_image_slots{};
    struct {
        int rasterData, depthBuffer, rowFog240, rowFogStep240;
        int spanZ239, spanPw239, spanInvPw239, spanFog239;
        int currAlphaFactor, compBlender, texMode;
        int delta[4], step[4];
        int last = -2;
    } m3g_g3d_slots{};
    struct {
        int texImage, mipmaps, blendColor;
        int last = -2;
    } m3g_tex_slots{};
    struct {
        int v, invW, t, colors, sortZ, hasVertexColors;
        int last = -2;
    } m3g_tri_slots{};
    struct {
        int numVertices, numComponents, componentType, byteData, shortData;
        int last = -2;
    } m3g_va_slots{};
    struct {
        int rendering, scope, mode, color, intensity;
        int constant, linear, quadratic, cutoffCos, exponent;
        int last = -2;
    } m3g_light_slots{};
    struct {
        int translate, rotate, scale, matrix;
        int last = -2;
    } m3g_xformable_slots{};
    int m3g_matrix_slot = -2; // Transform.matrix "[F"
    int m3g_enum_cids[6] = {-2,-2,-2,-2,-2,-2}; // cached enum class IDs for kind()
    uint8_t m3g_exact_tag = 0; // 0=unresolved, 1..11=specific M3G/Vector classes, 255=other
    uint8_t m3g_std_xformable = 0; // 0=unresolved, 1=no, 2=yes
    bool trusted_startup_api = false; // exact unchanged MIDlet/StartTask/Thread API bytes
    bool trusted_m3g_gpu = false; // Exact frozen API SHA; derived, never serialized.
    uint8_t trusted_library = 0;
    int library_value_slot = -1, library_keys_slot = -1, library_count_slot = -1;
    // Derived stream layout only, rebuilt with the class on launch/restore.
    // -2 unresolved, -1 absent; no object values or Java roots are retained.
    int stream_slots[5] = {-2,-2,-2,-2,-2};
    std::string name;
    NativeClassId native_id = NativeClassId::Unresolved;
    int super_id = -1;
    vm_type::Relation relation;
    std::vector<int> interfaces;
    std::vector<Field> fields;
    std::vector<Method> methods;
    std::vector<CpEntry> cp;
    int instance_fields = 0;
    // Derived at class layout; no heap references, never part of J2S5.
    uint64_t instance_wide_mask = 0;
    bool instance_plan = false, instance_thread = false;
    std::vector<Value> statics;
    int init_state = 0, init_error = 0; // prepared / initializing / initialized / erroneous
    void* init_owner = nullptr;
    Method init_stub;
    uint16_t flags = 0;
};
 VMS_HEAP_ACCESSOR(g_frame_buffer_pool, FrameBufferPool<Value>)
struct Frame {
    uint64_t native_gesture_edge=0;
    int native_gesture_branch=-1;
    uint8_t native_gesture_role=0;
    int int_scratch_site=-1; // A restored frame must establish fresh private ownership.
    ResourceKey int_scratch_ref;
    uint64_t startup_activation=0; // transient constructor ticket, never serialized
    Method* method = nullptr;
    uint64_t native_deadline_activation = 0; // transient provenance; not part of SavFrame/J2S5
    uint64_t cpu_raster_scope = 0; // main-only; never serialized; restored frames remain synchronous
    uint32_t cpu_raster_epoch = 0;
    uint64_t event_frame_cycle = 0; // transient loop iteration identity; not serialized
    uint64_t local_sleep_cycle = 0; // transient local-clock receipt identity
    CooperativePollObservation cooperative_poll; // transient; restore starts with no evidence
    CooperativePollObservation pure_poll; // idle-loop evidence must not erase an earned frame wait
    std::shared_ptr<PureCfgFrameState> pure_cfg; // lazy, transient; no values/roots retained
#if J2ME_OPT_FRAME_POOL
    using ValueVec = std::vector<Value>;
#else
    using ValueVec = SmallValueVec<Value, 16>;
#endif
    ValueVec locals, stack;
    int pc = 0, op_pc = 0;
    int sync_monitor = 0, init_class = -1;
    bool sync_acquired = false, entry_checked = false, return_object = false, init_super_pending = false;
    bool midlet_step_updated=false; // transient post-update evidence
    Value constructed;
    Frame() = default;
    Frame(const Frame&) = default;
    Frame& operator=(const Frame&) = default;
    Frame(Frame&&) noexcept = default;
    Frame& operator=(Frame&&) noexcept = default;
#if J2ME_OPT_FRAME_POOL
    ~Frame() {
        if (locals.capacity()) VMS_HEAP(g_frame_buffer_pool).release(locals);
        if (stack.capacity()) VMS_HEAP(g_frame_buffer_pool).release(stack);
    }
#endif
};
