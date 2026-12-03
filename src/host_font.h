#ifndef J2ME_HOST_FONT_H
#define J2ME_HOST_FONT_H

// Host-menu rasterizer only. Font bytes must be trusted OS fonts (or trusted
// local test fixtures) and remain alive until this Font is destroyed. stb is
// not a hardened parser for downloaded/user-supplied font files.
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <list>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "third_party/stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#undef STB_TRUETYPE_IMPLEMENTATION
#undef STBTT_STATIC

namespace host_font {
class Font {
public:
    static constexpr size_t max_cache_bytes = 4 * 1024 * 1024;
    static constexpr size_t max_cache_glyphs = 1024;

    bool add_font(const void* bytes, size_t length) {
        const auto* data = static_cast<const unsigned char*>(bytes);
        // Reject short headers and out-of-range collection/table offsets before
        // invoking stb. These checks do not make arbitrary font input safe.
        if (!data || length < 12 || length > static_cast<size_t>(INT_MAX)) return false;
        size_t offset = 0;
        if (be32(data) == 0x74746366u) { // ttcf: use the first face
            if (length < 16 || be32(data + 8) == 0) return false;
            const size_t faces = be32(data + 8);
            if (faces > (length - 12) / 4) return false;
            offset = be32(data + 12);
        }
        if (offset > length - 12) return false;
        const uint32_t magic = be32(data + offset);
        if (magic != 0x00010000u && magic != 0x4f54544fu &&
            magic != 0x74727565u && magic != 0x74797031u) return false;
        const size_t tables = (size_t(data[offset + 4]) << 8) | data[offset + 5];
        if (!tables || tables > (length - offset - 12) / 16) return false;
        for (size_t n = 0; n < tables; ++n) {
            const auto* table = data + offset + 12 + n * 16;
            const size_t start = be32(table + 8), size = be32(table + 12);
            if (start > length || size > length - start) return false;
        }
        Face face{};
        if (!stbtt_InitFont(&face.info, data, static_cast<int>(offset))) return false;
        stbtt_GetFontVMetrics(&face.info, &face.ascent, &face.descent, &face.linegap);
        if (face.ascent <= face.descent) return false;
        faces_.push_back(face);
        cache_.clear();
        glyph_lru_.clear();
        cache_bytes_ = 0;
        layouts_.clear();
        layout_lru_.clear();
        return true;
    }
    bool ready() const { return !faces_.empty(); }
    size_t cache_bytes() const { return cache_bytes_; }
    size_t cache_glyphs() const { return cache_.size(); }

    // Ink of draw(0, 0, ...). x/y is the top-left of nonzero pixels.
    struct Measure { bool ok = false; int x = 0, y = 0, w = 0, h = 0, advance = 0; };
    Measure measure(const std::string& utf8, int height) {
        Measure m;
        if (!ready() || height <= 0) return m;
        const Layout& layout = cached_layout(utf8, height);
        const float scale = stbtt_ScaleForMappingEmToPixels(&faces_[0].info, float(height));
        const int baseline = int(std::lround(faces_[0].ascent * double(scale)));
        m.ok = true;
        m.advance = int(std::lround(layout.advance));
        if (!layout.ink) {
            m.w = std::max(0, m.advance);
            m.h = height;
            return m;
        }
        m.x = int(layout.left);
        m.y = baseline + int(layout.top);
        m.w = int(layout.right - layout.left) + 1;
        m.h = int(layout.bottom - layout.top) + 1;
        if (m.w < 1) m.w = 1;
        if (m.h < 1) m.h = 1;
        if (m.advance < m.x + m.w) m.advance = m.x + m.w;
        return m;
    }

    // pitch is measured in uint32_t pixels. y is the top of the font's
    // ascent/descent line box; height is em size, not a glyph's ink height.
    bool draw(uint32_t* frame, size_t pitch, int x, int y,
              const std::string& utf8, uint32_t rgba, int height, int maxwidth,
              int screenw = 1280, int screenh = 720) {
        if (!ready()) return false;
        if (!valid_target(frame, pitch, height, maxwidth, screenw, screenh)) return true;
        const Layout& layout = cached_layout(utf8, height);
        const float scale = stbtt_ScaleForMappingEmToPixels(&faces_[0].info, float(height));
        const int64_t baseline = int64_t(y) + std::lround(faces_[0].ascent * scale);
        paint(frame, pitch, layout, x, baseline, rgba, x, int64_t(x) + maxwidth,
              screenw, screenh);
        return true;
    }

    // Menu-history A2: fixed 12-degree oblique. Uses cached layouts and lazily
    // pre-shears per-glyph oblique bitmaps (exact match to 12-degree shear).
    bool draw_oblique(uint32_t* frame, size_t pitch, int x, int y,
                      const std::string& utf8, uint32_t rgba, int height, int maxwidth,
                      int screenw = 1280, int screenh = 720, int overhang = 0) {
        if (!ready()) return false;
        if (!valid_target(frame, pitch, height, maxwidth, screenw, screenh)) return true;
        const Layout& layout = cached_layout(utf8, height);
        const float scale = stbtt_ScaleForMappingEmToPixels(&faces_[0].info, float(height));
        const int64_t baseline_off = std::lround(faces_[0].ascent * scale);
        const int64_t baseline = int64_t(y) + baseline_off;
        // Callers with a reserved text gutter may explicitly retain slanted
        // edge pixels. Default remains the strict caller clip.
        overhang = std::max(0, std::min(4, overhang));
        const int64_t clip_left = std::max<int64_t>(0, int64_t(x) - overhang);
        const int64_t clip_right = std::min<int64_t>(screenw, int64_t(x) + maxwidth + overhang);
        if (clip_left >= clip_right) return true;
        const unsigned opacity = rgba >> 24;
        if (!opacity) return true;
        if (opacity == 255u) {
            const uint32_t opaque_rgba = rgba | 0xff000000u;
            for (const auto& p : layout.glyphs) {
                Glyph& g = *p.glyph;
                if (g.width <= 0 || g.height <= 0) continue;
                ensure_oblique(g, height, baseline_off);
                const int64_t left = int64_t(x) + p.x + g.x + g.oblique_dx;
                const int64_t top = baseline + g.y;
                const int64_t x0 = std::max<int64_t>(0, clip_left - left);
                const int64_t end_x = std::min<int64_t>(g.oblique_w, clip_right - left);
                const int64_t start_y = std::max<int64_t>(0, -top);
                const int64_t end_y = std::min<int64_t>(g.height, int64_t(screenh) - top);
                if (x0 >= end_x || start_y >= end_y) continue;
                for (int64_t gy = start_y; gy < end_y; ++gy) {
                    const unsigned char* src_row = g.oblique_pixels.data() + size_t(gy) * size_t(g.oblique_w);
                    uint32_t* dst_row = frame + size_t(top + gy) * pitch + size_t(left);
                    for (int64_t gx = x0; gx < end_x; ++gx) {
                        const unsigned a = src_row[gx];
                        if (!a) continue;
                        if (a == 255u) dst_row[gx] = opaque_rgba;
                        else dst_row[gx] = blend_pixel(dst_row[gx], rgba, a);
                    }
                }
            }
            return true;
        }
        // Semi-transparent oblique fallback: hoist per-row shear math out of xx loop.
        const double opacity_scale = double(opacity) / 255.0;
        for (const auto& p : layout.glyphs) {
            const auto& g = *p.glyph;
            if (g.width <= 0 || g.height <= 0) continue;
            const int64_t left = int64_t(x) + p.x + g.x, top = baseline + g.y;
            for (int gy = 0; gy < g.height; ++gy) {
                const int64_t yy = top + gy;
                if (yy < 0 || yy >= screenh) continue;
                const double shift = (double(y) + height * 11.0 / 14.0 - double(yy)) * 0.21255656167;
                const int64_t first = std::max<int64_t>(clip_left, left + int64_t(std::floor(shift)) - 1);
                const int64_t end = std::min<int64_t>(clip_right, left + g.width + int64_t(std::ceil(shift)) + 1);
                if (first >= end) continue;
                const unsigned char* src_row = g.pixels.data() + size_t(gy) * size_t(g.width);
                uint32_t* dst_row = frame + size_t(yy) * pitch;
                for (int64_t xx = first; xx < end; ++xx) {
                    const double sample = double(xx - left) - shift;
                    const int sx = int(std::floor(sample));
                    const double f = sample - sx;
                    const unsigned a0 = sx >= 0 && sx < g.width ? src_row[sx] : 0u;
                    const unsigned a1 = sx + 1 >= 0 && sx + 1 < g.width ? src_row[sx + 1] : 0u;
                    if (!a0 && !a1) continue;
                    const unsigned a = unsigned(std::lround((a0 * (1.0 - f) + a1 * f) * opacity_scale));
                    if (!a) continue;
                    dst_row[xx] = blend_pixel(dst_row[xx], rgba, a);
                }
            }
        }
        return true;
    }

    // Center the union of nonzero bitmap pixels, rather than advance widths
    // or the font line box, so A/X/B/L/R sit in the middle of controller disks.
    bool draw_centered(uint32_t* frame, size_t pitch, int center_x, int center_y,
                       const std::string& utf8, uint32_t rgba, int height,
                       int maxwidth, int screenw = 1280, int screenh = 720) {
        if (!ready()) return false;
        if (!valid_target(frame, pitch, height, maxwidth, screenw, screenh)) return true;
        const Layout& layout = cached_layout(utf8, height);
        if (!layout.ink) return true;
        const int64_t x = std::llround(double(center_x) -
                                      (double(layout.left) + layout.right) / 2.0);
        const int64_t baseline = std::llround(double(center_y) -
                                            (double(layout.top) + layout.bottom) / 2.0);
        const int64_t clip_left = int64_t(center_x) - maxwidth / 2;
        paint(frame, pitch, layout, x, baseline, rgba, clip_left,
              clip_left + maxwidth, screenw, screenh);
        return true;
    }

    // Menu path only: paint glyphs whose ink intersects [clip_left, clip_right).
    // Origin is the unclipped pen position (same as draw's x). Does not write
    // left of clip_left, so callers do not need a keep/restore strip.
    bool draw_clipped(uint32_t* frame, size_t pitch, int x, int y,
                      const std::string& utf8, uint32_t rgba, int height,
                      int clip_left, int clip_right,
                      int screenw = 1280, int screenh = 720) {
        if (!ready()) return false;
        if (!frame || height <= 0 || height > 256 || clip_right <= clip_left ||
            screenw <= 0 || screenh <= 0 || pitch < size_t(screenw) ||
            pitch > std::numeric_limits<size_t>::max() / size_t(screenh)) return true;
        const Layout& layout = cached_layout(utf8, height);
        const float scale = stbtt_ScaleForMappingEmToPixels(&faces_[0].info, float(height));
        const int64_t baseline = int64_t(y) + std::lround(faces_[0].ascent * scale);
        paint(frame, pitch, layout, x, baseline, rgba, clip_left, clip_right,
              screenw, screenh);
        return true;
    }

    static constexpr size_t layout_cache_rows = 10;
    static constexpr size_t layout_cache_per_row = 8;
    static constexpr size_t layout_cache_pages = 4;
    static constexpr size_t layout_cache_chrome = 192;
    static constexpr size_t max_layout_cache =
        layout_cache_rows * layout_cache_per_row * layout_cache_pages + layout_cache_chrome;
    size_t layout_cache_size() const { return layouts_.size(); }
    size_t layout_cache_hits() const { return layout_hits_; }
    size_t layout_cache_misses() const { return layout_misses_; }
    void reset_layout_stats() { layout_hits_ = layout_misses_ = 0; }

private:
    struct Face { stbtt_fontinfo info{}; int ascent = 0, descent = 0, linegap = 0; };
    struct Key {
        size_t face; int glyph, height;
        bool operator==(const Key& b) const {
            return face == b.face && glyph == b.glyph && height == b.height;
        }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const noexcept {
            size_t h = k.face * 0x9e3779b97f4a7c15ull;
            h ^= size_t(uint32_t(k.glyph)) + 0x9e3779b9u + (h << 6) + (h >> 2);
            h ^= size_t(uint32_t(k.height)) + 0x9e3779b9u + (h << 6) + (h >> 2);
            return h;
        }
    };
    struct Glyph {
        int width = 0, height = 0, x = 0, y = 0;
        int left = 0, top = 0, right = -1, bottom = -1;
        float advance = 0;
        std::vector<unsigned char> pixels;
        // Lazily populated 12-degree pre-sheared alpha bitmap (opacity=255).
        bool oblique_ready = false;
        int oblique_dx = 0, oblique_w = 0;
        int oblique_height = 0;
        int64_t oblique_baseline_off = 0;
        std::vector<unsigned char> oblique_pixels;
    };
    struct Placement { int64_t x; std::shared_ptr<Glyph> glyph; };
    struct Layout {
        std::vector<Placement> glyphs;
        bool ink = false;
        int64_t left = 0, top = 0, right = 0, bottom = 0;
        double advance = 0;
    };
    struct LayoutEntry {
        int height = 0;
        std::string text;
        Layout layout;
    };
    struct LayoutKeyRef {
        int height = 0;
        std::string_view text;
        bool operator==(const LayoutKeyRef& o) const noexcept {
            return height == o.height && text == o.text;
        }
    };
    struct LayoutKeyHash {
        size_t operator()(const LayoutKeyRef& k) const noexcept {
            size_t h = std::hash<std::string_view>{}(k.text);
            h ^= size_t(uint32_t(k.height)) * 0x9e3779b9u + (h << 6) + (h >> 2);
            return h;
        }
    };

    std::vector<Face> faces_;
    // Declaration order ensures hash indices destroy before their owning lists.
    using GlyphNode = std::pair<Key, std::shared_ptr<Glyph>>;
    std::list<GlyphNode> glyph_lru_;
    std::unordered_map<Key, std::list<GlyphNode>::iterator, KeyHash> cache_;
    size_t cache_bytes_ = 0;

    // Layout entries: O(1) zero-copy lookup via string_view into stable list nodes.
    std::list<LayoutEntry> layout_lru_;
    std::unordered_map<LayoutKeyRef, std::list<LayoutEntry>::iterator, LayoutKeyHash> layouts_;
    size_t layout_hits_ = 0, layout_misses_ = 0;

    static inline uint32_t blend_pixel(uint32_t dst, uint32_t rgba, unsigned a) {
        if (a >= 255u) return rgba | 0xff000000u;
        const unsigned inv = 255u - a;
        const unsigned r = (((rgba & 255u) * a + (dst & 255u) * inv + 128u) * 257u) >> 16;
        const unsigned g = ((((rgba >> 8) & 255u) * a + ((dst >> 8) & 255u) * inv + 128u) * 257u) >> 16;
        const unsigned b = ((((rgba >> 16) & 255u) * a + ((dst >> 16) & 255u) * inv + 128u) * 257u) >> 16;
        return 0xff000000u | r | (g << 8) | (b << 16);
    }

    static void ensure_oblique(Glyph& g, int height, int64_t baseline_off) {
        if (g.oblique_ready && g.oblique_height == height && g.oblique_baseline_off == baseline_off)
            return;
        int min_dx = INT_MAX, max_dx = INT_MIN;
        for (int gy = 0; gy < g.height; ++gy) {
            const double shift = (height * 11.0 / 14.0 - double(baseline_off + g.y + gy)) * 0.21255656167;
            const int rfirst = int(std::floor(shift)) - 1;
            const int rend = g.width + int(std::ceil(shift)) + 1;
            if (rfirst < min_dx) min_dx = rfirst;
            if (rend > max_dx) max_dx = rend;
        }
        g.oblique_dx = min_dx;
        g.oblique_w = std::max(0, max_dx - min_dx);
        g.oblique_height = height;
        g.oblique_baseline_off = baseline_off;
        g.oblique_pixels.assign(size_t(g.height) * size_t(g.oblique_w), 0);
        for (int gy = 0; gy < g.height; ++gy) {
            const double shift = (height * 11.0 / 14.0 - double(baseline_off + g.y + gy)) * 0.21255656167;
            const int rfirst = int(std::floor(shift)) - 1;
            const int rend = g.width + int(std::ceil(shift)) + 1;
            const unsigned char* src_row = g.pixels.data() + size_t(gy) * size_t(g.width);
            unsigned char* out_row = g.oblique_pixels.data() + size_t(gy) * size_t(g.oblique_w);
            for (int rel_x = rfirst; rel_x < rend; ++rel_x) {
                const double sample = double(rel_x) - shift;
                const int sx = int(std::floor(sample));
                const double f = sample - sx;
                const unsigned a0 = sx >= 0 && sx < g.width ? src_row[sx] : 0u;
                const unsigned a1 = sx + 1 >= 0 && sx + 1 < g.width ? src_row[sx + 1] : 0u;
                if (!a0 && !a1) continue;
                const unsigned a = unsigned(std::lround(a0 * (1.0 - f) + a1 * f));
                out_row[rel_x - min_dx] = static_cast<unsigned char>(std::min(255u, a));
            }
        }
        g.oblique_ready = true;
    }

    void evict_layout() {
        if (layout_lru_.empty()) return;
        const auto& victim = layout_lru_.front();
        layouts_.erase(LayoutKeyRef{victim.height, victim.text});
        layout_lru_.pop_front();
    }

    const Layout& cached_layout(const std::string& s, int height) {
        const LayoutKeyRef lookup{height, s};
        const auto found = layouts_.find(lookup);
        if (found != layouts_.end()) {
            layout_lru_.splice(layout_lru_.end(), layout_lru_, found->second);
            ++layout_hits_;
            return found->second->layout;
        }
        ++layout_misses_;
        while (layouts_.size() >= max_layout_cache) evict_layout();
        layout_lru_.push_back(LayoutEntry{height, s, make_layout(s, height)});
        auto it = std::prev(layout_lru_.end());
        layouts_.emplace(LayoutKeyRef{it->height, it->text}, it);
        return it->layout;
    }

    static uint32_t be32(const unsigned char* p) {
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }
    static bool valid_target(uint32_t* frame, size_t pitch, int height,
                             int maxwidth, int screenw, int screenh) {
        return frame && height > 0 && height <= 256 && maxwidth > 0 &&
               screenw > 0 && screenh > 0 && pitch >= size_t(screenw) &&
               pitch <= std::numeric_limits<size_t>::max() / size_t(screenh);
    }
    static int next_codepoint(const std::string& s, size_t& i) {
        const auto first = static_cast<unsigned char>(s[i++]);
        if (first < 0x80) return first;
        unsigned count = 0; uint32_t cp = 0, minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) { count = 1; cp = first & 31; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { count = 2; cp = first & 15; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { count = 3; cp = first & 7; minimum = 0x10000; }
        else return 0xfffd;
        if (count > s.size() - i) return 0xfffd;
        for (unsigned n = 0; n < count; ++n) {
            const auto c = static_cast<unsigned char>(s[i + n]);
            if ((c & 0xc0) != 0x80) return 0xfffd;
            cp = (cp << 6) | (c & 63);
        }
        i += count;
        return cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)
                   ? 0xfffd : static_cast<int>(cp);
    }
    Key select(int cp, int height) const {
        for (size_t f = 0; f < faces_.size(); ++f) {
            const int glyph = stbtt_FindGlyphIndex(&faces_[f].info, cp);
            if (glyph) return {f, glyph, height};
        }
        int glyph = stbtt_FindGlyphIndex(&faces_[0].info, 0xfffd);
        if (!glyph) glyph = stbtt_FindGlyphIndex(&faces_[0].info, '?');
        return {0, glyph, height};
    }
    std::shared_ptr<Glyph> bitmap(const Key& key) {
        const auto found = cache_.find(key);
        if (found != cache_.end()) {
            glyph_lru_.splice(glyph_lru_.end(), glyph_lru_, found->second);
            return found->second->second;
        }
        auto g = std::make_shared<Glyph>();
        const auto* info = &faces_[key.face].info;
        const float scale = stbtt_ScaleForMappingEmToPixels(info, float(key.height));
        int advance = 0, bearing = 0;
        stbtt_GetGlyphHMetrics(info, key.glyph, &advance, &bearing);
        g->advance = advance * scale;
        int right = 0, bottom = 0;
        stbtt_GetGlyphBitmapBox(info, key.glyph, scale, scale, &g->x, &g->y, &right, &bottom);
        g->width = right - g->x; g->height = bottom - g->y;
        if (g->width > 0 && g->height > 0 &&
            size_t(g->width) <= max_cache_bytes / size_t(g->height)) {
            g->pixels.resize(size_t(g->width) * g->height);
            stbtt_MakeGlyphBitmap(info, g->pixels.data(), g->width, g->height,
                                 g->width, scale, scale, key.glyph);
            bool ink = false;
            for (int y = 0; y < g->height; ++y) {
                const unsigned char* row = g->pixels.data() + size_t(y) * size_t(g->width);
                for (int x = 0; x < g->width; ++x) {
                    if (!row[x]) continue;
                    if (!ink) { g->left = g->right = x; g->top = g->bottom = y; ink = true; }
                    else {
                        if (x < g->left) g->left = x;
                        if (x > g->right) g->right = x;
                        if (y < g->top) g->top = y;
                        if (y > g->bottom) g->bottom = y;
                    }
                }
            }
        } else { g->width = g->height = 0; }
        while (!glyph_lru_.empty() && (cache_.size() >= max_cache_glyphs ||
               cache_bytes_ + g->pixels.size() > max_cache_bytes)) {
            const auto& victim = glyph_lru_.front();
            cache_bytes_ -= victim.second->pixels.size();
            cache_.erase(victim.first);
            glyph_lru_.pop_front();
        }
        cache_bytes_ += g->pixels.size();
        glyph_lru_.emplace_back(key, g);
        cache_.emplace(key, std::prev(glyph_lru_.end()));
        return g;
    }
    Layout make_layout(const std::string& s, int height) {
        Layout layout;
        double pen = 0;
        Key previous{0, 0, height}; bool have_previous = false;
        for (size_t i = 0; i < s.size();) {
            const int cp = next_codepoint(s, i);
            if (cp == '\n' || cp == '\r') break; // menu labels are single-line
            const Key key = select(cp == '\t' ? ' ' : cp, height);
            if (have_previous && previous.face == key.face) {
                const auto* info = &faces_[key.face].info;
                pen += stbtt_GetGlyphKernAdvance(info, previous.glyph, key.glyph) *
                       stbtt_ScaleForMappingEmToPixels(info, float(height));
            }
            auto g = bitmap(key);
            const int64_t gx = std::llround(pen);
            layout.glyphs.push_back({gx, g});
            if (g->right >= g->left && g->bottom >= g->top) {
                const int64_t left = gx + g->x + g->left, right = gx + g->x + g->right;
                const int64_t top = g->y + g->top, bottom = g->y + g->bottom;
                if (!layout.ink) { layout.left = left; layout.right = right;
                                  layout.top = top; layout.bottom = bottom; layout.ink = true; }
                else { layout.left = std::min(layout.left, left); layout.right = std::max(layout.right, right);
                       layout.top = std::min(layout.top, top); layout.bottom = std::max(layout.bottom, bottom); }
            }
            pen += g->advance;
            previous = key; have_previous = true;
        }
        layout.advance = pen;
        return layout;
    }
    static void paint(uint32_t* frame, size_t pitch, const Layout& layout,
                      int64_t x, int64_t baseline, uint32_t rgba,
                      int64_t clip_left, int64_t clip_right, int screenw, int screenh) {
        clip_left = std::max<int64_t>(0, clip_left);
        clip_right = std::min<int64_t>(screenw, clip_right);
        if (clip_left >= clip_right) return;
        const unsigned alpha = rgba >> 24;
        if (!alpha) return;
        const uint32_t opaque_rgba = rgba | 0xff000000u;
        const bool full_alpha = (alpha == 255u);
        for (const auto& p : layout.glyphs) {
            const Glyph& g = *p.glyph;
            const int64_t left = x + p.x + g.x, top = baseline + g.y;
            const int64_t x0 = std::max<int64_t>(0, clip_left - left);
            const int64_t end_x = std::min<int64_t>(g.width, clip_right - left);
            const int64_t start_y = std::max<int64_t>(0, -top);
            const int64_t end_y = std::min<int64_t>(g.height, int64_t(screenh) - top);
            if (x0 >= end_x || start_y >= end_y) continue;
            for (int64_t gy = start_y; gy < end_y; ++gy) {
                const unsigned char* src_row = g.pixels.data() + size_t(gy) * size_t(g.width);
                uint32_t* dst_row = frame + size_t(top + gy) * pitch + size_t(left);
                if (full_alpha) {
                    for (int64_t gx = x0; gx < end_x; ++gx) {
                        const unsigned a = src_row[gx];
                        if (!a) continue;
                        if (a == 255u) dst_row[gx] = opaque_rgba;
                        else dst_row[gx] = blend_pixel(dst_row[gx], rgba, a);
                    }
                } else {
                    for (int64_t gx = x0; gx < end_x; ++gx) {
                        const unsigned px = src_row[gx];
                        if (!px) continue;
                        const unsigned a = ((px * alpha + 128u) * 257u) >> 16;
                        if (!a) continue;
                        dst_row[gx] = blend_pixel(dst_row[gx], rgba, a);
                    }
                }
            }
        }
    }
};
} // namespace host_font
#endif
