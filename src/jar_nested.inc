// Switch-only, one-level nested JAR compatibility loader.
static int jar_class_files() {
    int n = 0;
    for (auto& kv : VMS_CL(g_jar_files))
        if (kv.second.size() >= 4 && ru32(kv.second.data()) == 0xCAFEBABE) ++n;
    return n;
}
static bool unpack_nested_jars(ArchiveLoadBudget& budget, std::string& err) {
    if (jar_class_files() != 0) return true;
    std::string inner;
    int jars = 0;
    for (auto& kv : VMS_CL(g_jar_files)) {
        std::string lower = kv.first;
        for (char& c : lower) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        bool zip = kv.second.size() >= 4 && kv.second[0] == 'P' && kv.second[1] == 'K';
        if (zip || (lower.size() > 4 && lower.substr(lower.size() - 4) == ".jar")) { ++jars; inner = kv.first; }
    }
    if (jars != 1) return true;
    std::unordered_map<std::string, std::vector<uint8_t>> nested;
    std::string nested_error;
    // Parsing fills a separate map. Keep the inner resource readable by the
    // game without duplicating its compressed bytes during expansion.
    const auto& blob = VMS_CL(g_jar_files).at(inner);
    if (unzip(blob, nested, nested_error, kJarLoadLimits, budget)) {
        for (auto& kv : nested)
            if (VMS_CL(g_jar_files).find(kv.first) == VMS_CL(g_jar_files).end() || kv.first.find("MANIFEST.MF") != std::string::npos)
                VMS_CL(g_jar_files)[kv.first] = std::move(kv.second);
        log_line("JAR nested " + inner + " files=" + std::to_string(nested.size()));
    } else {
        log_line("JAR nested failed " + nested_error);
        // Preserve existing compatibility for malformed optional nested archives,
        // but never disguise a resource rejection as a missing MIDlet/class.
        if(nested_error.find("JAR resource budget exceeded:")==0) {err=nested_error;return false;}
    }
    return true;
}
