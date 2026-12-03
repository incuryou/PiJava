// Execute bounded, acyclic, read-only instance methods with the SAME fast
// interpreter. No Java allocation/call/write/monitor/clock read can occur.
// The scratch frame is not published. On any unresolved member, null/bounds
// check or insufficient budget, discard it and perform the ordinary invocation;
// the real Java frame then owns exceptions and their original stack trace.
static bool classify_switch_field_leaf(const Method& m) {
#ifdef J2ME_P61_PROF
    return false;
#else
    const auto& b=m.code;
    if(m.native || (m.flags&(0x0008|0x0020|0x0100|0x0400)) || !m.handlers.empty() ||
       m.desc!="(I)I" || m.max_locals<2 || m.max_stack<1 || city_method_traced_name(&m) ||
       b.size()<25 || b.size()>512 || b[0]!=27 || b[1]!=170)return false;
    const int64_t count=int64_t(jitr::s32(b.data()+12))-jitr::s32(b.data()+8)+1;
    if(count<=0||count>64||16+4*count>int64_t(b.size()))return false;
    const int64_t end=16+4*count;
    for(int64_t i=0;i<count;++i){
        const int64_t pc=1+int64_t(jitr::s32(b.data()+16+4*i));
        if(pc>=end&&pc+4<int64_t(b.size())&&b[pc]==42&&b[pc+1]==180&&b[pc+4]==172)return true;
    }
    return false;
#endif
}

static bool prepare_switch_field_cache(Method& m) {
    if (m.class_id < 0 || size_t(m.class_id) >= VMS_CL(g_classes).size()) return false;
    const auto& b = m.code;
    auto& cache = m.switch_field_cache;
    if (cache.slots.empty()) {
        const int32_t low = jitr::s32(b.data() + 8), high = jitr::s32(b.data() + 12);
        const int64_t span = int64_t(high) - low + 1;
        if (span <= 0 || span > 64) return false;
        cache.low = low; cache.high = high; cache.slots.assign(size_t(span), -2);
    }
    const auto& cp = VMS_CL(g_classes)[m.class_id].cp;
    auto tagged = [&](int i, int tag) { return i > 0 && size_t(i) < cp.size() && cp[size_t(i)].tag == tag; };
    const int64_t span = int64_t(cache.high) - cache.low + 1;
    const int64_t end = 16 + 4 * span;
    for (int64_t k = 0; k < span; ++k) {
        if (cache.slots[size_t(k)] != -2) continue;
        const int64_t pc = 1 + int64_t(jitr::s32(b.data() + 16 + 4 * k));
        if (pc < end || pc + 4 >= int64_t(b.size()) || b[pc] != 42 || b[pc + 1] != 180 || b[pc + 4] != 172) {
            cache.slots[size_t(k)] = -1; continue;
        }
        if (size_t(pc + 1) >= m.quick.size()) continue;
        const auto& q = m.quick[size_t(pc + 1)];
        if (q.kind != 1 || q.b < 0 || q.b > 32767) continue;
        const unsigned field = (unsigned(b[pc + 2]) << 8) | b[pc + 3];
        if (!tagged(int(field), 9) || !tagged(cp[field].b, 12)) { cache.slots[size_t(k)] = -1; continue; }
        const int descriptor = cp[size_t(cp[field].b)].b;
        if (!tagged(descriptor, 1) || cp[size_t(descriptor)].utf != "I") { cache.slots[size_t(k)] = -1; continue; }
        cache.slots[size_t(k)] = int16_t(q.b);
    }
    return !cache.slots.empty();
}

static bool read_switch_field(Method& m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
    if(count!=2||budget<5||!args||args[0].i||args[0].l||args[0].is_long||
       args[1].ref||args[1].l||args[1].is_long)return false;
    heap_raw_ensure();
    const int self=args[0].ref;
    if(self<=0||size_t(self)>=g_heap_raw.size())return false;
    const Obj& object=*g_heap_raw[size_t(self)];
    if(object.is_array||object.cls!=m.class_id||m.class_id<0||size_t(m.class_id)>=VMS_CL(g_classes).size())return false;

    const auto& b=m.code;
    auto& cache=m.switch_field_cache;
    if(cache.slots.empty()) {
        const int32_t low=jitr::s32(b.data()+8),high=jitr::s32(b.data()+12);
        const int64_t span=int64_t(high)-low+1;
        if(span<=0||span>64)return false;
        cache.low=low;cache.high=high;cache.slots.assign(size_t(span),-2); // -2 = unresolved, -1 = ineligible
    }
    const int32_t key=args[1].i;
    if(key<cache.low||key>cache.high)return false;
    int16_t slot=cache.slots[size_t(int64_t(key)-cache.low)];
    if(slot==-1)return false;
    if(slot==-2) {
        const int64_t pc=1+int64_t(jitr::s32(b.data()+16+4*(int64_t(key)-cache.low)));
        const int64_t end=16+4*(int64_t(cache.high)-cache.low+1);
        if(pc<end||pc+4>=int64_t(b.size())||b[pc]!=42||b[pc+1]!=180||b[pc+4]!=172) {
            cache.slots[size_t(int64_t(key)-cache.low)]=-1;return false;
        }
        if(size_t(pc+1)>=m.quick.size())return false;
        const auto& q=m.quick[size_t(pc+1)];
        if(q.kind!=1||q.b<0||q.b>32767)return false;
        const auto& cp=VMS_CL(g_classes)[m.class_id].cp;
        const unsigned field=(unsigned(b[pc+2])<<8)|b[pc+3];
        const auto tagged=[&](int i,int tag){return i>0&&size_t(i)<cp.size()&&cp[size_t(i)].tag==tag;};
        if(!tagged(field,9)||!tagged(cp[field].b,12)){cache.slots[size_t(int64_t(key)-cache.low)]=-1;return false;}
        const int descriptor=cp[size_t(cp[field].b)].b;
        if(!tagged(descriptor,1)||cp[size_t(descriptor)].utf!="I"){cache.slots[size_t(int64_t(key)-cache.low)]=-1;return false;}
        slot=int16_t(q.b);
        cache.slots[size_t(int64_t(key)-cache.low)]=slot;
    }
    if(size_t(slot)>=object.fields.size())return false;
    const auto& value=object.fields[size_t(slot)];
    if(value.is_long||value.ref||value.l)return false;
    result=value;executed=5;
    return true;
}

static bool classify_read_leaf_depth(const Method& m, int depth, bool allow_static = false) {
#ifdef J2ME_P61_PROF
    (void)m; (void)depth; (void)allow_static;
    return false; // retain per-op diagnostic hook accounting
#else
    const uint16_t mask = allow_static ? uint16_t(0x0020|0x0100|0x0400) : uint16_t(0x0008|0x0020|0x0100|0x0400);
    if(m.native || (m.flags&mask) || (allow_static && !(m.flags&0x0008)) || !m.handlers.empty() ||
       m.code.empty() || m.code.size()>112 || m.max_locals>8 || m.max_stack>10 ||
       m.name=="<init>" || m.name=="<clinit>" || city_method_traced_name(&m))return false;
    // Wide arguments need JVM two-local-slot layout, which this path excludes.
    const size_t close=m.desc.find(')');
    if(close==std::string::npos || close+1>=m.desc.size() || m.desc.find('J')!=std::string::npos || m.desc.find('D')!=std::string::npos)return false;
    const char ret=m.desc[close+1];if(ret!='I' && ret!='B' && ret!='C' && ret!='S' && ret!='Z' && ret!='L' && ret!='[')return false;
    bool start[112]={};
    for(size_t pc=0;pc<m.code.size();) {
        start[pc]=true;const int op=m.code[pc],len=jvm_op_length(m.code,int(pc));
        if(len<=0 || pc+size_t(len)>m.code.size())return false;
        bool allowed=op<=8 || op==16 || op==17 || op==18 || op==19 || op==21 || op==25 ||
            (op>=26&&op<=29)||(op>=42&&op<=45)||op==46||(op>=50&&op<=54)||op==58||
            (op>=59&&op<=62)||(op>=75&&op<=78)||op==87||op==89||op==90||op==95||op==96||op==100||op==104||op==116||
            op==120||op==122||op==124||op==126||op==128||op==130||op==132||(op>=145&&op<=147)||
            (op>=153&&op<=167)||op==172||op==176||op==178||op==180||op==190||op==198||op==199;
        if(!allowed && depth<2 && (op==182 || op==183 || op==184)) {
            const Method* sub=nullptr;
            bool sub_static=false;
            if(op==183) {
                if(size_t(pc)<m.quick.size() && m.quick[pc].kind==3 && m.quick[pc].argc==0 && !(m.quick[pc].flags&1)) {
                    sub=method_at((uint32_t(m.quick[pc].a)<<16)|uint32_t(m.quick[pc].b));
                } else if(pc+2<m.code.size() && m.class_id>=0 && size_t(m.class_id)<VMS_CL(g_classes).size()) {
                    std::string oc, mn, md;
                    resolve_member(VMS_CL(g_classes)[m.class_id], (m.code[pc+1]<<8)|m.code[pc+2], oc, mn, md);
                    if(oc==VMS_CL(g_classes)[m.class_id].name && md.size()>=3 && md[0]=='(' && md[1]==')' && md[2]!='V') {
                        sub=find_method(m.class_id, mn, md, false);
                    }
                }
            } else if(op==182 && size_t(pc)<m.quick.size()) {
                const auto& q=m.quick[pc];
                if(q.kind==4 && !(q.flags&1) && !q.intrinsic && !q.library_intrinsic && q.vclass>=0 && q.argc<=7) {
                    sub=method_at((uint32_t(q.va)<<16)|uint32_t(q.vb));
                }
            } else if(op==184 && size_t(pc)<m.quick.size()) {
                const auto& q=m.quick[pc];
                if(q.kind==3 && !(q.flags&1) && q.a>=0 && size_t(q.a)<VMS_CL(g_classes).size() &&
                   VMS_CL(g_classes)[size_t(q.a)].init_state==2 && q.argc<=8) {
                    sub=method_at((uint32_t(q.a)<<16)|uint32_t(q.b));
                    sub_static=true;
                }
            }
            if(sub && sub!=&m && classify_read_leaf_depth(*sub, depth+1, sub_static)) allowed=true;
        }
        if(!allowed)return false;
        pc+=size_t(len);
    }
    for(size_t pc=0;pc<m.code.size();) {
        const int op=m.code[pc],len=jvm_op_length(m.code,int(pc));
        if((op>=153&&op<=167)||op==198||op==199) {
            const int target=int(pc)+rs16(m.code.data()+pc+1);
            if(target<=int(pc) || target>=int(m.code.size()) || !start[target])return false;
        }
        pc+=size_t(len);
    }
    return true;
#endif
}
static bool classify_read_leaf(const Method& m) {
    return classify_read_leaf_depth(m, 0, false);
}
static bool classify_static_read_leaf(const Method& m) {
    return classify_read_leaf_depth(m, 0, true);
}
// V4/V7: Extended strictly read-only leaf classifier for native ReadLeafJit (!r4::state.active).
// Allows <=256B, <=16 locals/stack, idiv/irem, tableswitch/lookupswitch, float ops, dup_x2/dup2,
// nested read-leaf calls (up to depth 2), and bounded read-only loops (executed strictly under budget by native JIT; zero heap writes).
static bool classify_extended_read_leaf(const Method& m, bool allow_static, int depth) {
#ifdef J2ME_P61_PROF
    (void)m; (void)allow_static; (void)depth;
    return false;
#else
    if (r4::state.active || depth > 1) return false;
    const uint16_t mask = allow_static ? uint16_t(0x0020|0x0100|0x0400) : uint16_t(0x0008|0x0020|0x0100|0x0400);
    if (m.native || (m.flags & mask) || (allow_static && !(m.flags & 0x0008)) || !m.handlers.empty() ||
        m.code.empty() || m.code.size() > 256 || m.max_locals > 16 || m.max_stack > 16 ||
        m.name == "<init>" || m.name == "<clinit>" || city_method_traced_name(&m)) return false;
    const size_t close = m.desc.find(')');
    if (close == std::string::npos || close + 1 >= m.desc.size() ||
        m.desc.find('J') != std::string::npos || m.desc.find('D') != std::string::npos) return false;
    const char ret = m.desc[close + 1];
    if (ret != 'I' && ret != 'B' && ret != 'C' && ret != 'S' && ret != 'Z' && ret != 'F' && ret != 'L' && ret != '[') return false;
    bool start[256] = {};
    bool has_return = false;
    const bool allow_lcmp = m.name != "run" && m.name != "paint" &&
        m.time_gates.empty() && !m.has_rechecked_deadline && m.cached_elapsed_gates.empty() &&
        !m.counter_gate && m.cooperative_polls.empty() && m.compensated_sleep_patterns.empty() &&
        m.event_frame_sleep_patterns.empty() && !m.sync_canvas_poll_pattern.valid();
    for (size_t pc = 0; pc < m.code.size(); ) {
        start[pc] = true;
        const int op = m.code[pc], len = jvm_op_length(m.code, int(pc));
        if (len <= 0 || pc + size_t(len) > m.code.size()) return false;
        if (op == 172 || op == 174 || op == 176) has_return = true;
        bool allowed = op <= 8 || (op >= 11 && op <= 13) || op == 16 || op == 17 || op == 18 || op == 19 ||
            op == 21 || op == 23 || op == 25 || (op >= 26 && op <= 29) || (op >= 34 && op <= 37) || (op >= 42 && op <= 45) ||
            op == 46 || op == 48 || (op >= 50 && op <= 54) || op == 56 || op == 58 ||
            (op >= 59 && op <= 62) || (op >= 67 && op <= 70) || (op >= 75 && op <= 78) ||
            op == 87 || (op >= 89 && op <= 92) || op == 95 ||
            op == 96 || op == 98 || op == 100 || op == 102 || op == 104 || op == 106 || op == 108 || op == 110 || op == 112 ||
            op == 116 || op == 118 || op == 120 || op == 122 || op == 124 || op == 126 || op == 128 || op == 130 || op == 132 ||
            op == 134 || op == 139 || (op >= 145 && op <= 147) || op == 149 || op == 150 ||
            (op >= 153 && op <= 167) || op == 170 || op == 171 || op == 172 || op == 174 || op == 176 ||
            op == 178 || op == 180 || op == 190 || op == 198 || op == 199 || op == 200;
        if (!allowed && (op == 9 || op == 10 || op == 20 || op == 88 || op == 97 || op == 105 || op == 117 ||
            op == 121 || op == 123 || op == 125 || op == 127 || op == 129 || op == 131 || op == 133 || op == 136 ||
            (op == 148 && allow_lcmp && !jitr::is_pacing_lcmp_pc(int(pc))))) {
            allowed = true;
        }
        if (!allowed && (op == 182 || op == 183 || op == 184)) {
            const Method* sub = nullptr;
            bool sub_static = false;
            if (op == 183 && size_t(pc) < m.quick.size() && m.quick[pc].kind == 3 && !(m.quick[pc].flags & 1)) {
                sub = method_at((uint32_t(m.quick[pc].a) << 16) | uint32_t(m.quick[pc].b));
            } else if (op == 182 && size_t(pc) < m.quick.size()) {
                const auto& q = m.quick[pc];
                if (q.kind == 4 && !(q.flags & 1) && !q.intrinsic && !q.library_intrinsic && q.vclass >= 0 && q.argc <= 7)
                    sub = method_at((uint32_t(q.va) << 16) | uint32_t(q.vb));
            } else if (op == 184 && size_t(pc) < m.quick.size()) {
                const auto& q = m.quick[pc];
                if (q.kind == 3 && !(q.flags & 1) && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() &&
                    VMS_CL(g_classes)[size_t(q.a)].init_state == 2 && q.argc <= 8) {
                    sub = method_at((uint32_t(q.a) << 16) | uint32_t(q.b));
                    sub_static = true;
                }
            }
            if (sub && sub != &m &&
                (classify_read_leaf_depth(*sub, 1, sub_static) ||
                 (depth < 1 && classify_extended_read_leaf(*sub, sub_static, depth + 1)))) allowed = true;
        }
        if (!allowed) return false;
        pc += size_t(len);
    }
    if (!has_return) return false;
    for (size_t pc = 0; pc < m.code.size(); ) {
        const int op = m.code[pc], len = jvm_op_length(m.code, int(pc));
        if ((op >= 153 && op <= 167) || op == 198 || op == 199) {
            const int target = int(pc) + rs16(m.code.data() + pc + 1);
            if (target < 0 || target >= int(m.code.size()) || !start[target]) return false;
            if (op == 167 && target == int(pc)) return false;
        } else if (op == 200) {
            const int target = int(pc) + jitr::s32(m.code.data() + pc + 1);
            if (target < 0 || target >= int(m.code.size()) || !start[target] || target == int(pc)) return false;
        } else if (op == 170 || op == 171) {
            const size_t base = (pc + 4) & ~size_t(3);
            if (base + 8 > m.code.size()) return false;
            const int def_t = int(pc) + jitr::s32(m.code.data() + base);
            if (def_t < 0 || def_t >= int(m.code.size()) || !start[def_t]) return false;
            if (op == 170) {
                if (base + 12 > m.code.size()) return false;
                const int32_t lo = jitr::s32(m.code.data() + base + 4), hi = jitr::s32(m.code.data() + base + 8);
                if (hi < lo) return false;
                const int64_t cnt = int64_t(hi) - int64_t(lo) + 1;
                if (cnt <= 0 || size_t(cnt) > jitr::MaxSwitchCases || base + 12 + size_t(cnt) * 4 > m.code.size()) return false;
                for (int64_t k = 0; k < cnt; ++k) {
                    const int t = int(pc) + jitr::s32(m.code.data() + base + 12 + size_t(k) * 4);
                    if (t < 0 || t >= int(m.code.size()) || !start[t]) return false;
                }
            } else {
                const int32_t np = jitr::s32(m.code.data() + base + 4);
                if (np < 0 || size_t(np) > jitr::MaxSwitchCases || base + 8 + size_t(np) * 8 > m.code.size()) return false;
                for (int32_t k = 0; k < np; ++k) {
                    const int t = int(pc) + jitr::s32(m.code.data() + base + 12 + size_t(k) * 8);
                    if (t < 0 || t >= int(m.code.size()) || !start[t]) return false;
                }
            }
        }
        pc += size_t(len);
    }
    return true;
#endif
}
static bool is_reference_test_leaf(const Method& m) {
    const auto& b=m.code;
    return m.desc=="()Z"&&b.size()==11&&b[0]==42&&b[1]==180&&
           (b[4]==198||b[4]==199)&&b[5]==0&&b[6]==5&&
           (b[7]==3||b[7]==4)&&b[8]==172&&(b[9]==3||b[9]==4)&&b[10]==172;
}
static inline bool read_leaf_ref_result(uint8_t results,const Value& value,Value& out,unsigned& executed) {
    if(value.is_long||value.i||value.l)return false;
    out=Value::of_i((results >> (value.ref!=0)) & 1);
    executed=5;
    return true;
}
// Exact read-only bodies avoid scratch-vector/frame setup. All declines
// retain the generic interpreter below; neither arguments nor output change.
static bool execute_read_leaf_fused(Method* m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
#ifdef J2ME_P61_PROF
    (void)m;(void)args;(void)count;(void)budget;(void)result;(void)executed;
    return false;
#else
    if(!m||!args||m->class_id<0||size_t(m->class_id)>=VMS_CL(g_classes).size())return false;
    heap_raw_ensure();
    const int self=args[0].ref;
    if(self<=0||size_t(self)>=g_heap_raw.size())return false;
    const Obj& object=*g_heap_raw[size_t(self)];
    if(object.is_array||object.cls!=m->class_id)return false;

    // Fast path for already-verified fused leaf bodies (zero CP/string checks).
    if(m->read_leaf_ref_results) {
        if(count!=1||budget<5||m->quick.size()<2)return false;
        const int slot=m->quick[1].b;
        if(slot<0||size_t(slot)>=object.fast_fields_len)return false;
        return read_leaf_ref_result(m->read_leaf_ref_results,object.fast_fields[size_t(slot)],result,executed);
    }
    const auto& fc=m->fused_leaf_cache;
    if(fc.kind==4)return false;
    if(fc.kind!=0) {
        const unsigned cost=fc.kind==3?7u:3u;
        if(budget<cost||fc.slot<0||size_t(fc.slot)>=object.fast_fields_len)return false;
        const Value& value=object.fast_fields[size_t(fc.slot)];
        if(fc.kind==1||fc.kind==2) {
            if(count!=1||value.is_long)return false;
            result=value;executed=3;return true;
        }
        // fc.kind == 3: short[] element & 0xffff
        if(count!=2||value.i||value.l||value.is_long||args[1].ref||args[1].l||args[1].is_long)return false;
        const int array=value.ref,at=args[1].i;
        if(array<=0||size_t(array)>=g_heap_raw.size()||at<0)return false;
        const Obj& source=*g_heap_raw[size_t(array)];
        if(!source.is_array||source.elems.kind()!='S'||size_t(at)>=source.elems.size())return false;
        result=Value::of_i(source.elems.get_short_fast(size_t(at))&65535);
        executed=7;return true;
    }

    const auto& b=m->code;
    const bool field=b.size()==5&&b[0]==42&&b[1]==180&&(b[4]==172||b[4]==176)&&count==1&&m->desc.size()>=3&&m->desc[0]=='('&&m->desc[1]==')';
    const bool ref_test=count==1&&is_reference_test_leaf(*m);
    const bool short_mask=(b.size()==10||b.size()==11)&&b[0]==42&&b[1]==180&&b[4]==27&&b[5]==53&&
        ((b.size()==10&&b[6]==18&&b[8]==126&&b[9]==172)||(b.size()==11&&b[6]==19&&b[9]==126&&b[10]==172))&&count==2&&m->desc=="(I)I";
    if(!field&&!short_mask&&!ref_test){m->fused_leaf_cache.kind=4;return false;}
    const unsigned cost=field?3:(ref_test?5:7);
    if(budget<cost||m->quick.size()<2)return false;
    const auto& q=m->quick[1];
    if(q.kind!=1||q.a<0||size_t(q.a)>=VMS_CL(g_classes).size()||q.b<0||q.b>32767||size_t(q.b)>=object.fast_fields_len)return false;
    const auto& cp=VMS_CL(g_classes)[m->class_id].cp;
    const unsigned index=(unsigned(b[2])<<8)|b[3];
    auto tagged=[&](int i,int tag){return i>0&&size_t(i)<cp.size()&&cp[size_t(i)].tag==tag;};
    if(!tagged(int(index),9))return false;
    const auto& ref=cp[index];
    if(!tagged(ref.a,7)||!tagged(ref.b,12))return false;
    const auto& nt=cp[size_t(ref.b)];
    if(!tagged(cp[size_t(ref.a)].a,1)||!tagged(nt.a,1)||!tagged(nt.b,1))return false;
    const auto& type=cp[size_t(nt.b)].utf;
    const Value& value=object.fast_fields[size_t(q.b)];
    if(ref_test){
        if(type.empty()||(type[0]!='L'&&type[0]!='['))return false;
        const uint8_t on_null=b[b[4]==198?9:7]-3, on_nonnull=b[b[4]==198?7:9]-3;
        m->read_leaf_ref_results=uint8_t(4u | on_null | (on_nonnull << 1));
        return read_leaf_ref_result(m->read_leaf_ref_results,value,result,executed);
    } else if(field) {
        auto integral=[](char c){return c=='I'||c=='B'||c=='C'||c=='S'||c=='Z';};
        const bool integer=type.size()==1&&integral(type[0]);
        const bool reference=!type.empty()&&(type[0]=='L'||type[0]=='[');
        const char returned=m->desc[2];
        if(value.is_long||(b[4]==172?(!integer||!integral(returned)):(!reference||(returned!='L'&&returned!='['))))return false;
        m->fused_leaf_cache={uint8_t(b[4]==172?1:2),int16_t(q.b)};
        result=value;
    } else {
        if(type!="[S"||value.i||value.l||value.is_long||args[1].ref||args[1].l||args[1].is_long)return false;
        const unsigned mask=b[6]==18?b[7]:(unsigned(b[7])<<8)|b[8];
        if(!tagged(int(mask),3)||cp[mask].a!=65535)return false;
        const int array=value.ref,at=args[1].i;
        if(array<=0||size_t(array)>=g_heap_raw.size()||at<0)return false;
        const Obj& source=*g_heap_raw[size_t(array)];
        if(!source.is_array||source.elems.kind()!='S'||size_t(at)>=source.elems.size())return false;
        m->fused_leaf_cache={3,int16_t(q.b)};
        result=Value::of_i(source.elems.get_short_fast(size_t(at))&65535);
    }
    executed=cost;return true;
#endif
}
static bool execute_read_leaf_impl(Method* m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed,int depth) {
    constexpr uint8_t Eligible=1,Rejected=2,SwitchField=3,PendingQuick=4,ExtendedNative=5;
    executed=0;
    if(!m || count<0 || count>16 || !budget || depth>2)return false;
    const bool is_static=(m->flags&0x0008)!=0;
    if(!is_static && count<1)return false;
    if(!m->read_leaf_kind || m->read_leaf_kind==PendingQuick) {
        if(!is_static && classify_switch_field_leaf(*m))m->read_leaf_kind=SwitchField;
        else if(classify_read_leaf_depth(*m, depth, is_static))m->read_leaf_kind=Eligible;
        else if(!r4::state.active && depth<=1 && classify_extended_read_leaf(*m, is_static, depth))m->read_leaf_kind=ExtendedNative;
        else {
            // A small leaf with an unresolved invoke may become eligible
            // after its first ordinary execution populates quick[].
            bool has_cold_call=false;
            const size_t cold_code=r4::state.active?112u:256u;
            const unsigned cold_loc=r4::state.active?8u:16u;
            const unsigned cold_stk=r4::state.active?10u:16u;
            if(depth<2 && !m->native && !(m->flags&(0x0020|0x0100|0x0400)) && m->handlers.empty() &&
               !m->code.empty() && m->code.size()<=cold_code && m->max_locals<=cold_loc && m->max_stack<=cold_stk &&
               m->name!="<init>" && m->name!="<clinit>") {
                for(size_t pc=0;pc<m->code.size();) {
                    const int len=jvm_op_length(m->code,int(pc));if(len<=0)break;
                    const int op=m->code[pc];
                    if((op==182||op==183||op==184) && (pc>=m->quick.size() || m->quick[pc].kind==0)){has_cold_call=true;break;}
                    pc+=size_t(len);
                }
            }
            m->read_leaf_kind=has_cold_call?PendingQuick:Rejected;
        }
    }
    if(m->read_leaf_kind==SwitchField){
        if(count>8 || !read_switch_field(*m,args,count,budget,result,executed))return false;
        ++m->read_leaf_calls;return true;
    }
    if(m->read_leaf_kind==ExtendedNative){
        if(r4::state.active)return false;
        if(execute_read_leaf_native(m,args,count,budget,result,executed))return true;
        ++m->read_leaf_fallbacks;return false;
    }
    if(m->read_leaf_kind!=Eligible || count>8)return false;
    if(!is_static && execute_read_leaf_fused(m,args,count,budget,result,executed)){++m->read_leaf_calls;return true;}
    if(execute_read_leaf_native(m,args,count,budget,result,executed)){return true;}
    struct Scratch {Frame::ValueVec locals,stack;};
    static thread_local Scratch scratch[3];
    Scratch& sc=scratch[depth];
    Frame frame;frame.method=m;frame.locals.swap(sc.locals);frame.stack.swap(sc.stack);
    struct ReturnBuffers {
        Frame& f;Scratch& s;
        ~ReturnBuffers(){f.locals.clear();f.stack.clear();f.locals.swap(s.locals);f.stack.swap(s.stack);}
    } release{frame,sc};
    frame.locals.assign(std::max<int>(m->max_locals,count),Value{});frame.stack.clear();frame.stack.reserve(m->max_stack);
    for(int i=0;i<count;++i)frame.locals[size_t(i)]=args[i];
    unsigned total=0;
    const unsigned cap=std::min<unsigned>(budget,128);
    for(int sub_calls=0;sub_calls<6;++sub_calls) {
        if(total>=cap)break;
        const int done=execute_fast_batch(frame,int(cap-total));
        total+=unsigned(done);
        if(frame.pc<0 || size_t(frame.pc)>=m->code.size())break;
        const uint8_t op=m->code[size_t(frame.pc)];
        if((op==172 || op==176) && total<budget && frame.stack.size()==1 && !frame.stack.back().is_long) {
            result=frame.stack.back();executed=total+1;++m->read_leaf_calls;return true;
        }
        if((op==182 || op==183 || op==184) && depth<2 && total+1<cap && size_t(frame.pc)<m->quick.size()) {
            const auto& q=m->quick[size_t(frame.pc)];
            Method* sub=nullptr;
            int need=0;
            if(op==183 && q.kind==3 && q.argc==0 && !(q.flags&1)) {
                sub=method_at((uint32_t(q.a)<<16)|uint32_t(q.b));
                need=1;
            } else if(op==182 && q.kind==4 && !(q.flags&1) && !q.intrinsic && !q.library_intrinsic && q.vclass>=0 && q.argc<=7) {
                sub=method_at((uint32_t(q.va)<<16)|uint32_t(q.vb));
                need=int(q.argc)+1;
            } else if(op==184 && q.kind==3 && !(q.flags&1) && q.a>=0 && size_t(q.a)<VMS_CL(g_classes).size() &&
                      VMS_CL(g_classes)[size_t(q.a)].init_state==2 && q.argc<=8) {
                sub=method_at((uint32_t(q.a)<<16)|uint32_t(q.b));
                need=int(q.argc);
            }
            if(!sub || sub==m || int(frame.stack.size())<need)break;
            Value sub_args[8]{};
            const size_t base=frame.stack.size()-size_t(need);
            for(int i=0;i<need;++i)sub_args[i]=frame.stack[base+size_t(i)];
            if(op!=184) {
                const int r=sub_args[0].ref;
                if(r<=0 || size_t(r)>=VMS_HEAP(g_heap).size())break;
                if(op==182) {
                    const auto& o=VMS_HEAP(g_heap)[size_t(r)];
                    if(o.is_array || o.cls!=q.vclass)break;
                }
            }
            Value sub_res{};unsigned sub_ops=0;
            if(!execute_read_leaf_impl(sub,sub_args,need,cap-total-1,sub_res,sub_ops,depth+1))break;
            frame.stack.resize(base);
            frame.stack.push_back(sub_res);
            frame.op_pc=frame.pc;frame.pc+=3;
            total+=1+sub_ops;
            continue;
        }
        break;
    }
    ++m->read_leaf_fallbacks;return false;
}
static bool execute_read_leaf(Method* m,const Value* args,int count,unsigned budget,Value& result,unsigned& executed) {
    return execute_read_leaf_impl(m,args,count,budget,result,executed,0);
}
static bool classify_early_void_leaf(const Method& m) {
#ifdef J2ME_P61_PROF
    (void)m; return false;
#else
    if(m.native || (m.flags&(0x0020|0x0100|0x0400)) || !m.handlers.empty() ||
       m.code.size()<6 || m.code.size()>256 || m.max_locals>8 || m.max_stack>8 ||
       m.desc.empty() || m.desc.back()!='V' || m.desc.find('J')!=std::string::npos || m.desc.find('D')!=std::string::npos ||
       m.name=="<init>" || m.name=="<clinit>" || city_method_traced_name(&m)) return false;
    // Static forward-only DFS over strictly read-only ops: prove a conditional branch leads to return (177).
    const auto& c=m.code;
    bool visited[256]={};
    uint16_t stack_pc[64]; uint8_t stack_br[64];
    int sp=0; stack_pc[sp]=0; stack_br[sp]=0; ++sp;
    while(sp>0) {
        --sp;
        const size_t pc=stack_pc[sp];
        const uint8_t br=stack_br[sp];
        if(pc>=c.size() || visited[pc])continue;
        visited[pc]=true;
        const int op=c[pc];
        if(op==177) { if(br)return true; continue; }
        const int len=jvm_op_length(c,int(pc));
        if(len<=0 || pc+size_t(len)>c.size())continue;
        const bool cond=(op>=153&&op<=166)||op==198||op==199;
        if(cond || op==167) {
            const int dst=int(pc)+rs16(c.data()+pc+1);
            if(dst>int(pc) && dst<int(c.size()) && sp<62) {
                stack_pc[sp]=uint16_t(dst); stack_br[sp]=uint8_t(br || cond); ++sp;
            }
            if(cond && pc+size_t(len)<c.size() && sp<62) {
                stack_pc[sp]=uint16_t(pc+size_t(len)); stack_br[sp]=1; ++sp;
            }
            continue;
        }
        const bool ro=op<=8 || op==16 || op==17 || op==18 || op==19 || op==21 || op==25 ||
            (op>=26&&op<=29)||(op>=42&&op<=45)||op==46||(op>=50&&op<=54)||op==58||
            (op>=59&&op<=62)||(op>=75&&op<=78)||op==87||op==89||op==90||op==95||
            op==96||op==100||op==104||op==116||op==120||op==122||op==124||op==126||op==128||op==130||
            op==132||(op>=145&&op<=147)||op==178||op==180||op==190;
        if(ro && pc+size_t(len)<c.size() && sp<62) {
            stack_pc[sp]=uint16_t(pc+size_t(len)); stack_br[sp]=br; ++sp;
        }
    }
    return false;
#endif
}
// Strictly read-only evaluator for early-return void methods. Never mutates heap or statics;
// returns true ONLY upon reaching op=177 (return) without executing any write/invoke/alloc.
static bool execute_early_void_leaf(Method* m,const Value* args,int count,unsigned budget) {
    if(!m || m->early_void_kind!=1 || count<0 || count>8 || !budget)return false;
    const auto& code=m->code;
    Value locals[8]{};
    Value stack[10]{};
    for(int i=0;i<count;++i)locals[i]=args[i];
    int pc=0, sp=0;
    const unsigned cap=std::min<unsigned>(budget, 64u);
    heap_raw_ensure();
    const size_t hsz=g_heap_raw.size();
    for(unsigned step=0; step<cap; ++step) {
        if(pc<0 || size_t(pc)>=code.size())break;
        const uint8_t op=code[size_t(pc)];
        if(op==177) { ++m->early_void_ok; return true; }
        int next=pc+1;
        auto push=[&](const Value& v)->bool{ if(sp>=10)return false; stack[sp++]=v; return true; };
        if(op>=26 && op<=29) { if(!push(locals[op-26]))break; }
        else if(op>=42 && op<=45) { if(!push(locals[op-42]))break; }
        else if(op>=59 && op<=62) { if(sp<1)break; locals[op-59]=stack[--sp]; }
        else if(op>=75 && op<=78) { if(sp<1)break; locals[op-75]=stack[--sp]; }
        else switch(op) {
        case 0: break;
        case 1: if(!push(Value::of_ref(0)))return false; break;
        case 2:case 3:case 4:case 5:case 6:case 7:case 8:
            if(!push(Value::of_i(int(op)-3)))return false; break;
        case 16: if(size_t(pc+1)>=code.size()||!push(Value::of_i(int8_t(code[size_t(pc+1)]))))return false; next=pc+2; break;
        case 17: if(size_t(pc+2)>=code.size()||!push(Value::of_i(rs16(code.data()+pc+1))))return false; next=pc+3; break;
        case 18:case 19: {
            const int extra=op==18?1:2;
            if(size_t(pc+extra)>=code.size())goto bail;
            const unsigned idx=op==18?code[size_t(pc+1)]:ru16(code.data()+pc+1);
            const auto& cp=VMS_CL(g_classes)[size_t(m->class_id)].cp;
            if(idx>=cp.size()||(cp[idx].tag!=3&&cp[idx].tag!=4)||!push(Value::of_i(cp[idx].a)))goto bail;
            next=pc+1+extra; break;
        }
        case 21:case 25:
            if(size_t(pc+1)>=code.size()||code[size_t(pc+1)]>=8||!push(locals[code[size_t(pc+1)]]))goto bail;
            next=pc+2; break;
        case 54:case 58:
            if(sp<1||size_t(pc+1)>=code.size()||code[size_t(pc+1)]>=8)goto bail;
            locals[code[size_t(pc+1)]]=stack[--sp]; next=pc+2; break;
        case 87: if(sp<1)goto bail; --sp; break;
        case 89: if(sp<1||!push(stack[sp-1]))goto bail; break;
        case 90: { if(sp<2||sp>=10)goto bail; Value v=stack[sp-1],w=stack[sp-2]; stack[sp-2]=v; stack[sp-1]=w; stack[sp++]=v; break; }
        case 95: if(sp<2)goto bail; std::swap(stack[sp-1],stack[sp-2]); break;
        case 46:case 50:case 51:case 52:case 53: {
            if(sp<2)goto bail;
            const int r=stack[sp-2].ref, idx=stack[sp-1].i;
            if(r<=0||size_t(r)>=hsz||idx<0)goto bail;
            const auto& el=g_heap_raw[size_t(r)]->elems;
            if(size_t(idx)>=el.size())goto bail;
            Value v;
            switch(el.kind()) {
            case 'I': v=Value::of_i(el.get_int_fast(size_t(idx))); break;
            case 'B': case 'Z': v=Value::of_i(el.get_byte_fast(size_t(idx))); break;
            case 'S': v=Value::of_i(el.get_short_fast(size_t(idx))); break;
            case 'C': v=Value::of_i(el.get_char_fast(size_t(idx))); break;
            case 'R': v=Value::of_ref(el.get_ref_fast(size_t(idx))); break;
            default: goto bail;
            }
            stack[sp-2]=v; --sp; break;
        }
        case 190: {
            if(sp<1)goto bail;
            const int r=stack[sp-1].ref;
            if(r<=0||size_t(r)>=hsz)goto bail;
            stack[sp-1]=Value::of_i(int32_t(g_heap_raw[size_t(r)]->elems.size())); break;
        }
        case 96:case 100:case 104:case 120:case 122:case 124:case 126:case 128:case 130: {
            if(sp<2)goto bail;
            const int32_t a=stack[sp-2].i, b=stack[sp-1].i;
            int32_t v=0;
            switch(op) {
            case 96: v=int_bits(uint32_t(a)+uint32_t(b)); break;
            case 100: v=int_bits(uint32_t(a)-uint32_t(b)); break;
            case 104: v=int_bits(uint32_t(a)*uint32_t(b)); break;
            case 120: v=int_bits(uint32_t(a)<<(b&31)); break;
            case 122: v=a>>(b&31); break;
            case 124: v=int_bits(uint32_t(a)>>(b&31)); break;
            case 126: v=a&b; break;
            case 128: v=a|b; break;
            default: v=a^b; break;
            }
            stack[sp-2]=Value::of_i(v); --sp; break;
        }
        case 116: if(sp<1)goto bail; stack[sp-1]=Value::of_i(int_bits(0u-uint32_t(stack[sp-1].i))); break;
        case 132:
            if(size_t(pc+2)>=code.size()||code[size_t(pc+1)]>=8)goto bail;
            locals[code[size_t(pc+1)]].i=int_bits(uint32_t(locals[code[size_t(pc+1)]].i)+uint32_t(int32_t(int8_t(code[size_t(pc+2)]))));
            next=pc+3; break;
        case 145: if(sp<1)goto bail; stack[sp-1]=Value::of_i(int8_t(stack[sp-1].i)); break;
        case 146: if(sp<1)goto bail; stack[sp-1]=Value::of_i(uint16_t(stack[sp-1].i)); break;
        case 147: if(sp<1)goto bail; stack[sp-1]=Value::of_i(int16_t(stack[sp-1].i)); break;
        case 153:case 154:case 155:case 156:case 157:case 158:case 198:case 199: {
            if(sp<1||size_t(pc+2)>=code.size())goto bail;
            const int32_t v=op>=198?stack[--sp].ref:stack[--sp].i;
            const bool take=op==153||op==198?v==0:op==154||op==199?v!=0:op==155?v<0:op==156?v>=0:op==157?v>0:v<=0;
            const int dst=take?pc+rs16(code.data()+pc+1):pc+3;
            if(dst<=pc)goto bail;
            next=dst; break;
        }
        case 159:case 160:case 161:case 162:case 163:case 164:case 165:case 166: {
            if(sp<2||size_t(pc+2)>=code.size())goto bail;
            const int32_t a=op>=165?stack[sp-2].ref:stack[sp-2].i, b=op>=165?stack[sp-1].ref:stack[sp-1].i;
            sp-=2;
            const bool take=op==159||op==165?a==b:op==160||op==166?a!=b:op==161?a<b:op==162?a>=b:op==163?a>b:a<=b;
            const int dst=take?pc+rs16(code.data()+pc+1):pc+3;
            if(dst<=pc)goto bail;
            next=dst; break;
        }
        case 167: {
            if(size_t(pc+2)>=code.size())goto bail;
            const int dst=pc+rs16(code.data()+pc+1);
            if(dst<=pc)goto bail;
            next=dst; break;
        }
        case 178: {
            if(size_t(pc+2)>=code.size()||size_t(pc)>=m->quick.size())goto bail;
            const auto& q=m->quick[size_t(pc)];
            if(q.kind!=1||q.a<0||size_t(q.a)>=VMS_CL(g_classes).size()||q.b<0)goto bail;
            const auto& cls=VMS_CL(g_classes)[size_t(q.a)];
            if(cls.init_state!=2||size_t(q.b)>=cls.statics.size())goto bail;
            const Value& v=cls.statics[size_t(q.b)];
            if(v.is_long||!push(v))goto bail;
            next=pc+3; break;
        }
        case 180: {
            if(sp<1||size_t(pc+2)>=code.size()||size_t(pc)>=m->quick.size())goto bail;
            const auto& q=m->quick[size_t(pc)];
            if(q.kind!=1||q.b<0)goto bail;
            const int r=stack[sp-1].ref;
            if(r<=0||size_t(r)>=hsz)goto bail;
            const Obj& o=*g_heap_raw[size_t(r)];
            if(uint32_t(q.b)>=o.fast_fields_len)goto bail;
            const Value& v=o.fast_fields[size_t(q.b)];
            if(v.is_long)goto bail;
            stack[sp-1]=v; next=pc+3; break;
        }
        default: goto bail;
        }
        pc=next;
    }
bail:
    if(++m->early_void_fail>=16 && uint32_t(m->early_void_fail)>uint32_t(m->early_void_ok)*4u)
        m->early_void_kind=2;
    return false;
}
// Bounded, acyclic, staged-write leaf classifier (void or single-slot return).
// Every branch/switch must jump strictly forward; only pure read-leaf nested calls
// (executed strictly before any staged write) are allowed; no allocations, monitors,
// exceptions, or 64-bit (J/D) values are allowed.
static bool classify_write_leaf(const Method& m, bool allow_static = false) {
#ifdef J2ME_P61_PROF
    (void)m; (void)allow_static;
    return false;
#else
    const uint16_t mask = allow_static ? uint16_t(0x0020|0x0100|0x0400) : uint16_t(0x0008|0x0020|0x0100|0x0400);
    if (m.native || (m.flags & mask) || (allow_static && !(m.flags & 0x0008)) || !m.handlers.empty() ||
        m.code.empty() || m.code.size() > 160 || m.max_locals > 12 || m.max_stack > 12 ||
        m.desc.find('J') != std::string::npos || m.desc.find('D') != std::string::npos ||
        m.name == "<init>" || m.name == "<clinit>" || city_method_traced_name(&m)) return false;
    const size_t close = m.desc.find(')');
    if (close == std::string::npos || close + 1 >= m.desc.size()) return false;
    const char ret = m.desc[close + 1];
    int ret_op = -1;
    if (ret == 'V') ret_op = 177;
    else if (ret == 'F') ret_op = 174;
    else if (ret == 'L' || ret == '[') ret_op = 176;
    else if (ret == 'I' || ret == 'B' || ret == 'C' || ret == 'S' || ret == 'Z') ret_op = 172;
    else return false;
    if (m.name == "add" && m.desc == "(Ljava/util/TimerTask;)V") return false;
    if (m.class_id < 0 || size_t(m.class_id) >= VMS_CL(g_classes).size()) return false;
    const auto& owner = VMS_CL(g_classes)[size_t(m.class_id)];
    if (owner.trusted_m3g_gpu) return false;
    const auto& cp = owner.cp;
    bool start[160] = {};
    bool has_write = false, has_return = false;
    for (size_t pc = 0; pc < m.code.size();) {
        start[pc] = true;
        const int op = m.code[pc], len = jvm_op_length(m.code, int(pc));
        if (len <= 0 || pc + size_t(len) > m.code.size()) return false;
        const bool is_write = op == 179 || op == 181 || op == 79 || op == 81 || op == 83 || op == 84 || op == 85 || op == 86;
        if (is_write) has_write = true;
        if (op == ret_op) has_return = true;
        bool allowed =
            op <= 8 || (op >= 11 && op <= 13) || op == 16 || op == 17 || op == 18 || op == 19 ||
            op == 21 || op == 23 || op == 25 || (op >= 26 && op <= 29) || (op >= 34 && op <= 37) || (op >= 42 && op <= 45) ||
            op == 46 || op == 48 || (op >= 50 && op <= 54) || op == 56 || op == 58 ||
            (op >= 59 && op <= 62) || (op >= 67 && op <= 70) || (op >= 75 && op <= 78) ||
            op == 79 || op == 81 || op == 83 || op == 84 || op == 85 || op == 86 ||
            op == 87 || op == 89 || op == 90 || op == 91 || op == 92 || op == 95 ||
            op == 96 || op == 98 || op == 100 || op == 102 || op == 104 || op == 106 ||
            op == 108 || op == 110 || op == 112 || op == 116 || op == 118 ||
            op == 120 || op == 122 || op == 124 || op == 126 || op == 128 || op == 130 || op == 132 ||
            op == 134 || op == 139 || (op >= 145 && op <= 147) || op == 149 || op == 150 ||
            (op >= 153 && op <= 167) || op == 170 || op == 171 || op == ret_op ||
            op == 178 || op == 179 || op == 180 || op == 181 ||
            op == 190 || op == 198 || op == 199;
        if (!allowed && !r4::state.active && (op == 182 || op == 183 || op == 184) && size_t(pc) < m.quick.size()) {
            const Method* sub = nullptr;
            bool sub_static = false;
            const auto& q = m.quick[pc];
            if (op == 183 && q.kind == 3 && !(q.flags & 1) && q.argc <= 7) {
                sub = method_at((uint32_t(q.a) << 16) | uint32_t(q.b));
            } else if (op == 182 && q.kind == 4 && !(q.flags & 1) && !q.intrinsic && !q.library_intrinsic && q.vclass >= 0 && q.argc <= 7) {
                sub = method_at((uint32_t(q.va) << 16) | uint32_t(q.vb));
            } else if (op == 184 && q.kind == 3 && !(q.flags & 1) && q.a >= 0 && size_t(q.a) < VMS_CL(g_classes).size() &&
                       VMS_CL(g_classes)[size_t(q.a)].init_state == 2 && q.argc <= 8) {
                sub = method_at((uint32_t(q.a) << 16) | uint32_t(q.b));
                sub_static = true;
            }
            if (sub && sub != &m &&
                (classify_read_leaf_depth(*sub, 1, sub_static) || classify_extended_read_leaf(*sub, sub_static, 1)))
                allowed = true;
        }
        if (!allowed) return false;
        if (op == 178 || op == 179 || op == 180 || op == 181) {
            const unsigned idx = (unsigned(m.code[pc + 1]) << 8) | m.code[pc + 2];
            if (idx == 0 || idx >= cp.size() || cp[idx].tag != 9) return false;
            const int nti = cp[idx].b;
            if (nti <= 0 || size_t(nti) >= cp.size() || cp[size_t(nti)].tag != 12) return false;
            const int di = cp[size_t(nti)].b;
            if (di <= 0 || size_t(di) >= cp.size() || cp[size_t(di)].tag != 1) return false;
            const auto& fd = cp[size_t(di)].utf;
            if (fd.empty() || fd[0] == 'J' || fd[0] == 'D') return false;
        }
        pc += size_t(len);
    }
    if (!has_write || !has_return) return false;
    for (size_t pc = 0; pc < m.code.size();) {
        const int op = m.code[pc], len = jvm_op_length(m.code, int(pc));
        if ((op >= 153 && op <= 167) || op == 198 || op == 199) {
            const int target = int(pc) + rs16(m.code.data() + pc + 1);
            if (target <= int(pc) || target >= int(m.code.size()) || !start[target]) return false;
        } else if (op == 170 || op == 171) {
            const size_t base = (pc + 4) & ~size_t(3);
            if (base + 8 > m.code.size()) return false;
            const int def_t = int(pc) + jitr::s32(m.code.data() + base);
            if (def_t <= int(pc) || def_t >= int(m.code.size()) || !start[def_t]) return false;
            if (op == 170) {
                if (base + 12 > m.code.size()) return false;
                const int32_t lo = jitr::s32(m.code.data() + base + 4), hi = jitr::s32(m.code.data() + base + 8);
                if (hi < lo) return false;
                const int64_t cnt = int64_t(hi) - int64_t(lo) + 1;
                if (cnt <= 0 || size_t(cnt) > jitr::MaxSwitchCases || base + 12 + size_t(cnt) * 4 > m.code.size()) return false;
                for (int64_t k = 0; k < cnt; ++k) {
                    const int t = int(pc) + jitr::s32(m.code.data() + base + 12 + size_t(k) * 4);
                    if (t <= int(pc) || t >= int(m.code.size()) || !start[t]) return false;
                }
            } else {
                const int32_t np = jitr::s32(m.code.data() + base + 4);
                if (np < 0 || size_t(np) > jitr::MaxSwitchCases || base + 8 + size_t(np) * 8 > m.code.size()) return false;
                for (int32_t k = 0; k < np; ++k) {
                    const int t = int(pc) + jitr::s32(m.code.data() + base + 12 + size_t(k) * 8);
                    if (t <= int(pc) || t >= int(m.code.size()) || !start[t]) return false;
                }
            }
        }
        pc += size_t(len);
    }
    return true;
#endif
}
static bool write_leaf_has_cold_call(const Method& m) {
    if (r4::state.active || m.native || (m.flags & (0x0020 | 0x0100 | 0x0400)) || !m.handlers.empty() ||
        m.code.empty() || m.code.size() > 160 || m.max_locals > 12 || m.max_stack > 12 ||
        m.name == "<init>" || m.name == "<clinit>") return false;
    for (size_t pc = 0; pc < m.code.size(); ) {
        const int len = jvm_op_length(m.code, int(pc));
        if (len <= 0 || pc + size_t(len) > m.code.size()) return false;
        const int op = m.code[pc];
        if ((op == 182 || op == 183 || op == 184) && (pc >= m.quick.size() || m.quick[pc].kind == 0)) return true;
        pc += size_t(len);
    }
    return false;
}
// Staged-write leaf evaluator (void or single-slot return): buffers up to 16
// heap/static/array writes on the C++ stack with read-after-write forwarding,
// committing atomically ONLY at return (177/172/174/176). Any bail leaves ZERO mutations.
static bool execute_write_leaf(Method* m, const Value* args, int count, unsigned budget, Value& result, unsigned& executed) {
    executed = 0;
#ifdef J2ME_P61_PROF
    (void)m; (void)args; (void)count; (void)budget; (void)result;
    return false;
#else
    if (!m || count < 0 || count > 8 || !budget) return false;
    const bool is_static = (m->flags & 0x0008) != 0;
    if (!is_static && count < 1) return false;
    if (m->write_leaf_kind == 0 || m->write_leaf_kind == 3)
        m->write_leaf_kind = classify_write_leaf(*m, is_static) ? 1 : (write_leaf_has_cold_call(*m) ? 3 : 2);
    if (m->write_leaf_kind != 1) return false;
    if (m->class_id < 0 || size_t(m->class_id) >= VMS_CL(g_classes).size()) return false;
    if (VMS_CL(g_classes)[size_t(m->class_id)].init_state != 2) return false;
    const bool is_void = !m->desc.empty() && m->desc.back() == 'V';
    Value locals[12]{};
    Value stack[12]{};
    for (int i = 0; i < count; ++i) {
        if (args[i].is_long || args[i].l != 0 || args[i].ref < 0) return false;
        locals[i] = args[i];
    }
    struct PendingWrite {
        uint8_t kind;     // 1=field, 2=static, 3=array
        uint8_t arr_op;   // 79/81/83/84/85/86
        int32_t target;   // obj ref (field/array) or class id (static)
        int32_t index;    // field/static slot or array index
        Value val;
    };
    PendingWrite staged[16]{};
    int n_staged = 0;
    auto stage_write = [&](uint8_t kind, uint8_t arr_op, int32_t target, int32_t index, const Value& val) -> bool {
        for (int i = 0; i < n_staged; ++i) {
            if (staged[i].kind == kind && staged[i].target == target && staged[i].index == index) {
                staged[i].arr_op = arr_op;
                staged[i].val = val;
                return true;
            }
        }
        if (n_staged >= 16) return false;
        staged[n_staged++] = PendingWrite{kind, arr_op, target, index, val};
        return true;
    };
    auto find_staged = [&](uint8_t kind, int32_t target, int32_t index, Value& out) -> bool {
        for (int i = n_staged - 1; i >= 0; --i) {
            if (staged[i].kind == kind && staged[i].target == target && staged[i].index == index) {
                out = staged[i].val;
                return true;
            }
        }
        return false;
    };
    const auto& code = m->code;
    int pc = 0, sp = 0;
    const unsigned cap = std::min<unsigned>(budget, 192u);
    heap_raw_ensure();
    const size_t hsz = g_heap_raw.size();
    for (unsigned step = 0; step < cap; ++step) {
        if (pc < 0 || size_t(pc) >= code.size()) goto bail;
        const uint8_t op = code[size_t(pc)];
        if ((is_void && op == 177) || (!is_void && (op == 172 || op == 174 || op == 176))) {
            Value rv{};
            if (!is_void) {
                if (sp < 1) goto bail;
                rv = stack[sp - 1];
                if (rv.is_long || rv.l != 0 || rv.ref < 0) goto bail;
                if ((op == 172 || op == 174) && rv.ref != 0) goto bail;
                if (op == 176 && rv.i != 0) goto bail;
            }
            for (int i = 0; i < n_staged; ++i) {
                const auto& w = staged[i];
                if (w.kind == 1) {
                    g_heap_raw[size_t(w.target)]->fast_fields[size_t(w.index)] = w.val;
                } else if (w.kind == 2) {
                    VMS_CL(g_classes)[size_t(w.target)].statics[size_t(w.index)] = w.val;
                } else {
                    store_array_element(*g_heap_raw[size_t(w.target)], size_t(w.index), w.arr_op, w.val);
                }
            }
            result = rv;
            executed = step + 1u;
            ++m->write_leaf_calls;
            return true;
        }
        int next = pc + 1;
        auto push = [&](const Value& v) -> bool { if (sp >= 12) return false; stack[sp++] = v; return true; };
        if (op >= 26 && op <= 29) { if (!push(locals[op - 26])) goto bail; }
        else if (op >= 34 && op <= 37) { if (!push(locals[op - 34])) goto bail; }
        else if (op >= 42 && op <= 45) { if (!push(locals[op - 42])) goto bail; }
        else if (op >= 59 && op <= 62) { if (sp < 1) goto bail; locals[op - 59] = stack[--sp]; }
        else if (op >= 67 && op <= 70) { if (sp < 1) goto bail; locals[op - 67] = stack[--sp]; }
        else if (op >= 75 && op <= 78) { if (sp < 1) goto bail; locals[op - 75] = stack[--sp]; }
        else switch (op) {
        case 0: break;
        case 1: if (!push(Value::of_ref(0))) goto bail; break;
        case 2: case 3: case 4: case 5: case 6: case 7: case 8:
            if (!push(Value::of_i(int(op) - 3))) goto bail; break;
        case 11: if (!push(Value::of_i(f_bits(0.0f)))) goto bail; break;
        case 12: if (!push(Value::of_i(f_bits(1.0f)))) goto bail; break;
        case 13: if (!push(Value::of_i(f_bits(2.0f)))) goto bail; break;
        case 16: if (size_t(pc + 1) >= code.size() || !push(Value::of_i(int8_t(code[size_t(pc + 1)])))) goto bail; next = pc + 2; break;
        case 17: if (size_t(pc + 2) >= code.size() || !push(Value::of_i(rs16(code.data() + pc + 1)))) goto bail; next = pc + 3; break;
        case 18: case 19: {
            const int extra = op == 18 ? 1 : 2;
            if (size_t(pc + extra) >= code.size()) goto bail;
            const unsigned idx = op == 18 ? code[size_t(pc + 1)] : ru16(code.data() + pc + 1);
            const auto& cp = VMS_CL(g_classes)[size_t(m->class_id)].cp;
            if (idx >= cp.size() || (cp[idx].tag != 3 && cp[idx].tag != 4) || !push(Value::of_i(cp[idx].a))) goto bail;
            next = pc + 1 + extra; break;
        }
        case 21: case 23: case 25:
            if (size_t(pc + 1) >= code.size() || code[size_t(pc + 1)] >= 12 || !push(locals[code[size_t(pc + 1)]])) goto bail;
            next = pc + 2; break;
        case 54: case 56: case 58:
            if (sp < 1 || size_t(pc + 1) >= code.size() || code[size_t(pc + 1)] >= 12) goto bail;
            locals[code[size_t(pc + 1)]] = stack[--sp]; next = pc + 2; break;
        case 87: if (sp < 1) goto bail; --sp; break;
        case 89: if (sp < 1 || !push(stack[sp - 1])) goto bail; break;
        case 90: { if (sp < 2 || sp >= 12) goto bail; Value v = stack[sp - 1], w = stack[sp - 2]; stack[sp - 2] = v; stack[sp - 1] = w; stack[sp++] = v; break; }
        case 91: { if (sp < 3 || sp >= 12) goto bail; Value v = stack[sp - 1], w = stack[sp - 2], u = stack[sp - 3]; stack[sp - 3] = v; stack[sp - 2] = u; stack[sp - 1] = w; stack[sp++] = v; break; }
        case 92: { if (sp < 2 || sp + 2 > 12) goto bail; Value a = stack[sp - 1], b = stack[sp - 2]; stack[sp++] = b; stack[sp++] = a; break; }
        case 95: if (sp < 2) goto bail; std::swap(stack[sp - 1], stack[sp - 2]); break;
        case 46: case 48: case 50: case 51: case 52: case 53: {
            if (sp < 2) goto bail;
            const int r = stack[sp - 2].ref, idx = stack[sp - 1].i;
            if (r <= 0 || size_t(r) >= hsz || idx < 0) goto bail;
            const Obj& arr = *g_heap_raw[size_t(r)];
            if (!arr.is_array || size_t(idx) >= arr.elems.size()) goto bail;
            const char k = arr.elems.kind();
            const bool kind_ok = (op == 46 && k == 'I') || (op == 48 && k == 'F') || (op == 50 && k == 'R') ||
                (op == 51 && (k == 'B' || k == 'Z')) || (op == 52 && k == 'C') || (op == 53 && k == 'S');
            if (!kind_ok) goto bail;
            Value v;
            if (!find_staged(3, r, idx, v)) {
                switch (k) {
                case 'I': case 'F': v = Value::of_i(arr.elems.get_int_fast(size_t(idx))); break;
                case 'B': case 'Z': v = Value::of_i(arr.elems.get_byte_fast(size_t(idx))); break;
                case 'S': v = Value::of_i(arr.elems.get_short_fast(size_t(idx))); break;
                case 'C': v = Value::of_i(arr.elems.get_char_fast(size_t(idx))); break;
                case 'R': v = Value::of_ref(arr.elems.get_ref_fast(size_t(idx))); break;
                default: goto bail;
                }
            }
            stack[sp - 2] = v; --sp; break;
        }
        case 79: case 81: case 83: case 84: case 85: case 86: {
            if (sp < 3) goto bail;
            const Value raw = stack[sp - 1];
            const int idx = stack[sp - 2].i, r = stack[sp - 3].ref;
            sp -= 3;
            if (r <= 0 || size_t(r) >= hsz || idx < 0 || raw.is_long || raw.l != 0 || raw.ref < 0) goto bail;
            const Obj& arr = *g_heap_raw[size_t(r)];
            if (!arr.is_array || size_t(idx) >= arr.elems.size()) goto bail;
            const char k = arr.elems.kind();
            Value norm;
            if (op == 79) { if (k != 'I') goto bail; norm = Value::of_i(raw.i); }
            else if (op == 81) { if (k != 'F') goto bail; norm = Value::of_i(raw.i); }
            else if (op == 84) {
                if (k != 'B' && k != 'Z') goto bail;
                const uint32_t bits = uint32_t(raw.i);
                norm = Value::of_i(k == 'Z' ? int32_t(bits & 1u) : int32_t(bits & 0x7fu) - int32_t(bits & 0x80u));
            } else if (op == 85) { if (k != 'C') goto bail; norm = Value::of_i(int32_t(uint32_t(raw.i) & 0xffffu)); }
            else if (op == 86) {
                if (k != 'S') goto bail;
                const uint32_t bits = uint32_t(raw.i);
                norm = Value::of_i(int32_t(bits & 0x7fffu) - int32_t(bits & 0x8000u));
            } else { // op == 83 (aastore)
                if (k != 'R' || raw.i != 0) goto bail;
                if (raw.ref != 0) {
                    if (size_t(raw.ref) >= hsz) goto bail;
                    int32_t ecls = arr.array_elem_cls;
                    if (ecls == -1) ecls = resolve_array_elem_cls_fast(arr.array_desc);
                    if (ecls != -2) {
                        if (ecls < 0) goto bail;
                        const Obj& vo = *g_heap_raw[size_t(raw.ref)];
                        if (vo.is_array || vo.cls < 0 || size_t(vo.cls) >= VMS_CL(g_classes).size()) goto bail;
                        if (vo.cls != ecls && !class_assignable(vo.cls, ecls)) goto bail;
                    }
                }
                norm = Value::of_ref(raw.ref);
            }
            if (!stage_write(3, op, r, idx, norm)) goto bail;
            break;
        }
        case 190: {
            if (sp < 1) goto bail;
            const int r = stack[sp - 1].ref;
            if (r <= 0 || size_t(r) >= hsz || !g_heap_raw[size_t(r)]->is_array) goto bail;
            stack[sp - 1] = Value::of_i(int32_t(g_heap_raw[size_t(r)]->elems.size())); break;
        }
        case 96: case 100: case 104: case 108: case 112: case 120: case 122: case 124: case 126: case 128: case 130: {
            if (sp < 2) goto bail;
            const int32_t a = stack[sp - 2].i, b = stack[sp - 1].i;
            int32_t v = 0;
            switch (op) {
            case 96: v = int_bits(uint32_t(a) + uint32_t(b)); break;
            case 100: v = int_bits(uint32_t(a) - uint32_t(b)); break;
            case 104: v = int_bits(uint32_t(a) * uint32_t(b)); break;
            case 108: if (b == 0) goto bail; v = (a == INT32_MIN && b == -1) ? INT32_MIN : (a / b); break;
            case 112: if (b == 0) goto bail; v = (a == INT32_MIN && b == -1) ? 0 : (a % b); break;
            case 120: v = int_bits(uint32_t(a) << (b & 31)); break;
            case 122: v = a >> (b & 31); break;
            case 124: v = int_bits(uint32_t(a) >> (b & 31)); break;
            case 126: v = a & b; break;
            case 128: v = a | b; break;
            default: v = a ^ b; break;
            }
            stack[sp - 2] = Value::of_i(v); --sp; break;
        }
        case 98: case 102: case 106: case 110: {
            if (sp < 2) goto bail;
            const float a = bits_f(stack[sp - 2].i), b = bits_f(stack[sp - 1].i);
            const float r = op == 98 ? (a + b) : op == 102 ? (a - b) : op == 106 ? (a * b) : (a / b);
            stack[sp - 2] = Value::of_i(f_bits(r)); --sp; break;
        }
        case 116: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(int_bits(0u - uint32_t(stack[sp - 1].i))); break;
        case 118: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(f_bits(-bits_f(stack[sp - 1].i))); break;
        case 132:
            if (size_t(pc + 2) >= code.size() || code[size_t(pc + 1)] >= 12) goto bail;
            locals[code[size_t(pc + 1)]].i = int_bits(uint32_t(locals[code[size_t(pc + 1)]].i) + uint32_t(int32_t(int8_t(code[size_t(pc + 2)]))));
            next = pc + 3; break;
        case 134: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(f_bits(float(stack[sp - 1].i))); break;
        case 139: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(java_fp_integer<int32_t>(bits_f(stack[sp - 1].i))); break;
        case 145: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(int8_t(stack[sp - 1].i)); break;
        case 146: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(uint16_t(stack[sp - 1].i)); break;
        case 147: if (sp < 1) goto bail; stack[sp - 1] = Value::of_i(int16_t(stack[sp - 1].i)); break;
        case 149: case 150: {
            if (sp < 2) goto bail;
            const float a = bits_f(stack[sp - 2].i), b = bits_f(stack[sp - 1].i);
            const int32_t res = (a > b) ? 1 : (a == b) ? 0 : (a < b) ? -1 : (op == 150 ? 1 : -1);
            stack[sp - 2] = Value::of_i(res); --sp; break;
        }
        case 153: case 154: case 155: case 156: case 157: case 158: case 198: case 199: {
            if (sp < 1 || size_t(pc + 2) >= code.size()) goto bail;
            const int32_t v = op >= 198 ? stack[--sp].ref : stack[--sp].i;
            const bool take = op == 153 || op == 198 ? v == 0 : op == 154 || op == 199 ? v != 0 : op == 155 ? v < 0 : op == 156 ? v >= 0 : op == 157 ? v > 0 : v <= 0;
            const int dst = take ? pc + rs16(code.data() + pc + 1) : pc + 3;
            if (dst <= pc) goto bail;
            next = dst; break;
        }
        case 159: case 160: case 161: case 162: case 163: case 164: case 165: case 166: {
            if (sp < 2 || size_t(pc + 2) >= code.size()) goto bail;
            const int32_t a = op >= 165 ? stack[sp - 2].ref : stack[sp - 2].i, b = op >= 165 ? stack[sp - 1].ref : stack[sp - 1].i;
            sp -= 2;
            const bool take = op == 159 || op == 165 ? a == b : op == 160 || op == 166 ? a != b : op == 161 ? a < b : op == 162 ? a >= b : op == 163 ? a > b : a <= b;
            const int dst = take ? pc + rs16(code.data() + pc + 1) : pc + 3;
            if (dst <= pc) goto bail;
            next = dst; break;
        }
        case 167: {
            if (size_t(pc + 2) >= code.size()) goto bail;
            const int dst = pc + rs16(code.data() + pc + 1);
            if (dst <= pc) goto bail;
            next = dst; break;
        }
        case 170: {
            if (sp < 1) goto bail;
            const int32_t key = stack[--sp].i;
            const size_t base = (size_t(pc) + 4) & ~size_t(3);
            if (base + 12 > code.size()) goto bail;
            const int32_t def_off = jitr::s32(code.data() + base);
            const int32_t lo = jitr::s32(code.data() + base + 4);
            const int32_t hi = jitr::s32(code.data() + base + 8);
            int32_t off = def_off;
            if (key >= lo && key <= hi) {
                const size_t idx_off = base + 12 + size_t(int64_t(key) - lo) * 4;
                if (idx_off + 4 > code.size()) goto bail;
                off = jitr::s32(code.data() + idx_off);
            }
            const int dst = pc + off;
            if (dst <= pc || size_t(dst) >= code.size()) goto bail;
            next = dst; break;
        }
        case 171: {
            if (sp < 1) goto bail;
            const int32_t key = stack[--sp].i;
            const size_t base = (size_t(pc) + 4) & ~size_t(3);
            if (base + 8 > code.size()) goto bail;
            int32_t off = jitr::s32(code.data() + base);
            const int32_t np = jitr::s32(code.data() + base + 4);
            if (np < 0 || base + 8 + size_t(np) * 8 > code.size()) goto bail;
            int32_t lo = 0, hi = np - 1;
            while (lo <= hi) {
                const int32_t mid = lo + ((hi - lo) >> 1);
                const int32_t mk = jitr::s32(code.data() + base + 8 + size_t(mid) * 8);
                if (mk == key) { off = jitr::s32(code.data() + base + 12 + size_t(mid) * 8); break; }
                if (mk < key) lo = mid + 1; else hi = mid - 1;
            }
            const int dst = pc + off;
            if (dst <= pc || size_t(dst) >= code.size()) goto bail;
            next = dst; break;
        }
        case 182: case 183: case 184: {
            if (n_staged != 0 || r4::state.active || size_t(pc + 2) >= code.size() || size_t(pc) >= m->quick.size()) goto bail;
            const auto& q = m->quick[size_t(pc)];
            if ((q.flags & 1) || q.intrinsic || q.library_intrinsic) goto bail;
            Method* sub = nullptr;
            int need = 0;
            if (op == 184) {
                if (q.kind != 3 || q.a < 0 || size_t(q.a) >= VMS_CL(g_classes).size() ||
                    VMS_CL(g_classes)[size_t(q.a)].init_state != 2 || q.argc > 8) goto bail;
                sub = method_at((uint32_t(q.a) << 16) | uint32_t(q.b));
                need = int(q.argc);
            } else if (op == 183) {
                if (q.kind != 3 || q.argc > 7) goto bail;
                sub = method_at((uint32_t(q.a) << 16) | uint32_t(q.b));
                need = int(q.argc) + 1;
            } else {
                if (q.kind != 4 || q.vclass < 0 || q.argc > 7) goto bail;
                sub = method_at((uint32_t(q.va) << 16) | uint32_t(q.vb));
                need = int(q.argc) + 1;
            }
            if (!sub || sub == m || sp < need || need > 8) goto bail;
            if (op != 184) {
                const int r = stack[sp - need].ref;
                if (r <= 0 || size_t(r) >= hsz) goto bail;
                const Obj& o = *g_heap_raw[size_t(r)];
                if (o.is_array || o.cls < 0) goto bail;
                if (op == 182 && o.cls != q.vclass) goto bail;
            }
            const unsigned sub_budget = cap > step + 1u ? (cap - step - 1u) : 0u;
            if (sub_budget < 2) goto bail;
            Value sub_args[8]{};
            for (int i = 0; i < need; ++i) sub_args[i] = stack[sp - need + i];
            Value sub_res{};
            unsigned sub_exec = 0;
            if (!execute_read_leaf(sub, sub_args, need, sub_budget, sub_res, sub_exec)) goto bail;
            if (sub_res.is_long || sub_res.l != 0 || sub_res.ref < 0) goto bail;
            if (step + sub_exec >= cap) goto bail;
            sp -= need;
            if (!push(sub_res)) goto bail;
            step += sub_exec;
            next = pc + 3; break;
        }
        case 178: {
            if (size_t(pc + 2) >= code.size() || size_t(pc) >= m->quick.size()) goto bail;
            const auto& q = m->quick[size_t(pc)];
            if (q.kind != 1 || q.a < 0 || size_t(q.a) >= VMS_CL(g_classes).size() || q.b < 0) goto bail;
            const auto& cls = VMS_CL(g_classes)[size_t(q.a)];
            if (cls.init_state != 2 || size_t(q.b) >= cls.statics.size()) goto bail;
            Value v;
            if (!find_staged(2, q.a, q.b, v)) v = cls.statics[size_t(q.b)];
            if (v.is_long || v.l != 0 || v.ref < 0 || !push(v)) goto bail;
            next = pc + 3; break;
        }
        case 179: {
            if (sp < 1 || size_t(pc + 2) >= code.size() || size_t(pc) >= m->quick.size()) goto bail;
            const auto& q = m->quick[size_t(pc)];
            if (q.kind != 1 || q.a < 0 || size_t(q.a) >= VMS_CL(g_classes).size() || q.b < 0) goto bail;
            const auto& cls = VMS_CL(g_classes)[size_t(q.a)];
            if (cls.init_state != 2 || size_t(q.b) >= cls.statics.size()) goto bail;
            if (counter_gate_watched_static(q.a, q.b)) goto bail;
            const Value v = stack[--sp];
            if (v.is_long || v.l != 0 || v.ref < 0) goto bail;
            if (!stage_write(2, 0, q.a, q.b, v)) goto bail;
            next = pc + 3; break;
        }
        case 180: {
            if (sp < 1 || size_t(pc + 2) >= code.size() || size_t(pc) >= m->quick.size()) goto bail;
            const auto& q = m->quick[size_t(pc)];
            if (q.kind != 1 || q.b < 0) goto bail;
            const int r = stack[sp - 1].ref;
            if (r <= 0 || size_t(r) >= hsz) goto bail;
            const Obj& o = *g_heap_raw[size_t(r)];
            if (o.is_array || uint32_t(q.b) >= o.fast_fields_len) goto bail;
            Value v;
            if (!find_staged(1, r, q.b, v)) v = o.fast_fields[size_t(q.b)];
            if (v.is_long || v.l != 0 || v.ref < 0) goto bail;
            stack[sp - 1] = v; next = pc + 3; break;
        }
        case 181: {
            if (sp < 2 || size_t(pc + 2) >= code.size() || size_t(pc) >= m->quick.size()) goto bail;
            if (pc == 63 && VMS_EXEC(g_exec_ctx).paint_schedule_owner) goto bail;
            const auto& q = m->quick[size_t(pc)];
            if (q.kind != 1 || q.b < 0) goto bail;
            const Value v = stack[sp - 1];
            const int r = stack[sp - 2].ref;
            sp -= 2;
            if (r <= 0 || size_t(r) >= hsz || v.is_long || v.l != 0 || v.ref < 0) goto bail;
            const Obj& o = *g_heap_raw[size_t(r)];
            if (o.is_array || o.indexed_key || uint32_t(q.b) >= o.fast_fields_len) goto bail;
            if (!stage_write(1, 0, r, q.b, v)) goto bail;
            next = pc + 3; break;
        }
        default: goto bail;
        }
        pc = next;
    }
bail:
    ++m->write_leaf_fallbacks;
    return false;
#endif
}
static bool execute_write_leaf(Method* m, const Value* args, int count, unsigned budget, unsigned& executed) {
    Value unused{};
    return execute_write_leaf(m, args, count, budget, unused, executed);
}
