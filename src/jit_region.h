#pragma once
// P6.2 T2 / P6.3 T3 / R52: region JIT (+ non-empty-stack entry, checkcast/instanceof, monomorphic IC inlining,
// inline machine-code heap/field/array/Vector/switch-field/early-void fast paths for x86-64 & AArch64,
// multi-entry region reuse, basic-block budget batching with local peephole fusion & exact cold-tail fallback).
#include "native_jit236.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>
namespace jitr {
using jit236::Bytes; using jit236::Constant;
// Helper ABI: returns (uint64(ref)<<32)|uint32(i); 0xFFFFFFFF in the high half = bail (op not executed).
using Helper = uint64_t (*)(int32_t a, int32_t b, int32_t c);

// Live runtime pointers read once in the region prologue (invariant across a region call since no allocation runs inside).
struct RuntimeState {
    const void* const* heap_data = nullptr;   // offset 0:  g_heap_raw.data() (Obj* const*)
    size_t heap_size = 0;                     // offset 8:  g_heap_raw.size()
    uint64_t* resver_clock = nullptr;         // offset 16: &resver::g_clock
    uint64_t* resver_array_content = nullptr; // offset 24: &resver::g_stats.array_content
    const void* entry_target = nullptr;       // offset 32: optional multi-entry jump target (nullptr = default entry)
    const void* current_ctx = nullptr;        // offset 40: &current_context() (invariant inside region)
    const void* cast_sites_base = nullptr;    // offset 48: g_jitr_casts.data() (refreshed before every call)
    uint32_t cast_sites_len = 0;              // offset 56: g_jitr_casts.size()
    uint32_t counter_gate_active = 0;         // offset 60: 1 when g_counter_gate_owner != nullptr
    uint32_t ic_budget = 0;                   // offset 64: remaining budget passed to dynamic-cost IC helper
    uint32_t last_ic_ops = 0;                 // offset 68: exact ops consumed by dynamic-cost IC helper
};
static_assert(offsetof(RuntimeState, heap_data) == 0, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, heap_size) == 8, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, resver_clock) == 16, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, resver_array_content) == 24, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, entry_target) == 32, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, current_ctx) == 40, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, cast_sites_base) == 48, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, cast_sites_len) == 56, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, counter_gate_active) == 60, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, ic_budget) == 64, "RuntimeState ABI");
static_assert(offsetof(RuntimeState, last_ic_ops) == 68, "RuntimeState ABI");

// Verified runtime byte offsets inside Obj / ArrayStorage / Monitor / JitrCastSite for inline machine-code fast paths.
struct RuntimeLayout {
    bool enabled = false;
    uint16_t off_cls = 0;               // Obj::cls (int32_t)
    uint16_t off_is_array = 0;          // Obj::is_array (uint8_t)
    uint16_t off_is_object_array = 0;   // Obj::is_object_array (uint8_t)
    uint16_t off_indexed_key = 0;       // Obj::indexed_key (uint8_t)
    uint16_t off_fast_fields = 0;       // Obj::fast_fields (Value*)
    uint16_t off_fast_fields_len = 0;   // Obj::fast_fields_len (uint32_t)
    uint16_t off_fast_monitor = 0;      // Obj::fast_monitor (Monitor*)
    uint16_t off_mon_owner = 0;         // Monitor::owner (JavaThreadContext*)
    uint16_t off_arr_fast_data = 0;     // Obj::elems.fast_data_ (uint8_t*)
    uint16_t off_arr_length = 0;        // Obj::elems.length_ (uint32_t)
    uint16_t off_arr_kind = 0;          // Obj::elems.kind_ (uint8_t / char)
    uint16_t off_arr_content_ver = 0;   // Obj::elems.content_version_ (uint64_t)
    uint16_t off_cast_stride = 0;       // sizeof(JitrCastSite)
    uint16_t off_cast_ok_cls = 0;       // offsetof(JitrCastSite, ok_cls)
    uint16_t off_cast_no_cls = 0;       // offsetof(JitrCastSite, no_cls)
    uint16_t off_array_elem_cls = 0;    // Obj::array_elem_cls (int32_t)
    uint16_t sizeof_value = 16;         // sizeof(Value) == 16 (compact tagged slot ABI)
    uint16_t off_arr_ref_ver = 0;       // ArrayStorage reference revision (uint64_t)
    uint16_t off_arr_last_ref_write = 0; // ArrayStorage last reference index (size_t)
};

struct Helpers {
    Helper getfield = nullptr, aload = nullptr, alen = nullptr;
    Helper icget = nullptr, icchk = nullptr, cast = nullptr, inst = nullptr, icgfx = nullptr;
    Helper iastore = nullptr, getstatic = nullptr;
    Helper bastore = nullptr, castore = nullptr, sastore = nullptr;
    Helper icreadleaf = nullptr, icreadleaf_args = nullptr, icvector_read = nullptr;
    Helper putfield = nullptr, int_scratch = nullptr, static_leaf = nullptr, static_gfx = nullptr, icsetter = nullptr;
    Helper fastore = nullptr, m3g_native = nullptr;
    Helper putstatic = nullptr, aastore = nullptr, static_readleaf = nullptr, early_void_leaf = nullptr;
    Helper anewarray = nullptr, icwriteleaf = nullptr, newobj = nullptr;
    const RuntimeState* rt = nullptr;
    const RuntimeLayout* layout = nullptr;
    Helper method_jit = nullptr;
};

// V8.2: Direct AArch64-to-AArch64 descriptor for helper-free compiled ReadLeafJit methods.
struct ReadLeafDirectDesc {
    void* fn = nullptr;                 // offset 0: entry->exe.fn (nullptr when stale/uninstalled)
    uint32_t id = 0;                    // offset 8: entry->exe.id
    uint32_t code_size = 0;             // offset 12: m->code.size()
    uint16_t locals = 0;                // offset 16: entry->locals
    uint16_t stack = 0;                 // offset 18: m->max_stack
    int32_t ret_pc0 = -1;               // offset 20: 1st valid return PC (-1 if none)
    int32_t ret_pc1 = -1;               // offset 24: 2nd valid return PC (-1 if none)
    int32_t ret_pc2 = -1;               // offset 28: 3rd valid return PC (-1 if none)
    const uint8_t* ret_flags = nullptr; // offset 32: fallback table when >3 return PCs
};
static_assert(offsetof(ReadLeafDirectDesc, fn) == 0, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, id) == 8, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, code_size) == 12, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, locals) == 16, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, stack) == 18, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, ret_pc0) == 20, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, ret_pc1) == 24, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, ret_pc2) == 28, "ReadLeafDirectDesc ABI");
static_assert(offsetof(ReadLeafDirectDesc, ret_flags) == 32, "ReadLeafDirectDesc ABI");

// T3 / R52 / R53 / V8 monomorphic IC. Guard miss / null -> exit at the invoke pc (not executed).
enum IcKind : uint8_t {
    IC_NONE = 0, IC_GET = 1, IC_CONST = 2, IC_VOID = 3, IC_SELF = 4, IC_READLEAF = 5,
    IC_GFX = 6, IC_READLEAF_ARGS = 7, IC_VECTOR_READ = 8, IC_STATIC_ABS = 9,
    IC_SETTER = 10, IC_STATIC_LEAF = 11, IC_STATIC_GFX = 12,
    IC_EARLY_VOID = 13, IC_VECTOR_WRAP = 14, IC_STATIC_NATIVE = 15, IC_INST_NATIVE = 16,
    IC_STATIC_REFTEST = 17, IC_STATIC_MINMAX = 18, IC_STATIC_READLEAF = 19, IC_EARLY_VOID_LEAF = 20,
    IC_WRITELEAF = 21, IC_METHOD_JIT = 22
};
enum FastSubKind : uint8_t { FAST_NONE = 0, FAST_REF_TEST = 1, FAST_SWITCH_FIELD = 2, FAST_DYN_COST = 3 };
inline bool graphics_query(unsigned id) { return id >= 10 && id <= 16; }
using OpCost = uint8_t;
constexpr OpCost AbsNonnegativeCost = 5, AbsNegativeCost = 7;
struct IcSite {
    uint8_t kind = IC_NONE, argc = 0, fast_subkind = FAST_NONE;
    OpCost cost = 0;
    int32_t cls = -1, slot = 0, value = 0;
    int32_t fast_a = 0, fast_b = 0;
    const void* ptr = nullptr;
};
// Packs two concrete class IDs into a non-negative 32-bit guard token for 2-way PIC
// sites resolving to the exact same target Method*. c2 < 0 keeps raw monomorphic c1.
inline int32_t pack_ic_cls(int32_t c1, int32_t c2) {
    if (c1 < 0 || c1 > 0xffff || c2 < 0 || c2 > 0x7ffe || c1 == c2) return c1;
    return c1 | ((c2 + 1) << 16);
}
constexpr uint64_t Bail = 0xFFFFFFFF00000000ull;
inline uint64_t pack(int32_t i, int32_t ref) { return (uint64_t(uint32_t(ref)) << 32) | uint32_t(i); }
struct StaticSite { int32_t cls = -1, slot = -1; void* ptr = nullptr; };
struct IntScratchSite { int32_t site_idx = -1, local = -1, size = 0, store_pc = -1, end = -1; OpCost cost = 0; };

struct Spec {
    const uint8_t* code = nullptr; size_t size = 0; int entry = 0; unsigned max_locals = 0, max_stack = 0;
    const std::vector<Constant>* constants = nullptr;
    const std::vector<int>* field_slot = nullptr;
    unsigned entry_depth = 0;
    const std::vector<IcSite>* ic = nullptr;
    const std::vector<int>* cast_site = nullptr;
    bool int_array_stores = false;
    const std::vector<StaticSite>* static_site = nullptr;
    const std::vector<int>* putfield_slot = nullptr;
    const std::vector<IntScratchSite>* int_scratch = nullptr;
    const std::vector<StaticSite>* putstatic_site = nullptr;
    bool object_array_stores = false;
    const std::vector<int>* anewarray_site = nullptr;
    bool newarray_enable = false;
    const std::vector<int>* newobj_site = nullptr;
    bool long_ops = false;
    bool allow_lcmp = false;
    const std::vector<int64_t>* long_constants = nullptr;
    const std::vector<uint8_t>* long_const_valid = nullptr;
    const std::vector<int>* long_field_slot = nullptr;
    const std::vector<StaticSite>* long_static_site = nullptr;
};

enum Kind : uint8_t { K_NONE = 0, K_OP = 1, K_EXIT = 2 };
struct Ins {
    int pc = 0, next = 0, op = 0, index = 0, target = -1, depth = 0;
    int32_t value = 0, aux = 0, fast_a = 0, fast_b = 0;
    int64_t lvalue = 0;
    const void* ptr = nullptr;
    OpCost cost = 1;
    uint8_t fast_subkind = FAST_NONE;
    unsigned argc = 0;
    Kind kind = K_NONE;
    std::vector<std::pair<int32_t, int>> sw;
};
constexpr size_t MaxSwitchCases = 64;
inline int32_t s32(const uint8_t* p) { return int32_t((uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3])); }
constexpr int OP_IC = 0x100;
constexpr int OP_INT_SCRATCH = 0x200;
constexpr int OP_GETFIELD_LONG = 0x201;
constexpr int OP_GETSTATIC_LONG = 0x202;

struct Region {
    std::vector<Ins> ins;
    std::vector<int8_t> depth;
    std::vector<uint64_t> long_mask; // non-empty iff has_long: bit k = 1 means stack slot k holds raw int64_t
    std::vector<uint8_t> stored;
    std::vector<uint8_t> loaded;
    unsigned locals = 0, stack = 0;
    int ops = 0;
    bool has_long = false;
    bool has_lcmp = false;
};
constexpr unsigned MaxLocals = 255, MaxStack = 64; constexpr size_t MaxIns = 2048;
static_assert(MaxStack <= INT8_MAX, "verified depths and the unreachable sentinel must fit in int8_t");
inline int s16(const uint8_t* p) { int v = (p[0] << 8) | p[1]; return v < 32768 ? v : v - 65536; }
inline bool is_pacing_lcmp_pc(int pc) {
    switch (pc) {
    case 17: case 20: case 22: case 33: case 37: case 42: case 45:
    case 53: case 61: case 63: case 65: case 107: case 111: case 137:
    case 146: case 152: case 304: case 359: case 490: case 502: case 935:
        return true;
    default:
        return false;
    }
}
inline bool load_op(int op) { return op == 21 || op == 23 || op == 25 || (op >= 26 && op <= 29) || (op >= 34 && op <= 37) || (op >= 42 && op <= 45); }
inline bool iload_op(int op) { return op == 21 || (op >= 26 && op <= 29); }
inline bool aload_op(int op) { return op == 25 || (op >= 42 && op <= 45); }
inline bool store_op(int op) { return op == 54 || op == 56 || op == 58 || (op >= 59 && op <= 62) || (op >= 67 && op <= 70) || (op >= 75 && op <= 78); }
inline bool istore_op(int op) { return op == 54 || (op >= 59 && op <= 62); }
inline bool iconst_op(int op) { return (op >= 2 && op <= 8) || (op >= 11 && op <= 13) || op == 16 || op == 17 || op == 18 || op == 19; }
inline bool is_int_const(const Ins& n) { return iconst_op(n.op) && n.aux == 0; }
inline bool fbinop(int op) { return op == 98 || op == 102 || op == 106 || op == 110 || op == 149 || op == 150; }
inline bool funary(int op) { return op == 118 || op == 134; }
inline bool lbinop(int op) { return op == 97 || op == 105 || op == 127 || op == 129 || op == 131; }
inline bool lshift(int op) { return op == 121 || op == 123 || op == 125; }
inline bool lpure_op(int op) { return op == 9 || op == 10 || op == 20 || op == 88 || op == 117 || op == 133 || op == 136 || op == 148 || lbinop(op) || lshift(op); }
inline bool cond1(int op) { return (op >= 153 && op <= 158) || op == 198 || op == 199; }
inline bool cond2(int op) { return op >= 159 && op <= 166; }

// Builds the region reachable from s.entry. false = do not compile (inconsistent depth, too big, malformed).
inline bool build(const Spec& s, Region& r) {
    r = Region{}; if (!s.code || !s.size || s.size > 65535 || size_t(s.entry) >= s.size) return false;
    if (s.max_locals > MaxLocals || s.max_stack > MaxStack || s.entry_depth > s.max_stack) return false;
    r.locals = s.max_locals; r.stack = s.max_stack; r.depth.assign(s.size, -1);
    r.stored.assign(s.max_locals, 0); r.loaded.assign(s.max_locals, 0);
    std::vector<uint64_t> lmask;
    if (s.long_ops) lmask.assign(s.size, 0);
    std::vector<int> work{s.entry}; r.depth[size_t(s.entry)] = int8_t(s.entry_depth); std::vector<int> at(s.size, -1);
    auto send = [&](int pc, int d, uint64_t m) { if (pc < 0 || size_t(pc) >= s.size) return false;
        if (r.depth[size_t(pc)] < 0) { r.depth[size_t(pc)] = int8_t(d); if (s.long_ops) lmask[size_t(pc)] = m; work.push_back(pc); return true; }
        return r.depth[size_t(pc)] == d && (!s.long_ops || lmask[size_t(pc)] == m); };
    while (!work.empty()) {
        const int pc = work.back(); work.pop_back(); if (at[size_t(pc)] >= 0) continue;
        if (r.ins.size() >= MaxIns) return false;
        Ins n; n.pc = pc; n.op = s.code[size_t(pc)]; n.depth = r.depth[size_t(pc)]; const int d = n.depth;
        const uint64_t cur_mask = s.long_ops ? lmask[size_t(pc)] : 0ull;
        uint64_t next_mask = cur_mask;
        bool long_op_handled = false;
        auto have = [&](size_t k) { return size_t(pc) + k < s.size; };
        int len = 1, need = 0, delta = 0; bool ok = true;
        const int op = n.op;
        if (op == 0) { }
        else if (op >= 2 && op <= 8) { n.value = op - 3; delta = 1; }
        else if (op == 1) { delta = 1; }
        else if ((op == 9 || op == 10) && s.long_ops) { n.lvalue = op - 9; delta = 1; if (d < 64) next_mask = cur_mask | (1ull << d); long_op_handled = true; }
        else if (op == 11) { n.value = 0; delta = 1; }
        else if (op == 12) { n.value = 0x3f800000; delta = 1; }
        else if (op == 13) { n.value = 0x40000000; delta = 1; }
        else if (op == 16) { if (!have(1)) return false; n.value = int8_t(s.code[pc + 1]); len = 2; delta = 1; }
        else if (op == 17) { if (!have(2)) return false; n.value = s16(s.code + pc + 1); len = 3; delta = 1; }
        else if (op == 18 || op == 19) { if (!have(op == 18 ? 1 : 2)) return false; unsigned x = op == 18 ? s.code[pc + 1] : unsigned((s.code[pc + 1] << 8) | s.code[pc + 2]);
            len = op == 18 ? 2 : 3;
            if (s.constants && x < s.constants->size() && ((*s.constants)[x].integer || (*s.constants)[x].is_ref)) {
                n.value = (*s.constants)[x].value;
                n.aux = (*s.constants)[x].is_ref ? 1 : 0;
                delta = 1;
            } else ok = false; }
        else if (op == 20 && s.long_ops) { if (!have(2)) return false; len = 3; unsigned x = unsigned((s.code[pc + 1] << 8) | s.code[pc + 2]);
            if (s.long_constants && s.long_const_valid && x < s.long_constants->size() && x < s.long_const_valid->size() && (*s.long_const_valid)[x]) {
                n.lvalue = (*s.long_constants)[x]; delta = 1; if (d < 64) next_mask = cur_mask | (1ull << d);
            } else ok = false;
            long_op_handled = true; }
        else if (op == 21 || op == 23 || op == 25 || op == 54 || op == 56 || op == 58) { if (!have(1)) return false; n.index = s.code[pc + 1]; len = 2; if (op <= 25) delta = 1; else { need = 1; delta = -1; } }
        else if ((op >= 26 && op <= 29) || (op >= 34 && op <= 37) || (op >= 42 && op <= 45)) { n.index = (op - 26) % 4; delta = 1; }
        else if ((op >= 59 && op <= 62) || (op >= 67 && op <= 70) || (op >= 75 && op <= 78)) { n.index = (op - 59) % 4; need = 1; delta = -1; }
        else if (op == 132) { if (!have(2)) return false; n.index = s.code[pc + 1]; n.value = int8_t(s.code[pc + 2]); len = 3; }
        else if (op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53) { need = 2; delta = -1; }
        else if (((op == 79 || op == 81 || op == 84 || op == 85 || op == 86) && s.int_array_stores) ||
                 (op == 83 && s.object_array_stores)) { need = 3; delta = -3; }
        else if (op == 190) { need = 1; }
        else if (op == 178) { if (!have(2)) return false; len = 3; delta = 1;
            if (s.static_site && size_t(pc) < s.static_site->size() && (*s.static_site)[size_t(pc)].cls >= 0 && (*s.static_site)[size_t(pc)].slot >= 0) {
                n.aux = (*s.static_site)[size_t(pc)].cls; n.index = (*s.static_site)[size_t(pc)].slot; n.ptr = (*s.static_site)[size_t(pc)].ptr;
            } else if (s.long_ops && s.long_static_site && size_t(pc) < s.long_static_site->size() && (*s.long_static_site)[size_t(pc)].ptr != nullptr) {
                n.op = OP_GETSTATIC_LONG; n.aux = (*s.long_static_site)[size_t(pc)].cls; n.index = (*s.long_static_site)[size_t(pc)].slot; n.ptr = (*s.long_static_site)[size_t(pc)].ptr;
                if (d < 64) next_mask = cur_mask | (1ull << d);
                long_op_handled = true;
            } else ok = false; }
        else if (op == 179) { if (!have(2)) return false; len = 3; need = 1; delta = -1;
            if (!s.putstatic_site || size_t(pc) >= s.putstatic_site->size() || (*s.putstatic_site)[size_t(pc)].cls < 0 || (*s.putstatic_site)[size_t(pc)].slot < 0) ok = false;
            else { n.aux = (*s.putstatic_site)[size_t(pc)].cls; n.index = (*s.putstatic_site)[size_t(pc)].slot; n.ptr = (*s.putstatic_site)[size_t(pc)].ptr; } }
        else if (op == 180) { if (!have(2)) return false; len = 3; need = 1;
            if (s.field_slot && size_t(pc) < s.field_slot->size() && (*s.field_slot)[size_t(pc)] >= 0) {
                n.index = (*s.field_slot)[size_t(pc)];
            } else if (s.long_ops && s.long_field_slot && size_t(pc) < s.long_field_slot->size() && (*s.long_field_slot)[size_t(pc)] >= 0) {
                if (d < 1 || (cur_mask & (1ull << (d - 1)))) ok = false;
                else { n.op = OP_GETFIELD_LONG; n.index = (*s.long_field_slot)[size_t(pc)]; next_mask = cur_mask | (1ull << (d - 1)); }
                long_op_handled = true;
            } else ok = false; }
        else if (op == 181) { if (!have(2)) return false; len = 3; need = 2; delta = -2;
            if (!s.putfield_slot || size_t(pc) >= s.putfield_slot->size() || (*s.putfield_slot)[size_t(pc)] < 0) ok = false; else n.index = (*s.putfield_slot)[size_t(pc)]; }
        else if (op == 187) {
            if (!have(2)) return false;
            len = 3; need = 0; delta = 1;
            if (!s.newobj_site || size_t(pc) >= s.newobj_site->size() || (*s.newobj_site)[size_t(pc)] < 0) ok = false;
            else n.index = (*s.newobj_site)[size_t(pc)];
        }
        else if (op == 188) {
            if (!have(1)) return false;
            len = 2; need = 1; delta = -1;
            const IntScratchSite* sc = s.int_scratch && size_t(pc) < s.int_scratch->size() ? &(*s.int_scratch)[size_t(pc)] : nullptr;
            if (sc && sc->site_idx >= 0 && sc->local >= 0 && unsigned(sc->local) < s.max_locals &&
                sc->end > pc && size_t(sc->end) <= s.size && sc->cost >= 2 && d + 3 <= int(s.max_stack)) {
                n.op = OP_INT_SCRATCH; n.index = sc->site_idx; n.aux = sc->local; n.value = sc->store_pc;
                n.cost = sc->cost; len = sc->end - pc;
            } else if (s.newarray_enable && s.code[pc + 1] >= 4 && s.code[pc + 1] <= 11) {
                delta = 0; n.op = 189; n.index = -int(s.code[pc + 1]);
            } else {
                ok = false;
            }
        }
        else if (op == 189) {
            if (!have(2)) return false;
            len = 3; need = 1; delta = 0;
            if (!s.anewarray_site || size_t(pc) >= s.anewarray_site->size() || (*s.anewarray_site)[size_t(pc)] < 0) ok = false;
            else n.index = (*s.anewarray_site)[size_t(pc)];
        }
        else if (op == 87) { need = 1; delta = -1; }
        else if (op == 88 && s.long_ops) {
            if (d >= 1 && (cur_mask & (1ull << (d - 1)))) { need = 1; delta = -1; next_mask = cur_mask & ~(1ull << (d - 1)); long_op_handled = true; }
            else ok = false;
        }
        else if (op == 89) { need = 1; delta = 1; }
        else if (op == 90) { need = 2; delta = 1; }
        else if (op == 91) { need = 3; delta = 1; }
        else if (op == 92) { need = 2; delta = 2; }
        else if (op == 95) { need = 2; }
        else if (op == 96 || op == 100 || op == 104 || op == 108 || op == 112 || op == 120 || op == 122 || op == 124 || op == 126 || op == 128 || op == 130 || fbinop(op)) { need = 2; delta = -1; }
        else if (op == 116 || (op >= 145 && op <= 147) || funary(op) || op == 139) { need = 1; }
        else if (op == 133 && s.long_ops) { need = 1; if (d < 1 || (cur_mask & (1ull << (d - 1)))) ok = false; else next_mask = cur_mask | (1ull << (d - 1)); long_op_handled = true; }
        else if (op == 136 && s.long_ops) { need = 1; if (d < 1 || !(cur_mask & (1ull << (d - 1)))) ok = false; else next_mask = cur_mask & ~(1ull << (d - 1)); long_op_handled = true; }
        else if (op == 117 && s.long_ops) { need = 1; if (d < 1 || !(cur_mask & (1ull << (d - 1)))) ok = false; else next_mask = cur_mask; long_op_handled = true; }
        else if (lbinop(op) && s.long_ops) { need = 2; delta = -1; if (d < 2 || !(cur_mask & (1ull << (d - 2))) || !(cur_mask & (1ull << (d - 1)))) ok = false; else next_mask = (cur_mask & ~(1ull << (d - 1))) | (1ull << (d - 2)); long_op_handled = true; }
        else if (lshift(op) && s.long_ops) { need = 2; delta = -1; if (d < 2 || !(cur_mask & (1ull << (d - 2))) || (cur_mask & (1ull << (d - 1)))) ok = false; else next_mask = cur_mask & ~(1ull << (d - 1)); long_op_handled = true; }
        else if (op == 148 && s.long_ops) { need = 2; delta = -1;
            if (!s.allow_lcmp || is_pacing_lcmp_pc(pc) ||
                d < 2 || !(cur_mask & (1ull << (d - 2))) || !(cur_mask & (1ull << (d - 1)))) ok = false;
            else next_mask = cur_mask & ~((1ull << (d - 1)) | (1ull << (d - 2)));
            long_op_handled = true; }
        else if (cond1(op)) { if (!have(2)) return false; len = 3; need = 1; delta = -1; n.target = pc + s16(s.code + pc + 1); }
        else if (cond2(op)) { if (!have(2)) return false; len = 3; need = 2; delta = -2; n.target = pc + s16(s.code + pc + 1); }
        else if (op == 167) { if (!have(2)) return false; len = 3; n.target = pc + s16(s.code + pc + 1); }
        else if (op == 200) { if (!have(4)) return false; len = 5; n.target = pc + s32(s.code + pc + 1); }
        else if (op == 192 || op == 193) { if (!have(2)) return false; len = 3; need = 1; n.aux = -1; n.value = -1;
            if (!s.cast_site || size_t(pc) >= s.cast_site->size() || (*s.cast_site)[size_t(pc)] < 0) ok = false; else n.index = (*s.cast_site)[size_t(pc)]; }
        else if (op == 184) {
            if (!have(2)) return false;
            len = 3;
            const auto* ic = s.ic && size_t(pc) < s.ic->size() ? &(*s.ic)[size_t(pc)] : nullptr;
            if (!ic || ic->kind == IC_NONE || ic->cost < 1) ok = false;
            else if (ic->kind == IC_STATIC_ABS) {
                need = 1; delta = 0;
                if (ic->argc != 1 || ic->cost != AbsNonnegativeCost || ic->value != AbsNegativeCost) ok = false;
                else { n.op = OP_IC + IC_STATIC_ABS; n.cost = ic->cost; n.value = ic->value; }
            } else if (ic->kind == IC_STATIC_REFTEST) {
                need = 1; delta = 0;
                if (ic->argc != 1) ok = false;
                else { n.op = OP_IC + IC_STATIC_REFTEST; n.argc = 1; n.cost = ic->cost; n.value = ic->value; }
            } else if (ic->kind == IC_STATIC_MINMAX) {
                need = 2; delta = -1;
                if (ic->argc != 2) ok = false;
                else { n.op = OP_IC + IC_STATIC_MINMAX; n.argc = 2; n.cost = ic->cost; n.value = ic->value; }
            } else if (ic->kind == IC_STATIC_LEAF || ic->kind == IC_STATIC_READLEAF) {
                need = int(ic->argc); delta = 1 - int(ic->argc);
                if (ic->argc > 8) ok = false;
                else { n.op = OP_IC + ic->kind; n.argc = ic->argc; n.cost = ic->cost; n.index = ic->slot; n.aux = ic->cls; n.value = ic->value; n.fast_subkind = ic->fast_subkind; n.fast_a = ic->fast_a; n.fast_b = ic->fast_b; n.ptr = ic->ptr; }
            } else if (ic->kind == IC_STATIC_GFX) {
                need = int(ic->argc); delta = (ic->value == 1 ? 1 : 0) - int(ic->argc);
                if (ic->argc > 10) ok = false;
                else { n.op = OP_IC + IC_STATIC_GFX; n.argc = ic->argc; n.cost = ic->cost; n.index = ic->slot; n.aux = ic->cls; n.value = ic->value; }
            } else if (ic->kind == IC_EARLY_VOID_LEAF || ic->kind == IC_WRITELEAF || ic->kind == IC_METHOD_JIT) {
                const bool ret_val = ((ic->kind == IC_WRITELEAF || ic->kind == IC_METHOD_JIT) && ic->value == 1);
                need = int(ic->argc); delta = (ret_val ? 1 : 0) - int(ic->argc);
                if (ic->argc > 8) ok = false;
                else { n.op = OP_IC + ic->kind; n.argc = ic->argc; n.cost = ic->cost; n.index = ic->slot; n.aux = -1; n.value = ret_val ? 1 : 0; n.fast_a = 0; n.fast_subkind = ic->fast_subkind; }
            } else if (ic->kind == IC_STATIC_NATIVE) {
                need = int(ic->argc); delta = 1 - int(ic->argc);
                if (ic->argc > 24) ok = false;
                else { n.op = OP_IC + IC_STATIC_NATIVE; n.argc = ic->argc; n.cost = ic->cost; n.index = ic->slot; n.aux = ic->cls; n.value = ic->value; }
            } else ok = false;
        }
        else if (op == 182 || op == 183 || op == 185) { len = op == 185 ? 5 : 3; if (!have(size_t(len - 1))) return false;
            const IcSite* ic = s.ic && size_t(pc) < s.ic->size() ? &(*s.ic)[size_t(pc)] : nullptr;
            if (!ic || ic->kind == IC_NONE || ic->cost < 1) ok = false;
            else if (op == 185 && (s.code[pc + 3] != unsigned(ic->argc) + 1 || s.code[pc + 4] != 0)) ok = false;
            else { n.op = OP_IC + ic->kind; n.argc = ic->argc; n.cost = ic->cost; n.aux = ic->cls; n.index = ic->slot; n.value = ic->value;
                n.fast_subkind = ic->fast_subkind; n.fast_a = ic->fast_a; n.fast_b = ic->fast_b; n.ptr = ic->ptr;
                need = int(ic->argc) + 1;
                if (ic->kind == IC_GFX && graphics_query(unsigned(ic->value))) {
                    if (ic->argc != 0) ok = false;
                } else if (ic->kind == IC_VOID || ic->kind == IC_GFX || ic->kind == IC_SETTER || ic->kind == IC_EARLY_VOID || ic->kind == IC_EARLY_VOID_LEAF || ic->kind == IC_WRITELEAF || ic->kind == IC_METHOD_JIT) {
                    if (ic->kind == IC_SETTER && (ic->argc < 1 || ic->argc > 2)) ok = false;
                    if (ic->kind == IC_EARLY_VOID && (ic->argc < 1 || ic->argc > 8)) ok = false;
                    if (ic->kind == IC_EARLY_VOID_LEAF || ic->kind == IC_WRITELEAF || ic->kind == IC_METHOD_JIT) {
                        if (ic->argc > 7) ok = false;
                        else n.fast_a = 1 | (op == 185 ? 2 : 0);
                    }
                    const bool ret_val = ((ic->kind == IC_WRITELEAF || ic->kind == IC_METHOD_JIT) && ic->value == 1);
                    delta = (ret_val ? 1 : 0) - need;
                }
                else if (ic->kind == IC_SELF || ic->kind == IC_GET || ic->kind == IC_CONST || ic->kind == IC_READLEAF ||
                         ic->kind == IC_READLEAF_ARGS || ic->kind == IC_VECTOR_READ || ic->kind == IC_VECTOR_WRAP || ic->kind == IC_INST_NATIVE) {
                    if (ic->kind == IC_VECTOR_WRAP && ic->argc > 1) ok = false;
                    if (ic->kind == IC_INST_NATIVE && ic->argc > 24) ok = false;
                    delta = -int(ic->argc);
                }
                else ok = false; } }
        else if (op == 170 || op == 171) {
            const size_t base = (size_t(pc) + 4) & ~size_t(3); need = 1; delta = -1;
            if (base + 8 > s.size) return false; n.target = pc + s32(s.code + base);
            if (op == 170) { const int32_t lo = s32(s.code + base + 4); if (base + 12 > s.size) return false; const int32_t hi = s32(s.code + base + 8);
                if (hi < lo) return false; const int64_t cnt = int64_t(hi) - int64_t(lo) + 1; if (base + 12 + size_t(4 * cnt) > s.size) return false;
                len = int(base + 12 + size_t(4 * cnt) - size_t(pc));
                if (size_t(cnt) > MaxSwitchCases) ok = false;
                else for (int64_t k = 0; k < cnt; ++k) n.sw.push_back({int32_t(int64_t(lo) + k), pc + s32(s.code + base + 12 + size_t(4 * k))}); }
            else { const int32_t np = s32(s.code + base + 4); if (np < 0 || base + 8 + size_t(8) * size_t(np) > s.size) return false;
                len = int(base + 8 + size_t(8) * size_t(np) - size_t(pc));
                if (size_t(np) > MaxSwitchCases) ok = false;
                else for (int32_t k = 0; k < np; ++k) n.sw.push_back({s32(s.code + base + 8 + size_t(8 * k)), pc + s32(s.code + base + 12 + size_t(8 * k))}); } }
        else ok = false;
        n.next = pc + len;
        if (ok && (load_op(op) || store_op(op) || op == 132) && unsigned(n.index) >= s.max_locals) ok = false;
        if (ok && (d < need || unsigned(d + delta) > s.max_stack)) ok = false;
        if (!long_op_handled && ok && s.long_ops && d >= need) {
            const uint64_t popped = need == 0 ? 0ull : (need >= 64 ? ~0ull : (((1ull << need) - 1ull) << (d - need)));
            if (cur_mask & popped) ok = false;
            else {
                const unsigned keep_n = unsigned(d - need);
                const uint64_t keep = keep_n == 0 ? 0ull : (keep_n >= 64 ? ~0ull : ((1ull << keep_n) - 1ull));
                next_mask = cur_mask & keep;
            }
        }
        if (!ok) { n.kind = K_EXIT; at[size_t(pc)] = int(r.ins.size()); r.ins.push_back(n); continue; }
        n.kind = K_OP; r.ops += int(n.cost);
        if (op == 148) r.has_lcmp = true;
        if (store_op(op) || op == 132) r.stored[size_t(n.index)] = 1;
        if (load_op(op) || op == 132) r.loaded[size_t(n.index)] = 1;
        if (n.op == OP_INT_SCRATCH) { r.stored[size_t(n.aux)] = 1; r.loaded[size_t(n.aux)] = 1; }
        at[size_t(pc)] = int(r.ins.size()); r.ins.push_back(n);
        const int nd = d + delta;
        if (n.target >= 0 && !send(n.target, nd, next_mask)) return false;
        for (const auto& c : r.ins.back().sw) if (!send(c.second, nd, next_mask)) return false;
        if (op != 167 && op != 200 && op != 170 && op != 171 && !send(n.next, nd, next_mask)) return false;
    }
    if (s.long_ops) {
        for (uint64_t m : lmask) if (m != 0) { r.has_long = true; break; }
        if (r.has_long) r.long_mask = std::move(lmask);
    }
    return r.ops > 0;
}

inline unsigned off_local(const Region& r, unsigned k) { (void)r; return 8 + 8 * k; }
inline unsigned off_stack(const Region& r, unsigned d) { return 8 + 8 * (r.locals + d); }
using Fn = uint64_t (*)(int32_t*, uint32_t);
inline bool binop(int op) { return op == 96 || op == 100 || op == 104 || op == 108 || op == 112 || op == 120 || op == 122 || op == 124 || op == 126 || op == 128 || op == 130; }
inline bool pure_binop(int op) { return binop(op) && op != 108 && op != 112; }

inline bool batch_inner_op(const Ins& n) {
    if (n.kind != K_OP || n.cost != 1) return false;
    const int op = n.op;
    if (op == 0) return true;
    if (load_op(op) || store_op(op)) return true;
    if ((op >= 1 && op <= 8) || (op >= 11 && op <= 13) || op == 16 || op == 17 || op == 18 || op == 19) return true;
    if (op == 132 || op == 87 || op == 89 || op == 90 || op == 91 || op == 92 || op == 95) return true;
    if (pure_binop(op) || fbinop(op) || lpure_op(op)) return true;
    if (op == 116 || (op >= 145 && op <= 147) || funary(op)) return true;
    return false;
}
inline bool batch_tail_op(const Ins& n) {
    if (batch_inner_op(n)) return true;
    return n.kind == K_OP && n.cost == 1 && (cond1(n.op) || cond2(n.op) || n.op == 167 || n.op == 200);
}

inline bool pure_op(const Ins& n) {
    const int op = n.op;
    if (op == 0) return true;
    if (op == OP_INT_SCRATCH) return false;
    if (op == OP_GETFIELD_LONG || op == OP_GETSTATIC_LONG) return true;
    if (op >= OP_IC) return op == OP_IC + IC_GET || op == OP_IC + IC_CONST || op == OP_IC + IC_VOID || op == OP_IC + IC_SELF ||
        op == OP_IC + IC_READLEAF || op == OP_IC + IC_READLEAF_ARGS || op == OP_IC + IC_VECTOR_READ || op == OP_IC + IC_STATIC_ABS ||
        op == OP_IC + IC_STATIC_LEAF || op == OP_IC + IC_EARLY_VOID || op == OP_IC + IC_VECTOR_WRAP ||
        op == OP_IC + IC_STATIC_REFTEST || op == OP_IC + IC_STATIC_MINMAX || op == OP_IC + IC_STATIC_READLEAF || op == OP_IC + IC_EARLY_VOID_LEAF;
    if ((op >= 1 && op <= 8) || (op >= 11 && op <= 13) || (op >= 16 && op <= 19) || load_op(op) || store_op(op) || op == 132) return true;
    if (op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53 || op == 190 || op == 178 || op == 180) return true;
    if (op == 87 || op == 89 || op == 90 || op == 91 || op == 92 || op == 95 || binop(op) || fbinop(op) || lpure_op(op) || op == 116 || (op >= 145 && op <= 147) || funary(op) || op == 139) return true;
    if (cond1(op) || cond2(op) || op == 167 || op == 200 || op == 170 || op == 171 || op == 192 || op == 193) return true;
    return false;
}
inline bool region_pure(const Region& r) { for (const auto& n : r.ins) if (n.kind == K_OP && !pure_op(n)) return false; return true; }
// V8.2: True iff every compiled op executes purely inline in emit_a64 without any C++ helper call.
inline bool region_inline_a64(const Region& r) {
    for (const auto& n : r.ins) {
        if (n.kind != K_OP) continue;
        if (batch_inner_op(n)) continue;
        const int op = n.op;
        if (op == 108 || op == 112 || op == 139 || op == 190 || op == 180 || op == OP_GETFIELD_LONG) continue;
        if (op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53) continue;
        if ((op == 178 || op == OP_GETSTATIC_LONG) && n.ptr != nullptr) continue;
        if (cond1(op) || cond2(op) || op == 167 || op == 200 || op == 170 || op == 171) continue;
        if (op == OP_IC + IC_GET || op == OP_IC + IC_CONST || op == OP_IC + IC_VOID || op == OP_IC + IC_SELF ||
            op == OP_IC + IC_STATIC_ABS || op == OP_IC + IC_STATIC_REFTEST || op == OP_IC + IC_STATIC_MINMAX) continue;
        if (op == OP_IC + IC_READLEAF && n.fast_subkind == FAST_REF_TEST) continue;
        if (op == OP_IC + IC_READLEAF_ARGS && n.fast_subkind == FAST_SWITCH_FIELD && n.ptr != nullptr) continue;
        return false;
    }
    return true;
}
inline bool bad_exit_must_fail(bool pure, int done) { return !pure && done != 0; }

constexpr uint32_t StaleMark = 0xffffffffu;
inline bool stale_result(uint64_t rc) { return uint32_t(rc >> 32) == StaleMark; }
#ifdef J2ME_EXPERIMENTAL_REGION_FALLTHROUGH
constexpr bool X64Fallthrough = J2ME_EXPERIMENTAL_REGION_FALLTHROUGH;
constexpr bool A64Fallthrough = J2ME_EXPERIMENTAL_REGION_FALLTHROUGH;
#else
#if defined(__linux__) && defined(__x86_64__)
constexpr bool X64Fallthrough = true;
#else
constexpr bool X64Fallthrough = false;
#endif
constexpr bool A64Fallthrough = true;
#endif

// ---------------- x86-64 SysV ----------------
inline std::vector<uint8_t> emit_x64(const Region& r, const Helpers& h, uint32_t id = 0,
                                     bool elide_adjacent = X64Fallthrough,
                                     std::vector<uint32_t>* pc_offsets = nullptr) {
    Bytes o;
    std::vector<size_t> label(r.depth.size(), SIZE_MAX), stub(r.depth.size(), SIZE_MAX);
    if (pc_offsets) pc_offsets->assign(r.depth.size(), 0);
    struct Fix { size_t at; int pc; uint8_t kind; }; // 0=label, 1=stub, 2=bail_stub, 3=cold_tail
    std::vector<Fix> fix;
    struct BailTarget { int pc; OpCost cost; };
    std::vector<BailTarget> bail_targets;
    std::vector<size_t> bail_pos;
    auto get_bail = [&](int pc, OpCost cost) -> int {
        for (size_t k = 0; k < bail_targets.size(); ++k)
            if (bail_targets[k].pc == pc && bail_targets[k].cost == cost) return int(k);
        bail_targets.push_back({pc, cost});
        return int(bail_targets.size() - 1);
    };
    struct ColdTail { size_t start, end; };
    std::vector<ColdTail> cold_tails;
    std::vector<size_t> cold_pos;

    const bool has_rt = h.rt != nullptr;
    const bool inline_fast = has_rt && h.layout && h.layout->enabled && h.layout->sizeof_value == 16;
    const bool use_batch = elide_adjacent && has_rt;

    std::vector<uint8_t> in_deg;
    if (use_batch) {
        in_deg.assign(r.depth.size(), 0);
        if (!r.ins.empty()) in_deg[size_t(r.ins[0].pc)] = 2;
        for (const auto& n : r.ins) {
            if (n.kind != K_OP) continue;
            if (n.target >= 0 && size_t(n.target) < in_deg.size()) in_deg[size_t(n.target)] = 2;
            for (const auto& c : n.sw) if (c.second >= 0 && size_t(c.second) < in_deg.size()) in_deg[size_t(c.second)] = 2;
            if (n.op != 167 && n.op != 200 && n.op != 170 && n.op != 171 && n.next >= 0 && size_t(n.next) < in_deg.size())
                if (in_deg[size_t(n.next)] < 2) ++in_deg[size_t(n.next)];
        }
    }

    auto ld = [&](int reg, unsigned off) { o.b(0x8b); o.b(uint8_t(0x83 | (reg << 3))); o.u32(off); };
    auto st = [&](int reg, unsigned off) { o.b(0x89); o.b(uint8_t(0x83 | (reg << 3))); o.u32(off); };
    auto ld64 = [&](int reg, unsigned off) { o.b(0x48); ld(reg, off); };
    auto st64 = [&](int reg, unsigned off) { o.b(0x48); st(reg, off); };
    auto copy_slot = [&](unsigned from, unsigned to) { ld64(0, from); st64(0, to); };
    auto movi = [&](int reg, uint32_t v) { o.b(uint8_t(0xb8 + reg)); o.u32(v); };
    auto mov64 = [&](int reg, uint64_t v) { o.b(0x48); o.b(uint8_t(0xb8 + reg)); for (int k = 0; k < 8; ++k) o.b(uint8_t(v >> (8 * k))); };
    auto jcc_stub = [&](uint8_t cc, int pc) { o.b(0x0f); o.b(cc); fix.push_back({o.v.size(), pc, 1}); o.u32(0); };
    auto jmp_stub = [&](int pc) { o.b(0xe9); fix.push_back({o.v.size(), pc, 1}); o.u32(0); };
    auto jcc_lab = [&](uint8_t cc, int pc) { o.b(0x0f); o.b(cc); fix.push_back({o.v.size(), pc, 0}); o.u32(0); };
    auto jmp_lab = [&](int pc) { o.b(0xe9); fix.push_back({o.v.size(), pc, 0}); o.u32(0); };
    auto jcc_bail = [&](uint8_t cc, int bid) { o.b(0x0f); o.b(cc); fix.push_back({o.v.size(), bid, 2}); o.u32(0); };
    auto jmp_bail = [&](int bid) { o.b(0xe9); fix.push_back({o.v.size(), bid, 2}); o.u32(0); };
    auto jcc_cold = [&](uint8_t cc, int cid) { o.b(0x0f); o.b(cc); fix.push_back({o.v.size(), cid, 3}); o.u32(0); };

    // prologue: push rbx,rbp,r12,r13,r14,r15 ; sub rsp,8 ; rbx=rdi ; r13d=esi ; r12d=0 ; r14d=-1 (last pc)
    for (uint8_t b : {0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x08, 0x48, 0x89, 0xfb, 0x41, 0x89, 0xf5, 0x45, 0x31, 0xe4}) o.b(b);
    o.b(0x41); o.b(0xbe); o.u32(0xffffffffu);
    size_t guard_at = SIZE_MAX;
    if (id) { o.b(0x8b); o.b(0x43); o.b(0x04); o.b(0x3d); o.u32(id); o.b(0x0f); o.b(0x85); guard_at = o.v.size(); o.u32(0); }
    if (has_rt) {
        mov64(0, uint64_t(reinterpret_cast<uintptr_t>(h.rt)));
        o.b(0x4c); o.b(0x8b); o.b(0x38);                   // mov r15, [rax+0]
        o.b(0x48); o.b(0x8b); o.b(0x68); o.b(0x08);        // mov rbp, [rax+8]
        o.b(0x48); o.b(0x8b); o.b(0x48); o.b(0x20);        // mov rcx, [rax+32]
        o.b(0x48); o.b(0x85); o.b(0xc9);                   // test rcx, rcx
        o.b(0x74); o.b(0x0a);                              // jz +10
        o.b(0x48); o.b(0xc7); o.b(0x40); o.b(0x20); o.u32(0); // mov qword [rax+32], 0
        o.b(0xff); o.b(0xe1);                              // jmp rcx
    }
    jmp_lab(r.ins.empty() ? 0 : -1);
    const size_t entry_fix = fix.size() - 1;

    auto helper_call = [&](Helper fn) { mov64(0, uint64_t(reinterpret_cast<uintptr_t>(fn))); o.b(0xff); o.b(0xd0); };
    auto S = [&](unsigned k) { return off_stack(r, k); };
    auto L = [&](unsigned k) { return off_local(r, k); };

    auto emit_load_obj = [&](int bid) {
        o.b(0x85); o.b(0xc0); jcc_bail(0x8e, bid);
        o.b(0x48); o.b(0x39); o.b(0xe8); jcc_bail(0x83, bid);
        o.b(0x49); o.b(0x8b); o.b(0x04); o.b(0xc7);
    };
    auto emit_ic_guard = [&](unsigned ref_off, int32_t cls, int bid) {
        const auto& ly = *h.layout;
        ld(0, ref_off); emit_load_obj(bid);
        o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
        o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
        o.b(0x8b); o.b(0x90); o.u32(ly.off_cls);
        if (cls >= 0) {
            const int32_t c1 = cls & 0xffff;
            const int32_t c2 = ((cls >> 16) & 0xffff) - 1;
            if (c2 < 0) {
                o.b(0x81); o.b(0xfa); o.u32(uint32_t(c1)); jcc_bail(0x85, bid);
            } else {
                o.b(0x81); o.b(0xfa); o.u32(uint32_t(c1));
                o.b(0x74); const size_t j_ok = o.v.size(); o.b(0);
                o.b(0x81); o.b(0xfa); o.u32(uint32_t(c2)); jcc_bail(0x85, bid);
                o.v[j_ok] = uint8_t(o.v.size() - j_ok - 1);
            }
        }
        else { o.b(0x85); o.b(0xd2); jcc_bail(0x88, bid); }
    };
    auto emit_inline_getfield = [&](uint32_t slot, unsigned dst_off, int bid) {
        const auto& ly = *h.layout;
        movi(1, slot);
        o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
        o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
        const uint32_t boff = slot * 16u;
        o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(boff + 8u);
        o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
        o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(boff);
        o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
        o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
        st64(0, dst_off);
    };
    auto emit_binop_regs = [&](int op) {
        // Inputs: eax, ecx -> output: eax.
        switch (op) {
        case 96: o.b(0x01); o.b(0xc8); break; case 100: o.b(0x29); o.b(0xc8); break; case 104: o.b(0x0f); o.b(0xaf); o.b(0xc1); break;
        case 120: o.b(0xd3); o.b(0xe0); break; case 122: o.b(0xd3); o.b(0xf8); break; case 124: o.b(0xd3); o.b(0xe8); break;
        case 126: o.b(0x21); o.b(0xc8); break; case 128: o.b(0x09); o.b(0xc8); break; default: o.b(0x31); o.b(0xc8);
        }
    };
    auto emit_int_src = [&](int reg, const Ins& n) {
        if (iload_op(n.op)) ld(reg, L(unsigned(n.index)));
        else movi(reg, uint32_t(n.value));
    };
    auto emit_pure_body = [&](const Ins& n) {
        const unsigned d = unsigned(n.depth); const int op = n.op;
        if (load_op(op)) copy_slot(L(unsigned(n.index)), S(d));
        else if (store_op(op)) copy_slot(S(d - 1), L(unsigned(n.index)));
        else if (iconst_op(op)) {
            if (n.aux == 1) { movi(0, 0); st(0, S(d)); movi(2, uint32_t(n.value)); st(2, S(d) + 4); }
            else { movi(0, uint32_t(n.value)); st(0, S(d)); movi(2, 0); st(2, S(d) + 4); }
        }
        else if (op == 1) { movi(0, 0); st(0, S(d)); st(0, S(d) + 4); }
        else if (op == 132) { ld(0, L(unsigned(n.index))); o.b(0x05); o.u32(uint32_t(n.value)); st(0, L(unsigned(n.index))); }
        else if (op == 0 || op == 87 || op == 88) { }
        else if (op == 9 || op == 10 || op == 20) { mov64(0, uint64_t(n.lvalue)); st64(0, S(d)); }
        else if (op == 133) { o.b(0x48); o.b(0x63); o.b(0x83); o.u32(S(d - 1)); st64(0, S(d - 1)); }
        else if (op == 136) { ld(0, S(d - 1)); st64(0, S(d - 1)); }
        else if (op == 117) { ld64(0, S(d - 1)); o.b(0x48); o.b(0xf7); o.b(0xd8); st64(0, S(d - 1)); }
        else if (lbinop(op)) {
            ld64(0, S(d - 2)); ld64(1, S(d - 1));
            switch (op) {
            case 97: o.b(0x48); o.b(0x01); o.b(0xc8); break;
            case 105: o.b(0x48); o.b(0x0f); o.b(0xaf); o.b(0xc1); break;
            case 127: o.b(0x48); o.b(0x21); o.b(0xc8); break;
            case 129: o.b(0x48); o.b(0x09); o.b(0xc8); break;
            default: o.b(0x48); o.b(0x31); o.b(0xc8); break;
            }
            st64(0, S(d - 2));
        }
        else if (lshift(op)) {
            ld64(0, S(d - 2)); ld(1, S(d - 1));
            o.b(0x48); o.b(0xd3); o.b(op == 121 ? 0xe0 : op == 123 ? 0xf8 : 0xe8);
            st64(0, S(d - 2));
        }
        else if (op == 148) {
            ld64(0, S(d - 2)); ld64(1, S(d - 1));
            o.b(0x48); o.b(0x39); o.b(0xc8);                      // cmp rax, rcx
            o.b(0x0f); o.b(0x9f); o.b(0xc0);                      // setg al
            o.b(0x0f); o.b(0xb6); o.b(0xc0);                      // movzx eax, al
            movi(2, 0xffffffffu);                                 // mov edx, -1
            o.b(0x0f); o.b(0x4c); o.b(0xc2);                      // cmovl eax, edx
            st64(0, S(d - 2));
        }
        else if (op == 89) copy_slot(S(d - 1), S(d));
        else if (op == 90) { ld64(0, S(d - 1)); ld64(1, S(d - 2)); st64(0, S(d)); st64(1, S(d - 1)); st64(0, S(d - 2)); }
        else if (op == 91) { ld64(0, S(d - 1)); ld64(1, S(d - 2)); ld64(2, S(d - 3)); st64(0, S(d)); st64(1, S(d - 1)); st64(2, S(d - 2)); st64(0, S(d - 3)); }
        else if (op == 92) { copy_slot(S(d - 2), S(d)); copy_slot(S(d - 1), S(d + 1)); }
        else if (op == 95) { ld64(0, S(d - 1)); ld64(1, S(d - 2)); st64(0, S(d - 2)); st64(1, S(d - 1)); }
        else if (binop(op)) { ld(0, S(d - 2)); ld(1, S(d - 1)); emit_binop_regs(op); st(0, S(d - 2)); movi(2, 0); st(2, S(d - 2) + 4); }
        else if (op == 116 || (op >= 145 && op <= 147)) {
            ld(0, S(d - 1));
            if (op == 116) { o.b(0xf7); o.b(0xd8); }
            else if (op == 145) { o.b(0x0f); o.b(0xbe); o.b(0xc0); }
            else if (op == 146) { o.b(0x0f); o.b(0xb7); o.b(0xc0); }
            else { o.b(0x0f); o.b(0xbf); o.b(0xc0); }
            st(0, S(d - 1)); movi(2, 0); st(2, S(d - 1) + 4);
        }
        else if (funary(op)) {
            ld(0, S(d - 1));
            if (op == 118) { o.b(0x35); o.u32(0x80000000u); } // fneg: xor eax, 0x80000000
            else { // i2f: cvtsi2ss xmm0, eax; movd eax, xmm0
                o.b(0xf3); o.b(0x0f); o.b(0x2a); o.b(0xc0);
                o.b(0x66); o.b(0x0f); o.b(0x7e); o.b(0xc0);
            }
            st(0, S(d - 1)); movi(2, 0); st(2, S(d - 1) + 4);
        }
        else if (fbinop(op)) {
            ld(0, S(d - 2)); ld(1, S(d - 1));
            o.b(0x66); o.b(0x0f); o.b(0x6e); o.b(0xc0); // movd xmm0, eax
            o.b(0x66); o.b(0x0f); o.b(0x6e); o.b(0xc9); // movd xmm1, ecx
            if (op == 149 || op == 150) {
                o.b(0x0f); o.b(0x2e); o.b(0xc1); // ucomiss xmm0, xmm1
                movi(0, uint32_t(op == 150 ? 1 : -1));
                o.b(0x7a); const size_t j_nan = o.v.size(); o.b(0);
                movi(0, 1);
                o.b(0x77); const size_t j_gt = o.v.size(); o.b(0);
                movi(0, uint32_t(-1));
                o.b(0x72); const size_t j_lt = o.v.size(); o.b(0);
                o.b(0x31); o.b(0xc0); // xor eax, eax
                const size_t end = o.v.size();
                o.v[j_nan] = uint8_t(end - j_nan - 1);
                o.v[j_gt]  = uint8_t(end - j_gt - 1);
                o.v[j_lt]  = uint8_t(end - j_lt - 1);
            } else {
                const uint8_t sse_op = op == 98 ? 0x58 : op == 102 ? 0x5c : op == 106 ? 0x59 : 0x5e;
                o.b(0xf3); o.b(0x0f); o.b(sse_op); o.b(0xc1);
                o.b(0x66); o.b(0x0f); o.b(0x7e); o.b(0xc0); // movd eax, xmm0
            }
            st(0, S(d - 2)); movi(2, 0); st(2, S(d - 2) + 4);
        }
    };
    auto emit_single = [&](const Ins& n, size_t idx, bool allow_fallthrough) -> bool {
        auto transfer = [&](int pc) {
            if (allow_fallthrough && elide_adjacent && idx + 1 < r.ins.size() && r.ins[idx + 1].pc == pc) return;
            jmp_lab(pc);
        };
        if (n.kind == K_EXIT) { jmp_stub(n.pc); return true; }
        if (n.op == OP_IC + IC_STATIC_ABS) {
            const auto slot = S(unsigned(n.depth) - 1);
            ld(2, slot + 4); o.b(0x85); o.b(0xd2); jcc_stub(0x85, n.pc);
            ld(0, slot); o.b(0x85); o.b(0xc0);
            movi(1, n.cost); movi(6, uint32_t(n.value));
            for (uint8_t b : {0x0f, 0x48, 0xce}) o.b(b);
            for (uint8_t b : {0x44, 0x89, 0xea, 0x44, 0x29, 0xe2}) o.b(b);
            o.b(0x39); o.b(0xd1); jcc_stub(0x87, n.pc);
            for (uint8_t b : {0x41, 0x01, 0xcc, 0x99, 0x31, 0xd0, 0x29, 0xd0}) o.b(b);
            st64(0, slot); o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc));
            transfer(n.next); return true;
        }
        if ((n.op == OP_IC + IC_READLEAF || n.op == OP_IC + IC_READLEAF_ARGS || n.op == OP_IC + IC_STATIC_READLEAF ||
             n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) &&
            n.fast_subkind == FAST_DYN_COST && h.rt != nullptr) {
            const unsigned d = unsigned(n.depth);
            const bool is_void_ic = (n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) && n.value == 0;
            const unsigned dst_slot = (n.op == OP_IC + IC_STATIC_READLEAF || ((n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) && (n.fast_a & 1) == 0))
                ? S(d - n.argc) : S(d - 1 - n.argc);
            const Helper helper = n.op == OP_IC + IC_READLEAF ? h.icreadleaf
                : n.op == OP_IC + IC_READLEAF_ARGS ? h.icreadleaf_args
                : n.op == OP_IC + IC_STATIC_READLEAF ? h.static_readleaf
                : n.op == OP_IC + IC_METHOD_JIT ? h.method_jit : h.icwriteleaf;
            if (!helper) return false;
            for (uint8_t b : {0x44, 0x89, 0xea, 0x44, 0x29, 0xe2}) o.b(b); // mov edx, r13d ; sub edx, r12d
            o.b(0x81); o.b(0xfa); o.u32(uint32_t(n.cost));                  // cmp edx, n.cost
            jcc_stub(0x82, n.pc);                                           // jb stub
            mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->ic_budget)));
            o.b(0x89); o.b(0x11);                                           // mov [rcx], edx
            if (n.op == OP_IC + IC_METHOD_JIT) {
                movi(0, uint32_t(n.pc)); st(0, 0);                          // record caller invoke_pc in slots[0]
            }
            if (n.op == OP_IC + IC_READLEAF) {
                ld(7, S(d - 1 - n.argc) + 4); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
            } else if (n.op == OP_IC + IC_READLEAF_ARGS) {
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
            } else if (n.op == OP_IC + IC_STATIC_READLEAF) {
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.index)); movi(2, 0);
            } else {
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8) | (uint32_t(n.fast_a) << 24));
                movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
            }
            helper_call(helper);
            o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x20);
            o.b(0x83); o.b(0xfa); o.b(0xff);
            jcc_stub(0x84, n.pc);                                           // bail before modifying done
            if (!is_void_ic) { st(0, dst_slot); st(2, dst_slot + 4); }
            if (n.op == OP_IC + IC_METHOD_JIT) {
                mov64(0, uint64_t(reinterpret_cast<uintptr_t>(h.rt)));
                o.b(0x4c); o.b(0x8b); o.b(0x38);                            // mov r15, [rax+0] (heap_data)
                o.b(0x48); o.b(0x8b); o.b(0x68); o.b(0x08);                 // mov rbp, [rax+8] (heap_size)
            }
            mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->last_ic_ops)));
            o.b(0x44); o.b(0x03); o.b(0x21);                                // add r12d, [rcx]
            o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc));
            transfer(n.next); return true;
        }
        if (n.cost == 1) {
            o.b(0x45); o.b(0x39); o.b(0xec); jcc_stub(0x83, n.pc);
            o.b(0x41); o.b(0xff); o.b(0xc4);
        } else {
            o.b(0x41); o.b(0x8d); o.b(0x84); o.b(0x24); o.u32(n.cost);
            o.b(0x44); o.b(0x39); o.b(0xe8); jcc_stub(0x87, n.pc);
            o.b(0x41); o.b(0x89); o.b(0xc4);
        }
        const unsigned d = unsigned(n.depth); const int op = n.op;
        auto bail_check = [&]() {
            o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x20);
            o.b(0x83); o.b(0xfa); o.b(0xff);
            jcc_bail(0x84, get_bail(n.pc, n.cost));
        };
        if (batch_inner_op(n)) { emit_pure_body(n); }
        else if (op == 108 || op == 112) {
            ld(0, S(d - 2)); ld(1, S(d - 1));
            o.b(0x85); o.b(0xc9); jcc_bail(0x84, get_bail(n.pc, 1));
            for (uint8_t b : {0x48, 0x63, 0xc0, 0x48, 0x63, 0xc9, 0x48, 0x99, 0x48, 0xf7, 0xf9}) o.b(b);
            if (op == 112) { o.b(0x89); o.b(0xd0); }
            st(0, S(d - 2)); movi(2, 0); st(2, S(d - 2) + 4);
        }
        else if (op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53) {
            if (inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
                ld(0, S(d - 2) + 4); emit_load_obj(bid);
                ld(1, S(d - 1)); o.b(0x85); o.b(0xc9); jcc_bail(0x88, bid);
                o.b(0x3b); o.b(0x88); o.u32(ly.off_arr_length); jcc_bail(0x83, bid);
                o.b(0x48); o.b(0x8b); o.b(0x90); o.u32(ly.off_arr_fast_data);
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x84, bid);
                o.b(0x0f); o.b(0xb6); o.b(0xb0); o.u32(ly.off_arr_kind);
                if (op == 46 || op == 48) {
                    o.b(0x83); o.b(0xfe); o.b(uint8_t(op == 46 ? 'I' : 'F')); jcc_bail(0x85, bid);
                    o.b(0x8b); o.b(0x04); o.b(0x8a);
                } else if (op == 50) {
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('R')); jcc_bail(0x85, bid);
                    o.b(0x8b); o.b(0x04); o.b(0x8a);
                    o.b(0x85); o.b(0xc0); jcc_bail(0x88, bid);
                    o.b(0x48); o.b(0xc1); o.b(0xe0); o.b(0x20);
                } else if (op == 51) {
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('B'));
                    o.b(0x74); const size_t ok_at = o.v.size(); o.b(0);
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('Z')); jcc_bail(0x85, bid);
                    o.v[ok_at] = uint8_t(o.v.size() - ok_at - 1);
                    o.b(0x0f); o.b(0xbe); o.b(0x04); o.b(0x0a);
                } else if (op == 52) {
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('C')); jcc_bail(0x85, bid);
                    o.b(0x0f); o.b(0xb7); o.b(0x04); o.b(0x4a);
                } else {
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('S')); jcc_bail(0x85, bid);
                    o.b(0x0f); o.b(0xbf); o.b(0x04); o.b(0x4a);
                }
                st64(0, S(d - 2));
            } else {
                ld(7, S(d - 2) + 4); ld(6, S(d - 1)); movi(2, uint32_t(op)); helper_call(h.aload); bail_check(); st(0, S(d - 2)); st(2, S(d - 2) + 4);
            }
        }
        else if (op == 139) {
            // f2i: cvttss2si returns 0x80000000 on NaN, overflow, or -2^31 -> bail to interpreter for exact Java saturation.
            const int bid = get_bail(n.pc, 1);
            ld(0, S(d - 1));
            o.b(0x66); o.b(0x0f); o.b(0x6e); o.b(0xc0); // movd xmm0, eax
            o.b(0xf3); o.b(0x0f); o.b(0x2c); o.b(0xc0); // cvttss2si eax, xmm0
            o.b(0x3d); o.u32(0x80000000u); jcc_bail(0x84, bid);
            st(0, S(d - 1)); movi(2, 0); st(2, S(d - 1) + 4);
        }
        else if (op == 79 || op == 81 || op == 84 || op == 85 || op == 86) {
            if (inline_fast && h.rt->resver_clock && h.rt->resver_array_content) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
                ld(0, S(d - 3) + 4); emit_load_obj(bid);
                o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
                o.b(0x85); o.b(0xd2); jcc_bail(0x84, bid);
                ld(1, S(d - 2)); o.b(0x85); o.b(0xc9); jcc_bail(0x88, bid);
                o.b(0x3b); o.b(0x88); o.u32(ly.off_arr_length); jcc_bail(0x83, bid);
                o.b(0x48); o.b(0x8b); o.b(0x90); o.u32(ly.off_arr_fast_data);
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x84, bid);
                o.b(0x0f); o.b(0xb6); o.b(0xb8); o.u32(ly.off_arr_kind);
                ld(6, S(d - 1));
                if (op == 79 || op == 81) {
                    o.b(0x83); o.b(0xff); o.b(uint8_t(op == 79 ? 'I' : 'F')); jcc_bail(0x85, bid);
                    o.b(0x89); o.b(0x34); o.b(0x8a);
                } else if (op == 85 || op == 86) {
                    o.b(0x83); o.b(0xff); o.b(uint8_t(op == 85 ? 'C' : 'S')); jcc_bail(0x85, bid);
                    o.b(0x66); o.b(0x89); o.b(0x34); o.b(0x4a);
                } else {
                    o.b(0x83); o.b(0xff); o.b(uint8_t('B'));
                    o.b(0x74); const size_t b_ok = o.v.size(); o.b(0);
                    o.b(0x83); o.b(0xff); o.b(uint8_t('Z')); jcc_bail(0x85, bid);
                    o.b(0x83); o.b(0xe6); o.b(0x01);
                    o.v[b_ok] = uint8_t(o.v.size() - b_ok - 1);
                    o.b(0x40); o.b(0x88); o.b(0x34); o.b(0x0a);
                }
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(h.rt->resver_clock)));
                o.b(0x48); o.b(0x8b); o.b(0x11);
                o.b(0x48); o.b(0xff); o.b(0xc2);
                o.b(0x48); o.b(0x89); o.b(0x11);
                o.b(0x48); o.b(0x89); o.b(0x90); o.u32(ly.off_arr_content_ver);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(h.rt->resver_array_content)));
                o.b(0x48); o.b(0xff); o.b(0x01);
            } else {
                const Helper store = op == 79 ? h.iastore : op == 81 ? h.fastore : op == 84 ? h.bastore : op == 85 ? h.castore : h.sastore;
                if (!store) return false;
                ld(7, S(d - 3) + 4); ld(6, S(d - 2)); ld(2, S(d - 1)); helper_call(store); bail_check();
            }
        }
        else if (op == 83) {
            if (!h.aastore) return false;
            if (inline_fast && h.layout->off_array_elem_cls > 0 && h.layout->off_arr_ref_ver &&
                h.layout->off_arr_last_ref_write && h.rt->resver_clock && h.rt->resver_array_content) {
                const auto& ly = *h.layout;
                auto jcc32 = [&](uint8_t cc) { o.b(0x0f); o.b(cc); const size_t p = o.v.size(); o.u32(0); return p; };
                auto jmp32 = [&]() { o.b(0xe9); const size_t p = o.v.size(); o.u32(0); return p; };
                auto patch32 = [&](size_t p) { o.patch32(p, uint32_t(int32_t(o.v.size() - p - 4))); };
                ld(0, S(d - 3) + 4);                                             // eax = arr_ref
                o.b(0x85); o.b(0xc0); const size_t j_a0 = jcc32(0x8e);           // jle slow
                o.b(0x48); o.b(0x39); o.b(0xe8); const size_t j_aoob = jcc32(0x83); // jae slow
                o.b(0x49); o.b(0x8b); o.b(0x04); o.b(0xc7);                      // rax = heap[arr_ref]
                o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
                o.b(0x85); o.b(0xd2); const size_t j_na = jcc32(0x84);           // jz slow
                ld(1, S(d - 2));                                                 // ecx = idx
                o.b(0x85); o.b(0xc9); const size_t j_in = jcc32(0x88);           // js slow
                o.b(0x3b); o.b(0x88); o.u32(ly.off_arr_length); const size_t j_io = jcc32(0x83); // jae slow
                o.b(0x0f); o.b(0xb6); o.b(0xb8); o.u32(ly.off_arr_kind);
                o.b(0x83); o.b(0xff); o.b(uint8_t('R')); const size_t j_nk = jcc32(0x85); // jne slow
                ld(6, S(d - 1) + 4);                                             // esi = val_ref
                o.b(0x85); o.b(0xf6); const size_t j_vnull = jcc32(0x84);        // jz do_store
                const size_t j_vn = jcc32(0x88);                                 // js slow
                o.b(0x48); o.b(0x39); o.b(0xee); const size_t j_vo = jcc32(0x83);// cmp rsi, rbp; jae slow
                o.b(0x8b); o.b(0xb8); o.u32(ly.off_array_elem_cls);              // edi = arr->array_elem_cls
                o.b(0x83); o.b(0xff); o.b(0xfe); const size_t j_vobj = jcc32(0x84); // cmp edi,-2; je do_store
                o.b(0x85); o.b(0xff); const size_t j_vu = jcc32(0x88);           // test edi,edi; js slow
                o.b(0x49); o.b(0x8b); o.b(0x14); o.b(0xf7);                      // mov rdx, [r15+rsi*8] (val Obj*)
                o.b(0x80); o.b(0xba); o.u32(ly.off_is_array); o.b(0x00);         // cmp byte [rdx+off_is_array], 0
                const size_t j_va = jcc32(0x85);                                 // jne slow
                o.b(0x3b); o.b(0xba); o.u32(ly.off_cls);                         // cmp edi, [rdx+off_cls]
                const size_t j_vc = jcc32(0x85);                                 // jne slow
                patch32(j_vnull); patch32(j_vobj);
                o.b(0x48); o.b(0x8b); o.b(0x90); o.u32(ly.off_arr_fast_data);    // rdx = fast_data
                o.b(0x48); o.b(0x85); o.b(0xd2); const size_t j_nd = jcc32(0x84);// jz slow
                o.b(0x89); o.b(0x34); o.b(0x8a);                                 // mov [rdx+rcx*4], esi
                o.b(0x48); o.b(0xff); o.b(0x80); o.u32(ly.off_arr_ref_ver);     // inc qword [rax+version]
                o.b(0x48); o.b(0x89); o.b(0x88); o.u32(ly.off_arr_last_ref_write); // [rax+last_write] = rcx
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(h.rt->resver_clock)));
                o.b(0x48); o.b(0x8b); o.b(0x11); o.b(0x48); o.b(0xff); o.b(0xc2);
                o.b(0x48); o.b(0x89); o.b(0x11); o.b(0x48); o.b(0x89); o.b(0x90); o.u32(ly.off_arr_content_ver);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(h.rt->resver_array_content)));
                o.b(0x48); o.b(0xff); o.b(0x01);
                const size_t j_done = jmp32();
                patch32(j_a0); patch32(j_aoob); patch32(j_na); patch32(j_in); patch32(j_io);
                patch32(j_nk); patch32(j_vn); patch32(j_vo); patch32(j_vu); patch32(j_va); patch32(j_vc); patch32(j_nd);
                ld(7, S(d - 3) + 4); ld(6, S(d - 2)); ld(2, S(d - 1) + 4); helper_call(h.aastore); bail_check();
                patch32(j_done);
            } else {
                ld(7, S(d - 3) + 4); ld(6, S(d - 2)); ld(2, S(d - 1) + 4); helper_call(h.aastore); bail_check();
            }
        }
        else if (op == 190) {
            if (inline_fast) {
                const int bid = get_bail(n.pc, 1);
                ld(0, S(d - 1) + 4); emit_load_obj(bid);
                o.b(0x8b); o.b(0x80); o.u32(h.layout->off_arr_length);
                st64(0, S(d - 1));
            } else {
                ld(7, S(d - 1) + 4); movi(6, 0); movi(2, 0); helper_call(h.alen); bail_check(); st(0, S(d - 1)); st(2, S(d - 1) + 4);
            }
        }
        else if (op == 178) {
            if (inline_fast && n.ptr) {
                const int bid = get_bail(n.pc, 1);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                o.b(0x48); o.b(0x8b); o.b(0x51); o.b(0x08);
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                o.b(0x48); o.b(0x8b); o.b(0x01);
                o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                st64(0, S(d));
            } else {
                if (!h.getstatic) return false;
                movi(7, uint32_t(n.aux)); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.getstatic); bail_check(); st(0, S(d)); st(2, S(d) + 4);
            }
        }
        else if (op == 179) {
            if (inline_fast && n.ptr) {
                const int bid = get_bail(n.pc, 1);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->counter_gate_active)));
                o.b(0x8b); o.b(0x01); o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);
                ld64(6, S(d - 1));
                o.b(0x48); o.b(0x89); o.b(0xf2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                o.b(0x48); o.b(0x89); o.b(0x31);
                o.b(0x48); o.b(0xc7); o.b(0x41); o.b(0x08); o.u32(0);
            } else {
                if (!h.putstatic) return false;
                movi(7, uint32_t(d)); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index)); helper_call(h.putstatic); bail_check();
            }
        }
        else if (op == 180) {
            if (inline_fast) {
                const int bid = get_bail(n.pc, 1);
                ld(0, S(d - 1) + 4); emit_load_obj(bid);
                emit_inline_getfield(uint32_t(n.index), S(d - 1), bid);
            } else {
                ld(7, S(d - 1) + 4); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.getfield); bail_check(); st(0, S(d - 1)); st(2, S(d - 1) + 4);
            }
        }
        else if (op == 181) {
            if (inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
                ld(0, S(d - 2) + 4); emit_load_obj(bid);
                o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_indexed_key);
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                movi(1, uint32_t(n.index));
                o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                ld64(6, S(d - 1));
                o.b(0x48); o.b(0x89); o.b(0xf2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
                const uint32_t boff = uint32_t(n.index) * 16u;
                o.b(0x48); o.b(0x89); o.b(0xb1); o.u32(boff);
                o.b(0x48); o.b(0xc7); o.b(0x81); o.u32(boff + 8u); o.u32(0);
            } else {
                if (!h.putfield) return false;
                movi(7, uint32_t(d)); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.putfield); bail_check();
            }
        }
        else if (op == OP_GETFIELD_LONG) {
            if (!inline_fast) return false;
            const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
            const uint32_t slot = uint32_t(n.index);
            ld(0, S(d - 1) + 4); emit_load_obj(bid);
            movi(1, slot);
            o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
            o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
            const uint32_t boff = slot * 16u;
            o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(boff);                 // mov rdx, [rcx+boff] (word0|word1)
            o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x89, bid);         // test rdx,rdx; jns bail (bit63=is_long must be 1)
            o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(boff + 8u);            // mov rax, [rcx+boff+8] (Value::l)
            st64(0, S(d - 1));
        }
        else if (op == OP_GETSTATIC_LONG) {
            if (!inline_fast || !n.ptr) return false;
            const int bid = get_bail(n.pc, 1);
            mov64(1, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
            o.b(0x48); o.b(0x8b); o.b(0x11);                              // mov rdx, [rcx]
            o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x89, bid);         // test rdx,rdx; jns bail
            o.b(0x48); o.b(0x8b); o.b(0x41); o.b(0x08);                   // mov rax, [rcx+8]
            st64(0, S(d));
        }
        else if (op == OP_INT_SCRATCH) {
            if (!h.int_scratch) return false;
            ld(7, S(d - 1)); movi(6, uint32_t(n.index)); ld(2, L(unsigned(n.aux)) + 4);
            helper_call(h.int_scratch); bail_check();
            st(0, L(unsigned(n.aux))); st(2, L(unsigned(n.aux)) + 4);
            o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.value));
            transfer(n.next); return true;
        }
        else if (op == 187) {
            if (!h.newobj) return false;
            movi(7, uint32_t(n.index)); movi(6, 0); movi(2, 0);
            helper_call(h.newobj); bail_check();
            st(0, S(d)); st(2, S(d) + 4);
            if (has_rt) {
                mov64(0, uint64_t(reinterpret_cast<uintptr_t>(h.rt)));
                o.b(0x4c); o.b(0x8b); o.b(0x38);                   // mov r15, [rax+0] (heap_data)
                o.b(0x48); o.b(0x8b); o.b(0x68); o.b(0x08);        // mov rbp, [rax+8] (heap_size)
            }
        }
        else if (op == 189) {
            if (!h.anewarray) return false;
            ld(7, S(d - 1)); movi(6, uint32_t(n.index)); movi(2, 0);
            helper_call(h.anewarray); bail_check();
            st(0, S(d - 1)); st(2, S(d - 1) + 4);
            if (has_rt) {
                mov64(0, uint64_t(reinterpret_cast<uintptr_t>(h.rt)));
                o.b(0x4c); o.b(0x8b); o.b(0x38);                   // mov r15, [rax+0] (heap_data)
                o.b(0x48); o.b(0x8b); o.b(0x68); o.b(0x08);        // mov rbp, [rax+8] (heap_size)
            }
        }
        else if (op == 192) {
            if (inline_fast && h.layout->off_cast_stride > 0) {
                const auto& ly = *h.layout;
                auto jcc32 = [&](uint8_t cc) { o.b(0x0f); o.b(cc); const size_t p = o.v.size(); o.u32(0); return p; };
                auto patch32 = [&](size_t p) { o.patch32(p, uint32_t(int32_t(o.v.size() - p - 4))); };
                ld(0, S(d - 1) + 4);
                o.b(0x85); o.b(0xc0); const size_t j_null = jcc32(0x84); // jz done
                const size_t j_neg = jcc32(0x88);                         // js slow
                o.b(0x48); o.b(0x39); o.b(0xe8); const size_t j_oob = jcc32(0x83); // jae slow
                o.b(0x49); o.b(0x8b); o.b(0x04); o.b(0xc7);              // mov rax,[r15+rax*8]
                o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
                o.b(0x85); o.b(0xd2); const size_t j_arr = jcc32(0x85);  // jnz slow
                o.b(0x8b); o.b(0x90); o.u32(ly.off_cls);                 // edx = obj->cls
                o.b(0x85); o.b(0xd2); const size_t j_badc = jcc32(0x88); // js slow
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->cast_sites_base)));
                o.b(0x48); o.b(0x8b); o.b(0x09);                         // mov rcx,[rcx]
                o.b(0x48); o.b(0x85); o.b(0xc9); const size_t j_nob = jcc32(0x84);
                const uint32_t ok_off = uint32_t(n.index) * uint32_t(ly.off_cast_stride) + uint32_t(ly.off_cast_ok_cls);
                o.b(0x3b); o.b(0x91); o.u32(ok_off);                     // cmp edx,[rcx+ok_off]
                const size_t j_hit = jcc32(0x84);                        // je done
                patch32(j_neg); patch32(j_oob); patch32(j_arr); patch32(j_badc); patch32(j_nob);
                ld(7, S(d - 1) + 4); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.cast); bail_check();
                patch32(j_null); patch32(j_hit);
            } else {
                ld(7, S(d - 1) + 4); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.cast); bail_check();
            }
        }
        else if (op == 193) {
            if (inline_fast && h.layout->off_cast_stride > 0) {
                const auto& ly = *h.layout;
                auto jcc32 = [&](uint8_t cc) { o.b(0x0f); o.b(cc); const size_t p = o.v.size(); o.u32(0); return p; };
                auto jmp32 = [&]() { o.b(0xe9); const size_t p = o.v.size(); o.u32(0); return p; };
                auto patch32 = [&](size_t p) { o.patch32(p, uint32_t(int32_t(o.v.size() - p - 4))); };
                ld(0, S(d - 1) + 4);
                o.b(0x85); o.b(0xc0); const size_t j_null = jcc32(0x84);
                const size_t j_neg = jcc32(0x88);
                o.b(0x48); o.b(0x39); o.b(0xe8); const size_t j_oob = jcc32(0x83);
                o.b(0x49); o.b(0x8b); o.b(0x04); o.b(0xc7);
                o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
                o.b(0x85); o.b(0xd2); const size_t j_arr = jcc32(0x85);
                o.b(0x8b); o.b(0x90); o.u32(ly.off_cls);
                o.b(0x85); o.b(0xd2); const size_t j_badc = jcc32(0x88);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->cast_sites_base)));
                o.b(0x48); o.b(0x8b); o.b(0x09);
                o.b(0x48); o.b(0x85); o.b(0xc9); const size_t j_nob = jcc32(0x84);
                const uint32_t ok_off = uint32_t(n.index) * uint32_t(ly.off_cast_stride) + uint32_t(ly.off_cast_ok_cls);
                const uint32_t no_off = uint32_t(n.index) * uint32_t(ly.off_cast_stride) + uint32_t(ly.off_cast_no_cls);
                o.b(0x3b); o.b(0x91); o.u32(ok_off); const size_t j_ok = jcc32(0x84);
                o.b(0x3b); o.b(0x91); o.u32(no_off); const size_t j_no = jcc32(0x84);
                patch32(j_neg); patch32(j_oob); patch32(j_arr); patch32(j_badc); patch32(j_nob);
                ld(7, S(d - 1) + 4); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.inst); bail_check();
                st(0, S(d - 1)); movi(2, 0); st(2, S(d - 1) + 4);
                const size_t j_end1 = jmp32();
                patch32(j_ok); movi(0, 1); st64(0, S(d - 1)); const size_t j_end2 = jmp32();
                patch32(j_null); patch32(j_no); movi(0, 0); st64(0, S(d - 1));
                patch32(j_end1); patch32(j_end2);
            } else {
                ld(7, S(d - 1) + 4); movi(6, uint32_t(n.index)); movi(2, 0); helper_call(h.inst); bail_check(); st(0, S(d - 1)); movi(2, 0); st(2, S(d - 1) + 4);
            }
        }
        else if (op == OP_IC + IC_STATIC_REFTEST) {
            const uint32_t on_null = uint32_t(n.value) & 1u, on_nonnull = (uint32_t(n.value) >> 1) & 1u;
            ld(0, S(d - 1) + 4); o.b(0x85); o.b(0xc0);
            movi(0, on_null); movi(1, on_nonnull);
            o.b(0x0f); o.b(0x45); o.b(0xc1);
            st64(0, S(d - 1));
        }
        else if (op == OP_IC + IC_STATIC_MINMAX) {
            ld(0, S(d - 2)); ld(1, S(d - 1));
            o.b(0x39); o.b(0xc8);
            o.b(0x0f); o.b(n.value ? 0x4c : 0x4f); o.b(0xc1);
            st(0, S(d - 2)); movi(2, 0); st(2, S(d - 2) + 4);
        }
        else if (op == OP_IC + IC_STATIC_LEAF || op == OP_IC + IC_STATIC_READLEAF) {
            const auto helper = op == OP_IC + IC_STATIC_LEAF ? h.static_leaf : h.static_readleaf;
            if (!helper) return false;
            movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.index)); movi(2, 0);
            helper_call(helper); bail_check();
            st(0, S(d - n.argc)); st(2, S(d - n.argc) + 4);
        }
        else if (op == OP_IC + IC_STATIC_GFX) {
            if (!h.static_gfx) return false;
            movi(0, uint32_t(n.pc)); st(0, 0);
            movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.index)); movi(2, 0);
            helper_call(h.static_gfx); bail_check();
            if (n.value == 1) { st(0, S(d - n.argc)); st(2, S(d - n.argc) + 4); }
        }
        else if (op == OP_IC + IC_EARLY_VOID_LEAF || op == OP_IC + IC_WRITELEAF) {
            const Helper helper = op == OP_IC + IC_EARLY_VOID_LEAF ? h.early_void_leaf : h.icwriteleaf;
            if (!helper) return false;
            movi(7, uint32_t(n.argc) | (uint32_t(d) << 8) | (uint32_t(n.fast_a) << 24));
            movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
            helper_call(helper); bail_check();
            if (op == OP_IC + IC_WRITELEAF && n.value == 1) {
                const unsigned dst_slot = n.fast_a ? S(d - 1 - n.argc) : S(d - n.argc);
                st(0, dst_slot); st(2, dst_slot + 4);
            }
        }
        else if (op == OP_IC + IC_STATIC_NATIVE) {
            if (!h.m3g_native) return false;
            movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.index)); movi(2, uint32_t(n.value));
            helper_call(h.m3g_native); bail_check();
            st(0, S(d - n.argc)); st(2, S(d - n.argc) + 4);
        }
        else if (op > OP_IC) {
            const unsigned rd = d - 1 - n.argc;
            if (op == OP_IC + IC_INST_NATIVE) {
                if (!h.m3g_native) return false;
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8) | (1u << 24)); movi(6, uint32_t(n.aux));
                movi(2, (uint32_t(n.value) & 0xffu) | (uint32_t(n.index) << 8));
                helper_call(h.m3g_native); bail_check();
                st(0, S(rd)); st(2, S(rd) + 4);
            } else if (op == OP_IC + IC_GFX) {
                if (n.value == 1 || n.value == 2 || n.value == 9 || graphics_query(unsigned(n.value))) { movi(0, uint32_t(n.pc)); st(0, 0); }
                ld(7, S(rd) + 4); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.value) | (uint32_t(n.argc) << 8) | (uint32_t(d) << 16));
                helper_call(h.icgfx); bail_check();
                if (graphics_query(unsigned(n.value))) st64(0, S(rd));
            } else if ((op == OP_IC + IC_VECTOR_READ || op == OP_IC + IC_VECTOR_WRAP) && inline_fast) {
                // Inline Vector.size() / Vector.elementAt(idx) (direct or 1-field delegating wrapper).
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const uint32_t cslot = uint32_t(n.value) & 0xffffu, kslot = (uint32_t(n.value) >> 16) & 0xffffu;
                ld(0, S(rd)); o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);                  // self.i != 0 -> bail
                emit_ic_guard(S(rd) + 4, n.aux, bid);                                     // rax = self Obj* (or wrapper Obj*)
                if (op == OP_IC + IC_VECTOR_WRAP) {
                    const uint32_t fslot = uint32_t(n.index);
                    movi(1, fslot);
                    o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                    o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
                    o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(fslot * 16u + 8u);
                    o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(fslot * 16u);
                    o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);                            // vec.i != 0 -> bail
                    o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                    o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);                            // is_long || ref<0 -> bail
                    o.b(0x48); o.b(0xc1); o.b(0xe8); o.b(0x20);                           // eax = vec_ref
                    emit_load_obj(bid);                                                   // rax = vec Obj*
                    o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_is_array);
                    o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    o.b(0x8b); o.b(0x90); o.u32(ly.off_cls);
                    o.b(0x81); o.b(0xfa); o.u32(uint32_t(n.fast_a)); jcc_bail(0x85, bid);
                }
                // Monitor check: fast_monitor != nullptr && (owner == nullptr || owner == current_ctx)
                o.b(0x48); o.b(0x8b); o.b(0x90); o.u32(ly.off_fast_monitor);              // mov rdx,[rax+fast_monitor]
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x84, bid);                     // !mon -> bail
                o.b(0x48); o.b(0x8b); o.b(0x92); o.u32(ly.off_mon_owner);                 // mov rdx,[rdx+owner]
                o.b(0x48); o.b(0x85); o.b(0xd2); o.b(0x74); const size_t mon_free = o.v.size(); o.b(0);
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(&h.rt->current_ctx)));
                o.b(0x48); o.b(0x3b); o.b(0x11); jcc_bail(0x85, bid);                     // cmp rdx,[rcx]; jne bail
                o.v[mon_free] = uint8_t(o.v.size() - mon_free - 1);
                // Read count = self.fast_fields[cslot]
                movi(1, cslot);
                o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);               // rcx = fast_fields
                o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(cslot * 16u + 8u);                 // count.l
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(cslot * 16u);                      // rdx = count {i, word1}
                o.b(0x48); o.b(0x89); o.b(0xd6); o.b(0x48); o.b(0xc1); o.b(0xee); o.b(0x20); // rsi = word1
                o.b(0x85); o.b(0xf6); jcc_bail(0x85, bid);                                // ref|is_long != 0 -> bail
                o.b(0x85); o.b(0xd2); jcc_bail(0x88, bid);                                // count < 0 -> bail
                if (n.argc == 0) {
                    // Vector.size(): rdx holds {count, 0}
                    st64(2, S(rd));
                } else {
                    // edx = count (>= 0), rcx = self->fast_fields, rax = self
                    ld(6, S(rd + 1) + 4); o.b(0x85); o.b(0xf6); jcc_bail(0x85, bid);      // idx.ref != 0 -> bail
                    ld(7, S(rd + 1));                                                     // edi = idx
                    o.b(0x39); o.b(0xd7); jcc_bail(0x83, bid);                            // cmp edi,edx (unsigned: catches idx<0 and idx>=count!)
                    movi(6, kslot);
                    o.b(0x3b); o.b(0xb0); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid); // cmp esi,[rax+len]
                    o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(kslot * 16u + 8u);             // data.l
                    o.b(0x48); o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);
                    o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(kslot * 16u);                  // rax = data {i, word1}
                    o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);                            // data.i != 0 -> bail
                    o.b(0x48); o.b(0x89); o.b(0xc6); o.b(0x48); o.b(0xc1); o.b(0xee); o.b(0x3e);
                    o.b(0x85); o.b(0xf6); jcc_bail(0x85, bid);                            // is_long || ref<0 -> bail
                    o.b(0x48); o.b(0xc1); o.b(0xe8); o.b(0x20);                           // eax = data_ref
                    emit_load_obj(bid);                                                   // rax = array Obj*
                    o.b(0x0f); o.b(0xb6); o.b(0xb0); o.u32(ly.off_is_object_array);
                    o.b(0x85); o.b(0xf6); jcc_bail(0x84, bid);                            // !is_object_array -> bail
                    o.b(0x0f); o.b(0xb6); o.b(0xb0); o.u32(ly.off_arr_kind);
                    o.b(0x83); o.b(0xfe); o.b(uint8_t('R')); jcc_bail(0x85, bid);         // !references() -> bail
                    o.b(0x3b); o.b(0x90); o.u32(ly.off_arr_length); jcc_bail(0x87, bid);  // cmp edx,[rax+len]; ja bail (count > size)
                    o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_arr_fast_data);
                    o.b(0x48); o.b(0x85); o.b(0xc9); jcc_bail(0x84, bid);                 // !fast_data -> bail
                    // Load elem_ref = int32[rcx + rdi*4] (rdi already zero-extended & < count)
                    o.b(0x8b); o.b(0x04); o.b(0xb9);                                      // mov eax,[rcx+rdi*4] (ModRM=04, SIB=10 111 001=0xb9)
                    o.b(0x85); o.b(0xc0); o.b(0x74); const size_t elem_null = o.v.size(); o.b(0);
                    o.b(0x48); o.b(0x89); o.b(0xc2);                                      // mov rdx,rax (preserve elem_ref in rax)
                    o.b(0x85); o.b(0xd2); jcc_bail(0x88, bid);                            // elem_ref < 0 -> bail
                    o.b(0x48); o.b(0x39); o.b(0xea); jcc_bail(0x83, bid);                 // cmp rdx,rbp ; jae bail
                    o.b(0x49); o.b(0x8b); o.b(0x14); o.b(0xd7);                           // mov rdx,[r15+rdx*8] (eo)
                    o.b(0x0f); o.b(0xb6); o.b(0x8a); o.u32(ly.off_is_array);              // movzx ecx,byte [rdx+is_array]
                    o.b(0x85); o.b(0xc9); o.b(0x75); const size_t elem_ok = o.v.size(); o.b(0);
                    o.b(0x8b); o.b(0x8a); o.u32(ly.off_cls);                              // mov ecx,[rdx+cls]
                    o.b(0x85); o.b(0xc9); jcc_bail(0x88, bid);                            // cls < 0 -> bail
                    o.v[elem_ok] = uint8_t(o.v.size() - elem_ok - 1);
                    o.b(0x48); o.b(0xc1); o.b(0xe0); o.b(0x20);                           // shl rax,32 ({0, elem_ref})
                    o.v[elem_null] = uint8_t(o.v.size() - elem_null - 1);
                    st64(0, S(rd));
                }
            } else if (op == OP_IC + IC_READLEAF && n.fast_subkind == FAST_REF_TEST && inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const uint32_t slot = uint32_t(n.fast_a);
                const uint32_t on_null = uint32_t(n.fast_b) & 1u, on_nonnull = (uint32_t(n.fast_b) >> 1) & 1u;
                emit_ic_guard(S(rd) + 4, n.aux, bid);
                movi(1, slot);
                o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
                const uint32_t boff = slot * 16u;
                o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(boff + 8u);
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                o.b(0x48); o.b(0x8b); o.b(0x81); o.u32(boff);
                o.b(0x85); o.b(0xc0); jcc_bail(0x85, bid);                                // v.i != 0 -> bail
                o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);                                // is_long || ref<0 -> bail
                o.b(0x48); o.b(0xc1); o.b(0xe8); o.b(0x20);                               // eax = ref
                o.b(0x85); o.b(0xc0);                                                     // test eax,eax
                movi(0, on_null); movi(1, on_nonnull);
                o.b(0x0f); o.b(0x45); o.b(0xc1);                                          // cmovne eax,ecx
                st64(0, S(rd));
            } else if (op == OP_IC + IC_READLEAF_ARGS && n.fast_subkind == FAST_SWITCH_FIELD && inline_fast && n.ptr) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                emit_ic_guard(S(rd) + 4, n.aux, bid);                                     // rax = self Obj*
                ld(2, S(rd + 1) + 4); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);          // key.ref != 0 -> bail
                ld(2, S(rd + 1));                                                         // edx = key
                if (n.fast_a != 0) { o.b(0x81); o.b(0xea); o.u32(uint32_t(n.fast_a)); }   // sub edx, low
                o.b(0x81); o.b(0xfa); o.u32(uint32_t(n.fast_b)); jcc_bail(0x83, bid);     // cmp edx, span ; jae bail
                mov64(1, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));                   // rcx = slots_ptr
                o.b(0x0f); o.b(0xbf); o.b(0x0c); o.b(0x51);                               // movsx ecx, word [rcx+rdx*2]
                o.b(0x85); o.b(0xc9); jcc_bail(0x88, bid);                                // slot < 0 (-1 or -2) -> bail
                o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                o.b(0x48); o.b(0x8b); o.b(0xb0); o.u32(ly.off_fast_fields);               // rsi = fast_fields
                o.b(0x48); o.b(0xc1); o.b(0xe1); o.b(0x04);                               // shl rcx,4 (slot*16)
                o.b(0x48); o.b(0x8b); o.b(0x54); o.b(0x0e); o.b(0x08);                    // mov rdx,[rsi+rcx+8] (v.l)
                o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                o.b(0x48); o.b(0x8b); o.b(0x04); o.b(0x0e);                               // mov rax,[rsi+rcx]
                o.b(0x48); o.b(0x89); o.b(0xc2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x20); // edx = word1 (ref|is_long)
                o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);                                // word1 != 0 -> bail
                st64(0, S(rd));
            } else if (op == OP_IC + IC_EARLY_VOID && inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const unsigned pidx = uint32_t(n.index) & 0xffu;
                const unsigned cmpk = (uint32_t(n.index) >> 8) & 0xfu;
                const bool is_fld = ((uint32_t(n.index) >> 12) & 1u) != 0;
                emit_ic_guard(S(rd) + 4, n.aux, bid);
                if (is_fld) {
                    const uint32_t fslot = uint32_t(n.value);
                    movi(1, fslot);
                    o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                    o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
                    o.b(0x48); o.b(0x8b); o.b(0x91); o.u32(fslot * 16u + 8u);
                    o.b(0x48); o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    o.b(0x8b); o.b(0x89); o.u32(fslot * 16u);                             // ecx = field.i
                } else {
                    movi(1, uint32_t(n.value));
                }
                ld(0, S(rd + pidx));                                                      // eax = param.i
                o.b(0x39); o.b(0xc8);                                                     // cmp eax, ecx
                // Bail when early-return condition is FALSE (inverse cc of cmpk: 0=eq,1=ne,2=lt,3=ge,4=gt,5=le).
                static constexpr uint8_t inv_cc[6] = {0x85, 0x84, 0x8d, 0x8c, 0x8e, 0x8f};
                jcc_bail(inv_cc[cmpk < 6 ? cmpk : 0], bid);
            } else if (op == OP_IC + IC_READLEAF_ARGS || op == OP_IC + IC_VECTOR_READ) {
                const auto helper = op == OP_IC + IC_VECTOR_READ ? h.icvector_read : h.icreadleaf_args;
                if (!helper) return false;
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
                helper_call(helper); bail_check(); st(0, S(rd)); st(2, S(rd) + 4);
            } else if (op == OP_IC + IC_READLEAF) {
                if (!h.icreadleaf) return false;
                ld(7, S(rd) + 4); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
                helper_call(h.icreadleaf); bail_check(); st(0, S(rd)); st(2, S(rd) + 4);
            } else if (inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                emit_ic_guard(S(rd) + 4, n.aux, bid);
                if (op == OP_IC + IC_GET) {
                    emit_inline_getfield(uint32_t(n.index), S(rd), bid);
                } else if (op == OP_IC + IC_CONST) {
                    movi(0, uint32_t(n.value)); st(0, S(rd)); movi(2, 0); st(2, S(rd) + 4);
                } else if (op == OP_IC + IC_SETTER) {
                    const uint32_t slot1 = uint32_t(n.index) & 0xffffu;
                    const uint32_t slot2 = (uint32_t(n.index) >> 16) & 0xffffu;
                    o.b(0x0f); o.b(0xb6); o.b(0x90); o.u32(ly.off_indexed_key);
                    o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    movi(1, slot1);
                    o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                    ld64(6, S(rd + 1));
                    o.b(0x48); o.b(0x89); o.b(0xf2); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                    o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    if (n.argc == 2) {
                        movi(1, slot2);
                        o.b(0x3b); o.b(0x88); o.u32(ly.off_fast_fields_len); jcc_bail(0x83, bid);
                        ld64(7, S(rd + 2));
                        o.b(0x48); o.b(0x89); o.b(0xfa); o.b(0x48); o.b(0xc1); o.b(0xea); o.b(0x3e);
                        o.b(0x85); o.b(0xd2); jcc_bail(0x85, bid);
                    }
                    o.b(0x48); o.b(0x8b); o.b(0x88); o.u32(ly.off_fast_fields);
                    o.b(0x48); o.b(0x89); o.b(0xb1); o.u32(slot1 * 16u);
                    o.b(0x48); o.b(0xc7); o.b(0x81); o.u32(slot1 * 16u + 8u); o.u32(0);
                    if (n.argc == 2) {
                        o.b(0x48); o.b(0x89); o.b(0xb9); o.u32(slot2 * 16u);
                        o.b(0x48); o.b(0xc7); o.b(0x81); o.u32(slot2 * 16u + 8u); o.u32(0);
                    }
                }
            } else if (op == OP_IC + IC_SETTER) {
                if (!h.icsetter) return false;
                movi(7, uint32_t(n.argc) | (uint32_t(d) << 8)); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
                helper_call(h.icsetter); bail_check();
            } else if (op == OP_IC + IC_EARLY_VOID || op == OP_IC + IC_VECTOR_WRAP) {
                return false;
            } else {
                ld(7, S(rd) + 4); movi(6, uint32_t(n.aux)); movi(2, uint32_t(n.index));
                helper_call(op == OP_IC + IC_GET ? h.icget : h.icchk); bail_check();
                if (op == OP_IC + IC_GET) { st(0, S(rd)); st(2, S(rd) + 4); }
                else if (op == OP_IC + IC_CONST) { movi(0, uint32_t(n.value)); st(0, S(rd)); movi(2, 0); st(2, S(rd) + 4); }
            }
        }
        else if (cond1(op)) {
            ld(0, S(d - 1) + (op >= 198 ? 4 : 0)); o.b(0x85); o.b(0xc0);
            uint8_t cc = op == 153 || op == 198 ? 0x84 : op == 154 || op == 199 ? 0x85 : op == 155 ? 0x8c : op == 156 ? 0x8d : op == 157 ? 0x8f : 0x8e;
            o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc));
            jcc_lab(cc, n.target); transfer(n.next); return true;
        }
        else if (cond2(op)) {
            const unsigned w = op >= 165 ? 4 : 0; ld(0, S(d - 2) + w); ld(1, S(d - 1) + w); o.b(0x39); o.b(0xc8);
            const int k = op >= 165 ? op - 165 : op - 159; const uint8_t cc[] = {0x84, 0x85, 0x8c, 0x8d, 0x8f, 0x8e};
            o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc)); jcc_lab(cc[k], n.target); transfer(n.next); return true;
        }
        else if (op == 167 || op == 200) { o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc)); transfer(n.target); return true; }
        else if (op == 170 || op == 171) {
            ld(0, S(d - 1)); o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc));
            for (const auto& c : n.sw) { o.b(0x3d); o.u32(uint32_t(c.first)); jcc_lab(0x84, c.second); }
            transfer(n.target); return true;
        }
        o.b(0x41); o.b(0xbe); o.u32(uint32_t(n.pc));
        transfer(n.next);
        return true;
    };

    for (size_t i = 0; i < r.ins.size(); ++i) {
        if (use_batch && batch_inner_op(r.ins[i])) {
            size_t end = i + 1;
            while (end < r.ins.size() && (end - i) < 32 &&
                   r.ins[end - 1].next == r.ins[end].pc &&
                   in_deg[size_t(r.ins[end].pc)] == 1 && batch_tail_op(r.ins[end])) {
                const bool is_inner = batch_inner_op(r.ins[end]);
                ++end;
                if (!is_inner) break;
            }
            if (end - i >= 2) {
                const uint32_t K = uint32_t(end - i);
                label[size_t(r.ins[i].pc)] = o.v.size();
                if (pc_offsets) (*pc_offsets)[size_t(r.ins[i].pc)] = uint32_t(o.v.size());
                const int cid = int(cold_tails.size());
                cold_tails.push_back({i, end});
                o.b(0x41); o.b(0x8d); o.b(0x84); o.b(0x24); o.u32(K);
                o.b(0x44); o.b(0x39); o.b(0xe8); jcc_cold(0x87, cid);
                o.b(0x41); o.b(0x89); o.b(0xc4);
                const Ins& last = r.ins[end - 1];
                const bool ends_branch = !batch_inner_op(last);
                auto transfer_end = [&](int pc) {
                    if (end < r.ins.size() && r.ins[end].pc == pc) return;
                    jmp_lab(pc);
                };
                // Peephole-fused fast-path emission over [i .. end-1].
                bool branch_emitted = false;
                for (size_t j = i; j < end; ) {
                    const Ins& a = r.ins[j];
                    const bool a_isrc = iload_op(a.op) || is_int_const(a);
                    // 4-op: int_src + int_src + pure_binop + istore -> direct register ALU to local
                    if (j + 3 < end && a_isrc &&
                        (iload_op(r.ins[j + 1].op) || is_int_const(r.ins[j + 1])) &&
                        pure_binop(r.ins[j + 2].op) && istore_op(r.ins[j + 3].op)) {
                        emit_int_src(0, a); emit_int_src(1, r.ins[j + 1]);
                        emit_binop_regs(r.ins[j + 2].op);
                        st(0, L(unsigned(r.ins[j + 3].index))); movi(2, 0); st(2, L(unsigned(r.ins[j + 3].index)) + 4);
                        j += 4; continue;
                    }
                    // 3-op tail: int_src + int_src + if_icmp<cc> -> direct register compare + branch
                    if (ends_branch && j + 2 == end - 1 && a_isrc &&
                        (iload_op(r.ins[j + 1].op) || is_int_const(r.ins[j + 1])) &&
                        last.op >= 159 && last.op <= 164) {
                        emit_int_src(0, a); emit_int_src(1, r.ins[j + 1]);
                        o.b(0x39); o.b(0xc8);
                        static constexpr uint8_t cc[6] = {0x84, 0x85, 0x8c, 0x8d, 0x8f, 0x8e};
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        jcc_lab(cc[last.op - 159], last.target); transfer_end(last.next);
                        branch_emitted = true; break;
                    }
                    // 2-op tail: load + cond1 -> direct local test + branch
                    if (ends_branch && j + 1 == end - 1 &&
                        ((iload_op(a.op) && last.op >= 153 && last.op <= 158) ||
                         (aload_op(a.op) && (last.op == 198 || last.op == 199)))) {
                        ld(0, L(unsigned(a.index)) + (last.op >= 198 ? 4 : 0)); o.b(0x85); o.b(0xc0);
                        uint8_t cc = last.op == 153 || last.op == 198 ? 0x84 : last.op == 154 || last.op == 199 ? 0x85 : last.op == 155 ? 0x8c : last.op == 156 ? 0x8d : last.op == 157 ? 0x8f : 0x8e;
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        jcc_lab(cc, last.target); transfer_end(last.next);
                        branch_emitted = true; break;
                    }
                    // 2-op copy: load/const/null + store -> direct local write
                    if (j + 1 < end && store_op(r.ins[j + 1].op) && (load_op(a.op) || iconst_op(a.op) || a.op == 1)) {
                        const unsigned dst = L(unsigned(r.ins[j + 1].index));
                        if (load_op(a.op)) copy_slot(L(unsigned(a.index)), dst);
                        else if (a.op == 1) { movi(0, 0); st(0, dst); st(0, dst + 4); }
                        else if (a.aux == 1) { movi(0, 0); st(0, dst); movi(2, uint32_t(a.value)); st(2, dst + 4); }
                        else { movi(0, uint32_t(a.value)); st(0, dst); movi(2, 0); st(2, dst + 4); }
                        j += 2; continue;
                    }
                    if (ends_branch && j == end - 1) break;
                    emit_pure_body(a);
                    ++j;
                }
                if (!branch_emitted) {
                    const unsigned d = unsigned(last.depth); const int op = last.op;
                    if (cond1(op)) {
                        ld(0, S(d - 1) + (op >= 198 ? 4 : 0)); o.b(0x85); o.b(0xc0);
                        uint8_t cc = op == 153 || op == 198 ? 0x84 : op == 154 || op == 199 ? 0x85 : op == 155 ? 0x8c : op == 156 ? 0x8d : op == 157 ? 0x8f : 0x8e;
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        jcc_lab(cc, last.target); transfer_end(last.next);
                    } else if (cond2(op)) {
                        const unsigned w = op >= 165 ? 4 : 0; ld(0, S(d - 2) + w); ld(1, S(d - 1) + w); o.b(0x39); o.b(0xc8);
                        const int k = op >= 165 ? op - 165 : op - 159; const uint8_t cc[] = {0x84, 0x85, 0x8c, 0x8d, 0x8f, 0x8e};
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        jcc_lab(cc[k], last.target); transfer_end(last.next);
                    } else if (op == 167 || op == 200) {
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        transfer_end(last.target);
                    } else {
                        o.b(0x41); o.b(0xbe); o.u32(uint32_t(last.pc));
                        transfer_end(last.next);
                    }
                }
                i = end - 1;
                continue;
            }
        }
        label[size_t(r.ins[i].pc)] = o.v.size();
        if (pc_offsets && r.ins[i].kind == K_OP) (*pc_offsets)[size_t(r.ins[i].pc)] = uint32_t(o.v.size());
        if (!emit_single(r.ins[i], i, true)) return {};
    }

    cold_pos.resize(cold_tails.size(), SIZE_MAX);
    for (size_t c = 0; c < cold_tails.size(); ++c) {
        cold_pos[c] = o.v.size();
        for (size_t j = cold_tails[c].start; j < cold_tails[c].end; ++j) {
            if (pc_offsets && j > cold_tails[c].start) (*pc_offsets)[size_t(r.ins[j].pc)] = uint32_t(o.v.size());
            const bool is_last = (j + 1 == cold_tails[c].end);
            if (!emit_single(r.ins[j], j, !is_last)) return {};
        }
    }

    bail_pos.resize(bail_targets.size(), SIZE_MAX);
    for (size_t k = 0; k < bail_targets.size(); ++k) {
        bail_pos[k] = o.v.size();
        if (bail_targets[k].cost == 1) { o.b(0x41); o.b(0xff); o.b(0xcc); }
        else { o.b(0x41); o.b(0x81); o.b(0xec); o.u32(bail_targets[k].cost); }
        jmp_stub(bail_targets[k].pc);
    }

    std::vector<int> stubs; for (const auto& f : fix) if (f.kind == 1) stubs.push_back(f.pc);
    std::sort(stubs.begin(), stubs.end()); stubs.erase(std::unique(stubs.begin(), stubs.end()), stubs.end());
    std::vector<size_t> common_fix;
    for (int pc : stubs) { stub[size_t(pc)] = o.v.size(); movi(0, uint32_t(pc)); o.b(0xe9); common_fix.push_back(o.v.size()); o.u32(0); }
    const size_t common = o.v.size();
    o.b(0x44); o.b(0x89); o.b(0x33);
    o.b(0x44); o.b(0x89); o.b(0xe2); o.b(0x48); o.b(0xc1); o.b(0xe2); o.b(0x20); o.b(0x48); o.b(0x09); o.b(0xd0);
    for (uint8_t b : {0x48, 0x83, 0xc4, 0x08, 0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5d, 0x5b, 0xc3}) o.b(b);
    if (id) {
        o.patch32(guard_at, uint32_t(o.v.size() - (guard_at + 4)));
        movi(0, id); mov64(2, uint64_t(StaleMark) << 32); o.b(0x48); o.b(0x09); o.b(0xd0);
        for (uint8_t b : {0x48, 0x83, 0xc4, 0x08, 0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5d, 0x5b, 0xc3}) o.b(b);
    }
    for (size_t at : common_fix) o.patch32(at, uint32_t(int32_t(int64_t(common) - int64_t(at + 4))));
    fix[entry_fix].pc = r.ins.empty() ? 0 : r.ins.front().pc;
    for (const auto& f : fix) {
        size_t dst = SIZE_MAX;
        if (f.kind == 0) dst = label[size_t(f.pc)];
        else if (f.kind == 1) dst = stub[size_t(f.pc)];
        else if (f.kind == 2) dst = bail_pos[size_t(f.pc)];
        else dst = cold_pos[size_t(f.pc)];
        if (dst == SIZE_MAX) return {};
        o.patch32(f.at, uint32_t(int32_t(int64_t(dst) - int64_t(f.at + 4))));
    }
    return std::move(o.v);
}

// ---------------- AArch64 AAPCS64 ----------------
inline std::vector<uint8_t> emit_a64(const Region& r, const Helpers& h, uint32_t id = 0,
                                     bool elide_adjacent = A64Fallthrough,
                                     std::vector<uint32_t>* pc_offsets = nullptr) {
    Bytes o;
    std::vector<size_t> label(r.depth.size(), SIZE_MAX), stub(r.depth.size(), SIZE_MAX);
    if (pc_offsets) pc_offsets->assign(r.depth.size(), 0);
    struct Fix { size_t at; int pc; uint8_t kind; uint32_t base; bool cond; };
    std::vector<Fix> fix;
    struct BailTarget { int pc; OpCost cost; };
    std::vector<BailTarget> bail_targets;
    std::vector<size_t> bail_pos;
    auto get_bail = [&](int pc, OpCost cost) -> int {
        for (size_t k = 0; k < bail_targets.size(); ++k)
            if (bail_targets[k].pc == pc && bail_targets[k].cost == cost) return int(k);
        bail_targets.push_back({pc, cost});
        return int(bail_targets.size() - 1);
    };
    struct ColdTail { size_t start, end; };
    std::vector<ColdTail> cold_tails;
    std::vector<size_t> cold_pos;

    const bool has_rt = h.rt != nullptr;
    const bool inline_fast = has_rt && h.layout && h.layout->enabled && h.layout->sizeof_value == 16;
    const bool use_batch = elide_adjacent && has_rt;

    std::vector<uint8_t> in_deg;
    if (use_batch) {
        in_deg.assign(r.depth.size(), 0);
        if (!r.ins.empty()) in_deg[size_t(r.ins[0].pc)] = 2;
        for (const auto& n : r.ins) {
            if (n.kind != K_OP) continue;
            if (n.target >= 0 && size_t(n.target) < in_deg.size()) in_deg[size_t(n.target)] = 2;
            for (const auto& c : n.sw) if (c.second >= 0 && size_t(c.second) < in_deg.size()) in_deg[size_t(c.second)] = 2;
            if (n.op != 167 && n.op != 200 && n.op != 170 && n.op != 171 && n.next >= 0 && size_t(n.next) < in_deg.size())
                if (in_deg[size_t(n.next)] < 2) ++in_deg[size_t(n.next)];
        }
    }

    auto ins = [&](uint32_t v) { o.u32(v); };
    auto str = [&](unsigned t, unsigned off) { ins(0xb9000000u | ((off / 4) << 10) | (19u << 5) | t); };
    auto ldr64 = [&](unsigned t, unsigned off) { ins(0xf9400000u | ((off / 8) << 10) | (19u << 5) | t); };
    auto str64 = [&](unsigned t, unsigned off) { ins(0xf9000000u | ((off / 8) << 10) | (19u << 5) | t); };
    auto ldr_w = [&](unsigned t, unsigned rn, unsigned off) { ins(0xb9400000u | ((off / 4) << 10) | (rn << 5) | t); };
    auto str_w = [&](unsigned t, unsigned rn, unsigned off) { ins(0xb9000000u | ((off / 4) << 10) | (rn << 5) | t); };
    auto ldr_x = [&](unsigned t, unsigned rn, unsigned off) { ins(0xf9400000u | ((off / 8) << 10) | (rn << 5) | t); };
    auto str_x = [&](unsigned t, unsigned rn, unsigned off) { ins(0xf9000000u | ((off / 8) << 10) | (rn << 5) | t); };
    auto ldrb = [&](unsigned t, unsigned rn, unsigned off) { ins(0x39400000u | (off << 10) | (rn << 5) | t); };
    auto ldr_ref = [&](unsigned t, unsigned slot_off) { ldr64(t, slot_off); ins(0xd360fc00u | (t << 5) | t); };
    auto copy_slot = [&](unsigned from, unsigned to) { ldr64(9, from); str64(9, to); };
    auto movw = [&](unsigned d, uint32_t v) {
        if ((v >> 16) == 0xffffu) { ins(0x12800000u | ((~v & 0xffffu) << 5) | d); return; }
        ins(0x52800000u | ((v & 0xffffu) << 5) | d);
        if (v >> 16) ins(0x72a00000u | ((v >> 16) << 5) | d);
    };
    auto movx64 = [&](unsigned d, uint64_t a) {
        ins(0xd2800000u | (uint32_t(a & 0xffffu) << 5) | d);
        for (unsigned hw = 1; hw < 4; ++hw)
            ins(0xf2800000u | (hw << 21) | (uint32_t((a >> (16 * hw)) & 0xffffu) << 5) | d);
    };
    auto bcond_stub = [&](unsigned cc, int pc) { fix.push_back({o.v.size(), pc, 1, 0x54000000u | cc, true}); ins(0); };
    auto b_stub = [&](int pc) { fix.push_back({o.v.size(), pc, 1, 0x14000000u, false}); ins(0); };
    auto bcond_lab = [&](unsigned cc, int pc) { fix.push_back({o.v.size(), pc, 0, 0x54000000u | cc, true}); ins(0); };
    auto b_lab = [&](int pc) { fix.push_back({o.v.size(), pc, 0, 0x14000000u, false}); ins(0); };
    auto bcond_bail = [&](unsigned cc, int bid) { fix.push_back({o.v.size(), bid, 2, 0x54000000u | cc, true}); ins(0); };
    auto b_bail = [&](int bid) { fix.push_back({o.v.size(), bid, 2, 0x14000000u, false}); ins(0); };
    auto bcond_cold = [&](unsigned cc, int cid) { fix.push_back({o.v.size(), cid, 3, 0x54000000u | cc, true}); ins(0); };
    auto stp_pre = [&](unsigned t, unsigned t2, int imm) { ins(0xa9800000u | ((uint32_t(imm / 8) & 0x7fu) << 15) | (t2 << 10) | (31u << 5) | t); };
    auto stp_off = [&](unsigned t, unsigned t2, int imm) { ins(0xa9000000u | ((uint32_t(imm / 8) & 0x7fu) << 15) | (t2 << 10) | (31u << 5) | t); };
    auto ldp_off = [&](unsigned t, unsigned t2, int imm) { ins(0xa9400000u | ((uint32_t(imm / 8) & 0x7fu) << 15) | (t2 << 10) | (31u << 5) | t); };
    auto ldp_post = [&](unsigned t, unsigned t2, int imm) { ins(0xa8c00000u | ((uint32_t(imm / 8) & 0x7fu) << 15) | (t2 << 10) | (31u << 5) | t); };

    if (has_rt) {
        stp_pre(29, 30, -80); stp_off(19, 20, 16); stp_off(21, 22, 32); stp_off(23, 24, 48); stp_off(25, 26, 64);
    } else {
        stp_pre(29, 30, -48); stp_off(19, 20, 16); stp_off(21, 22, 32);
    }
    ins(0xaa0003f3u);
    ins(0x2a0103f5u);
    ins(0x52800014u);
    ins(0x12800016u);
    size_t guard_at = SIZE_MAX;
    if (id) { ins(0xb9400669u); movw(10, id); ins(0x6b0a013fu); guard_at = o.v.size(); ins(0x54000001u); }
    if (has_rt) {
        movx64(25, uint64_t(reinterpret_cast<uintptr_t>(h.rt)));
        ldr_x(23, 25, 0);
        ldr_x(24, 25, 8);
        ldr_x(9, 25, 32);
        ins(0xb4000069u);
        str_x(31, 25, 32);
        ins(0xd61f0120u);
    }
    const size_t entry_fix = fix.size(); b_lab(-1);

    auto setlast = [&](int pc) { movw(22, uint32_t(pc)); };
    auto helper_call = [&](Helper fn) { movx64(16, uint64_t(reinterpret_cast<uintptr_t>(fn))); ins(0xd63f0200u); };
    auto S = [&](unsigned k) { return off_stack(r, k); };
    auto L = [&](unsigned k) { return off_local(r, k); };

    auto emit_load_obj = [&](int bid) {
        ins(0x7100013fu); bcond_bail(13, bid);
        ins(0xeb18013fu); bcond_bail(2, bid);
        ins(0xf8697ae9u);
    };
    auto emit_ic_guard_stub = [&](unsigned slot_off, int32_t cls, int pc) {
        const auto& ly = *h.layout;
        ldr_ref(9, slot_off);
        ins(0x7100013fu); bcond_stub(13, pc);
        ins(0xeb18013fu); bcond_stub(2, pc);
        ins(0xf8697ae9u);
        ldrb(10, 9, ly.off_is_array);
        ins(0x7100015fu); bcond_stub(1, pc);
        ldr_w(10, 9, ly.off_cls);
        if (cls >= 0) {
            const int32_t c1 = cls & 0xffff;
            const int32_t c2 = ((cls >> 16) & 0xffff) - 1;
            if (c2 < 0) {
                movw(11, uint32_t(c1)); ins(0x6b0b015fu); bcond_stub(1, pc);
            } else {
                movw(11, uint32_t(c1)); ins(0x6b0b015fu);
                const size_t j_ok = o.v.size(); ins(0x54000000u);
                movw(11, uint32_t(c2)); ins(0x6b0b015fu); bcond_stub(1, pc);
                const int64_t rel = (int64_t(o.v.size()) - int64_t(j_ok)) / 4;
                o.patch32(j_ok, 0x54000000u | ((uint32_t(rel) & 0x7ffffu) << 5));
            }
        }
        else { ins(0x7100015fu); bcond_stub(11, pc); }
    };
    auto emit_ic_guard = [&](unsigned slot_off, int32_t cls, int bid) {
        const auto& ly = *h.layout;
        ldr_ref(9, slot_off); emit_load_obj(bid);
        ldrb(10, 9, ly.off_is_array);
        ins(0x7100015fu); bcond_bail(1, bid);
        ldr_w(10, 9, ly.off_cls);
        if (cls >= 0) {
            const int32_t c1 = cls & 0xffff;
            const int32_t c2 = ((cls >> 16) & 0xffff) - 1;
            if (c2 < 0) {
                movw(11, uint32_t(c1)); ins(0x6b0b015fu); bcond_bail(1, bid);
            } else {
                movw(11, uint32_t(c1)); ins(0x6b0b015fu);
                const size_t j_ok = o.v.size(); ins(0x54000000u); // b.eq ok
                movw(11, uint32_t(c2)); ins(0x6b0b015fu); bcond_bail(1, bid);
                const int64_t rel = (int64_t(o.v.size()) - int64_t(j_ok)) / 4;
                o.patch32(j_ok, 0x54000000u | ((uint32_t(rel) & 0x7ffffu) << 5));
            }
        }
        else { ins(0x7100015fu); bcond_bail(11, bid); }
    };
    auto field_addr = [&](unsigned base_reg, uint32_t slot, unsigned& out_base, unsigned& out_off) {
        const uint32_t boff = slot * 16u;
        if (boff + 8u <= 32760u) { out_base = base_reg; out_off = boff; }
        else { movw(13, boff); ins(0x8b0d0000u | (base_reg << 5) | 13u); out_base = 13; out_off = 0; }
    };
    auto emit_inline_getfield_to_reg = [&](uint32_t slot, unsigned dst_reg, int bid) {
        const auto& ly = *h.layout;
        movw(10, slot);
        ldr_w(11, 9, ly.off_fast_fields_len);
        ins(0x6b0b015fu); bcond_bail(2, bid);
        ldr_x(11, 9, ly.off_fast_fields);
        unsigned fb = 11, fo = 0; field_addr(11, slot, fb, fo);
        ldr_x(12, fb, fo + 8u);
        ins(0xf100019fu); bcond_bail(1, bid);
        ldr_x(dst_reg, fb, fo);
        ins(0xd37efc00u | (dst_reg << 5) | 11u);
        ins(0xf100017fu); bcond_bail(1, bid);
    };
    auto emit_inline_getfield = [&](uint32_t slot, unsigned dst_off, int bid) {
        emit_inline_getfield_to_reg(slot, 10, bid);
        str64(10, dst_off);
    };
    auto emit_inline_xaload_from_obj = [&](int xop, unsigned dst_off, int bid) {
        const auto& ly = *h.layout;
        ins(0x7100015fu); bcond_bail(11, bid);
        ldr_w(11, 9, ly.off_arr_length);
        ins(0x6b0b015fu); bcond_bail(2, bid);
        ldr_x(11, 9, ly.off_arr_fast_data);
        ins(0xf100017fu); bcond_bail(0, bid);
        ldrb(12, 9, ly.off_arr_kind);
        if (xop == 46 || xop == 48) {
            ins(0x7100019fu | (uint32_t(xop == 46 ? 'I' : 'F') << 10)); bcond_bail(1, bid);
            ins(0xb86a5969u);
        } else if (xop == 50) {
            ins(0x7100019fu | (uint32_t('R') << 10)); bcond_bail(1, bid);
            ins(0xb86a5969u);
            ins(0x7100013fu); bcond_bail(11, bid);
            ins(0xd3607d29u);
        } else if (xop == 51) {
            ins(0x7100019fu | (uint32_t('B') << 10));
            ins(0x54000060u);
            ins(0x7100019fu | (uint32_t('Z') << 10));
            bcond_bail(1, bid);
            ins(0x38ea4969u);
        } else if (xop == 52) {
            ins(0x7100019fu | (uint32_t('C') << 10)); bcond_bail(1, bid);
            ins(0x786a5969u);
        } else {
            ins(0x7100019fu | (uint32_t('S') << 10)); bcond_bail(1, bid);
            ins(0x78ea5969u);
        }
        str64(9, dst_off);
    };
    auto emit_binop_regs = [&](int op) {
        // Inputs: w9, w10 -> output: w9.
        uint32_t v = 0;
        switch (op) {
        case 96: v = 0x0b0a0129u; break; case 100: v = 0x4b0a0129u; break; case 104: v = 0x1b0a7d29u; break;
        case 120: v = 0x1aca2129u; break; case 122: v = 0x1aca2929u; break; case 124: v = 0x1aca2529u; break;
        case 126: v = 0x0a0a0129u; break; case 128: v = 0x2a0a0129u; break; default: v = 0x4a0a0129u;
        }
        ins(v);
    };
    auto emit_int_src = [&](unsigned reg, const Ins& n) {
        if (iload_op(n.op)) ldr64(reg, L(unsigned(n.index)));
        else movw(reg, uint32_t(n.value));
    };
    auto emit_pure_body = [&](const Ins& n) {
        const unsigned d = unsigned(n.depth); const int op = n.op;
        if (load_op(op)) copy_slot(L(unsigned(n.index)), S(d));
        else if (store_op(op)) copy_slot(S(d - 1), L(unsigned(n.index)));
        else if (iconst_op(op)) {
            if (n.aux == 1) { movw(9, uint32_t(n.value)); ins(0xd3607d29u); str64(9, S(d)); }
            else { movw(9, uint32_t(n.value)); str64(9, S(d)); }
        }
        else if (op == 1) { str64(31, S(d)); }
        else if (op == 132) {
            ldr64(9, L(unsigned(n.index)));
            if (n.value >= 0 && n.value <= 4095) ins(0x11000129u | (uint32_t(n.value) << 10));
            else if (n.value < 0 && n.value >= -4095) ins(0x51000129u | (uint32_t(-n.value) << 10));
            else { movw(10, uint32_t(n.value)); ins(0x0b0a0129u); }
            str64(9, L(unsigned(n.index)));
        }
        else if (op == 0 || op == 87 || op == 88) { }
        else if (op == 9 || op == 10 || op == 20) {
            if (n.lvalue == 0) str64(31, S(d));
            else { movx64(9, uint64_t(n.lvalue)); str64(9, S(d)); }
        }
        else if (op == 133) {
            ins(0xb9800000u | ((S(d - 1) / 4) << 10) | (19u << 5) | 9u); // ldrsw x9, [x19, #S(d-1)]
            str64(9, S(d - 1));
        }
        else if (op == 136) {
            ldr_w(9, 19, S(d - 1));                                       // ldr w9, [x19, #S(d-1)] (zero-extends to x9)
            str64(9, S(d - 1));
        }
        else if (op == 117) {
            ldr64(9, S(d - 1)); ins(0xcb0903e9u); str64(9, S(d - 1));     // neg x9, x9
        }
        else if (lbinop(op)) {
            ldr64(9, S(d - 2)); ldr64(10, S(d - 1));
            ins(op == 97 ? 0x8b0a0129u : op == 105 ? 0x9b0a7d29u : op == 127 ? 0x8a0a0129u : op == 129 ? 0xaa0a0129u : 0xca0a0129u);
            str64(9, S(d - 2));
        }
        else if (lshift(op)) {
            ldr64(9, S(d - 2)); ldr_w(10, 19, S(d - 1));
            ins(op == 121 ? 0x9aca2129u : op == 123 ? 0x9aca2929u : 0x9aca2529u);
            str64(9, S(d - 2));
        }
        else if (op == 148) {
            ldr64(9, S(d - 2)); ldr64(10, S(d - 1));
            ins(0xeb0a013fu);                                             // cmp x9, x10
            ins(0x1a9fd7ebu);                                             // cset w11, gt
            ins(0x5a9fa169u);                                             // csinv w9, w11, wzr, ge
            str64(9, S(d - 2));
        }
        else if (op == 89) copy_slot(S(d - 1), S(d));
        else if (op == 90) { ldr64(9, S(d - 1)); ldr64(10, S(d - 2)); str64(9, S(d)); str64(10, S(d - 1)); str64(9, S(d - 2)); }
        else if (op == 91) { ldr64(9, S(d - 1)); ldr64(10, S(d - 2)); ldr64(11, S(d - 3)); str64(9, S(d)); str64(10, S(d - 1)); str64(11, S(d - 2)); str64(9, S(d - 3)); }
        else if (op == 92) { copy_slot(S(d - 2), S(d)); copy_slot(S(d - 1), S(d + 1)); }
        else if (op == 95) { ldr64(9, S(d - 1)); ldr64(10, S(d - 2)); str64(9, S(d - 2)); str64(10, S(d - 1)); }
        else if (binop(op)) { ldr64(9, S(d - 2)); ldr64(10, S(d - 1)); emit_binop_regs(op); str64(9, S(d - 2)); }
        else if (op == 116 || (op >= 145 && op <= 147)) {
            ldr64(9, S(d - 1));
            ins(op == 116 ? 0x4b0903e9u : op == 145 ? 0x13001d29u : op == 146 ? 0x53003d29u : 0x13003d29u);
            str64(9, S(d - 1));
        }
        else if (funary(op)) {
            ldr64(9, S(d - 1));
            if (op == 118) { ins(0x52010129u); } // eor w9, w9, #0x80000000
            else { ins(0x1e220120u); ins(0x1e260009u); } // scvtf s0, w9; fmov w9, s0
            str64(9, S(d - 1));
        }
        else if (fbinop(op)) {
            ldr64(9, S(d - 2)); ldr64(10, S(d - 1));
            ins(0x1e270120u); // fmov s0, w9
            ins(0x1e270141u); // fmov s1, w10
            if (op == 149) {
                ins(0x1e212000u); // fcmp s0, s1
                movw(9, uint32_t(-1));
                ins(0x1a8903e9u); // csel w9, wzr, w9, eq
                movw(10, 1);
                ins(0x1a89c149u); // csel w9, w10, w9, gt
            } else if (op == 150) {
                ins(0x1e212000u); // fcmp s0, s1
                movw(9, 1);
                ins(0x1a8903e9u); // csel w9, wzr, w9, eq
                movw(10, uint32_t(-1));
                ins(0x1a894149u); // csel w9, w10, w9, mi
            } else {
                ins(op == 98 ? 0x1e212800u : op == 102 ? 0x1e213800u : op == 106 ? 0x1e210800u : 0x1e211800u);
                ins(0x1e260009u); // fmov w9, s0
            }
            str64(9, S(d - 2));
        }
    };
    auto emit_single = [&](const Ins& n, size_t idx, bool allow_fallthrough, bool allow_inline = true) -> bool {
        auto transfer = [&](int pc) {
            if (allow_fallthrough && elide_adjacent && idx + 1 < r.ins.size() && r.ins[idx + 1].pc == pc) return;
            b_lab(pc);
        };
        if (n.kind == K_EXIT) { b_stub(n.pc); return true; }
        if (n.op == OP_IC + IC_STATIC_ABS) {
            const auto slot = S(unsigned(n.depth) - 1);
            ldr64(9, slot); ins(0xd360fd2au); ins(0x7100015fu); bcond_stub(1, n.pc);
            movw(10, n.cost); movw(11, uint32_t(n.value));
            ins(0x7100013fu); ins(0x1a8a416au);
            ins(0x5a895529u);
            ins(0x4b1402abu); ins(0x6b0b015fu); bcond_stub(8, n.pc);
            ins(0x0b0a0294u); str64(9, slot); setlast(n.pc);
            transfer(n.next); return true;
        }
        if ((n.op == OP_IC + IC_READLEAF || n.op == OP_IC + IC_READLEAF_ARGS || n.op == OP_IC + IC_STATIC_READLEAF ||
             n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) &&
            n.fast_subkind == FAST_DYN_COST && h.rt != nullptr) {
            const unsigned d = unsigned(n.depth);
            const bool is_void_ic = (n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) && n.value == 0;
            const unsigned dst_slot = (n.op == OP_IC + IC_STATIC_READLEAF || ((n.op == OP_IC + IC_WRITELEAF || n.op == OP_IC + IC_METHOD_JIT) && (n.fast_a & 1) == 0))
                ? S(d - n.argc) : S(d - 1 - n.argc);
            const Helper helper = n.op == OP_IC + IC_READLEAF ? h.icreadleaf
                : n.op == OP_IC + IC_READLEAF_ARGS ? h.icreadleaf_args
                : n.op == OP_IC + IC_STATIC_READLEAF ? h.static_readleaf
                : n.op == OP_IC + IC_METHOD_JIT ? h.method_jit : h.icwriteleaf;
            if (!helper) return false;
            // V8.2: Direct AArch64-to-AArch64 call into helper-free compiled ReadLeafJit (zero C++ trampoline).
            const bool is_rl_ic = (n.op == OP_IC + IC_READLEAF || n.op == OP_IC + IC_READLEAF_ARGS || n.op == OP_IC + IC_STATIC_READLEAF);
            if (is_rl_ic && n.ptr != nullptr && inline_fast && allow_inline &&
                n.fast_a > 0 && n.fast_a <= 16 && n.fast_b >= 0 && n.fast_b <= 16) {
                const bool is_static_rl = (n.op == OP_IC + IC_STATIC_READLEAF);
                const unsigned need = is_static_rl ? n.argc : (n.argc + 1u);
                const unsigned leaf_locals = unsigned(n.fast_a);
                const unsigned leaf_stack = unsigned(n.fast_b);
                if (need <= leaf_locals && d >= need) {
                    auto patch_b19 = [&](size_t at, uint32_t base) {
                        const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                        o.patch32(at, base | ((uint32_t(rel) & 0x7ffffu) << 5));
                    };
                    auto patch_tb14 = [&](size_t at, uint32_t base) {
                        const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                        o.patch32(at, base | ((uint32_t(rel) & 0x3fffu) << 5));
                    };
                    ins(0x4b1402abu);                                       // sub w11, w21, w20
                    ins(0x71000d7fu);                                       // cmp w11, #3
                    bcond_stub(3, n.pc);                                    // b.lo stub
                    ins(0x51000961u);                                       // sub w1, w11, #2 (preserved across guard)
                    if (!is_static_rl) emit_ic_guard_stub(S(d - need), n.aux, n.pc);
                    movx64(26, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                    ldr_x(16, 26, 0);                                       // x16 = desc->fn
                    const size_t j_nofn = o.v.size(); ins(0xb4000010u);     // cbz x16, slow_no_sp
                    ldr_w(10, 26, 8);                                       // w10 = desc->id
                    const size_t j_noid = o.v.size(); ins(0x3400000au);     // cbz w10, slow_no_sp
                    const uint32_t frame_bytes = uint32_t(((8u + 8u * (leaf_locals + leaf_stack + 1u)) + 15u) & ~15u);
                    ins(0xd10003ffu | (frame_bytes << 10));                 // sub sp, sp, #frame_bytes
                    ins(0xd3607d4au);                                       // lsl x10, x10, #32
                    str_x(10, 31, 0);                                       // str x10, [sp, #0]
                    std::vector<size_t> j_slow_sp;
                    for (unsigned k = 0; k < need; ++k) {
                        ldr64(10, S(d - need + k));
                        j_slow_sp.push_back(o.v.size()); ins(0xb7f8000au);  // tbnz x10, #63, slow_sp
                        str_x(10, 31, 8u + 8u * k);
                    }
                    for (unsigned k = need; k < leaf_locals; ++k) str_x(31, 31, 8u + 8u * k);
                    ins(0x910003e0u);                                       // mov x0, sp
                    movw(12, 511);
                    ins(0x6b0c003fu);                                       // cmp w1, w12
                    ins(0x1a8c3021u);                                       // csel w1, w1, w12, lo
                    ins(0xd63f0200u);                                       // blr x16
                    ins(0xd360fc0au);                                       // lsr x10, x0, #32 (done)
                    ins(0x3100055fu);                                       // cmn w10, #1 (stale?)
                    const size_t j_stale = o.v.size(); ins(0x54000000u);    // b.eq slow_sp
                    ldr_w(12, 26, 20); ins(0x6b0c001fu); const size_t j_r0 = o.v.size(); ins(0x54000000u);
                    ldr_w(12, 26, 24); ins(0x6b0c001fu); const size_t j_r1 = o.v.size(); ins(0x54000000u);
                    ldr_w(12, 26, 28); ins(0x6b0c001fu); const size_t j_r2 = o.v.size(); ins(0x54000000u);
                    ldr_x(13, 26, 32); const size_t j_nofl = o.v.size(); ins(0xb400000du);
                    ldr_w(12, 26, 12); ins(0x6b0c001fu); const size_t j_oob = o.v.size(); ins(0x54000002u);
                    ins(0x386049acu);                                       // ldrb w12, [x13, w0, uxtw]
                    const size_t j_notret = o.v.size(); ins(0x3400000cu);   // cbz w12, slow_sp
                    patch_b19(j_r0, 0x54000000u); patch_b19(j_r1, 0x54000000u); patch_b19(j_r2, 0x54000000u);
                    ldr_x(11, 31, 8u + 8u * leaf_locals);                   // st[0]
                    const size_t j_negret = o.v.size(); ins(0xb7f8000bu);   // tbnz x11, #63, slow_sp
                    ins(0x910003ffu | (frame_bytes << 10));                 // add sp, sp, #frame_bytes
                    str64(11, dst_slot);
                    ins(0x1100094au);                                       // add w10, w10, #2
                    ins(0x0b0a0294u);                                       // add w20, w20, w10
                    setlast(n.pc);
                    b_lab(n.next);
                    for (size_t jp : j_slow_sp) patch_tb14(jp, 0xb7f8000au);
                    patch_b19(j_stale, 0x54000000u); patch_b19(j_nofl, 0xb400000du);
                    patch_b19(j_oob, 0x54000002u); patch_b19(j_notret, 0x3400000cu);
                    patch_tb14(j_negret, 0xb7f8000bu);
                    ins(0x910003ffu | (frame_bytes << 10));                 // add sp, sp, #frame_bytes
                    patch_b19(j_nofn, 0xb4000010u); patch_b19(j_noid, 0x3400000au);
                }
            }
            ins(0x4b1402abu);                                               // sub w11, w21, w20
            ins(0x7100017fu | (uint32_t(n.cost) << 10));                    // cmp w11, #n.cost
            bcond_stub(3, n.pc);                                            // b.lo stub
            str_w(11, 25, 64);                                              // str w11, [x25, #64] (ic_budget)
            if (n.op == OP_IC + IC_METHOD_JIT) {
                movw(9, uint32_t(n.pc)); str(9, 0);                         // record caller invoke_pc in slots[0]
            }
            if (n.op == OP_IC + IC_READLEAF) {
                ldr_ref(0, S(d - 1 - n.argc)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
            } else if (n.op == OP_IC + IC_READLEAF_ARGS) {
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
            } else if (n.op == OP_IC + IC_STATIC_READLEAF) {
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.index)); movw(2, 0);
            } else {
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8) | (uint32_t(n.fast_a) << 24));
                movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
            }
            helper_call(helper);
            ins(0xd360fc01u);                                               // lsr x1, x0, #32
            ins(0x3100043fu);                                               // cmn w1, #1
            bcond_stub(0, n.pc);                                            // b.eq stub (done untouched)
            if (!is_void_ic) str64(0, dst_slot);
            if (n.op == OP_IC + IC_METHOD_JIT) {
                ldr_x(23, 25, 0);                                           // reload x23 = heap_data
                ldr_x(24, 25, 8);                                           // reload x24 = heap_size
            }
            ldr_w(10, 25, 68);                                              // ldr w10, [x25, #68] (last_ic_ops)
            ins(0x0b0a0294u);                                               // add w20, w20, w10
            setlast(n.pc);
            transfer(n.next); return true;
        }
        if (n.cost == 1) {
            ins(0x6b15029fu); bcond_stub(2, n.pc);
            ins(0x11000694u);
        } else {
            ins(0x11000000u | (uint32_t(n.cost) << 10) | (20u << 5) | 9u);
            ins(0x6b15013fu); bcond_stub(8, n.pc);
            ins(0x2a0903f4u);
        }
        const unsigned d = unsigned(n.depth); const int op = n.op;
        auto bail_check = [&]() {
            ins(0xd360fc01u);
            ins(0x3100043fu);
            bcond_bail(0, get_bail(n.pc, n.cost));
        };
        if (batch_inner_op(n)) { emit_pure_body(n); }
        else if (op == 108 || op == 112) {
            ldr64(9, S(d - 2)); ldr64(10, S(d - 1));
            ins(0x7100015fu); bcond_bail(0, get_bail(n.pc, 1));
            ins(0x1aca0d2bu);
            if (op == 112) ins(0x1b0aa569u);
            str64(op == 108 ? 11 : 9, S(d - 2));
        }
        else if (op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53) {
            if (inline_fast && (allow_inline || !h.aload)) {
                const int bid = get_bail(n.pc, 1);
                ldr_ref(9, S(d - 2)); emit_load_obj(bid);
                ldr64(10, S(d - 1));
                emit_inline_xaload_from_obj(op, S(d - 2), bid);
            } else {
                ldr_ref(0, S(d - 2)); ldr64(1, S(d - 1)); movw(2, uint32_t(op)); helper_call(h.aload); bail_check(); str64(0, S(d - 2));
            }
        }
        else if (op == 139) {
            // AArch64 fcvtzs implements exact Java f2i semantics (NaN->0, saturation to INT32_MIN/MAX, trunc toward 0).
            ldr64(9, S(d - 1));
            ins(0x1e270120u); // fmov s0, w9
            ins(0x1e380009u); // fcvtzs w9, s0
            str64(9, S(d - 1));
        }
        else if (op == 79 || op == 81 || op == 84 || op == 85 || op == 86) {
            if (inline_fast && h.rt->resver_clock && h.rt->resver_array_content) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
                ldr_ref(9, S(d - 3)); emit_load_obj(bid);
                ldrb(10, 9, ly.off_is_array);
                ins(0x7100015fu); bcond_bail(0, bid);
                ldr64(10, S(d - 2));
                ins(0x7100015fu); bcond_bail(11, bid);
                ldr_w(11, 9, ly.off_arr_length);
                ins(0x6b0b015fu); bcond_bail(2, bid);
                ldr_x(11, 9, ly.off_arr_fast_data);
                ins(0xf100017fu); bcond_bail(0, bid);
                ldrb(13, 9, ly.off_arr_kind);
                ldr64(12, S(d - 1));
                if (op == 79 || op == 81) {
                    ins(0x710001bfu | (uint32_t(op == 79 ? 'I' : 'F') << 10)); bcond_bail(1, bid);
                    ins(0xb82a596cu);
                } else if (op == 85 || op == 86) {
                    ins(0x710001bfu | (uint32_t(op == 85 ? 'C' : 'S') << 10)); bcond_bail(1, bid);
                    ins(0x782a596cu);
                } else {
                    ins(0x710001bfu | (uint32_t('B') << 10));
                    ins(0x54000080u);
                    ins(0x710001bfu | (uint32_t('Z') << 10));
                    bcond_bail(1, bid);
                    ins(0x1200018cu);
                    ins(0x382a496cu);
                }
                ldr_x(14, 25, 16);
                ldr_x(10, 14, 0); ins(0x9100054au);
                str_x(10, 14, 0); str_x(10, 9, ly.off_arr_content_ver);
                ldr_x(14, 25, 24);
                ldr_x(10, 14, 0); ins(0x9100054au); str_x(10, 14, 0);
            } else {
                const Helper store = op == 79 ? h.iastore : op == 81 ? h.fastore : op == 84 ? h.bastore : op == 85 ? h.castore : h.sastore;
                if (!store) return false;
                ldr_ref(0, S(d - 3)); ldr64(1, S(d - 2)); ldr64(2, S(d - 1)); helper_call(store); bail_check();
            }
        }
        else if (op == 83) {
            if (!h.aastore) return false;
            if (inline_fast && h.layout->off_array_elem_cls > 0 && h.layout->off_arr_ref_ver &&
                h.layout->off_arr_last_ref_write && h.rt->resver_clock && h.rt->resver_array_content) {
                const auto& ly = *h.layout;
                auto patch_cb = [&](size_t at, uint32_t base) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, base | ((uint32_t(rel) & 0x7ffffu) << 5));
                };
                auto patch_bc = [&](size_t at, uint32_t cc) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, 0x54000000u | ((uint32_t(rel) & 0x7ffffu) << 5) | cc);
                };
                auto patch_b = [&](size_t at) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, 0x14000000u | (uint32_t(rel) & 0x3ffffffu));
                };
                ldr_ref(9, S(d - 3));                                            // w9 = arr_ref
                ins(0x7100013fu); const size_t j_a0 = o.v.size(); ins(0x5400000du); // cmp w9,#0; b.le slow
                ins(0xeb18013fu); const size_t j_aoob = o.v.size(); ins(0x54000002u); // cmp x9,x24; b.hs slow
                ins(0xf8697ae9u);                                                // ldr x9,[x23,x9,lsl #3]
                ldrb(10, 9, ly.off_is_array);
                const size_t j_na = o.v.size(); ins(0x3400000au);                // cbz w10, slow
                ldr_w(10, 19, S(d - 2));                                         // zero-extend Java index for size_t
                ins(0x7100015fu); const size_t j_in = o.v.size(); ins(0x5400000bu); // cmp w10,#0; b.lt slow
                ldr_w(11, 9, ly.off_arr_length);
                ins(0x6b0b015fu); const size_t j_io = o.v.size(); ins(0x54000002u); // cmp w10,w11; b.hs slow
                ldr_x(11, 9, ly.off_arr_fast_data);
                const size_t j_nd = o.v.size(); ins(0xb400000bu);                // cbz x11, slow
                ldrb(13, 9, ly.off_arr_kind);
                ins(0x710001bfu | (uint32_t('R') << 10));
                const size_t j_nk = o.v.size(); ins(0x54000001u);                // cmp w13,#'R'; b.ne slow
                ldr_ref(12, S(d - 1));                                           // w12 = val_ref
                const size_t j_vnull = o.v.size(); ins(0x3400000cu);             // cbz w12, do_store
                ins(0x7100019fu); const size_t j_vn = o.v.size(); ins(0x5400000bu); // cmp w12,#0; b.lt slow
                ins(0xeb18019fu); const size_t j_vo = o.v.size(); ins(0x54000002u); // cmp x12,x24; b.hs slow
                ldr_w(13, 9, ly.off_array_elem_cls);                             // w13 = arr->array_elem_cls
                ins(0x310009bfu); const size_t j_vobj = o.v.size(); ins(0x54000000u); // cmn w13,#2; b.eq do_store
                ins(0x710001bfu); const size_t j_vu = o.v.size(); ins(0x5400000bu); // cmp w13,#0; b.lt slow
                ins(0xf86c7aeeu);                                                // ldr x14,[x23,x12,lsl #3] (val Obj*)
                ldrb(15, 14, ly.off_is_array);
                const size_t j_va = o.v.size(); ins(0x3500000fu);                // cbnz w15, slow
                ldr_w(15, 14, ly.off_cls);
                ins(0x6b0d01ffu); const size_t j_vc = o.v.size(); ins(0x54000001u); // cmp w15,w13; b.ne slow
                patch_cb(j_vnull, 0x3400000cu); patch_bc(j_vobj, 0);
                ins(0xb82a596cu);                                                // str w12,[x11,w10,uxtw #2]
                str_x(10, 9, ly.off_arr_last_ref_write);
                ldr_x(10, 9, ly.off_arr_ref_ver); ins(0x9100054au);             // ++reference_version
                str_x(10, 9, ly.off_arr_ref_ver);
                ldr_x(14, 25, 16);
                ldr_x(10, 14, 0); ins(0x9100054au);
                str_x(10, 14, 0); str_x(10, 9, ly.off_arr_content_ver);
                ldr_x(14, 25, 24);
                ldr_x(10, 14, 0); ins(0x9100054au); str_x(10, 14, 0);
                const size_t j_done = o.v.size(); ins(0x14000000u);              // b done
                patch_bc(j_a0, 13); patch_bc(j_aoob, 2); patch_cb(j_na, 0x3400000au);
                patch_bc(j_in, 11); patch_bc(j_io, 2); patch_cb(j_nd, 0xb400000bu);
                patch_bc(j_nk, 1); patch_bc(j_vn, 11); patch_bc(j_vo, 2);
                patch_bc(j_vu, 11); patch_cb(j_va, 0x3500000fu); patch_bc(j_vc, 1);
                ldr_ref(0, S(d - 3)); ldr64(1, S(d - 2)); ldr_ref(2, S(d - 1)); helper_call(h.aastore); bail_check();
                patch_b(j_done);
            } else {
                ldr_ref(0, S(d - 3)); ldr64(1, S(d - 2)); ldr_ref(2, S(d - 1)); helper_call(h.aastore); bail_check();
            }
        }
        else if (op == 190) {
            if (inline_fast && (allow_inline || !h.alen)) {
                const int bid = get_bail(n.pc, 1);
                ldr_ref(9, S(d - 1)); emit_load_obj(bid);
                ldr_w(9, 9, h.layout->off_arr_length);
                str64(9, S(d - 1));
            } else {
                ldr_ref(0, S(d - 1)); movw(1, 0); movw(2, 0); helper_call(h.alen); bail_check(); str64(0, S(d - 1));
            }
        }
        else if (op == 178) {
            if (inline_fast && n.ptr && (allow_inline || !h.getstatic)) {
                const int bid = get_bail(n.pc, 1);
                movx64(11, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                ldr_x(12, 11, 8);
                ins(0xf100019fu); bcond_bail(1, bid);
                ldr_x(10, 11, 0);
                ins(0xd37efd4bu);
                ins(0xf100017fu); bcond_bail(1, bid);
                str64(10, S(d));
            } else {
                if (!h.getstatic) return false;
                movw(0, uint32_t(n.aux)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.getstatic); bail_check(); str64(0, S(d));
            }
        }
        else if (op == 179) {
            if (inline_fast && n.ptr) {
                const int bid = get_bail(n.pc, 1);
                ldr_w(10, 25, 60);                                               // ldr w10, [x25, #60] (counter_gate_active)
                ins(0x7100015fu); bcond_bail(1, bid);
                ldr64(12, S(d - 1));
                ins(0xd37efd8bu);
                ins(0xf100017fu); bcond_bail(1, bid);
                movx64(11, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                str_x(12, 11, 0); str_x(31, 11, 8);
            } else {
                if (!h.putstatic) return false;
                movw(0, uint32_t(d)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index)); helper_call(h.putstatic); bail_check();
            }
        }
        else if (op == 180) {
            if (inline_fast && (allow_inline || !h.getfield)) {
                const int bid = get_bail(n.pc, 1);
                ldr_ref(9, S(d - 1)); emit_load_obj(bid);
                emit_inline_getfield(uint32_t(n.index), S(d - 1), bid);
            } else {
                ldr_ref(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.getfield); bail_check(); str64(0, S(d - 1));
            }
        }
        else if (op == 181) {
            if (inline_fast && (allow_inline || !h.putfield)) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
                ldr_ref(9, S(d - 2)); emit_load_obj(bid);
                ldrb(10, 9, ly.off_indexed_key);
                ins(0x7100015fu); bcond_bail(1, bid);
                movw(10, uint32_t(n.index));
                ldr_w(11, 9, ly.off_fast_fields_len);
                ins(0x6b0b015fu); bcond_bail(2, bid);
                ldr64(12, S(d - 1));
                ins(0xd37efd8bu);
                ins(0xf100017fu); bcond_bail(1, bid);
                ldr_x(11, 9, ly.off_fast_fields);
                unsigned fb = 11, fo = 0; field_addr(11, uint32_t(n.index), fb, fo);
                str_x(12, fb, fo); str_x(31, fb, fo + 8u);
            } else {
                if (!h.putfield) return false;
                movw(0, uint32_t(d)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.putfield); bail_check();
            }
        }
        else if (op == OP_GETFIELD_LONG) {
            if (!inline_fast) return false;
            const auto& ly = *h.layout; const int bid = get_bail(n.pc, 1);
            const uint32_t slot = uint32_t(n.index);
            ldr_ref(9, S(d - 1)); emit_load_obj(bid);
            movw(10, slot);
            ldr_w(11, 9, ly.off_fast_fields_len);
            ins(0x6b0b015fu); bcond_bail(2, bid);
            ldr_x(11, 9, ly.off_fast_fields);
            unsigned fb = 11, fo = 0; field_addr(11, slot, fb, fo);
            ldr_x(12, fb, fo);                                              // word0|word1 (bit63 = is_long)
            ins(0xf100019fu); bcond_bail(10, bid);                          // cmp x12, #0; b.ge bail (not long)
            ldr_x(10, fb, fo + 8u);                                         // Value::l
            str64(10, S(d - 1));
        }
        else if (op == OP_GETSTATIC_LONG) {
            if (!inline_fast || !n.ptr) return false;
            const int bid = get_bail(n.pc, 1);
            movx64(11, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
            ldr_x(12, 11, 0);                                               // word0|word1 (bit63 = is_long)
            ins(0xf100019fu); bcond_bail(10, bid);                          // cmp x12, #0; b.ge bail
            ldr_x(10, 11, 8);                                               // Value::l
            str64(10, S(d));
        }
        else if (op == OP_INT_SCRATCH) {
            if (!h.int_scratch) return false;
            ldr64(0, S(d - 1)); movw(1, uint32_t(n.index)); ldr_ref(2, L(unsigned(n.aux)));
            helper_call(h.int_scratch); bail_check();
            str64(0, L(unsigned(n.aux)));
            setlast(n.value);
            transfer(n.next); return true;
        }
        else if (op == 187) {
            if (!h.newobj) return false;
            movw(0, uint32_t(n.index)); movw(1, 0); movw(2, 0);
            helper_call(h.newobj); bail_check();
            str64(0, S(d));
            if (has_rt) {
                ldr_x(23, 25, 0);                                                // reload x23 = heap_data
                ldr_x(24, 25, 8);                                                // reload x24 = heap_size
            }
        }
        else if (op == 189) {
            if (!h.anewarray) return false;
            ldr64(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0);
            helper_call(h.anewarray); bail_check();
            str64(0, S(d - 1));
            if (has_rt) {
                ldr_x(23, 25, 0);                                                // reload x23 = heap_data
                ldr_x(24, 25, 8);                                                // reload x24 = heap_size
            }
        }
        else if (op == 192) {
            if (inline_fast && h.layout->off_cast_stride > 0) {
                const auto& ly = *h.layout;
                auto patch_cb = [&](size_t at, uint32_t base) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, base | ((uint32_t(rel) & 0x7ffffu) << 5));
                };
                auto patch_bc = [&](size_t at, uint32_t cc) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, 0x54000000u | ((uint32_t(rel) & 0x7ffffu) << 5) | cc);
                };
                ldr_ref(9, S(d - 1));
                const size_t j_null = o.v.size(); ins(0x34000009u); // cbz w9, done
                ins(0x7100013fu); const size_t j_neg = o.v.size(); ins(0x5400000bu); // b.lt slow
                ins(0xeb18013fu); const size_t j_oob = o.v.size(); ins(0x54000002u); // b.hs slow
                ins(0xf8697ae9u);                                                     // ldr x9,[x23,x9,lsl #3]
                ldrb(10, 9, ly.off_is_array);
                const size_t j_arr = o.v.size(); ins(0x3500000au); // cbnz w10, slow
                ldr_w(10, 9, ly.off_cls);
                ins(0x7100015fu); const size_t j_badc = o.v.size(); ins(0x5400000bu); // b.lt slow
                ldr_x(11, 25, 48);                                                    // ldr x11,[x25,#48] (cast_sites_base)
                const size_t j_nob = o.v.size(); ins(0xb400000bu); // cbz x11, slow
                movw(12, uint32_t(n.index) * uint32_t(ly.off_cast_stride));
                ins(0x8b0c016bu);                                  // add x11,x11,x12
                ldr_w(12, 11, ly.off_cast_ok_cls);
                ins(0x6b0c015fu); const size_t j_hit = o.v.size(); ins(0x54000000u); // b.eq done
                patch_bc(j_neg, 11); patch_bc(j_oob, 2); patch_cb(j_arr, 0x3500000au);
                patch_bc(j_badc, 11); patch_cb(j_nob, 0xb400000bu);
                ldr_ref(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.cast); bail_check();
                patch_cb(j_null, 0x34000009u); patch_bc(j_hit, 0);
            } else {
                ldr_ref(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.cast); bail_check();
            }
        }
        else if (op == 193) {
            if (inline_fast && h.layout->off_cast_stride > 0) {
                const auto& ly = *h.layout;
                auto patch_cb = [&](size_t at, uint32_t base) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, base | ((uint32_t(rel) & 0x7ffffu) << 5));
                };
                auto patch_bc = [&](size_t at, uint32_t cc) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, 0x54000000u | ((uint32_t(rel) & 0x7ffffu) << 5) | cc);
                };
                auto patch_b = [&](size_t at) {
                    const int64_t rel = (int64_t(o.v.size()) - int64_t(at)) / 4;
                    o.patch32(at, 0x14000000u | (uint32_t(rel) & 0x3ffffffu));
                };
                ldr_ref(9, S(d - 1));
                const size_t j_null = o.v.size(); ins(0x34000009u);
                ins(0x7100013fu); const size_t j_neg = o.v.size(); ins(0x5400000bu);
                ins(0xeb18013fu); const size_t j_oob = o.v.size(); ins(0x54000002u);
                ins(0xf8697ae9u);
                ldrb(10, 9, ly.off_is_array);
                const size_t j_arr = o.v.size(); ins(0x3500000au);
                ldr_w(10, 9, ly.off_cls);
                ins(0x7100015fu); const size_t j_badc = o.v.size(); ins(0x5400000bu);
                ldr_x(11, 25, 48);                                                    // ldr x11,[x25,#48] (cast_sites_base)
                const size_t j_nob = o.v.size(); ins(0xb400000bu);
                movw(12, uint32_t(n.index) * uint32_t(ly.off_cast_stride));
                ins(0x8b0c016bu);
                ldr_w(12, 11, ly.off_cast_ok_cls);
                ins(0x6b0c015fu); const size_t j_ok = o.v.size(); ins(0x54000000u);
                ldr_w(12, 11, ly.off_cast_no_cls);
                ins(0x6b0c015fu); const size_t j_no = o.v.size(); ins(0x54000000u);
                patch_bc(j_neg, 11); patch_bc(j_oob, 2); patch_cb(j_arr, 0x3500000au);
                patch_bc(j_badc, 11); patch_cb(j_nob, 0xb400000bu);
                ldr_ref(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.inst); bail_check();
                str64(0, S(d - 1));
                const size_t j_end1 = o.v.size(); ins(0x14000000u);
                patch_bc(j_ok, 0); movw(9, 1); str64(9, S(d - 1));
                const size_t j_end2 = o.v.size(); ins(0x14000000u);
                patch_cb(j_null, 0x34000009u); patch_bc(j_no, 0); str64(31, S(d - 1));
                patch_b(j_end1); patch_b(j_end2);
            } else {
                ldr_ref(0, S(d - 1)); movw(1, uint32_t(n.index)); movw(2, 0); helper_call(h.inst); bail_check(); str64(0, S(d - 1));
            }
        }
        else if (op == OP_IC + IC_STATIC_REFTEST) {
            const uint32_t on_null = uint32_t(n.value) & 1u, on_nonnull = (uint32_t(n.value) >> 1) & 1u;
            ldr_ref(10, S(d - 1)); movw(11, on_nonnull); movw(12, on_null);
            ins(0x7100015fu); ins(0x1a8c1169u);
            str64(9, S(d - 1));
        }
        else if (op == OP_IC + IC_STATIC_MINMAX) {
            ldr64(9, S(d - 2)); ldr64(10, S(d - 1));
            ins(0x6b0a013fu);
            ins(n.value ? 0x1a8ac129u : 0x1a8ab129u);
            str64(9, S(d - 2));
        }
        else if (op == OP_IC + IC_STATIC_LEAF || op == OP_IC + IC_STATIC_READLEAF) {
            const auto helper = op == OP_IC + IC_STATIC_LEAF ? h.static_leaf : h.static_readleaf;
            if (!helper) return false;
            movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.index)); movw(2, 0);
            helper_call(helper); bail_check();
            str64(0, S(d - n.argc));
        }
        else if (op == OP_IC + IC_STATIC_GFX) {
            if (!h.static_gfx) return false;
            movw(9, uint32_t(n.pc)); str(9, 0);
            movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.index)); movw(2, 0);
            helper_call(h.static_gfx); bail_check();
            if (n.value == 1) str64(0, S(d - n.argc));
        }
        else if (op == OP_IC + IC_EARLY_VOID_LEAF || op == OP_IC + IC_WRITELEAF) {
            const Helper helper = op == OP_IC + IC_EARLY_VOID_LEAF ? h.early_void_leaf : h.icwriteleaf;
            if (!helper) return false;
            movw(0, uint32_t(n.argc) | (uint32_t(d) << 8) | (uint32_t(n.fast_a) << 24));
            movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
            helper_call(helper); bail_check();
            if (op == OP_IC + IC_WRITELEAF && n.value == 1) {
                const unsigned dst_slot = n.fast_a ? S(d - 1 - n.argc) : S(d - n.argc);
                str64(0, dst_slot);
            }
        }
        else if (op == OP_IC + IC_STATIC_NATIVE) {
            if (!h.m3g_native) return false;
            movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.index)); movw(2, uint32_t(n.value));
            helper_call(h.m3g_native); bail_check();
            str64(0, S(d - n.argc));
        }
        else if (op > OP_IC) {
            const unsigned rd = d - 1 - n.argc;
            if (op == OP_IC + IC_INST_NATIVE) {
                if (!h.m3g_native) return false;
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8) | (1u << 24)); movw(1, uint32_t(n.aux));
                movw(2, (uint32_t(n.value) & 0xffu) | (uint32_t(n.index) << 8));
                helper_call(h.m3g_native); bail_check();
                str64(0, S(rd));
            } else if (op == OP_IC + IC_GFX) {
                if (n.value == 1 || n.value == 2 || n.value == 9 || graphics_query(unsigned(n.value))) { movw(9, uint32_t(n.pc)); str(9, 0); }
                ldr_ref(0, S(rd)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.value) | (uint32_t(n.argc) << 8) | (uint32_t(d) << 16));
                helper_call(h.icgfx); bail_check();
                if (graphics_query(unsigned(n.value))) str64(0, S(rd));
            } else if ((op == OP_IC + IC_VECTOR_READ || op == OP_IC + IC_VECTOR_WRAP) && inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const uint32_t cslot = uint32_t(n.value) & 0xffffu, kslot = (uint32_t(n.value) >> 16) & 0xffffu;
                ldr64(10, S(rd)); ins(0x7100015fu); bcond_bail(1, bid);
                emit_ic_guard(S(rd), n.aux, bid);                                         // x9 = self Obj* (or wrapper Obj*)
                if (op == OP_IC + IC_VECTOR_WRAP) {
                    const uint32_t fslot = uint32_t(n.index);
                    movw(10, fslot); ldr_w(11, 9, ly.off_fast_fields_len);
                    ins(0x6b0b015fu); bcond_bail(2, bid);
                    ldr_x(11, 9, ly.off_fast_fields);
                    unsigned fb = 11, fo = 0; field_addr(11, fslot, fb, fo);
                    ldr_x(12, fb, fo + 8u); ins(0xf100019fu); bcond_bail(1, bid);
                    ldr_x(9, fb, fo);
                    ins(0x7100013fu); bcond_bail(1, bid);                                 // vec.i != 0 -> bail
                    ins(0xd37efd2bu); ins(0xf100017fu); bcond_bail(1, bid);               // is_long || ref<0 -> bail
                    ins(0xd360fd29u);                                                     // w9 = vec_ref
                    emit_load_obj(bid);                                                   // x9 = vec Obj*
                    ldrb(10, 9, ly.off_is_array); ins(0x7100015fu); bcond_bail(1, bid);
                    ldr_w(10, 9, ly.off_cls); movw(11, uint32_t(n.fast_a));
                    ins(0x6b0b015fu); bcond_bail(1, bid);
                }
                ldr_x(10, 9, ly.off_fast_monitor);
                ins(0xf100015fu); bcond_bail(0, bid);                                     // !mon -> bail
                ldr_x(10, 10, ly.off_mon_owner);
                const size_t mon_free = o.v.size(); ins(0xb400000au);                     // cbz x10, mon_ok
                ldr_x(11, 25, 40);                                                        // ldr x11,[x25,#40] (current_ctx)
                ins(0xeb0b015fu); bcond_bail(1, bid);                                     // cmp x10,x11 ; b.ne bail
                { const int64_t rel = (int64_t(o.v.size()) - int64_t(mon_free)) / 4; o.patch32(mon_free, 0xb400000au | ((uint32_t(rel) & 0x7ffffu) << 5)); }
                movw(10, cslot); ldr_w(11, 9, ly.off_fast_fields_len);
                ins(0x6b0b015fu); bcond_bail(2, bid);
                ldr_x(14, 9, ly.off_fast_fields);                                         // x14 = fast_fields
                unsigned fb = 14, fo = 0; field_addr(14, cslot, fb, fo);
                ldr_x(11, fb, fo + 8u); ins(0xf100017fu); bcond_bail(1, bid);
                ldr_x(10, fb, fo);                                                        // x10 = count {i, word1}
                ins(0xd360fd4bu); ins(0x7100017fu); bcond_bail(1, bid);                   // lsr x11,x10,#32; cmp w11,#0; b.ne bail
                ins(0x7100015fu); bcond_bail(11, bid);                                    // cmp w10,#0 ; b.lt bail (count < 0)
                if (n.argc == 0) {
                    str64(10, S(rd));
                } else {
                    // w10 = count (>=0), x14 = self->fast_fields, x9 = self
                    ldr64(15, S(rd + 1));                                                 // x15 = idx {i, ref}
                    ins(0xd360fdebu); ins(0x7100017fu); bcond_bail(1, bid);               // idx.ref != 0 -> bail
                    ins(0x6b0a01ffu); bcond_bail(2, bid);                                 // cmp w15,w10 ; b.hs bail (unsigned catches <0 and >=count)
                    movw(11, kslot); ldr_w(12, 9, ly.off_fast_fields_len);
                    ins(0x6b0c017fu); bcond_bail(2, bid);
                    unsigned kb = 14, ko = 0; field_addr(14, kslot, kb, ko);
                    ldr_x(12, kb, ko + 8u); ins(0xf100019fu); bcond_bail(1, bid);
                    ldr_x(9, kb, ko);                                                     // x9 = data {i, word1}
                    ins(0x7100013fu); bcond_bail(1, bid);                                 // data.i != 0 -> bail
                    ins(0xd37efd2bu); ins(0xf100017fu); bcond_bail(1, bid);               // lsr x11,x9,#62 ; cmp x11,#0 ; b.ne bail
                    ins(0xd360fd29u);                                                     // lsr x9,x9,#32 -> w9 = data_ref
                    emit_load_obj(bid);                                                   // x9 = array Obj*
                    ldrb(11, 9, ly.off_is_object_array); ins(0x7100017fu); bcond_bail(0, bid);
                    ldrb(11, 9, ly.off_arr_kind); ins(0x7100017fu | (uint32_t('R') << 10)); bcond_bail(1, bid);
                    ldr_w(11, 9, ly.off_arr_length);
                    ins(0x6b0b015fu); bcond_bail(8, bid);                                 // cmp w10,w11 ; b.hi bail (count > size)
                    ldr_x(11, 9, ly.off_arr_fast_data);
                    ins(0xf100017fu); bcond_bail(0, bid);
                    ins(0xb86f596cu);                                                     // ldr w12,[x11, w15, uxtw #2] (elem_ref)
                    const size_t elem_null = o.v.size(); ins(0x3400000cu);                // cbz w12, store
                    ins(0x7100019fu); bcond_bail(11, bid);                                // elem_ref < 0 -> bail
                    ins(0xeb18019fu); bcond_bail(2, bid);                                 // cmp x12,x24 ; b.hs bail
                    ins(0xf86c7aedu);                                                     // ldr x13,[x23, x12, lsl #3] (eo)
                    ldrb(11, 13, ly.off_is_array);
                    const size_t elem_ok = o.v.size(); ins(0x3500000bu);                  // cbnz w11, pack
                    ldr_w(11, 13, ly.off_cls);
                    ins(0x7100017fu); bcond_bail(11, bid);                                // cls < 0 -> bail
                    { const int64_t rel = (int64_t(o.v.size()) - int64_t(elem_ok)) / 4; o.patch32(elem_ok, 0x3500000bu | ((uint32_t(rel) & 0x7ffffu) << 5)); }
                    ins(0xd3607d8cu);                                                     // lsl x12,x12,#32
                    { const int64_t rel = (int64_t(o.v.size()) - int64_t(elem_null)) / 4; o.patch32(elem_null, 0x3400000cu | ((uint32_t(rel) & 0x7ffffu) << 5)); }
                    str64(12, S(rd));
                }
            } else if (op == OP_IC + IC_READLEAF && n.fast_subkind == FAST_REF_TEST && inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const uint32_t slot = uint32_t(n.fast_a);
                const uint32_t on_null = uint32_t(n.fast_b) & 1u, on_nonnull = (uint32_t(n.fast_b) >> 1) & 1u;
                emit_ic_guard(S(rd), n.aux, bid);
                movw(10, slot); ldr_w(11, 9, ly.off_fast_fields_len);
                ins(0x6b0b015fu); bcond_bail(2, bid);
                ldr_x(11, 9, ly.off_fast_fields);
                unsigned fb = 11, fo = 0; field_addr(11, slot, fb, fo);
                ldr_x(12, fb, fo + 8u); ins(0xf100019fu); bcond_bail(1, bid);
                ldr_x(10, fb, fo);
                ins(0x7100015fu); bcond_bail(1, bid);                                     // v.i != 0 -> bail
                ins(0xd37efd4bu); ins(0xf100017fu); bcond_bail(1, bid);                   // is_long || ref<0 -> bail
                ins(0xd360fd4au);                                                         // lsr x10,x10,#32 (ref)
                movw(11, on_nonnull); movw(12, on_null);
                ins(0x7100015fu);                                                         // cmp w10,#0
                ins(0x1a8c1169u);                                                         // csel w9,w11,w12,ne
                str64(9, S(rd));
            } else if (op == OP_IC + IC_READLEAF_ARGS && n.fast_subkind == FAST_SWITCH_FIELD && inline_fast && n.ptr) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                emit_ic_guard(S(rd), n.aux, bid);
                ldr64(10, S(rd + 1));
                ins(0xd360fd4bu); ins(0x7100017fu); bcond_bail(1, bid);                   // idx.ref != 0 -> bail
                if (n.fast_a != 0) { movw(11, uint32_t(n.fast_a)); ins(0x4b0b014au); }    // sub w10,w10,w11
                movw(11, uint32_t(n.fast_b)); ins(0x6b0b015fu); bcond_bail(2, bid);       // cmp w10,span ; b.hs bail
                movx64(11, uint64_t(reinterpret_cast<uintptr_t>(n.ptr)));
                ins(0x78ea596au);                                                         // ldrsh w10,[x11, w10, uxtw #1]
                ins(0x7100015fu); bcond_bail(11, bid);                                    // slot < 0 -> bail
                ldr_w(11, 9, ly.off_fast_fields_len);
                ins(0x6b0b015fu); bcond_bail(2, bid);
                ldr_x(11, 9, ly.off_fast_fields);
                ins(0x8b0a116bu);                                                         // add x11,x11,x10,lsl #4
                ldr_x(12, 11, 8); ins(0xf100019fu); bcond_bail(1, bid);
                ldr_x(10, 11, 0);
                ins(0xd360fd4bu); ins(0x7100017fu); bcond_bail(1, bid);                   // word1 != 0 -> bail
                str64(10, S(rd));
            } else if (op == OP_IC + IC_EARLY_VOID && inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                const unsigned pidx = uint32_t(n.index) & 0xffu;
                const unsigned cmpk = (uint32_t(n.index) >> 8) & 0xfu;
                const bool is_fld = ((uint32_t(n.index) >> 12) & 1u) != 0;
                emit_ic_guard(S(rd), n.aux, bid);
                if (is_fld) {
                    const uint32_t fslot = uint32_t(n.value);
                    movw(10, fslot); ldr_w(11, 9, ly.off_fast_fields_len);
                    ins(0x6b0b015fu); bcond_bail(2, bid);
                    ldr_x(11, 9, ly.off_fast_fields);
                    unsigned fb = 11, fo = 0; field_addr(11, fslot, fb, fo);
                    ldr_x(12, fb, fo + 8u); ins(0xf100019fu); bcond_bail(1, bid);
                    ldr_w(10, fb, fo);                                                    // w10 = field.i
                } else {
                    movw(10, uint32_t(n.value));
                }
                ldr64(9, S(rd + pidx));                                                   // w9 = param.i
                ins(0x6b0a013fu);                                                         // cmp w9,w10
                // Inverse AArch64 condition codes of (0=eq,1=ne,2=lt,3=ge,4=gt,5=le):
                static constexpr unsigned inv_cc[6] = {1, 0, 10, 11, 13, 12};
                bcond_bail(inv_cc[cmpk < 6 ? cmpk : 0], bid);
            } else if (op == OP_IC + IC_READLEAF_ARGS || op == OP_IC + IC_VECTOR_READ) {
                const auto helper = op == OP_IC + IC_VECTOR_READ ? h.icvector_read : h.icreadleaf_args;
                if (!helper) return false;
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
                helper_call(helper); bail_check(); str64(0, S(rd));
            } else if (op == OP_IC + IC_READLEAF) {
                if (!h.icreadleaf) return false;
                ldr_ref(0, S(rd)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
                helper_call(h.icreadleaf); bail_check(); str64(0, S(rd));
            } else if (inline_fast) {
                const auto& ly = *h.layout; const int bid = get_bail(n.pc, n.cost);
                emit_ic_guard(S(rd), n.aux, bid);
                if (op == OP_IC + IC_GET) {
                    emit_inline_getfield(uint32_t(n.index), S(rd), bid);
                } else if (op == OP_IC + IC_CONST) {
                    movw(9, uint32_t(n.value)); str64(9, S(rd));
                } else if (op == OP_IC + IC_SETTER) {
                    const uint32_t slot1 = uint32_t(n.index) & 0xffffu;
                    const uint32_t slot2 = (uint32_t(n.index) >> 16) & 0xffffu;
                    ldrb(10, 9, ly.off_indexed_key);
                    ins(0x7100015fu); bcond_bail(1, bid);
                    ldr_w(14, 9, ly.off_fast_fields_len);
                    movw(10, slot1); ins(0x6b0e015fu); bcond_bail(2, bid);
                    ldr64(12, S(rd + 1));
                    ins(0xd37efd8bu); ins(0xf100017fu); bcond_bail(1, bid);
                    if (n.argc == 2) {
                        movw(10, slot2); ins(0x6b0e015fu); bcond_bail(2, bid);
                        ldr64(15, S(rd + 2));
                        ins(0xd37efdebu); ins(0xf100017fu); bcond_bail(1, bid);
                    }
                    ldr_x(11, 9, ly.off_fast_fields);
                    unsigned fb1 = 11, fo1 = 0; field_addr(11, slot1, fb1, fo1);
                    str_x(12, fb1, fo1); str_x(31, fb1, fo1 + 8u);
                    if (n.argc == 2) {
                        unsigned fb2 = 11, fo2 = 0; field_addr(11, slot2, fb2, fo2);
                        str_x(15, fb2, fo2); str_x(31, fb2, fo2 + 8u);
                    }
                }
            } else if (op == OP_IC + IC_SETTER) {
                if (!h.icsetter) return false;
                movw(0, uint32_t(n.argc) | (uint32_t(d) << 8)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
                helper_call(h.icsetter); bail_check();
            } else if (op == OP_IC + IC_EARLY_VOID || op == OP_IC + IC_VECTOR_WRAP) {
                return false;
            } else {
                ldr_ref(0, S(rd)); movw(1, uint32_t(n.aux)); movw(2, uint32_t(n.index));
                helper_call(op == OP_IC + IC_GET ? h.icget : h.icchk); bail_check();
                if (op == OP_IC + IC_GET) str64(0, S(rd));
                else if (op == OP_IC + IC_CONST) { movw(9, uint32_t(n.value)); str64(9, S(rd)); }
            }
        }
        else if (cond1(op)) {
            if (op >= 198) ldr_ref(9, S(d - 1)); else ldr64(9, S(d - 1));
            setlast(n.pc); ins(0x7100013fu);
            unsigned cc = op == 153 || op == 198 ? 0 : op == 154 || op == 199 ? 1 : op == 155 ? 11 : op == 156 ? 10 : op == 157 ? 12 : 13;
            bcond_lab(cc, n.target); transfer(n.next); return true;
        }
        else if (cond2(op)) {
            if (op >= 165) { ldr_ref(9, S(d - 2)); ldr_ref(10, S(d - 1)); }
            else { ldr64(9, S(d - 2)); ldr64(10, S(d - 1)); }
            setlast(n.pc); ins(0x6b0a013fu);
            const int k = op >= 165 ? op - 165 : op - 159; const unsigned cc[] = {0, 1, 11, 10, 12, 13};
            bcond_lab(cc[k], n.target); transfer(n.next); return true;
        }
        else if (op == 167 || op == 200) { setlast(n.pc); transfer(n.target); return true; }
        else if (op == 170 || op == 171) {
            ldr64(9, S(d - 1)); setlast(n.pc);
            for (const auto& c : n.sw) { movw(10, uint32_t(c.first)); ins(0x6b0a013fu); bcond_lab(0, c.second); }
            transfer(n.target); return true;
        }
        setlast(n.pc); transfer(n.next);
        return true;
    };

    auto is_xaload = [](int op) { return op == 46 || op == 48 || op == 50 || op == 51 || op == 52 || op == 53; };
    auto is_cont_op = [&](size_t base, size_t off) -> bool {
        return base + off < r.ins.size() &&
               r.ins[base + off - 1].next == r.ins[base + off].pc &&
               in_deg[size_t(r.ins[base + off].pc)] == 1 &&
               r.ins[base + off].kind == K_OP && r.ins[base + off].cost == 1;
    };
    struct MemFusion { uint8_t kind = 0; uint8_t len = 0; };
    auto match_mem_fusion = [&](size_t idx) -> MemFusion {
        if (!use_batch || !inline_fast || idx >= r.ins.size()) return {};
        const Ins& a = r.ins[idx];
        if (a.kind != K_OP || a.cost != 1) return {};
        if (aload_op(a.op)) {
            if (is_cont_op(idx, 1) && r.ins[idx + 1].op == 180) {
                // Kind 1: aload + getfield + (iload|iconst) + xaload [+ store]
                if (is_cont_op(idx, 2) && (iload_op(r.ins[idx + 2].op) || is_int_const(r.ins[idx + 2])) &&
                    is_cont_op(idx, 3) && is_xaload(r.ins[idx + 3].op)) {
                    const bool has_st = is_cont_op(idx, 4) && store_op(r.ins[idx + 4].op);
                    return {1, uint8_t(has_st ? 5 : 4)};
                }
                // Kind 10: aload + getfield + (iload|iconst) + if_icmpXX
                if (is_cont_op(idx, 2) && (iload_op(r.ins[idx + 2].op) || is_int_const(r.ins[idx + 2])) &&
                    is_cont_op(idx, 3) && r.ins[idx + 3].op >= 159 && r.ins[idx + 3].op <= 164) {
                    return {10, 4};
                }
                // Kind 9: aload + getfield + cond1
                if (is_cont_op(idx, 2) && cond1(r.ins[idx + 2].op)) {
                    return {9, 3};
                }
                // Kind 5: aload + getfield [+ store]
                const bool has_st = is_cont_op(idx, 2) && store_op(r.ins[idx + 2].op);
                return {5, uint8_t(has_st ? 3 : 2)};
            }
            // Kind 2: aload + (iload|iconst) + xaload [+ store]
            if (is_cont_op(idx, 1) && (iload_op(r.ins[idx + 1].op) || is_int_const(r.ins[idx + 1])) &&
                is_cont_op(idx, 2) && is_xaload(r.ins[idx + 2].op)) {
                const bool has_st = is_cont_op(idx, 3) && store_op(r.ins[idx + 3].op);
                return {2, uint8_t(has_st ? 4 : 3)};
            }
            // Kind 4: aload + (load|iconst|aconst_null) + putfield
            if (is_cont_op(idx, 1) && (load_op(r.ins[idx + 1].op) || iconst_op(r.ins[idx + 1].op) || r.ins[idx + 1].op == 1) &&
                is_cont_op(idx, 2) && r.ins[idx + 2].op == 181) {
                return {4, 3};
            }
            // Kind 7: aload + arraylength [+ store]
            if (is_cont_op(idx, 1) && r.ins[idx + 1].op == 190) {
                const bool has_st = is_cont_op(idx, 2) && store_op(r.ins[idx + 2].op);
                return {7, uint8_t(has_st ? 3 : 2)};
            }
        }
        // Kind 3: getstatic(ptr) + (iload|iconst) + xaload [+ store]
        if (a.op == 178 && a.ptr != nullptr &&
            is_cont_op(idx, 1) && (iload_op(r.ins[idx + 1].op) || is_int_const(r.ins[idx + 1])) &&
            is_cont_op(idx, 2) && is_xaload(r.ins[idx + 2].op)) {
            const bool has_st = is_cont_op(idx, 3) && store_op(r.ins[idx + 3].op);
            return {3, uint8_t(has_st ? 4 : 3)};
        }
        // Kind 6: (iload|iconst) + aload + arraylength + if_icmpXX
        if ((iload_op(a.op) || is_int_const(a)) &&
            is_cont_op(idx, 1) && aload_op(r.ins[idx + 1].op) &&
            is_cont_op(idx, 2) && r.ins[idx + 2].op == 190 &&
            is_cont_op(idx, 3) && r.ins[idx + 3].op >= 159 && r.ins[idx + 3].op <= 164) {
            return {6, 4};
        }
        // Kind 8: (getfield | getstatic(ptr) | xaload) + store
        if ((a.op == 180 || (a.op == 178 && a.ptr != nullptr) || is_xaload(a.op)) &&
            is_cont_op(idx, 1) && store_op(r.ins[idx + 1].op)) {
            return {8, 2};
        }
        return {};
    };

    for (size_t i = 0; i < r.ins.size(); ++i) {
        if (const MemFusion mf = match_mem_fusion(i); mf.kind != 0) {
            const size_t end = i + mf.len;
            const uint32_t K = mf.len;
            const Ins& a = r.ins[i];
            const Ins& last = r.ins[end - 1];
            label[size_t(a.pc)] = o.v.size();
            if (pc_offsets) (*pc_offsets)[size_t(a.pc)] = uint32_t(o.v.size());
            const int cid = int(cold_tails.size());
            cold_tails.push_back({i, end});
            ins(0x11000000u | (K << 10) | (20u << 5) | 9u);
            ins(0x6b15013fu); bcond_cold(8, cid);
            ins(0x2a0903f4u);
            const int bid = get_bail(a.pc, OpCost(K));
            auto transfer_end = [&](int pc) {
                if (end < r.ins.size() && r.ins[end].pc == pc) return;
                b_lab(pc);
            };
            const auto& ly = *h.layout;
            bool ended_branch = false;
            if (mf.kind == 1) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                emit_inline_getfield_to_reg(uint32_t(r.ins[i + 1].index), 9, bid);
                ins(0xd360fd29u); emit_load_obj(bid);
                emit_int_src(10, r.ins[i + 2]);
                emit_inline_xaload_from_obj(r.ins[i + 3].op, K == 5 ? L(unsigned(r.ins[i + 4].index)) : S(unsigned(a.depth)), bid);
            } else if (mf.kind == 2) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                emit_int_src(10, r.ins[i + 1]);
                emit_inline_xaload_from_obj(r.ins[i + 2].op, K == 4 ? L(unsigned(r.ins[i + 3].index)) : S(unsigned(a.depth)), bid);
            } else if (mf.kind == 3) {
                movx64(11, uint64_t(reinterpret_cast<uintptr_t>(a.ptr)));
                ldr_x(12, 11, 8); ins(0xf100019fu); bcond_bail(1, bid);
                ldr_x(9, 11, 0); ins(0xd37efd2bu); ins(0xf100017fu); bcond_bail(1, bid);
                ins(0xd360fd29u); emit_load_obj(bid);
                emit_int_src(10, r.ins[i + 1]);
                emit_inline_xaload_from_obj(r.ins[i + 2].op, K == 4 ? L(unsigned(r.ins[i + 3].index)) : S(unsigned(a.depth)), bid);
            } else if (mf.kind == 4) {
                const Ins& v = r.ins[i + 1];
                const Ins& p = r.ins[i + 2];
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                ldrb(10, 9, ly.off_indexed_key); ins(0x7100015fu); bcond_bail(1, bid);
                movw(10, uint32_t(p.index));
                ldr_w(11, 9, ly.off_fast_fields_len); ins(0x6b0b015fu); bcond_bail(2, bid);
                if (load_op(v.op)) {
                    ldr64(12, L(unsigned(v.index)));
                    ins(0xd37efd8bu); ins(0xf100017fu); bcond_bail(1, bid);
                } else if (v.op == 1) {
                    ins(0xaa1f03ecu); // mov x12, xzr
                } else if (v.aux == 1) {
                    movw(12, uint32_t(v.value)); ins(0xd3607d8cu);
                    ins(0xd37efd8bu); ins(0xf100017fu); bcond_bail(1, bid);
                } else {
                    movw(12, uint32_t(v.value));
                }
                ldr_x(11, 9, ly.off_fast_fields);
                unsigned fb = 11, fo = 0; field_addr(11, uint32_t(p.index), fb, fo);
                str_x(12, fb, fo); str_x(31, fb, fo + 8u);
            } else if (mf.kind == 5) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                emit_inline_getfield(uint32_t(r.ins[i + 1].index), K == 3 ? L(unsigned(r.ins[i + 2].index)) : S(unsigned(a.depth)), bid);
            } else if (mf.kind == 6) {
                ldr_ref(9, L(unsigned(r.ins[i + 1].index))); emit_load_obj(bid);
                ldr_w(10, 9, ly.off_arr_length);
                emit_int_src(9, a);
                setlast(last.pc); ins(0x6b0a013fu);
                static constexpr unsigned cc[6] = {0, 1, 11, 10, 12, 13};
                bcond_lab(cc[last.op - 159], last.target); transfer_end(last.next);
                ended_branch = true;
            } else if (mf.kind == 7) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                ldr_w(9, 9, ly.off_arr_length);
                str64(9, K == 3 ? L(unsigned(r.ins[i + 2].index)) : S(unsigned(a.depth)));
            } else if (mf.kind == 8) {
                const unsigned dst = L(unsigned(r.ins[i + 1].index));
                if (a.op == 180) {
                    ldr_ref(9, S(unsigned(a.depth) - 1)); emit_load_obj(bid);
                    emit_inline_getfield(uint32_t(a.index), dst, bid);
                } else if (a.op == 178) {
                    movx64(11, uint64_t(reinterpret_cast<uintptr_t>(a.ptr)));
                    ldr_x(12, 11, 8); ins(0xf100019fu); bcond_bail(1, bid);
                    ldr_x(10, 11, 0); ins(0xd37efd4bu); ins(0xf100017fu); bcond_bail(1, bid);
                    str64(10, dst);
                } else {
                    ldr_ref(9, S(unsigned(a.depth) - 2)); emit_load_obj(bid);
                    ldr64(10, S(unsigned(a.depth) - 1));
                    emit_inline_xaload_from_obj(a.op, dst, bid);
                }
            } else if (mf.kind == 9) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                emit_inline_getfield_to_reg(uint32_t(r.ins[i + 1].index), 9, bid);
                if (last.op >= 198) ins(0xd360fd29u);
                setlast(last.pc); ins(0x7100013fu);
                const unsigned cc = last.op == 153 || last.op == 198 ? 0 : last.op == 154 || last.op == 199 ? 1 : last.op == 155 ? 11 : last.op == 156 ? 10 : last.op == 157 ? 12 : 13;
                bcond_lab(cc, last.target); transfer_end(last.next);
                ended_branch = true;
            } else if (mf.kind == 10) {
                ldr_ref(9, L(unsigned(a.index))); emit_load_obj(bid);
                emit_inline_getfield_to_reg(uint32_t(r.ins[i + 1].index), 9, bid);
                emit_int_src(10, r.ins[i + 2]);
                setlast(last.pc); ins(0x6b0a013fu);
                static constexpr unsigned cc[6] = {0, 1, 11, 10, 12, 13};
                bcond_lab(cc[last.op - 159], last.target); transfer_end(last.next);
                ended_branch = true;
            }
            if (!ended_branch) { setlast(last.pc); transfer_end(last.next); }
            i = end - 1;
            continue;
        }
        if (use_batch && batch_inner_op(r.ins[i])) {
            size_t end = i + 1;
            while (end < r.ins.size() && (end - i) < 32 &&
                   r.ins[end - 1].next == r.ins[end].pc &&
                   in_deg[size_t(r.ins[end].pc)] == 1 && batch_tail_op(r.ins[end]) &&
                   match_mem_fusion(end).kind == 0) {
                const bool is_inner = batch_inner_op(r.ins[end]);
                ++end;
                if (!is_inner) break;
            }
            if (end - i >= 2) {
                const uint32_t K = uint32_t(end - i);
                label[size_t(r.ins[i].pc)] = o.v.size();
                if (pc_offsets) (*pc_offsets)[size_t(r.ins[i].pc)] = uint32_t(o.v.size());
                const int cid = int(cold_tails.size());
                cold_tails.push_back({i, end});
                ins(0x11000000u | (K << 10) | (20u << 5) | 9u);
                ins(0x6b15013fu); bcond_cold(8, cid);
                ins(0x2a0903f4u);
                const Ins& last = r.ins[end - 1];
                const bool ends_branch = !batch_inner_op(last);
                auto transfer_end = [&](int pc) {
                    if (end < r.ins.size() && r.ins[end].pc == pc) return;
                    b_lab(pc);
                };
                bool branch_emitted = false;
                for (size_t j = i; j < end; ) {
                    const Ins& a = r.ins[j];
                    const bool a_isrc = iload_op(a.op) || is_int_const(a);
                    if (j + 3 < end && a_isrc &&
                        (iload_op(r.ins[j + 1].op) || is_int_const(r.ins[j + 1])) &&
                        pure_binop(r.ins[j + 2].op) && istore_op(r.ins[j + 3].op)) {
                        emit_int_src(9, a); emit_int_src(10, r.ins[j + 1]);
                        emit_binop_regs(r.ins[j + 2].op);
                        str64(9, L(unsigned(r.ins[j + 3].index)));
                        j += 4; continue;
                    }
                    if (j + 2 < end && a_isrc &&
                        (iload_op(r.ins[j + 1].op) || is_int_const(r.ins[j + 1])) &&
                        pure_binop(r.ins[j + 2].op)) {
                        emit_int_src(9, a); emit_int_src(10, r.ins[j + 1]);
                        emit_binop_regs(r.ins[j + 2].op);
                        str64(9, S(unsigned(a.depth)));
                        j += 3; continue;
                    }
                    if (ends_branch && j + 2 == end - 1 && a_isrc &&
                        (iload_op(r.ins[j + 1].op) || is_int_const(r.ins[j + 1])) &&
                        last.op >= 159 && last.op <= 164) {
                        emit_int_src(9, a); emit_int_src(10, r.ins[j + 1]);
                        setlast(last.pc); ins(0x6b0a013fu);
                        static constexpr unsigned cc[6] = {0, 1, 11, 10, 12, 13};
                        bcond_lab(cc[last.op - 159], last.target); transfer_end(last.next);
                        branch_emitted = true; break;
                    }
                    if (ends_branch && j + 1 == end - 1 &&
                        ((iload_op(a.op) && last.op >= 153 && last.op <= 158) ||
                         (aload_op(a.op) && (last.op == 198 || last.op == 199)))) {
                        if (last.op >= 198) ldr_ref(9, L(unsigned(a.index))); else ldr64(9, L(unsigned(a.index)));
                        setlast(last.pc); ins(0x7100013fu);
                        unsigned cc = last.op == 153 || last.op == 198 ? 0 : last.op == 154 || last.op == 199 ? 1 : last.op == 155 ? 11 : last.op == 156 ? 10 : last.op == 157 ? 12 : 13;
                        bcond_lab(cc, last.target); transfer_end(last.next);
                        branch_emitted = true; break;
                    }
                    if (j + 1 < end && store_op(r.ins[j + 1].op) && (load_op(a.op) || iconst_op(a.op) || a.op == 1)) {
                        const unsigned dst = L(unsigned(r.ins[j + 1].index));
                        if (load_op(a.op)) copy_slot(L(unsigned(a.index)), dst);
                        else if (a.op == 1) str64(31, dst);
                        else if (a.aux == 1) { movw(9, uint32_t(a.value)); ins(0xd3607d29u); str64(9, dst); }
                        else { movw(9, uint32_t(a.value)); str64(9, dst); }
                        j += 2; continue;
                    }
                    if (ends_branch && j == end - 1) break;
                    emit_pure_body(a);
                    ++j;
                }
                if (!branch_emitted) {
                    const unsigned d = unsigned(last.depth); const int op = last.op;
                    if (cond1(op)) {
                        if (op >= 198) ldr_ref(9, S(d - 1)); else ldr64(9, S(d - 1));
                        setlast(last.pc); ins(0x7100013fu);
                        unsigned cc = op == 153 || op == 198 ? 0 : op == 154 || op == 199 ? 1 : op == 155 ? 11 : op == 156 ? 10 : op == 157 ? 12 : 13;
                        bcond_lab(cc, last.target); transfer_end(last.next);
                    } else if (cond2(op)) {
                        if (op >= 165) { ldr_ref(9, S(d - 2)); ldr_ref(10, S(d - 1)); }
                        else { ldr64(9, S(d - 2)); ldr64(10, S(d - 1)); }
                        setlast(last.pc); ins(0x6b0a013fu);
                        const int k = op >= 165 ? op - 165 : op - 159; const unsigned cc[] = {0, 1, 11, 10, 12, 13};
                        bcond_lab(cc[k], last.target); transfer_end(last.next);
                    } else if (op == 167 || op == 200) {
                        setlast(last.pc); transfer_end(last.target);
                    } else {
                        setlast(last.pc); transfer_end(last.next);
                    }
                }
                i = end - 1;
                continue;
            }
        }
        label[size_t(r.ins[i].pc)] = o.v.size();
        if (pc_offsets && r.ins[i].kind == K_OP) (*pc_offsets)[size_t(r.ins[i].pc)] = uint32_t(o.v.size());
        if (!emit_single(r.ins[i], i, true)) return {};
    }

    cold_pos.resize(cold_tails.size(), SIZE_MAX);
    for (size_t c = 0; c < cold_tails.size(); ++c) {
        cold_pos[c] = o.v.size();
        for (size_t j = cold_tails[c].start; j < cold_tails[c].end; ++j) {
            if (pc_offsets && j > cold_tails[c].start) (*pc_offsets)[size_t(r.ins[j].pc)] = uint32_t(o.v.size());
            const bool is_last = (j + 1 == cold_tails[c].end);
            if (!emit_single(r.ins[j], j, !is_last, false)) return {};
        }
    }

    bail_pos.resize(bail_targets.size(), SIZE_MAX);
    for (size_t k = 0; k < bail_targets.size(); ++k) {
        bail_pos[k] = o.v.size();
        ins(0x51000000u | (uint32_t(bail_targets[k].cost) << 10) | (20u << 5) | 20u);
        b_stub(bail_targets[k].pc);
    }

    std::vector<int> stubs; for (const auto& f : fix) if (f.kind == 1) stubs.push_back(f.pc);
    std::sort(stubs.begin(), stubs.end()); stubs.erase(std::unique(stubs.begin(), stubs.end()), stubs.end());
    std::vector<size_t> common_fix;
    for (int pc : stubs) { stub[size_t(pc)] = o.v.size(); movw(0, uint32_t(pc)); common_fix.push_back(o.v.size()); ins(0x14000000u); }
    const size_t common = o.v.size();
    str(22, 0);
    ins(0xaa148000u);
    if (has_rt) { ldp_off(25, 26, 64); ldp_off(23, 24, 48); ldp_off(21, 22, 32); ldp_off(19, 20, 16); ldp_post(29, 30, 80); }
    else { ldp_off(21, 22, 32); ldp_off(19, 20, 16); ldp_post(29, 30, 48); }
    ins(0xd65f03c0u);
    if (id) {
        const int64_t rel = (int64_t(o.v.size()) - int64_t(guard_at)) / 4; o.patch32(guard_at, 0x54000001u | ((uint32_t(rel) & 0x7ffffu) << 5));
        movw(0, id); ins(0xd2dfffe1u); ins(0xf2ffffe1u); ins(0xaa010000u);
        if (has_rt) { ldp_off(25, 26, 64); ldp_off(23, 24, 48); ldp_off(21, 22, 32); ldp_off(19, 20, 16); ldp_post(29, 30, 80); }
        else { ldp_off(21, 22, 32); ldp_off(19, 20, 16); ldp_post(29, 30, 48); }
        ins(0xd65f03c0u);
    }
    for (size_t at : common_fix) o.patch32(at, 0x14000000u | (uint32_t((int64_t(common) - int64_t(at)) / 4) & 0x3ffffffu));
    fix[entry_fix].pc = r.ins.empty() ? 0 : r.ins.front().pc;
    for (const auto& f : fix) {
        size_t dst = SIZE_MAX;
        if (f.kind == 0) dst = label[size_t(f.pc)];
        else if (f.kind == 1) dst = stub[size_t(f.pc)];
        else if (f.kind == 2) dst = bail_pos[size_t(f.pc)];
        else dst = cold_pos[size_t(f.pc)];
        if (dst == SIZE_MAX) return {};
        const int64_t rel = (int64_t(dst) - int64_t(f.at)) / 4;
        if (f.cond) { if (rel < -(1 << 18) || rel >= (1 << 18)) return {}; o.patch32(f.at, f.base | ((uint32_t(rel) & 0x7ffffu) << 5)); }
        else o.patch32(f.at, f.base | (uint32_t(rel) & 0x3ffffffu));
    }
    return std::move(o.v);
}

inline std::vector<uint8_t> emit_host(const Region& r, const Helpers& h, uint32_t id = 0,
                                      std::vector<uint32_t>* pc_offsets = nullptr) {
#if defined(__aarch64__)
    return emit_a64(r, h, id, A64Fallthrough, pc_offsets);
#elif defined(__x86_64__)
    return emit_x64(r, h, id, X64Fallthrough, pc_offsets);
#else
    (void)r; (void)h; (void)id; (void)pc_offsets; return {};
#endif
}
} // namespace jitr
