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
    c.statics.assign(sslot, Value{});
    for (const auto& f : c.fields) if (f.is_static && (f.desc == "J" || f.desc == "D")) c.statics[f.slot] = Value::of_l(0);
}
static int load_class_bytes(const std::string& name, const std::vector<uint8_t>& data);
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
static int load_class_file(const std::string& name, bool fatal) {
    if (VMS_CL(g_class_index).count(name)) return VMS_CL(g_class_index)[name];
    // Keep an owned reference while parsing: a failed binding may invalidate the store.
    if(auto sealed=m3g_gpu_bridge::sealed_class_bytes(name))return load_class_bytes(name,*sealed);
    if (!classpath_fs_unsafe(name)) {
        for (const auto& dir : VMS_CL(g_classpath)) {
            std::ifstream in(dir + "/" + name + ".class", std::ios::binary);
            if (!in) continue;
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
            return load_class_bytes(name, data);
        }
    }
    auto it = VMS_CL(g_jar_files).find(name + ".class");
    if (it != VMS_CL(g_jar_files).end()) return load_class_bytes(name, it->second);
    const bool damaged = p125_known_bad(name + ".class", "class");
    if (!fatal) return -1;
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
static int ensure_class(const std::string& name) { return load_class_file(name); }
static int load_class_bytes(const std::string& name, const std::vector<uint8_t>& data) {
    if (VMS_CL(g_class_index).count(name)) return VMS_CL(g_class_index)[name];
    if (data.size() < 10 || ru32(data.data()) != 0xCAFEBABE) die("bad class " + name);
    size_t p = 8;
    auto need = [&](size_t n) { if (p + n > data.size()) die("truncated " + name); };
    auto u1 = [&]() { need(1); return data[p++]; };
    auto u2 = [&]() { need(2); uint16_t v = ru16(&data[p]); p += 2; return v; };
    auto u4 = [&]() { need(4); uint32_t v = ru32(&data[p]); p += 4; return v; };
    int cp_count = u2();
    std::vector<CpEntry> cp(cp_count);
    for (int i = 1; i < cp_count; ++i) {
        CpEntry e; e.tag = u1();
        switch (e.tag) {
        case 7: case 8: case 16: case 19: case 20: e.a = u2(); break;
        case 3: case 4: e.a = (int32_t)u4(); break;
        case 5: case 6: e.l = ((int64_t)u4() << 32) | u4(); break;
        case 9: case 10: case 11: case 12: case 17: case 18: e.a = u2(); e.b = u2(); break;
        case 15: u1(); e.a = u2(); break;
        case 1: {
            int len = u2(); need(len);
            // CONSTANT_Utf8 uses modified UTF-8: normalize its encoded NUL to
            // the same internal byte used by char[] and decoded byte[] strings.
            e.utf.reserve(len);
            for (int n = 0; n < len; ++n) {
                if (data[p+n] == 0xc0 && n+1 < len && data[p+n+1] == 0x80) {
                    e.utf.push_back('\0'); ++n;
                } else e.utf.push_back((char)data[p+n]);
            }
            p += len; break;
        }
        default: die("cp tag " + std::to_string(e.tag) + " in " + name);
        }
        cp[i] = e;
        if (e.tag == 5 || e.tag == 6) ++i;
    }
    uint16_t class_flags = u2();
    int this_idx = u2(), super_idx = u2();
    int ifc = u2();
    std::vector<int> iface_cp(ifc);
    for (int i = 0; i < ifc; ++i) iface_cp[i] = u2();
    auto cp_ok = [&](int i) { return i > 0 && (size_t)i < cp.size(); };
    auto cp_ent = [&](int i) -> const CpEntry& {
        if (!cp_ok(i)) die("truncated " + name);
        return cp[i];
    };
    auto cp_utf_at = [&](int i) -> const std::string& { return cp_ent(i).utf; };
    auto cp_class_utf = [&](int class_idx) -> const std::string& { return cp_utf_at(cp_ent(class_idx).a); };
    std::string this_name = cp_class_utf(this_idx);
    int id = (int)VMS_CL(g_classes).size();
    VMS_CL(g_classes).push_back(Class{});
    VMS_CL(g_class_index)[this_name] = id;
    VMS_CL(g_class_index)[name] = id;
    VMS_CL(g_classes)[id].name = this_name; VMS_CL(g_classes)[id].flags = class_flags;
    VMS_CL(g_classes)[id].cp = std::move(cp);
    auto& pool = VMS_CL(g_classes)[id].cp;
    auto pool_ok = [&](int i) { return i > 0 && (size_t)i < pool.size(); };
    auto pool_ent = [&](int i) -> const CpEntry& {
        if (!pool_ok(i)) die("truncated " + name);
        return pool[i];
    };
    auto pool_utf = [&](int i) -> const std::string& { return pool_ent(i).utf; };
    auto pool_class_utf = [&](int class_idx) -> const std::string& { return pool_utf(pool_ent(class_idx).a); };
    if (super_idx) VMS_CL(g_classes)[id].super_id = ensure_class(pool_class_utf(super_idx));
    for (int ix : iface_cp) VMS_CL(g_classes)[id].interfaces.push_back(ensure_class(pool_class_utf(ix)));
    int fc = u2();
    for (int i = 0; i < fc; ++i) {
        Field f; f.flags = u2(); f.name = pool_utf(u2()); f.desc = pool_utf(u2());
        int ac = u2();
        for (int a = 0; a < ac; ++a) {
            int ni = u2(); uint32_t len = u4();
            size_t attr_end = (len > data.size() - p) ? data.size() : p + len;
            if (pool_utf(ni) == "ConstantValue" && len >= 2) {
                if (p + 2 > data.size()) die("truncated " + name);
                f.const_idx = ru16(&data[p]);
            }
            p = attr_end;
        }
        VMS_CL(g_classes)[id].fields.push_back(f);
    }
    int mc = u2();
    for (int i = 0; i < mc; ++i) {
        Method m; m.flags = u2(); m.name = pool_utf(u2()); m.desc = pool_utf(u2());
        m.native = (m.flags & 0x0100) != 0; m.class_id = id;
        int ac = u2();
        for (int a = 0; a < ac; ++a) {
            int ni = u2(); uint32_t len = u4();
            size_t attr_end = (len > data.size() - p) ? data.size() : p + len;
            if (pool_utf(ni) == "Code" && len >= 8) {
                if (p + 8 > data.size()) die("truncated " + name);
                size_t q = p;
                m.max_stack = ru16(&data[q]);
                m.max_locals = ru16(&data[q + 2]);
                uint32_t clen = ru32(&data[q + 4]);
                if (q + 8 > data.size() || clen > data.size() - (q + 8) || q + 8 + (size_t)clen > p + (size_t)len)
                    die("truncated " + name);
                m.code.assign(data.begin() + q + 8, data.begin() + q + 8 + clen);
                size_t hq = q + 8 + clen;
                if (hq + 2 <= p + len) {
                    int elen = ru16(&data[hq]); hq += 2;
                    for (int e = 0; e < elen && hq + 8 <= p + len; ++e) {
                        Handler h;
                        h.start = ru16(&data[hq]); h.end = ru16(&data[hq + 2]);
                        h.pc = ru16(&data[hq + 4]); h.catch_cp = ru16(&data[hq + 6]);
                        m.handlers.push_back(h); hq += 8;
                    }
                }
            }
            p = attr_end;
        }
        VMS_CL(g_classes)[id].methods.push_back(std::move(m));
    }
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
        else if (e.tag == 8) c.statics[f.slot] = Value::of_ref(literal_string(cp_utf(c, e.a)));
    }
    return id;
}
