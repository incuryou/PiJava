// Opt-in observer for realtime desktop runs. The ordinary host never constructs
// it. All game input still goes through the same dispatch_key() entry point.
struct DesktopReplay {
    std::vector<int64_t> marks_ms;
    size_t next = 0;
    int64_t origin_us = 0, window_us = 0;
    size_t press_index = 0;
    int64_t press_us = -1;
    uint64_t changes_before_press = 0;

    bool configure(const char* spec, int seconds) {
        std::istringstream stream(spec);
        std::string value;
        while (std::getline(stream, value, ',')) {
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
                return false;
            char* end = nullptr;
            long long ms = std::strtoll(value.c_str(), &end, 10);
            if (*end || ms >= int64_t(seconds) * 1000 || marks_ms.size() >= 64 ||
                (!marks_ms.empty() && ms <= marks_ms.back())) return false;
            marks_ms.push_back(ms);
        }
        return !marks_ms.empty() && marks_ms.front() == 0 && spec[std::strlen(spec)-1] != ',';
    }

    void close_press(const char* reason) {
        if (press_us < 0) return;
        int64_t delay = -1;
        if (VMS_RS(g_frame_metrics).pending.content_frames > changes_before_press) {
            delay = paint_clock_us() - press_us;
            reason = "next_observed_RGB_change";
        }
        log_line("REPLAY_RESPONSE index=" + std::to_string(press_index) +
                 " upper_us=" + std::to_string(delay) + " reason=" + reason);
        press_us = -1;
    }

    void key(size_t index, bool release) {
        if (!release) {
            close_press("superseded_by_press");
            press_index = index;
            changes_before_press = VMS_RS(g_frame_metrics).pending.content_frames;
            press_us = paint_clock_us();
        }
        log_line("REPLAY_KEY index=" + std::to_string(index) +
                 " actual_us=" + std::to_string(paint_clock_us()-origin_us));
    }

    void poll() {
        if (press_us >= 0 && VMS_RS(g_frame_metrics).pending.content_frames > changes_before_press)
            close_press("next_observed_RGB_change");
        if (next == marks_ms.size()) return;
        const int64_t now = paint_clock_us();
        if (now - origin_us < marks_ms[next] * 1000) return;

        const auto& frames = VMS_RS(g_frame_metrics).pending;
        uint64_t slow = 0;
        for (size_t i = 50000/250; i < frames.draw_intervals.buckets.size(); ++i)
            slow += frames.draw_intervals.buckets[i];
        log_line("REPLAY_PHASE end_index=" + std::to_string(next) +
                 " slow_intervals_ge_50ms=" + std::to_string(slow));
        report_frame_cpu_window(now-window_us, VMS_EXEC(g_runtime_profile).take());
        if (press_us >= 0) changes_before_press = 0; // report drained the same frame counters
        const size_t index = next++;
        const int w = VMS_RS(g_screen_w), h = VMS_RS(g_screen_h);
        const auto& fb = VMS_RS(g_fb);
        std::ofstream image("replay-" + std::to_string(index) + ".ppm", std::ios::binary);
        if (w > 0 && h > 0 && fb.size() == size_t(w) * h * 3) {
            image << "P6\n" << w << ' ' << h << "\n255\n";
            image.write(reinterpret_cast<const char*>(fb.data()), fb.size());
        } else image.setstate(std::ios::failbit);
        image.close();
        const int target = VMS_RS(g_shown);
        const auto canvas = target > 0 ? VMS_CL(g_classes)[VMS_HEAP(g_heap)[target].cls].name : "-";
        log_line("REPLAY_MARK index=" + std::to_string(index) +
                 " target_ms=" + std::to_string(marks_ms[index]) +
                 " actual_us=" + std::to_string(now-origin_us) +
                 " mono_us=" + std::to_string(now) +
                 " raw_ok=" + std::to_string(int(bool(image))) +
                 " canvas=" + canvas);
        // Phase CPU excludes the preceding report and raw image file I/O.
        window_us = paint_clock_us();
        VMS_PLAT(g_cpu_window_start_ns) = j2me_cpu_clock::now_ns();
        log_line("REPLAY_RESUME index=" + std::to_string(index) +
                 " actual_us=" + std::to_string(window_us-origin_us));
    }
};
