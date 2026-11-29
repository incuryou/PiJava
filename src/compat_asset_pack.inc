// Optional PNG resources supplied alongside the emulator, bound to the original JAR.
static void load_compat_asset_pack(const std::string& identity) {
    if (identity.size() != 64 || identity.find_first_not_of("0123456789abcdef") != std::string::npos) return;
#ifdef __SWITCH__
    const std::string path = "sdmc:/switch/j2me/compat-assets/" + identity + ".zip";
#else
    const std::string path = "compat-assets/" + identity + ".zip";
#endif
    std::ifstream input(path, std::ios::binary);
    if (!input) return;

    const ArchiveLoadLimits limits{2u * 1024 * 1024, 1024u * 1024, 2u * 1024 * 1024};
    ArchiveLoadBudget budget;
    std::vector<uint8_t> bytes;
    std::unordered_map<std::string, std::vector<uint8_t>> assets;
    std::string error;
    auto rejected = [](const char* reason) { log_line(std::string("COMPAT assets rejected reason=") + reason); };
    if (!read_stream_bounded(input, bytes, limits.input_bytes, error) ||
        !unzip_strict(bytes, assets, error, limits, budget)) {
        rejected("archive");
        return;
    }
    const auto owner = assets.find("suite.sha256");
    const std::string expected = identity + "\n";
    if (owner == assets.end() || owner->second.size() != expected.size() ||
        !std::equal(expected.begin(), expected.end(), owner->second.begin())) {
        rejected("suite_identity");
        return;
    }
    assets.erase(owner);
    if (assets.empty() || assets.size() > 8) {
        rejected("entry_count");
        return;
    }

    std::unordered_set<std::string> names;
    for (const auto& entry : assets) {
        const auto& name = entry.first;
        const auto dot = name.rfind('.');
        if (dot == std::string::npos || dot == 0 || dot > 64 ||
            p124res::lower(name.substr(dot)) != ".png" ||
            name.substr(0, dot).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos ||
            !names.insert(p124res::lower(name)).second) {
            rejected("entry_name");
            return;
        }
        const uint8_t png[] = {137, 80, 78, 71, 13, 10, 26, 10};
        const auto& data = entry.second;
        if (data.size() < 24 || !std::equal(std::begin(png), std::end(png), data.begin()) ||
            std::memcmp(data.data() + 12, "IHDR", 4) != 0) {
            rejected("png_header");
            return;
        }
        auto dimension = [&](size_t at) {
            return (uint32_t(data[at]) << 24) | (uint32_t(data[at + 1]) << 16) |
                   (uint32_t(data[at + 2]) << 8) | data[at + 3];
        };
        if (!dimension(16) || dimension(16) > 1024 || !dimension(20) || dimension(20) > 1024) {
            rejected("png_dimensions");
            return;
        }
        std::vector<uint8_t> rgb, alpha;
        int width = 0, height = 0;
        if (!decode_image(data, rgb, alpha, width, height, error)) {
            rejected("png_decode");
            return;
        }
    }

    auto collides = [&](const std::string& name) {
        return names.count(p124res::lower(name.substr(name.find_last_of('/') + 1))) != 0;
    };
    auto& original = VMS_CL(g_jar_files);
    for (const auto& entry : original) {
        if (collides(entry.first)) {
            rejected("existing_resource");
            return;
        }
    }
    for (const auto& name : p125zip::g_bad) {
        if (collides(name)) {
            rejected("damaged_original_resource");
            return;
        }
    }
    const auto count = assets.size();
    original.merge(assets);
    p124res::g_index = {};
    log_line("COMPAT assets added count=" + std::to_string(count) + " suite=" + identity);
}
