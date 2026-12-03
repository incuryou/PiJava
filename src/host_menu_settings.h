#pragma once

#include "host_menu.h"
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <string>

namespace host_menu {

namespace settings_detail {

enum class FileStatus { missing, readable, error };

// stdio reports ENOENT separately from an unreadable path. A one-byte probe
// also rejects a directory on platforms where fopen itself permits it.
inline FileStatus file_status(const std::string& path) {
    errno = 0;
    std::FILE* input = std::fopen(path.c_str(), "rb");
    if (!input) return errno == ENOENT ? FileStatus::missing : FileStatus::error;
    std::fgetc(input);
    const bool failed = std::ferror(input) != 0;
    const bool close_failed = std::fclose(input) != 0;
    return failed || close_failed ? FileStatus::error : FileStatus::readable;
}

inline int rename_file(const std::string& source, const std::string& target) {
#ifdef HOST_MENU_SETTINGS_RENAME
    // Standalone checks can inject filesystem failures without a runtime hook.
    return HOST_MENU_SETTINGS_RENAME(source.c_str(), target.c_str());
#else
    return std::rename(source.c_str(), target.c_str());
#endif
}

inline bool read_settings_file(const std::string& path, Settings& out, bool& missing) {
    missing = false;
    errno = 0;
    std::FILE* input = std::fopen(path.c_str(), "rb");
    if (!input) { missing = errno == ENOENT; return false; }
    // Read one byte beyond the limit without allocating by file size.
    char buffer[1025];
    const std::size_t size = std::fread(buffer, 1, sizeof(buffer), input);
    const bool failed = std::ferror(input) != 0;
    const bool close_failed = std::fclose(input) != 0;
    if (failed || close_failed || size > 1024) return false;
    const std::string record(buffer, size);
    const bool legacy = record.compare(0, 12, "J2ME_MENU 1\n") == 0;
    const bool version3 = record.compare(0, 12, "J2ME_MENU 3\n") == 0;
    const bool version4 = record.compare(0, 12, "J2ME_MENU 4\n") == 0;
    const std::string prefix = legacy ? "J2ME_MENU 1\nbezel=" : version3 ? "J2ME_MENU 3\nbezel=" :
        version4 ? "J2ME_MENU 4\nbezel=" : "J2ME_MENU 2\nbezel=";
    const int record_count = legacy ? 7 : bezel_count;
    if (record.compare(0, prefix.size(), prefix) != 0) return false;
    const std::size_t bezel_end = record.find('\n', prefix.size());
    if (bezel_end == std::string::npos || bezel_end == prefix.size()) return false;
    // Decimal digits only; cap each step before it can overflow.
    int bezel = 0;
    for (std::size_t i = prefix.size(); i < bezel_end; ++i) {
        if (record[i] < '0' || record[i] > '9') return false;
        if (bezel > (record_count - 1) / 10) return false;
        bezel = bezel * 10 + (record[i] - '0');
        if (bezel >= record_count) return false;
    }
    if (bezel < 0 || bezel >= record_count) return false;
    const std::string suffix = record.substr(bezel_end + 1);
    const std::string fps=suffix.substr(0,11);
    if (fps != "show_fps=0\n" && fps != "show_fps=1\n") return false;
    std::string extra=suffix.substr(11);
    int speed = out.default_speed;
    if (version4) {
        const auto start = extra.rfind("\nspeed=");
        if (start == std::string::npos) return false;
        const auto end = extra.find('\n',start+7);
        if(end==std::string::npos)return false;
        // An intermediate V4 writer appended input settings. Preserve the V8
        // display/speed fields when opening that file; these lines have no effect.
        for(size_t p=end+1;p<extra.size();){
            const auto next=extra.find('\n',p);
            if(next==std::string::npos)return false;
            const auto line=extra.substr(p,next-p);
            if(line!="double_tap_assist=off" && line!="double_tap_assist=directions" &&
               line!="double_tap_assist=all" && line!="hold_pace_guard=on" && line!="hold_pace_guard=off")return false;
            p=next+1;
        }
        const auto value = extra.substr(start + 7,end-start-6);
        if (value == "0\n") speed = 0;
        else if (value == "30\n") speed = 30;
        else if (value == "60\n") speed = 60;
        else return false;
        extra.resize(start + 1);
    }
    if(version3){
        // Accept the retired V3 field, but discard it; the feature no longer exists.
        constexpr size_t length=10;
        if(extra.size()<length||(extra.size()>length&&extra[extra.size()-length-1]!='\n'))return false;
        const auto field=extra.substr(extra.size()-length);
        if(field!="hd_font=0\n"&&field!="hd_font=1\n")return false;
        extra.resize(extra.size()-length);
    }
    display_filter::Filter filter=display_filter::Filter::Original;
    int rotation = 0;
    if (!extra.empty()) {
        if (legacy || extra.compare(0, 7, "filter=") != 0) return false;
        // Each optional field is validated independently so damaged rotation
        // cannot discard already validated bezel, FPS or filter preferences.
        const auto optional_number = [](const std::string& line, const std::string& key, int count) {
            if (line.compare(0, key.size(), key) != 0 || line.size() <= key.size() + 1 || line.back() != '\n') return 0;
            int value = 0;
            for (size_t i = key.size(); i + 1 < line.size(); ++i) {
                if (line[i] < '0' || line[i] > '9') return 0;
                value = value * 10 + line[i] - '0';
                if (value >= count) return 0;
            }
            return value;
        };
        const size_t filter_end = extra.find('\n');
        const std::string filter_line = extra.substr(0, filter_end == std::string::npos ? extra.size() : filter_end + 1);
        filter = static_cast<display_filter::Filter>(optional_number(filter_line, "filter=", display_filter::count));
        if (filter_end != std::string::npos && filter_end + 1 < extra.size())
            rotation = optional_number(extra.substr(filter_end + 1), "rotation=", 4);
    }
    Settings loaded = out;
    // Retired phone/no-border IDs migrate to adaptive; Pro IDs 4..6 stay stable.
    loaded.bezel = legacy || bezel<4 ? j2me_present::adaptive_bezel : bezel;
    loaded.show_fps = fps == "show_fps=1\n";
    loaded.filter = filter;
    loaded.rotation = rotation;
    loaded.default_speed = speed;
    out = loaded;
    return true;
}

} // namespace settings_detail

// Only a missing main file can recover the previous complete snapshot.
// Malformed, future-version, or unreadable main files preserve the caller.
inline bool load_settings(const std::string& path, Settings& out, bool allow_missing = false) {
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    bool missing = false;
    if (settings_detail::read_settings_file(path, out, missing)) return true;
    if (!missing) return false;
    if (settings_detail::read_settings_file(path + ".previous", out, missing)) return true;
    return allow_missing && missing;
}

// POSIX replacement is atomic. FAT/libnx can report EEXIST instead: journal
// the old file before committing, and restore it if the new commit fails.
// An interruption after the move is recovered by load_settings on next launch.
inline bool save_record(const std::string& path, const std::string& record) {
    if (path.empty() || path.find('\0') != std::string::npos) return false;
    using settings_detail::FileStatus;
    const std::string previous = path + ".previous";
    FileStatus main_status = settings_detail::file_status(path);
    if (main_status == FileStatus::error) return false;
    if (main_status == FileStatus::missing) {
        const FileStatus prior_status = settings_detail::file_status(previous);
        if (prior_status == FileStatus::error) return false;
        if (prior_status == FileStatus::readable &&
            settings_detail::rename_file(previous, path) != 0) return false;
    }
    const std::string temporary = path + ".tmp";
    std::ofstream output(temporary.c_str(), std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(record.data(), static_cast<std::streamsize>(record.size()));
    output.close();
    if (output.fail()) {
        std::remove(temporary.c_str());
        return false;
    }
    if (settings_detail::rename_file(temporary, path) != 0) {
        const int failure = errno;
        bool committed = false;
        if (failure == EEXIST &&
            settings_detail::file_status(path) == FileStatus::readable) {
            const FileStatus prior_status = settings_detail::file_status(previous);
            const bool ready = prior_status == FileStatus::missing ||
                (prior_status == FileStatus::readable &&
                 std::remove(previous.c_str()) == 0);
            if (ready && settings_detail::rename_file(path, previous) == 0) {
                if (settings_detail::rename_file(temporary, path) == 0) {
                    committed = true;
                } else {
                    // Even if rollback fails, .previous remains a complete
                    // readable record that the missing-main loader recovers.
                    settings_detail::rename_file(previous, path);
                }
            }
        }
        if (!committed) {
            std::remove(temporary.c_str());
            return false;
        }
    }
    // A complete main snapshot supersedes the journal. Never remove an
    // unreadable/directory path here; it was not our previous snapshot.
    if (settings_detail::file_status(previous) == FileStatus::readable)
        std::remove(previous.c_str());
    return true;
}

inline bool save_settings(const std::string& path, const Settings& settings, bool global_defaults = false) {
    if (settings.bezel < 0 || settings.bezel >= bezel_count || !display_filter::valid(settings.filter) || settings.rotation < 0 || settings.rotation >= 4) return false;
    if (global_defaults && settings.default_speed != 0 && settings.default_speed != 30 && settings.default_speed != 60) return false;
    std::string record = std::string(global_defaults ? "J2ME_MENU 4\nbezel=" : "J2ME_MENU 2\nbezel=") +
        std::to_string(settings.bezel==0?j2me_present::adaptive_bezel:settings.bezel) + "\nshow_fps=" +
        (settings.show_fps ? "1\n" : "0\n");
    if(global_defaults || settings.filter!=display_filter::Filter::Original || settings.rotation != 0)record+="filter="+std::to_string(int(settings.filter))+"\n";
    if (settings.rotation != 0) record += "rotation=" + std::to_string(settings.rotation) + "\n";
    if (global_defaults) record += "speed=" + std::to_string(settings.default_speed) + "\n";
    return save_record(path, record);
}

inline bool record_missing(const std::string& path) {
    using namespace settings_detail;
    return file_status(path)==FileStatus::missing && file_status(path+".previous")==FileStatus::missing;
}


} // namespace host_menu
