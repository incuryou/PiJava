// Headless runs show the same value as the Switch HUD before each present.
struct DesktopPresentFps {
    bool reset = true, has_sample = false;
    uint64_t seen = 0;
    int64_t started_us = 0;
    int shown = 0;

    void sample(int cap) {
        const auto now = paint_clock_us();
        const auto frames = VMS_RS(g_present_frames);
        const auto elapsed = now - started_us;
        const auto delta = frames >= seen ? frames - seen : 0;
        if (!update_present_fps(frames, now, reset, seen, started_us, shown)) return;
        has_sample = true;
        std::cout << "PRESENT_FPS fps=" << shown << " new_frames=" << delta << " window_us=" << elapsed
                  << " cap=" << cap << '\n' << std::flush;
    }
};

static void desktop_draw_fps(std::vector<uint8_t>& rgb, int w, int h, int fps) {
    const std::string label = "FPS " + std::to_string(fps);
    if (w < 8 || h < 12 || rgb.size() != size_t(w) * h * 3) return;
    const bool compact = w < int(label.size()) * 8 + 8;
    const int scale = w >= int(label.size()) * 16 + 12 && h >= 24 ? 2 : 1;
    const int glyph_width = compact ? 6 : 8;
    const std::string display = compact ? std::to_string(fps) : label;
    const int x0 = std::max(0, w - int(display.size()) * glyph_width * scale - 8);
    for (int y = 2; y < std::min(h, 6 + 8 * scale); ++y) {
        for (int x = x0; x < w - 2; ++x) {
            const size_t pixel = (size_t(y) * w + x) * 3;
            for (int channel = 0; channel < 3; ++channel) rgb[pixel + channel] /= 4;
        }
    }
    for (size_t i = 0; i < display.size(); ++i) {
        const auto* glyph = font8x8_basic[uint8_t(display[i])];
        for (int row = 0; row < 8 * scale; ++row) {
            for (int col = 0; col < glyph_width * scale; ++col) {
                const int x = x0 + 2 + (int(i) * glyph_width * scale) + col;
                const int y = 4 + row;
                if (x >= w || y >= h || !(glyph[row / scale] & (1u << (col / scale)))) continue;
                const size_t pixel = (size_t(y) * w + x) * 3;
                rgb[pixel] = rgb[pixel + 1] = rgb[pixel + 2] = 255;
            }
        }
    }
}
