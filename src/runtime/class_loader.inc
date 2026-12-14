// Class loading, layout and reviewed-library binding boundary.
// Included once by the runtime composition unit; not a standalone TU.
static void layout_class(int id) {
    Class& c = VMS_CL(g_classes)[id];
    int slot = c.super_id >= 0 ? VMS_CL(g_classes)[c.super_id].instance_fields : 0, sslot = 0;
    for (auto& f : c.fields) {
        f.owner = id;
        f.is_static = (f.flags & 0x0008) != 0;
        f.slot = f.is_static ? sslot++ : slot++;
    }
    c.instance_fields = slot;
    vm_type::seal(VMS_CL(g_classes),id);
    const Class* parent=c.super_id>=0?&VMS_CL(g_classes)[c.super_id]:nullptr;
    c.instance_plan=slot<=64&&(!parent||parent->instance_plan);
    c.instance_thread=c.name=="java/lang/Thread"||(parent&&parent->instance_thread);
    c.instance_wide_mask=parent?parent->instance_wide_mask:0;
    if(c.instance_plan)for(const auto& f:c.fields)
        if(!f.is_static&&(f.desc=="J"||f.desc=="D"))c.instance_wide_mask|=uint64_t(1)<<f.slot;
    c.statics.assign(sslot, Value{});
    for (const auto& f : c.fields) if (f.is_static && (f.desc == "J" || f.desc == "D")) c.statics[f.slot] = Value::of_l(0);
}
enum class ClassLoadMode { Required, Optional, Snapshot };
static int load_class_bytes(const std::string& name, const std::vector<uint8_t>& data, ClassLoadMode mode);
// M4: reject filesystem classpath traversal only. JAR map lookup is unchanged.
static bool classpath_fs_unsafe(const std::string& name) {
    if (name.empty()) return true;
    if (name[0] == '/' || name[0] == '\\') return true;
    if (name.size() >= 2 && name[1] == ':' &&
        ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= 'a' && name[0] <= 'z')))
        return true;
    size_t i = 0;
    for (;;) {
        size_t j = name.find_first_of("/\\", i);
        if (j == std::string::npos) j = name.size();
        if (j == i) return true;
        if (j - i == 2 && name[i] == '.' && name[i + 1] == '.') return true;
        if (j == name.size()) return false;
        i = j + 1;
    }
}
static int load_class_file(const std::string& name, ClassLoadMode mode) {
    const auto loaded = VMS_CL(g_class_index).find(name);
    if (loaded != VMS_CL(g_class_index).end()) {
        if (mode == ClassLoadMode::Snapshot && VMS_CL(g_classes)[loaded->second].instance_fields < 0) return -1;
        return loaded->second;
    }
    // Keep an owned reference while parsing: a failed binding may invalidate the store.
    if(auto sealed=m3g_gpu_bridge::sealed_class_bytes(name))return load_class_bytes(name,*sealed,mode);
    if (!classpath_fs_unsafe(name)) {
        for (const auto& dir : VMS_CL(g_classpath)) {
            std::ifstream in(dir + "/" + name + ".class", std::ios::binary);
            if (!in) continue;
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
            return load_class_bytes(name, data, mode);
        }
    }
    auto it = VMS_CL(g_jar_files).find(name + ".class");
    if (it != VMS_CL(g_jar_files).end()) return load_class_bytes(name, it->second, mode);
    const bool damaged = p125_known_bad(name + ".class", "class");
    if (mode != ClassLoadMode::Required) return -1;
    if (damaged) die("class entry damaged: " + name + ".class (ZIP CRC mismatch, entry excluded)");
    std::string have;
    int shown = 0;
    for (auto& kv : VMS_CL(g_jar_files)) {
        if (shown++ >= 8) { have += ",..."; break; }
        if (!have.empty()) have += ",";
        have += kv.first;
    }
    die("class not found: " + name + " jar=[" + have + "]");
    return -1;
}
static int load_class_file(const std::string& name, bool fatal) {
    return load_class_file(name, fatal ? ClassLoadMode::Required : ClassLoadMode::Optional);
}
static int ensure_class(const std::string& name) { return load_class_file(name); }
static int load_class_bytes(const std::string& name, const std::vector<uint8_t>& data, ClassLoadMode mode) {
    const bool snapshot = mode == ClassLoadMode::Snapshot;
    auto fail = [&](const std::string& error) {
        if (!snapshot) die(error);
        return -1;
    };
    auto truncated = [&]() { return fail("truncated " + name); };
    if (data.size() < 10 || ru32(data.data()) != 0xCAFEBABE) return fail("bad class " + name);
    size_t p = 8;
    bool valid = true;
    auto take = [&](size_t n) -> const uint8_t* {
        if (!valid || n > data.size() - p) { valid = false; return nullptr; }
        const auto* bytes = data.data() + p;
        p += n;
        return bytes;
    };
    auto u1 = [&]() { const auto* bytes = take(1); return bytes ? *bytes : uint8_t(0); };
    auto u2 = [&]() { const auto* bytes = take(2); return bytes ? ru16(bytes) : uint16_t(0); };
    auto u4 = [&]() { const auto* bytes = take(4); return bytes ? ru32(bytes) : uint32_t(0); };
    int cp_count = u2();
    std::vector<CpEntry> cp(cp_count);
    for (int i = 1; i < cp_count; ++i) {
        CpEntry e; e.tag = u1();
        if (!valid) return truncated();
        switch (e.tag) {
        case 7: case 8: case 16: case 19: case 20: e.a = u2(); break;
        case 3: case 4: e.a = (int32_t)u4(); break;
        case 5: case 6: e.l = int64_t(uint64_t(u4()) << 32); e.l |= u4(); break;
        case 9: case 10: case 11: case 12: case 17: case 18: e.a = u2(); e.b = u2(); break;
        case 15: u1(); e.a = u2(); break;
        case 1: {
            const int len = u2();
            const auto* bytes = take(len);
            if (!bytes) return truncated();
            // CONSTANT_Utf8 uses modified UTF-8: normalize its encoded NUL to
            // the same internal byte used by char[] and decoded byte[] strings.
            e.utf.reserve(len);
            for (int n = 0; n < len; ++n) {
                if (bytes[n] == 0xc0 && n+1 < len && bytes[n+1] == 0x80) {
                    e.utf.push_back('\0'); ++n;
                } else e.utf.push_back((char)bytes[n]);
            }
            break;
        }
        default: return fail("cp tag " + std::to_string(e.tag) + " in " + name);
        }
        if (!valid) return truncated();
        cp[i] = e;
        if (e.tag == 5 || e.tag == 6) ++i;
    }
    uint16_t class_flags = u2();
    int this_idx = u2(), super_idx = u2();
    int ifc = u2();
    std::vector<int> iface_cp(ifc);
    for (int i = 0; i < ifc; ++i) iface_cp[i] = u2();
    const CpEntry empty{};
    auto entry = [&](const std::vector<CpEntry>& pool, int i) -> const CpEntry& {
        if (i <= 0 || size_t(i) >= pool.size()) { valid = false; return empty; }
        return pool[i];
    };
    auto class_name = [&](const std::vector<CpEntry>& pool, int i) -> const std::string& {
        return entry(pool, entry(pool, i).a).utf;
    };
    std::string this_name = class_name(cp, this_idx);
    if (!valid) return truncated();
    int id = (int)VMS_CL(g_classes).size();
    VMS_CL(g_classes).push_back(Class{});
    VMS_CL(g_class_index)[this_name] = id;
    VMS_CL(g_class_index)[name] = id;
    VMS_CL(g_classes)[id].name = this_name; VMS_CL(g_classes)[id].flags = class_flags;
    VMS_CL(g_classes)[id].cp = std::move(cp);
    // Preflight can discard incomplete private metadata, and rejects cycles
    // through a class whose superclass/interface layout is still being loaded.
    if (snapshot) VMS_CL(g_classes)[id].instance_fields = -1;
    auto& pool = VMS_CL(g_classes)[id].cp;
    auto pool_utf = [&](int i) -> const std::string& { return entry(pool, i).utf; };
    auto load_dependency = [&](int i) {
        const auto& dependency = class_name(pool, i);
        if (!valid) return truncated();
        return load_class_file(dependency, snapshot ? ClassLoadMode::Snapshot : ClassLoadMode::Required);
    };
    if (super_idx) {
        const int super = load_dependency(super_idx);
        if (super < 0) return -1;
        VMS_CL(g_classes)[id].super_id = super;
    }
    for (int ix : iface_cp) {
        const int interface_id = load_dependency(ix);
        if (interface_id < 0) return -1;
        VMS_CL(g_classes)[id].interfaces.push_back(interface_id);
    }
    int fc = u2();
    for (int i = 0; i < fc; ++i) {
        Field f; f.flags = u2(); f.name = pool_utf(u2()); f.desc = pool_utf(u2());
        int ac = u2();
        for (int a = 0; a < ac; ++a) {
            const auto& attribute = pool_utf(u2());
            const uint32_t len = u4();
            if (!valid) return truncated();
            const size_t attr_end = p + std::min<size_t>(len, data.size() - p);
            if (attribute == "ConstantValue" && len >= 2) {
                if (attr_end - p < 2) return truncated();
                f.const_idx = ru16(&data[p]);
            }
            p = attr_end;
        }
        if (!valid) return truncated();
        VMS_CL(g_classes)[id].fields.push_back(f);
    }
    int mc = u2();
    for (int i = 0; i < mc; ++i) {
        Method m; m.flags = u2(); m.name = pool_utf(u2()); m.desc = pool_utf(u2());
        m.native = (m.flags & 0x0100) != 0; m.class_id = id;
        int ac = u2();
        for (int a = 0; a < ac; ++a) {
            const auto& attribute = pool_utf(u2());
            const uint32_t len = u4();
            if (!valid) return truncated();
            const size_t attr_end = p + std::min<size_t>(len, data.size() - p);
            if (attribute == "Code" && len >= 8) {
                if (attr_end - p < 8) return truncated();
                size_t q = p;
                m.max_stack = ru16(&data[q]);
                m.max_locals = ru16(&data[q + 2]);
                uint32_t clen = ru32(&data[q + 4]);
                if (clen > attr_end - (q + 8)) return truncated();
                m.code.assign(data.begin() + q + 8, data.begin() + q + 8 + clen);
                size_t hq = q + 8 + clen;
                if (attr_end - hq >= 2) {
                    int elen = ru16(&data[hq]); hq += 2;
                    for (int e = 0; e < elen && attr_end - hq >= 8; ++e) {
                        Handler h;
                        h.start = ru16(&data[hq]); h.end = ru16(&data[hq + 2]);
                        h.pc = ru16(&data[hq + 4]); h.catch_cp = ru16(&data[hq + 6]);
                        m.handlers.push_back(h); hq += 8;
                    }
                }
            }
            p = attr_end;
        }
        if (!valid) return truncated();
        VMS_CL(g_classes)[id].methods.push_back(std::move(m));
    }
    if (!valid) return truncated();
    layout_class(id);
    bind_library_layout(id, data);
#if J2ME_OPT_DEADLINE_YIELD60
    bind_deadline_console_api(id,data);
#endif
    m3g_gpu_bridge::bind_class(id, data, name);
    // Pins API implementation identity, not a game/JAR whitelist.
    const char* startup_sha=nullptr;
    if(name=="javax/microedition/midlet/MIDlet")startup_sha="027f3c7d5971b2aea16f6612c2a2e6c917ec673afe5cd192256328d00215303e";
    else if(name=="javax/microedition/midlet/MIDlet$StartTask")startup_sha="cbf1e1cbc4080282ad041b60fbd5a5864fc452c0858c095ab671b59b9dc52b4f";
    else if(name=="java/lang/Thread")startup_sha="b3f27b5146070f650030e25a5e80d0089c8387ee6a7917ec388052b0f5ab217a";
    VMS_CL(g_classes)[id].trusted_startup_api=startup_sha && VMS_CL(g_classes)[id].name==name && rms_jar_identity(data.data(),data.size())==startup_sha;
    Class& c = VMS_CL(g_classes)[id];
    if (m3g_gpu_bridge::trusted_class(id,"javax/microedition/media/Manager")) {
        auto* factory=find_method(id,"createPlayer","(Ljava/io/InputStream;Ljava/lang/String;)Ljavax/microedition/media/Player;",false);
        if (factory) factory->mmapi_stream_factory=true;
    }
    for (auto& f : c.fields) if (f.is_static && f.const_idx > 0 && f.const_idx < (int)c.cp.size()) {
        const CpEntry& e = c.cp[f.const_idx];
        if (e.tag == 3 || e.tag == 4) c.statics[f.slot] = Value::of_i(e.a);
        else if (e.tag == 5 || e.tag == 6) c.statics[f.slot] = Value::of_l(e.l);
        else if (e.tag == 8) {
            if (snapshot) {
                // The saved heap and statics supply the actual literal when
                // applied. Only verify the dependencies needed to load it.
                if (e.a <= 0 || size_t(e.a) >= c.cp.size() || c.cp[e.a].tag != 1) return -1;
                const int roots = load_class_file(kLiteralRootsClass, mode);
                if (roots < 0 || load_class_file("java/lang/String", mode) < 0) return -1;
                const Field* field = find_field(roots, "roots", "[Ljava/lang/String;");
                if (!field || !field->is_static) return -1;
            } else c.statics[f.slot] = Value::of_ref(literal_string(cp_utf(c, e.a)));
        }
    }
    if(native_gesture::state.certified>=0)native_gesture_reset();
    return id;
}
