#pragma once
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <cstring>
#include <vector>

// Host-only RGB presentation transform. The logical framebuffer is never changed.
namespace presentation { namespace orientation {
class Cache {
public:
    // turns: 0=original, 1=90 CW, 2=180, 3=270 CW.
    // A dirty source must be signalled even when epoch/frame have not advanced.
    // Returned storage remains valid until this cache is reused (or rgb changes).
    const std::vector<uint8_t>& apply(const std::vector<uint8_t>& rgb, int w, int h,
                                     int turns, uint64_t epoch, uint64_t frame, bool dirty) {
        if (w <= 0 || h <= 0 || w > 800 || h > 800 ||
            size_t(w) * size_t(h) > 409600 || turns < 0 || turns > 3 ||
            rgb.size() < size_t(w) * size_t(h) * 3) {
            valid_ = false;
            width_ = height_ = 0;
            rotated_.clear();
            return rotated_;
        }
        width_ = (turns & 1) ? h : w;
        height_ = (turns & 1) ? w : h;
        if (turns == 0) {
            // No allocation/copy on the normal route. Invalidate so a later
            // rotated route cannot revive pixels from before this direct route.
            valid_ = false;
            return rgb;
        }
        if (valid_ && !dirty && source_ == rgb.data() &&
            source_width_ == w && source_height_ == h && turns_ == turns &&
            epoch_ == epoch && frame_ == frame) return rotated_;

        rotated_.resize(size_t(w) * size_t(h) * 3);
        if (turns == 2) {
            const size_t count = size_t(w)*h;
            for (size_t i = 0; i < count; ++i)
                std::memcpy(rotated_.data() + 3*(count-1-i), rgb.data() + 3*i, 3);
        } else {
            // Work on a narrow strip of source rows at a time. Writes are
            // contiguous in each destination row, even at non-square extents.
            constexpr int strip = 24;
            const int stride = (turns == 1 ? -w : w)*3;
            for (int x0 = 0; x0 < h; x0 += strip) {
                const int n = std::min(strip, h-x0);
                const int sy = turns == 1 ? h-1-x0 : x0;
                for (int y = 0; y < w; ++y) {
                    const int sx = turns == 1 ? y : w-1-y;
                    const auto* src = rgb.data() + (sy*w + sx)*3;
                    auto* dst = rotated_.data() + (y*h + x0)*3;
                    for (int i = 0; i < n; ++i)
                        std::memcpy(dst + 3*i, src + stride*i, 3);
                }
            }
        }
        source_ = rgb.data(); source_width_ = w; source_height_ = h;
        turns_ = turns; epoch_ = epoch; frame_ = frame; valid_ = true;
        return rotated_;
    }
    int width() const { return width_; }
    int height() const { return height_; }
private:
    std::vector<uint8_t> rotated_;
    const uint8_t* source_ = nullptr;
    int width_ = 0, height_ = 0, source_width_ = 0, source_height_ = 0, turns_ = 0;
    uint64_t epoch_ = 0, frame_ = 0;
    bool valid_ = false;
};
}}
