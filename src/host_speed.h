#pragma once

#include "host_menu_settings.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <string>

// Per-game drawing target. 0 uses the game's own pace. 30/60 share one
// presentation grid and can shorten eligible Java frame sleeps.
namespace host_speed {

inline int normalize(int value) { return value == 30 || value == 60 ? value : 0; }

inline int next(int value) {
    value = normalize(value);
    if (value == 0) return 30;
    if (value == 30) return 60;
    return 0;
}

inline const char* label(int value) {
    if (value == 30) return "30帧";
    if (value == 60) return "60帧";
    return "原生";
}

inline const char* log_name(int value) {
    if (value == 30) return "30";
    if (value == 60) return "60";
    return "native";
}

inline bool load(const std::string& path, std::map<std::string, int>& out) {
    using namespace host_menu::settings_detail;
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    const auto status = file_status(path);
    if (status == FileStatus::error) return false;
    const std::string source = status == FileStatus::missing ? path + ".previous" : path;
    std::ifstream input(source.c_str(), std::ios::binary);
    if (!input) return false;
    std::string line;
    if (!std::getline(input, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "J2ME_SPEED 1") return false;
    std::map<std::string, int> loaded;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const std::size_t tab = line.rfind('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 >= line.size()) return false;
        const std::string key = line.substr(0, tab);
        const std::string value = line.substr(tab + 1);
        if (key.find('\n') != std::string::npos || key.find('\t') != std::string::npos) return false;
        if (value != "0" && value != "30" && value != "60") return false;
        loaded[key] = value == "30" ? 30 : value == "60" ? 60 : 0;
    }
    if (!input.eof()) return false;
    out.swap(loaded);
    return true;
}

inline bool save(const std::string& path, const std::map<std::string, int>& speeds) {
    std::string record = "J2ME_SPEED 1\n";
    for (const auto& item : speeds) {
        if (item.first.empty() || item.first.find('\t') != std::string::npos ||
            item.first.find('\n') != std::string::npos) return false;
        record += item.first + '\t' + std::to_string(normalize(item.second)) + '\n';
    }
    return host_menu::save_record(path, record);
}

} // namespace host_speed
