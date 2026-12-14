#ifndef J2MEVM_RASTER_REGION_H
#define J2MEVM_RASTER_REGION_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace raster_region {
struct Clip { bool on = false; int x = 0, y = 0, w = 0, h = 0; };

inline uint32_t div255_exact(uint32_t v) { return (v + 1u + (v >> 8)) >> 8; }

// Clip in source traversal coordinates so self-blits keep their original read/write
// order. All rectangle arithmetic is widened before addition/subtraction.
template<int Transform, bool Alpha>
inline void pixels(const std::vector<uint8_t>& src, const std::vector<uint8_t>& alpha,
                   int sw, std::vector<uint8_t>& dst, int dw, int sx, int sy,
                   int w, int h, int dx, int dy, int64_t xx0, int64_t xx1,
                   int64_t yy0, int64_t yy1) {
    const uint8_t* const sp = src.data();
    const uint8_t* const ap = Alpha ? alpha.data() : nullptr;
    uint8_t* const dp = dst.data();
    const int64_t xstep = Transform < 4 ? ((Transform == 2 || Transform == 3) ? -3 : 3)
        : ((Transform == 6 || Transform == 7) ? -int64_t(dw) * 3 : int64_t(dw) * 3);
    for (int64_t yy = yy0; yy < yy1; ++yy) {
        int64_t ox = xx0, oy = yy;
        if constexpr (Transform == 1) oy = int64_t(h) - 1 - yy;
        if constexpr (Transform == 2) ox = int64_t(w) - 1 - xx0;
        if constexpr (Transform == 3) { ox = int64_t(w) - 1 - xx0; oy = int64_t(h) - 1 - yy; }
        if constexpr (Transform == 4) { ox = yy; oy = xx0; }
        if constexpr (Transform == 5) { ox = int64_t(h) - 1 - yy; oy = xx0; }
        if constexpr (Transform == 6) { ox = yy; oy = int64_t(w) - 1 - xx0; }
        if constexpr (Transform == 7) { ox = int64_t(h) - 1 - yy; oy = int64_t(w) - 1 - xx0; }
        size_t si = (size_t(int64_t(sy) + yy) * size_t(sw) + size_t(int64_t(sx) + xx0)) * 3;
        int64_t di = ((int64_t(dy) + oy) * dw + int64_t(dx) + ox) * 3;
        size_t ai = si / 3;
        if constexpr (Transform == 0 && Alpha) {
            for (int64_t xx = xx0; xx < xx1; ) {
                unsigned a = ap[ai];
                if (a == 0) {
                    int64_t run = xx + 1;
                    size_t ra = ai + 1;
                    while (run < xx1 && ap[ra] == 0) { ++run; ++ra; }
                    const size_t skip = size_t(run - xx);
                    si += skip * 3; ai = ra; di += int64_t(skip) * 3; xx = run;
                    continue;
                }
                if (a != 255) {
                    const unsigned inv = 255u - a;
                    uint8_t* const d = dp + size_t(di);
                    const uint8_t* const s = sp + si;
                    d[0] = uint8_t(div255_exact(s[0] * a + d[0] * inv));
                    d[1] = uint8_t(div255_exact(s[1] * a + d[1] * inv));
                    d[2] = uint8_t(div255_exact(s[2] * a + d[2] * inv));
                    ++xx; si += 3; ++ai; di += 3; continue;
                }
                int64_t run = xx + 1;
                size_t ra = ai + 1;
                while (run < xx1 && ap[ra] == 255) { ++run; ++ra; }
                const size_t n = size_t(run - xx);
                // Self-blits can overlap inside this opaque run. Keep
                // source traversal and run boundaries, not a whole-image swap.
                if (&src == &dst) std::memmove(dp + size_t(di), sp + si, n * 3);
                else std::memcpy(dp + size_t(di), sp + si, n * 3);
                si += n * 3; ai = ra; di += int64_t(n) * 3; xx = run;
            }
            continue;
        }
        if constexpr ((Transform == 2 || Transform == 3) && Alpha) {
            for (int64_t xx = xx0; xx < xx1; ) {
                unsigned a = ap[ai];
                if (a == 0) {
                    int64_t run = xx + 1;
                    size_t ra = ai + 1;
                    while (run < xx1 && ap[ra] == 0) { ++run; ++ra; }
                    const size_t skip = size_t(run - xx);
                    si += skip * 3; ai = ra; di -= int64_t(skip) * 3; xx = run;
                    continue;
                }
                uint8_t* const d = dp + size_t(di);
                const uint8_t* const s = sp + si;
                if (a == 255) {
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
                } else {
                    const unsigned inv = 255u - a;
                    d[0] = uint8_t(div255_exact(s[0] * a + d[0] * inv));
                    d[1] = uint8_t(div255_exact(s[1] * a + d[1] * inv));
                    d[2] = uint8_t(div255_exact(s[2] * a + d[2] * inv));
                }
                ++xx; si += 3; ++ai; di -= 3;
            }
            continue;
        }
        for (int64_t xx = xx0; xx < xx1; ++xx, si += 3, ++ai, di += xstep) {
            unsigned a = 255;
            if constexpr (Alpha) a = ap[ai];
            if (a == 0) continue;
            uint8_t* const d = dp + size_t(di);
            const uint8_t* const s = sp + si;
            if (a == 255) {
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            } else {
                const unsigned inv = 255u - a;
                d[0] = uint8_t(div255_exact(s[0] * a + d[0] * inv));
                d[1] = uint8_t(div255_exact(s[1] * a + d[1] * inv));
                d[2] = uint8_t(div255_exact(s[2] * a + d[2] * inv));
            }
        }
    }
}

inline void draw_scalar(const std::vector<uint8_t>& src, const std::vector<uint8_t>& alpha,
                 int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh,
                 int sx, int sy, int w, int h, int transform, int dx, int dy, const Clip& clip) {
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    // Image dimensions can come from untrusted data; refuse incomplete storage.
    uint64_t source_count = uint64_t(sw) * uint64_t(sh), destination_count = uint64_t(dw) * uint64_t(dh);
    if (source_count > src.size() / 3 || destination_count > dst.size() / 3 ||
        (!alpha.empty() && source_count > alpha.size())) return;
    int64_t left = 0, top = 0, right = dw, bottom = dh;
    if (clip.on) {
        left = std::max(left, int64_t(clip.x)); top = std::max(top, int64_t(clip.y));
        right = std::min(right, int64_t(clip.x) + clip.w); bottom = std::min(bottom, int64_t(clip.y) + clip.h);
    }
    if (left >= right || top >= bottom) return;
    const bool full_identity = transform == 0 && sx >= 0 && sy >= 0 &&
        int64_t(sx) + w <= sw && int64_t(sy) + h <= sh && dx >= left && dy >= top &&
        int64_t(dx) + w <= right && int64_t(dy) + h <= bottom;
    // Keep the old pointer loop and its /256 rounding for fully visible alpha
    // sprites. Every clipped/transformed fallback continues to divide by 255.
    if (full_identity && !alpha.empty()) {
        for (int yy = 0; yy < h; ++yy) {
            const uint8_t* ss = src.data() + (size_t(sy + yy) * sw + sx) * 3;
            const uint8_t* aa = alpha.data() + size_t(sy + yy) * sw + sx;
            uint8_t* dd = dst.data() + (size_t(dy + yy) * dw + dx) * 3;
            for (int xx = 0; xx < w; ) {
                uint8_t a = aa[xx];
                if (a == 0) { ++xx; ss += 3; dd += 3; continue; }
                if (a != 255) {
                    dd[0] = uint8_t((ss[0] * a + dd[0] * (255 - a)) >> 8);
                    dd[1] = uint8_t((ss[1] * a + dd[1] * (255 - a)) >> 8);
                    dd[2] = uint8_t((ss[2] * a + dd[2] * (255 - a)) >> 8);
                    ++xx; ss += 3; dd += 3; continue;
                }
                int run = xx + 1;
                while (run < w && aa[run] == 255) ++run;
                if (&src == &dst) std::memmove(dd, ss, size_t(run - xx) * 3);
                else std::memcpy(dd, ss, size_t(run - xx) * 3);
                ss += size_t(run - xx) * 3;
                dd += size_t(run - xx) * 3;
                xx = run;
            }
        }
        return;
    }
    int64_t xx0 = std::max(int64_t(0), -int64_t(sx)), yy0 = std::max(int64_t(0), -int64_t(sy));
    int64_t xx1 = std::min(int64_t(w), int64_t(sw) - sx), yy1 = std::min(int64_t(h), int64_t(sh) - sy);
    auto xclip = [&](int64_t lo, int64_t hi) { xx0 = std::max(xx0, lo); xx1 = std::min(xx1, hi); };
    auto yclip = [&](int64_t lo, int64_t hi) { yy0 = std::max(yy0, lo); yy1 = std::min(yy1, hi); };
    switch (transform) {
    case 1: xclip(left - dx, right - dx); yclip(int64_t(dy) + h - bottom, int64_t(dy) + h - top); break;
    case 2: xclip(int64_t(dx) + w - right, int64_t(dx) + w - left); yclip(top - dy, bottom - dy); break;
    case 3: xclip(int64_t(dx) + w - right, int64_t(dx) + w - left); yclip(int64_t(dy) + h - bottom, int64_t(dy) + h - top); break;
    case 4: xclip(top - dy, bottom - dy); yclip(left - dx, right - dx); break;
    case 5: xclip(top - dy, bottom - dy); yclip(int64_t(dx) + h - right, int64_t(dx) + h - left); break;
    case 6: xclip(int64_t(dy) + w - bottom, int64_t(dy) + w - top); yclip(left - dx, right - dx); break;
    case 7: xclip(int64_t(dy) + w - bottom, int64_t(dy) + w - top); yclip(int64_t(dx) + h - right, int64_t(dx) + h - left); break;
    default: xclip(left - dx, right - dx); yclip(top - dy, bottom - dy); break;
    }
    if (xx0 >= xx1 || yy0 >= yy1) return;
    if (alpha.empty() && transform == 0 && (&src != &dst || full_identity)) {
        for (int64_t yy = yy0; yy < yy1; ++yy) {
            const uint8_t* source = src.data() + (size_t(int64_t(sy) + yy) * sw + size_t(int64_t(sx) + xx0)) * 3;
            uint8_t* destination = dst.data() + (size_t(int64_t(dy) + yy) * dw + size_t(int64_t(dx) + xx0)) * 3;
            // Preserve row-by-row self-copy order. memmove defines overlapping
            // rows where the historical full-identity memcpy was undefined.
            if (&src == &dst) std::memmove(destination, source, size_t(xx1 - xx0) * 3);
            else std::memcpy(destination, source, size_t(xx1 - xx0) * 3);
        }
        return;
    }
#define J2MEVM_RASTER_CASE(N) case N: \
    if (alpha.empty()) pixels<N, false>(src, alpha, sw, dst, dw, sx, sy, w, h, dx, dy, xx0, xx1, yy0, yy1); \
    else pixels<N, true>(src, alpha, sw, dst, dw, sx, sy, w, h, dx, dy, xx0, xx1, yy0, yy1); break
    switch (transform) {
    J2MEVM_RASTER_CASE(1); J2MEVM_RASTER_CASE(2); J2MEVM_RASTER_CASE(3); J2MEVM_RASTER_CASE(4);
    J2MEVM_RASTER_CASE(5); J2MEVM_RASTER_CASE(6); J2MEVM_RASTER_CASE(7);
    default:
        if (alpha.empty()) pixels<0, false>(src, alpha, sw, dst, dw, sx, sy, w, h, dx, dy, xx0, xx1, yy0, yy1);
        else pixels<0, true>(src, alpha, sw, dst, dw, sx, sy, w, h, dx, dy, xx0, xx1, yy0, yy1);
    }
#undef J2MEVM_RASTER_CASE
}
// The first byte is a known 0 or 255. Only inspect whole words within this
// visible row. A short or mixed tail keeps the original byte comparisons.
inline size_t alpha_run(const uint8_t* row, size_t length, uint8_t value) {
    if (length == 1 || row[1] != value) return 1;
    size_t matched = 0;
    const uint64_t expected = value == 0 ? 0 : UINT64_MAX;
    while (length - matched >= sizeof(expected)) {
        uint64_t word;
        std::memcpy(&word, row + matched, sizeof(word));
        if (word != expected) break;
        matched += sizeof(word);
    }
    if (matched == 0) matched = 2;
    while (matched < length && row[matched] == value) ++matched;
    return matched;
}

// Probe only the middle of a long row. Mixed or short rows keep the ordinary
// pixel loop, so isolated transparent pixels do not each pay for a span test.
inline bool has_alpha_span(const uint8_t* row, size_t length) {
    if (length < 24) return false;
    const auto* middle = row + (length-sizeof(uint64_t))/2;
    if (middle[0] != middle[1] || (middle[0] != 0 && middle[0] != 255)) return false;
    uint64_t word;
    std::memcpy(&word, middle, sizeof(word));
    return word == 0 || word == UINT64_MAX;
}

template<bool FullyVisible, bool Wide>
inline void alpha_row(const uint8_t* src, const uint8_t* alpha, uint8_t* dst, size_t length) {
    for (size_t x = 0; x < length;) {
        const unsigned a = alpha[x];
        if (a == 0 || a == 255) {
            size_t run = 1;
            if constexpr (Wide) {
                run = alpha_run(alpha+x, length-x, uint8_t(a));
            } else if (a) {
                while (run < length-x && alpha[x+run] == 255) ++run;
            }
            if (a) std::memcpy(dst, src, run*3);
            x += run; src += run*3; dst += run*3;
        } else {
            const unsigned inv = 255u - a;
            if constexpr (FullyVisible) {
                dst[0] = uint8_t((src[0] * a + dst[0] * inv) >> 8);
                dst[1] = uint8_t((src[1] * a + dst[1] * inv) >> 8);
                dst[2] = uint8_t((src[2] * a + dst[2] * inv) >> 8);
            } else {
                dst[0] = uint8_t(div255_exact(src[0] * a + dst[0] * inv));
                dst[1] = uint8_t(div255_exact(src[1] * a + dst[1] * inv));
                dst[2] = uint8_t(div255_exact(src[2] * a + dst[2] * inv));
            }
            ++x; src += 3; dst += 3;
        }
    }
}


// Separate the general renderer so small, noisy, aliased and transformed draws
// reach its original pixel loops without testing for a wide span at every pixel.
inline bool try_alpha_rows(const std::vector<uint8_t>& src, const std::vector<uint8_t>& alpha,
    int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh, int sx, int sy,
    int w, int h, int dx, int dy, const Clip& clip) {
    if (w < 24 || h <= 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 ||
        &src == &dst || &alpha == &dst) return false;
    const uint64_t source_count=uint64_t(sw)*sh, dest_count=uint64_t(dw)*dh;
    if (source_count > alpha.size() || source_count > src.size()/3 || dest_count > dst.size()/3) return false;
    int64_t l=std::max({int64_t(0),-int64_t(sx),-int64_t(dx)});
    int64_t r=std::min({int64_t(w),int64_t(sw)-sx,int64_t(dw)-dx});
    int64_t t=std::max({int64_t(0),-int64_t(sy),-int64_t(dy)});
    int64_t b=std::min({int64_t(h),int64_t(sh)-sy,int64_t(dh)-dy});
    if (clip.on) {
        l=std::max(l,int64_t(clip.x)-dx);r=std::min(r,int64_t(clip.x)+clip.w-dx);
        t=std::max(t,int64_t(clip.y)-dy);b=std::min(b,int64_t(clip.y)+clip.h-dy);
    }
    if (r-l < 24 || t >= b) return false;
    const size_t width=size_t(r-l);
    const size_t source_start=size_t(int64_t(sy)+t)*sw+size_t(int64_t(sx)+l);
    const auto* mask=alpha.data()+source_start;
    const size_t rows=size_t(b-t);
    if (!has_alpha_span(mask,width) && !has_alpha_span(mask+(rows/2)*sw,width)) return false;
    if (rows>2 && !has_alpha_span(mask+(rows-1)*sw,width) && !has_alpha_span(mask+(rows/4)*sw,width)) return false;
    const auto* rgb=src.data()+source_start*3;
    auto* output=dst.data()+(size_t(int64_t(dy)+t)*dw+size_t(int64_t(dx)+l))*3;
    const bool full=l==0 && t==0 && r==w && b==h;
    for (size_t y=0;y<rows;++y) {
        const auto* aa=mask+y*sw;
        const auto* ss=rgb+y*sw*3;
        auto* dd=output+y*dw*3;
        if (has_alpha_span(aa,width)) {
            if (full) alpha_row<true,true>(ss,aa,dd,width);
            else alpha_row<false,true>(ss,aa,dd,width);
        } else {
            if (full) alpha_row<true,false>(ss,aa,dd,width);
            else alpha_row<false,false>(ss,aa,dd,width);
        }
    }
    return true;
}

inline void draw(const std::vector<uint8_t>& src, const std::vector<uint8_t>& alpha,
                 int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh,
                 int sx, int sy, int w, int h, int transform, int dx, int dy, const Clip& clip) {
    if (w >= 24 && transform == 0 && !alpha.empty() &&
        try_alpha_rows(src,alpha,sw,sh,dst,dw,dh,sx,sy,w,h,dx,dy,clip)) return;
    draw_scalar(src,alpha,sw,sh,dst,dw,dh,sx,sy,w,h,transform,dx,dy,clip);
}
} // namespace raster_region
#endif
