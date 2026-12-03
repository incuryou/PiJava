#pragma once
#include "menu_actions.h"
#include <chrono>
#include "presentation/filters.h"
#include "presentation/viewport.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "switch_buttons.h"
#include "game_icon_pixels.h"
#include "playtime_display.h"
#include "menu_sort.h"

// Native host UI only. Pitch is measured in uint32_t pixels, not bytes.
// The text callback owns glyph drawing and must honor maxWidth (in pixels).
namespace host_menu {
// Optional compose substages. Disabled by default so existing tests and
// pixel comparisons are unaffected. The Switch menu enables this around
// a single render_menu call.
struct ComposeSplit {
    int64_t clear_us=0, rows_us=0, text_us=0, icons_us=0, oblique_us=0;
};
inline ComposeSplit g_compose_split{};
inline bool g_compose_split_on=false;
inline int64_t compose_now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}


constexpr int width = 1280;
constexpr int height = 720;
constexpr int visible_rows = 10;
constexpr int bezel_count = 8;
// ID 0 remains reserved for old records, but is no longer selectable.
inline constexpr std::array<int,4> bezel_choices={{4,5,6,j2me_present::adaptive_bezel}};
inline int next_bezel(int current){
    if(current==0)return j2me_present::adaptive_bezel;
    for(size_t i=0;i<bezel_choices.size();++i)if(bezel_choices[i]==current)return bezel_choices[(i+1)%bezel_choices.size()];
    return bezel_choices[0];
}
constexpr int game_x = 400;
constexpr int game_y = 40;
constexpr int game_width = 480;
constexpr int game_height = 640;

struct Settings {
    int bezel = 4; // Default: cream controller skin.
    bool show_fps = true;
    display_filter::Filter filter = display_filter::Filter::Original;
    int rotation = 0; // Clockwise quarter turns, independent of the bezel.
    int canvas = 0; // Selected game only; persisted by the host sidecar.
    int default_speed = 60;
};

enum class Focus { Games = 0, Bezel = 1, Filter = 2, Speed = 3, Fps = 4, Rotation = 5, Order = 6 };

// The renderer and touchscreen share these header bounds.
inline constexpr j2me_present::Viewport library_favorites_rect{40,26,208,56};
inline constexpr j2me_present::Viewport library_all_rect{248,26,208,56};
inline bool library_header_hit(const j2me_present::Viewport& r,int x,int y){return x>=r.x&&y>=r.y&&x<r.x+r.w&&y<r.y+r.h;}
inline int library_tab_hit(int x,int y){return library_header_hit(library_favorites_rect,x,y)?0:library_header_hit(library_all_rect,x,y)?1:-1;}

inline Focus option_step(Focus focus,int direction){
    constexpr Focus order[]={Focus::Bezel,Focus::Filter,Focus::Rotation,Focus::Speed,Focus::Fps,Focus::Order};
    int index=0;
    for(int i=0;i<6;++i)if(order[i]==focus){index=i;break;}
    return order[menu_actions::move(index,direction>0?1:direction<0?-1:0,6)];
}
inline bool change_filter(Settings& settings,int direction){
    if(!direction)return false;
    const int current=int(display_filter::normalized(settings.filter));
    settings.filter=static_cast<display_filter::Filter>((current+(direction>0?1:display_filter::count-1))%display_filter::count);
    return true;
}

inline bool change_rotation(Settings& settings, int direction) {
    if (!direction) return false;
    const int current = settings.rotation >= 0 && settings.rotation < 4 ? settings.rotation : 0;
    settings.rotation = (current + (direction > 0 ? 1 : 3)) % 4;
    return true;
}
inline const char* rotation_name(int rotation) {
    constexpr const char* names[] = {"0°", "90°", "180°", "270°"};
    return names[rotation >= 0 && rotation < 4 ? rotation : 0];
}

inline constexpr int canvas_count = 17;
inline std::pair<int, int> canvas_size(int canvas) {
    constexpr std::pair<int, int> sizes[] = {{0,0},{128,128},{128,160},{176,205},{176,208},{176,220},{208,208},{240,320},{240,400},{320,240},{320,480},{352,416},{360,360},{360,640},{480,800},{640,360},{800,480}};
    return sizes[canvas >= 0 && canvas < canvas_count ? canvas : 0];
}
inline const char* canvas_name(int canvas) {
    if (canvas == -1) return "自定义（现有配置）";
    constexpr const char* names[] = {"自动", "128×128", "128×160", "176×205", "176×208", "176×220", "208×208", "240×320", "240×400", "320×240", "320×480", "352×416", "360×360", "360×640", "480×800", "640×360", "800×480"};
    return names[canvas >= 0 && canvas < canvas_count ? canvas : 0];
}
inline bool change_canvas(Settings& settings, int direction) {
    if (!direction) return false;
    if (settings.canvas == -1) {
        settings.canvas = direction > 0 ? 0 : canvas_count - 1;
        return true;
    }
    const int current = settings.canvas >= 0 && settings.canvas < canvas_count ? settings.canvas : 0;
    settings.canvas = (current + (direction > 0 ? 1 : canvas_count - 1)) % canvas_count;
    return true;
}

using Text = std::function<void(int x, int y, const std::string& text,
                               uint32_t packed, int pixelHeight, int maxWidth)>;
// Same signature, but x/y identify the center of the rendered glyph ink.
using CenteredText = Text;
// Draw `text` as if its origin is origin_x, but only paint pixels in
// [clip_left, clip_right). Used by long-name scrolling so the host never
// writes left of the name box and does not need a keep/restore buffer.
using ClipText = std::function<void(int origin_x, int y, const std::string& text,
                                    uint32_t packed, int pixelHeight,
                                    int clip_left, int clip_right)>;

inline uint32_t color(uint32_t rgb) {
    return 0xff000000u | ((rgb & 0xffu) << 16) | (rgb & 0xff00u) |
           ((rgb >> 16) & 0xffu);
}

inline void rect(uint32_t* frame, size_t pitch, int x, int y, int w, int h,
                 uint32_t packed) {
    if (!frame || pitch < size_t(width) || w <= 0 || h <= 0) return;
    const int64_t right = int64_t(x) + w;
    const int64_t bottom = int64_t(y) + h;
    const int left = int(std::max<int64_t>(0, x));
    const int top = int(std::max<int64_t>(0, y));
    const int clipped_right = int(std::min<int64_t>(width, right));
    const int clipped_bottom = int(std::min<int64_t>(height, bottom));
    if (left >= clipped_right || top >= clipped_bottom) return;
    for (int row = top; row < clipped_bottom; ++row) {
        uint32_t* begin = frame + size_t(row) * pitch + size_t(left);
        std::fill(begin, begin + (clipped_right - left), packed);
    }
}

inline const char* bezel_name(int bezel) {
    switch (bezel) {
    case 4: return "手柄米白";
    case 5: return "手柄蓝";
    case 6: return "手柄黑";
    case j2me_present::adaptive_bezel:return "自适应屏幕";
    default: return "自适应屏幕";
    }
}

// Status line under the list (P8.11-r2 geometry): same right edge as the list text (82 + 754 = 836), 17 px.
constexpr int status_px = 17;
constexpr int status_width = 82 + 754 - 48;

inline int text_advance(const std::string& text, int size) {
    int width = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        int step = 1;
        if (c < 128) width += size / 2;
        else {
            width += size;
            if ((c & 0xe0) == 0xc0) step = 2;
            else if ((c & 0xf0) == 0xe0) step = 3;
            else if ((c & 0xf8) == 0xf0) step = 4;
        }
        if (i + size_t(step) > text.size()) break;
        i += size_t(step);
    }
    return width;
}

struct LibraryHeader {
    std::array<std::string,2> tabs;
    int tab_px=27,gap=0,y_left=0,y_caption_x=0,minus_left=0,minus_caption_x=0;
    j2me_present::Viewport toggle{};
};
inline LibraryHeader library_header_layout(int favorite_count,int total_count,
        const std::function<int(const std::string&,int)>& advance={}) {
    LibraryHeader h;h.tabs={"收藏列表 "+std::to_string(favorite_count),"全部游戏 "+std::to_string(total_count)};
    const auto measure=[&](const std::string& s,int px){return std::max(0,advance?advance(s,px):text_advance(s,px));};
    while(h.tab_px>18&&(measure(h.tabs[0],h.tab_px)>178||measure(h.tabs[1],h.tab_px)>178))--h.tab_px;
    h.gap=270-62-std::min(178,measure(h.tabs[0],h.tab_px));
    h.y_left=270+std::min(178,measure(h.tabs[1],h.tab_px))+h.gap;
    h.y_caption_x=h.y_left+kSwitchButtonN+10;
    const int y_right=h.y_caption_x+measure("切换",18);
    h.minus_left=y_right+h.gap;h.minus_caption_x=h.minus_left+kSwitchButtonN+10;
    h.toggle={h.y_left,30,y_right-h.y_left,52};
    return h;
}
inline bool library_toggle_hit(int x,int y,int favorite_count=0,int total_count=0,
        const std::function<int(const std::string&,int)>& advance={}) {
    return library_header_hit(library_header_layout(favorite_count,total_count,advance).toggle,x,y);
}

// P8.11: ping-pong scroll offset for a line wider than its box. Pauses 1.2 s at
// each end, moves 60 px/s. Returns 0 when the text fits. Pure function of time.
constexpr int scroll_pause_ms = 1200;
constexpr int scroll_px_per_s = 60;
inline int scroll_offset(int text_width, int box_width, int64_t ms) {
    const int over = text_width - box_width;
    if (over <= 0 || ms < 0) return 0;
    const int64_t move = int64_t(over) * 1000 / scroll_px_per_s;
    const int64_t cycle = 2 * (scroll_pause_ms + move);
    int64_t t = ms % cycle;
    if (t < scroll_pause_ms) return 0;
    t -= scroll_pause_ms;
    if (t < move) return int(t * scroll_px_per_s / 1000);
    t -= move;
    if (t < scroll_pause_ms) return over;
    t -= scroll_pause_ms;
    return over - int(t * scroll_px_per_s / 1000);
}

// Game names circulate within their own clip; detail/status scrolling retains
// the existing ping-pong contract.
inline int name_cycle_offset(int text_width,int box_width,int64_t ms){
    if(text_width<=box_width||ms<0)return 0;
    const int64_t travel=int64_t(text_width)+56;
    const int64_t cycle=1200+(travel*1000+43)/44;
    const int64_t t=ms%cycle;
    return t<1200?0:int((t-1200)*44/1000);
}

// Draw a five-point yellow star independently of shared-font glyph coverage.
inline void favorite_star(uint32_t* frame,size_t pitch,int cx,int cy,int diameter=24){
    if(!frame||pitch<size_t(width))return;
    const uint32_t gold=color(0xf4c542);
    static const auto trig=[](){
        std::array<std::pair<float,float>,10> t{};
        for(int i=0;i<10;++i){const float a=float(i)*0.62831853f-1.57079633f;t[size_t(i)]={std::cos(a),std::sin(a)};}
        return t;
    }();
    std::array<float,10> xs{},ys{},inv_dy{};
    for(int i=0;i<10;++i){const float r=diameter*(i%2?0.225f:0.5f);xs[size_t(i)]=cx+trig[size_t(i)].first*r;ys[size_t(i)]=cy+trig[size_t(i)].second*r;}
    for(int i=0,j=9;i<10;j=i++)inv_dy[size_t(i)]=(ys[size_t(j)]!=ys[size_t(i)])?(xs[size_t(j)]-xs[size_t(i)])/(ys[size_t(j)]-ys[size_t(i)]):0.f;
    const int y0=std::max(0,cy-diameter/2),y1=std::min(height,cy+diameter/2+1);
    const int x0=std::max(0,cx-diameter/2),x1=std::min(width,cx+diameter/2+1);
    for(int y=y0;y<y1;++y){
        const float py=float(y)+0.5f;
        float cross[10];int nc=0;
        for(int i=0,j=9;i<10;j=i++)if((ys[size_t(i)]>py)!=(ys[size_t(j)]>py))cross[nc++]=(py-ys[size_t(i)])*inv_dy[size_t(i)]+xs[size_t(i)];
        if(!nc)continue;
        uint32_t* row=frame+size_t(y)*pitch;
        for(int x=x0;x<x1;++x){
            const float px=float(x)+0.5f;
            bool inside=false;for(int k=0;k<nc;++k)if(px<cross[k])inside=!inside;
            if(inside)row[size_t(x)]=gold;
        }
    }
}

// All lists use one header-derived anchor, never their own row digit count.
// With the real 27px header font 藏 ends at x115 (exclusive116): number
// exclusive-right108, icon116, title164. Additional digits expand left.
// The selected-row marker sits to the left of that row's number, one actual
// character width (the glyph "0" at the number size) away. Longer numbers
// push the marker left; if the longest number would clip it, the whole
// column set shifts right so the marker stays in the visible area.
struct GameColumns {int number_right=0,icon_x=0,title_x=0;};
inline GameColumns game_columns(size_t,const std::function<int(const std::string&,int)>& ={},int icon_left=116){
    return {icon_left-8,icon_left,icon_left+game_icons::side+8};
}

constexpr int row_marker_size = 8;
constexpr int row_marker_min_left = 8;
constexpr int row_marker_highlight_x = 24;
constexpr int row_marker_highlight_w = 836;
constexpr int row_marker_highlight_pad = 8;
constexpr int row_number_px = 24;

inline int row_char_gap(const std::function<int(const std::string&,int)>& width_of={}){
    const int gap=width_of?width_of("0",row_number_px):text_advance("0",row_number_px);
    return std::max(1,gap);
}
inline int row_marker_x(int number_right,int number_width,int char_gap){
    return number_right-number_width-char_gap-row_marker_size;
}
inline void reserve_row_marker(GameColumns& columns,int widest_number,int char_gap){
    const int reserved=row_marker_size+char_gap+widest_number;
    if(columns.number_right-reserved<row_marker_min_left){
        const int shift=row_marker_min_left-(columns.number_right-reserved);
        columns.number_right+=shift;
        columns.icon_x+=shift;
        columns.title_x+=shift;
    }
}
inline void row_highlight_rect(int marker_leftmost,int& x,int& w){
    x=row_marker_highlight_x;
    w=row_marker_highlight_w;
    if(marker_leftmost-row_marker_highlight_pad<x){
        x=std::max(0,marker_leftmost-row_marker_highlight_pad);
        w=row_marker_highlight_w+(row_marker_highlight_x-x);
    }
}
inline void game_icon(uint32_t* frame,size_t pitch,int x,int y,const game_icons::Ptr& icon){
    if(!frame||pitch<size_t(width))return;
    constexpr int side=game_icons::side;
    if(!icon){
        rect(frame,pitch,x,y,side,side,color(0xd9d9d9));rect(frame,pitch,x+1,y+1,side-2,side-2,color(0xe9e9e9));
        for(int row=0;row<2;++row)for(int col=0;col<2;++col)rect(frame,pitch,x+(side-16)/2+col*9,y+(side-16)/2+row*9,7,7,color(0xb0b0b0));
        return;
    }
    const int r0=std::max(0,-y),r1=std::min(side,height-y);
    const int c0=std::max(0,-x),c1=std::min(side,width-x);
    for(int row=r0;row<r1;++row){
        const uint32_t* src_row=icon->pixels.data()+size_t(row)*side;
        uint32_t* dst_row=frame+size_t(y+row)*pitch+size_t(x);
        for(int col=c0;col<c1;++col){
            const uint32_t sample=src_row[col];const unsigned a=sample>>24;if(!a)continue;
            if(a==255u){dst_row[col]=sample|0xff000000u;continue;}
            const uint32_t dest=dst_row[col];const unsigned inv=255u-a;
            const unsigned r=(((sample&255u)*a+(dest&255u)*inv+128u)*257u)>>16;
            const unsigned g=((((sample>>8)&255u)*a+((dest>>8)&255u)*inv+128u)*257u)>>16;
            const unsigned b=((((sample>>16)&255u)*a+((dest>>16)&255u)*inv+128u)*257u)>>16;
            dst_row[col]=0xff000000u|r|(g<<8)|(b<<16);
        }
    }
}

inline void render_menu(uint32_t* frame, size_t pitch,
                        const std::vector<std::string>& labels, int sel,
                        Focus focus, const Settings& settings,
                        const std::string& status, const Text& text,
                        const CenteredText& centered = CenteredText{},
                        const std::string& speed_label = "60帧",
                        const std::vector<uint8_t>& saved = {},
                        const std::function<int(const std::string&, int)>& advance = {},
                        const std::vector<std::string>& details = {},
                        int64_t scroll_ms = 0,
                        bool* scrolling = nullptr,
                        bool status_error = false,
                        bool status_neutral = true,
                        const std::vector<uint8_t>& favorites = {},
                        bool favorites_tab = false,
                        const std::string& search_query = {},
                        int favorite_count = -1,
                        int total_count = -1,
                        const std::function<game_icons::Ptr(size_t)>& icon = {},
                        const std::function<int(const std::string&,int)>& ink_right = {},
                        const std::vector<playtime_display::Info>& history = {},
                        const Text& history_text = {},
                        const std::function<int(const std::string&,int)>& history_advance = {},
                        const std::string& order_label = "默认",
                        const ClipText& clip_text = {}) {
    if (scrolling) *scrolling = false;
    if (!frame || pitch < size_t(width)) return;
    const uint32_t background = color(0xf3f3f3);
    const uint32_t selected = color(0xf4dddd);
    const uint32_t foreground = color(0x262626);
    const uint32_t secondary = color(0x696969);
    const uint32_t line_color = color(0xd5d5d5);
    const uint32_t accent = color(0xd91526);
    const uint32_t on_accent = color(0xffffff);
    const int64_t clear_started=g_compose_split_on?compose_now_us():0;
    rect(frame, pitch, 0, 0, width, height, background);
    rect(frame, pitch, 0, 0, width, 6, accent);
    if(g_compose_split_on)g_compose_split.clear_us+=compose_now_us()-clear_started;
    const auto label = [&](int x, int y, const std::string& s, uint32_t c,
                           int px, int max_width) {
        if (text && !s.empty()) text(x, y, s, c, px, max_width);
    };
    struct WidthEntry { int px; std::string s; int adv; };
    std::vector<WidthEntry> width_cache;
    width_cache.reserve(32);
    const auto measure = [&](const std::string& s, int px) {
        for (const auto& e : width_cache)
            if (e.px == px && e.s == s) return e.adv;
        int adv = advance ? advance(s, px) : text_advance(s, px);
        if (adv < 0) adv = 0;
        width_cache.push_back({px, s, adv});
        return adv;
    };
    // Draws s inside [x, x+box) scrolled by the time-based offset. Hard-clips
    // to the box so nothing is written left of x; cycle's second copy is also
    // clipped to the box (never a full second layout/draw of the off-screen
    // part). Pixel result matches the previous keep/restore implementation.
    const auto scrolled = [&](int x, int y, const std::string& s, uint32_t c, int px, int box,bool cycle=false) {
        if (!text || s.empty() || box <= 0) return;
        const int w = measure(s, px);
        if (w > box && scrolling) *scrolling = true;  // keep repainting through the end pauses
        const int off = cycle?name_cycle_offset(w,box,scroll_ms):scroll_offset(w, box, scroll_ms);
        if (off <= 0) { text(x, y, s, c, px, box); return; }
        const auto paint_clipped = [&](int origin) {
            if (clip_text) { clip_text(origin, y, s, c, px, x, x + box); return; }
            // Fallback when the host did not supply a clip callback: still
            // honour the right edge through maxWidth. Without a left clip,
            // this may write left of the box (tests at off==0 never reach here).
            const int maxw = x + box - origin;
            if (maxw > 0) text(origin, y, s, c, px, maxw);
        };
        paint_clipped(x - off);
        if (cycle) {
            const int next = x - off + w + 56;
            if (next < x + box) paint_clipped(next);
        }
    };
    // Shapes use a one-pixel coverage boundary in the existing CPU buffer.
    const auto pixel = [&](int x, int y, uint32_t c, float coverage) {
        if (x < 0 || x >= width || y < 0 || y >= height || coverage <= 0) return;
        uint32_t& dst = frame[size_t(y) * pitch + size_t(x)];
        if (coverage >= 1) { dst = c; return; }
        uint32_t mixed = 0xff000000u;
        for (int shift = 0; shift < 24; shift += 8) {
            const float from = float((dst >> shift) & 255u);
            const float to = float((c >> shift) & 255u);
            mixed |= uint32_t(from + (to - from) * coverage + 0.5f) << shift;
        }
        dst = mixed;
    };
    const auto rounded = [&](int x, int y, int w, int h, float radius, uint32_t c) {
        if (w <= 0 || h <= 0) return;
        const int x0 = std::max(0, x), x1 = std::min(width, x + w);
        const int y0 = std::max(0, y), y1 = std::min(height, y + h);
        if (x0 >= x1 || y0 >= y1) return;
        const float cx = float(x) + float(w) * 0.5f;
        const float cy = float(y) + float(h) * 0.5f;
        const float inner_x = float(w) * 0.5f - radius;
        const float inner_y = float(h) * 0.5f - radius;
        const float r_in = std::max(0.0f, radius - 0.51f);
        const float r_out = radius + 0.51f;
        const float r_in_sq = r_in * r_in;
        const float r_out_sq = r_out * r_out;
        if (inner_x >= 0.0f && inner_y >= 0.0f) {
            const int r_int = std::max(0, int(std::ceil(radius)));
            const int mid_y0 = std::min(y1, std::max(y0, y + r_int));
            const int mid_y1 = std::max(mid_y0, std::min(y1, y + h - r_int));
            const int mid_x0 = std::min(x1, std::max(x0, x + r_int));
            const int mid_x1 = std::max(mid_x0, std::min(x1, x + w - r_int));
            for (int yy = mid_y0; yy < mid_y1; ++yy) {
                uint32_t* row_ptr = frame + size_t(yy) * pitch;
                std::fill(row_ptr + size_t(x0), row_ptr + size_t(x1), c);
            }
            const auto paint_band_row = [&](int yy) {
                const float dy = std::max(0.0f, std::fabs(float(yy) + 0.5f - cy) - inner_y);
                const float dy2 = dy * dy;
                uint32_t* row_ptr = frame + size_t(yy) * pitch;
                if (mid_x0 < mid_x1) {
                    if (dy <= r_in) std::fill(row_ptr + size_t(mid_x0), row_ptr + size_t(mid_x1), c);
                    else {
                        const float cov = std::min(1.0f, radius + 0.5f - dy);
                        for (int xx = mid_x0; xx < mid_x1; ++xx) pixel(xx, yy, c, cov);
                    }
                }
                const auto corner_span = [&](int sx, int ex) {
                    for (int xx = sx; xx < ex; ++xx) {
                        const float dx = std::max(0.0f, std::fabs(float(xx) + 0.5f - cx) - inner_x);
                        const float d2 = dx * dx + dy2;
                        if (d2 <= r_in_sq) row_ptr[size_t(xx)] = c;
                        else if (d2 < r_out_sq) {
                            const float coverage = std::min(1.0f, radius + 0.5f - std::sqrt(d2));
                            pixel(xx, yy, c, coverage);
                        }
                    }
                };
                corner_span(x0, mid_x0);
                corner_span(mid_x1, x1);
            };
            for (int yy = y0; yy < mid_y0; ++yy) paint_band_row(yy);
            for (int yy = mid_y1; yy < y1; ++yy) paint_band_row(yy);
            return;
        }
        for (int yy = y0; yy < y1; ++yy) {
            const float dy = std::max(0.0f, std::fabs(float(yy) + 0.5f - cy) - inner_y);
            const float dy2 = dy * dy;
            uint32_t* row_ptr = frame + size_t(yy) * pitch;
            for (int xx = x0; xx < x1; ++xx) {
                const float dx = std::max(0.0f, std::fabs(float(xx) + 0.5f - cx) - inner_x);
                const float d2 = dx * dx + dy2;
                if (d2 <= r_in_sq) row_ptr[size_t(xx)] = c;
                else if (d2 < r_out_sq) {
                    const float coverage = std::min(1.0f, radius + 0.5f - std::sqrt(d2));
                    pixel(xx, yy, c, coverage);
                }
            }
        }
    };
    // Kenney Nintendo Switch face buttons: one dark disk, white letter inside.
    const auto switch_key = [&](int cx, int cy, char key) {
        if(key=='+'||key=='-') {
            rounded(cx-15,cy-15,30,30,15.0f,color(0x2a2a2a));
            rect(frame,pitch,cx-7,cy-1,15,3,on_accent);
            if(key=='+')rect(frame,pitch,cx-1,cy-7,3,15,on_accent);
            return;
        }
        constexpr int n = kSwitchButtonN;
        const uint32_t* icon = switch_button_icon(key);
        const int left = cx - n / 2;
        const int top = cy - n / 2;
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const uint32_t sample = icon[y * n + x];
                const unsigned alpha = sample >> 24;
                if (!alpha) continue;
                pixel(left + x, top + y, sample | 0xff000000u, alpha / 255.0f);
            }
        }
    };

    constexpr int header_center_y=57;
    const int favorite_total=favorite_count>=0?favorite_count:favorites_tab?int(labels.size()):int(std::count_if(favorites.begin(),favorites.end(),[](uint8_t v){return v!=0;}));
    const int all_total=total_count>=0?total_count:int(labels.size());
    const auto header=library_header_layout(favorite_total,all_total,advance);
    const auto& tabs=header.tabs;
    const int tab_x[]={62,270};
    const int tab_px=header.tab_px;
    // L3-style tabs: a red vertical marker, no selected-card background.
    rect(frame,pitch,favorites_tab?45:253,43,5,28,accent);
    for(int tab=0;tab<2;++tab){const auto ink=(favorites_tab==(tab==0))?foreground:secondary;
        if(centered)centered(tab_x[tab]+measure(tabs[tab],tab_px)/2,header_center_y,tabs[tab],ink,tab_px,178);
        else label(tab_x[tab],header_center_y-tab_px/2,tabs[tab],ink,tab_px,178);
    }
    const int y_left=header.y_left,y_caption_x=header.y_caption_x;
    switch_key(y_left+kSwitchButtonN/2,header_center_y,'Y');
    if(centered)centered(y_caption_x+measure("切换",18)/2,header_center_y,"切换",secondary,18,86);
    else label(y_caption_x,48,"切换",secondary,18,86);
    const bool selected_favorite=!labels.empty()&&sel>=0&&size_t(sel)<labels.size()&&
        (favorites_tab||(size_t(sel)<favorites.size()&&favorites[size_t(sel)]));
    const std::string favorite_action=selected_favorite?"取消收藏":"收藏游戏";
    switch_key(header.minus_left+kSwitchButtonN/2,header_center_y,'-');
    if(centered)centered(header.minus_caption_x+measure(favorite_action,18)/2,header_center_y,favorite_action,secondary,18,110);
    else label(header.minus_caption_x,header_center_y-9,favorite_action,secondary,18,110);
    switch_key(1125, header_center_y, '+');
    if(centered)centered(1151+measure("更多设置",18)/2,header_center_y,"更多设置",secondary,18,95);
    else label(1151,header_center_y-9,"更多设置",secondary,18,95);
    label(920,header_center_y-11,"全局默认设置",foreground,22,182);
    rect(frame, pitch, 892, 91, 1, 524, line_color);

    const size_t count = labels.size();
    const size_t selected_index = count == 0 ? 0 :
        std::min<size_t>(sel < 0 ? 0 : size_t(sel), count - 1);
    const size_t first = (selected_index / visible_rows) * visible_rows;
    // Reuse this full-library header's font size for favorites and search too.
    // The trusted menu font has zero left ink bearing for 收. Match the same
    // integer-centered origin as draw_centered (including its half-pixel round).
    const auto header_ink_right=[&](const std::string& s){return ink_right?ink_right(s,tab_px):measure(s,tab_px);};
    const int header_origin=centered?int(std::lround(62+measure(tabs[0],tab_px)/2-(header_ink_right(tabs[0])-1)*0.5)):62;
    auto columns=game_columns(count,advance,header_origin+header_ink_right("收藏"));
    // Reserve the same marker gutter for every row, using actual font ink
    // widths (not the title-cache limit or an assumed decimal digit width).
    int widest_number=0;
    const size_t number_digits=std::to_string(std::max(size_t(1),count)).size();
    const auto number_extent=[&](const std::string& s){return ink_right?ink_right(s,row_number_px):measure(s,row_number_px);};
    for(char digit='0';digit<='9';++digit){
        const std::string probe=std::string(number_digits,digit)+".";
        widest_number=std::max(widest_number,number_extent(probe));
    }
    const int char_gap=std::max(1,number_extent("0"));
    reserve_row_marker(columns,widest_number,char_gap);
    const int marker_leftmost=row_marker_x(columns.number_right,widest_number,char_gap);
    int highlight_x=row_marker_highlight_x,highlight_w=row_marker_highlight_w;
    row_highlight_rect(marker_leftmost,highlight_x,highlight_w);
    if (count == 0) {
        label(82, 131, !search_query.empty()?"未找到游戏":favorites_tab?"暂无收藏":"暂无游戏", secondary, 24, 754);
        label(82, 178, !search_query.empty()?"请尝试其他名称":favorites_tab?"可在全部游戏中按 - 收藏游戏":"请将 JAR 游戏放入 /switch/j2me/games/", secondary, 20, 754);
    } else {
        for (int row = 0; row < visible_rows && first + size_t(row) < count; ++row) {
            const size_t index = first + size_t(row);
            const int y = 91 + row * 50;
            const std::string number=std::to_string(index+1)+".";
            const int number_width=std::max(1,number_extent(number));
            if (index == selected_index) {
                if (focus == Focus::Games) rounded(highlight_x, y, highlight_w, 46, 12.0f, selected);
                // Marker is always drawn on the selected row (appearance and
                // meaning unchanged). Its x tracks this row's number width,
                // one real character gap to the left, and is never omitted.
                const int marker_x=row_marker_x(columns.number_right,number_width,char_gap);
                rounded(marker_x, y + 19, row_marker_size, row_marker_size, 4.0f, focus == Focus::Games ? accent : secondary);
            }
            const playtime_display::Info info=index<history.size()?history[index]:playtime_display::Info{};
            const auto history_width=[&](const std::string& s){return history_advance?history_advance(s,14):measure(s,14);};
            const auto history_label=[&](int x,int yy,const std::string& s,int w){
                if(history_text)history_text(x,yy,s,secondary,14,w);
                else label(x,yy,s,secondary,14,w);
            };
            const int64_t oblique_started=g_compose_split_on?compose_now_us():0;
            const std::string recent=info.recent.size()<=64?info.recent:"记录不可用";
            const std::string total=info.duration.size()<=64?info.duration:"—";
            const int rw=history_width(recent);
            std::vector<std::pair<std::string,int>> pieces;size_t begin=0;
            while(begin<total.size()){
                const auto unit=total.find_first_of("hm",begin);
                if(unit==std::string::npos){pieces.push_back({total.substr(begin),pieces.empty()?0:6});break;}
                if(unit>begin)pieces.push_back({total.substr(begin,unit-begin),pieces.empty()?0:6});
                pieces.push_back({total.substr(unit,1),2});begin=unit+1;
            }
            int tw=0;for(const auto& p:pieces)tw+=p.second+history_width(p.first);
            int tx=758-tw/2;for(const auto& p:pieces){tx+=p.second;const int w=history_width(p.first);history_label(tx,y+3,p.first,w);tx+=w;}
            history_label(758-rw/2,y+25,recent,rw);
            if(g_compose_split_on)g_compose_split.oblique_us+=compose_now_us()-oblique_started;
            const bool mark = index < saved.size() && saved[index];
            const bool favorite = !favorites_tab && index < favorites.size() && favorites[index];
            constexpr int badge = 28, gap = 8, star = 24;
            const int64_t rows_started=g_compose_split_on?compose_now_us():0;
            label(columns.number_right-number_width,y+11,number,foreground,24,number_width);
            if(g_compose_split_on)g_compose_split.rows_us+=compose_now_us()-rows_started;
            const int64_t icons_started=g_compose_split_on?compose_now_us():0;
            game_icon(frame,pitch,columns.icon_x,y+(46-game_icons::side)/2,icon?icon(index):game_icons::Ptr{});
            if(g_compose_split_on)g_compose_split.icons_us+=compose_now_us()-icons_started;
            const int name_x=columns.title_x;
            const int name_limit=std::max(1,648-name_x-(mark?badge+gap:0)-(favorite?star+gap:0));
            const int64_t text_started=g_compose_split_on?compose_now_us():0;
            scrolled(name_x,y+11,labels[index],foreground,24,name_limit,true);
            if(g_compose_split_on)g_compose_split.text_us+=compose_now_us()-text_started;
            int tail=name_x+std::min(measure(labels[index],24),name_limit)+gap;
            if(favorite){favorite_star(frame,pitch,tail+star/2,y+23,star);tail+=star+gap;}
            if (mark) {
                rounded(tail, y + 9, badge, 28, 8.0f, accent);
                label(tail + 6, y + 15, "存", on_accent, 16, badge - 8);
            }
        }
    }

    const auto option = [&](int y, Focus option_focus, const std::string& name,
                            const std::string& value, bool enabled, int max_width) {
        if (focus == option_focus) {
            const int top=y==97?91:y-11,bottom=y==537?615:y+76;
            rounded(910,top+2,330,bottom-top-4,12.0f,selected);
        }
        label(920, y, name, secondary, 20, 310);
        label(920, y + 37, value, enabled ? foreground : secondary, 24, max_width);
    };
    option(97, Focus::Bezel, "遮罩", bezel_name(settings.bezel), true, 272);
    rect(frame, pitch, 920, 173, 310, 1, line_color);
    option(185, Focus::Filter, "滤镜", display_filter::name(settings.filter), true, 272);
    rect(frame, pitch, 920, 261, 310, 1, line_color);
    option(273, Focus::Rotation, "画面旋转", rotation_name(settings.rotation), true, 272);
    rect(frame, pitch, 920, 349, 310, 1, line_color);
    option(361, Focus::Speed, "运行速度", speed_label.empty() ? "60帧" : speed_label, true, 120);
    rect(frame, pitch, 920, 437, 310, 1, line_color);
    option(449, Focus::Fps, "显示帧率", settings.show_fps ? "开启" : "关闭", true, 190);
    {
        rounded(1178, 485, 52, 30, 15.0f, settings.show_fps ? accent : secondary);
        rounded(settings.show_fps ? 1203 : 1182, 489, 22, 22, 11.0f, on_accent);
    }
    rect(frame,pitch,920,525,310,1,line_color);
    option(537,Focus::Order,"列表顺序",order_label,true,272);
    // P8.11: no status -> the selected JAR's manifest name (details), else its label.
    // P8.11-r2: same right edge as the list text (82 + 754 = 836), left of the divider at 892.
    constexpr int detail_width = status_width;
    if (!status.empty()) label(48, 593, status, color(status_error?0xc81e41:status_neutral?0x718094:0x208351), status_px, detail_width);
    else if (count != 0)
        scrolled(48, 593, selected_index < details.size() && !details[selected_index].empty()
                              ? details[selected_index] : labels[selected_index], secondary, 20, detail_width);
    rect(frame, pitch, 48, 624, 1184, 1, line_color);
    // Match the approved preview: three compact hints, one confirm action.
    // Keep the same footer in either pane; X/B remain optional shortcuts.
    label(48, 660, "↑ ↓ 选择", secondary, 18, 90);
    label(160, 660, "← → 游戏 / 选项", secondary, 18, 148);
    label(326, 660, "L / R 翻页", secondary, 18, 148);
    if(!search_query.empty()){
        rounded(439,645,188,55,27.5f,accent);
        switch_key(472,672,'B');
        label(498,660,"清除搜索",on_accent,24,112);
    }

    rounded(936, 645, 140, 55, 27.5f, accent);
    switch_key(969, 672, 'X');
    label(995, 660, "继续", on_accent, 24, 65);
    rounded(1092, 645, 140, 55, 27.5f, accent);
    switch_key(1125, 672, 'A');
    label(1151, 660, "开始", on_accent, 24, 65);
}

// Fast retained-layer patch for main-menu marquee ticks: repaints ONLY
// overflowing game-name boxes and/or the bottom detail line on top of an
// already-rendered main-menu canvas, returning the tight dirty Y band.
// Pixel output is bit-for-bit identical to a full render_menu() call.
inline bool render_menu_scroll_patch(uint32_t* frame, size_t pitch,
                                     const std::vector<std::string>& labels, int sel,
                                     Focus focus, const std::string& status,
                                     const Text& text,
                                     const CenteredText& centered,
                                     const std::vector<uint8_t>& saved,
                                     const std::function<int(const std::string&, int)>& advance,
                                     const std::vector<std::string>& details,
                                     int64_t scroll_ms,
                                     const std::vector<uint8_t>& favorites,
                                     bool favorites_tab,
                                     int favorite_count,
                                     int total_count,
                                     const std::function<int(const std::string&, int)>& ink_right,
                                     const ClipText& clip_text,
                                     uint16_t& dirty_y0, uint16_t& dirty_y1) {
    dirty_y0 = 0; dirty_y1 = 0;
    if (!frame || pitch < size_t(width) || !text || !clip_text || labels.empty()) return false;
    const uint32_t background = color(0xf3f3f3);
    const uint32_t selected_bg = color(0xf4dddd);
    const uint32_t foreground = color(0x262626);
    const uint32_t secondary = color(0x696969);
    const auto measure = [&](const std::string& s, int px) {
        int adv = advance ? advance(s, px) : text_advance(s, px);
        return adv < 0 ? 0 : adv;
    };
    const int favorite_total = favorite_count >= 0 ? favorite_count :
        favorites_tab ? int(labels.size()) :
        int(std::count_if(favorites.begin(), favorites.end(), [](uint8_t v){ return v != 0; }));
    const int all_total = total_count >= 0 ? total_count : int(labels.size());
    const auto header = library_header_layout(favorite_total, all_total, advance);
    const int tab_px = header.tab_px;
    const auto header_ink_right = [&](const std::string& s){ return ink_right ? ink_right(s, tab_px) : measure(s, tab_px); };
    const int header_origin = centered ? int(std::lround(62 + measure(header.tabs[0], tab_px) / 2 - (header_ink_right(header.tabs[0]) - 1) * 0.5)) : 62;
    const size_t count = labels.size();
    const size_t selected_index = std::min<size_t>(sel < 0 ? 0 : size_t(sel), count - 1);
    const size_t first = (selected_index / visible_rows) * visible_rows;
    auto columns = game_columns(count, advance, header_origin + header_ink_right("收藏"));
    int widest_number = 0;
    const size_t number_digits = std::to_string(std::max(size_t(1), count)).size();
    const auto number_extent = [&](const std::string& s){ return ink_right ? ink_right(s, row_number_px) : measure(s, row_number_px); };
    for (char digit = '0'; digit <= '9'; ++digit) {
        const std::string probe = std::string(number_digits, digit) + ".";
        widest_number = std::max(widest_number, number_extent(probe));
    }
    const int char_gap = std::max(1, number_extent("0"));
    reserve_row_marker(columns, widest_number, char_gap);
    int min_y = height, max_y = 0;
    const auto include_band = [&](int y0, int y1) {
        if (y0 < min_y) min_y = std::max(0, y0);
        if (y1 > max_y) max_y = std::min(height, y1);
    };
    constexpr int badge = 28, gap = 8, star = 24;
    for (int row = 0; row < visible_rows && first + size_t(row) < count; ++row) {
        const size_t index = first + size_t(row);
        const bool mark = index < saved.size() && saved[index];
        const bool favorite = !favorites_tab && index < favorites.size() && favorites[index];
        const int name_x = columns.title_x;
        const int name_limit = std::max(1, 648 - name_x - (mark ? badge + gap : 0) - (favorite ? star + gap : 0));
        const int w = measure(labels[index], 24);
        if (w <= name_limit) continue;
        const int y = 91 + row * 50;
        const uint32_t bg = (index == selected_index && focus == Focus::Games) ? selected_bg : background;
        rect(frame, pitch, name_x, y, name_limit, 46, bg);
        const int off = name_cycle_offset(w, name_limit, scroll_ms);
        if (off <= 0) {
            text(name_x, y + 11, labels[index], foreground, 24, name_limit);
        } else {
            clip_text(name_x - off, y + 11, labels[index], foreground, 24, name_x, name_x + name_limit);
            const int next = name_x - off + w + 56;
            if (next < name_x + name_limit)
                clip_text(next, y + 11, labels[index], foreground, 24, name_x, name_x + name_limit);
        }
        include_band(y, y + 46);
    }
    if (status.empty()) {
        const std::string& detail = (selected_index < details.size() && !details[selected_index].empty())
            ? details[selected_index] : labels[selected_index];
        const int dw = measure(detail, 20);
        if (dw > status_width) {
            rect(frame, pitch, 48, 588, status_width, 35, background);
            const int off = scroll_offset(dw, status_width, scroll_ms);
            if (off <= 0) text(48, 593, detail, secondary, 20, status_width);
            else clip_text(48 - off, 593, detail, secondary, 20, 48, 48 + status_width);
            include_band(588, 623);
        }
    }
    if (min_y >= max_y) return false;
    dirty_y0 = uint16_t(min_y);
    dirty_y1 = uint16_t(max_y);
    return true;
}

// Fast retained-layer patch for same-page row selection changes on the main
// menu: repaints ONLY the old row, the new row, the bottom detail/status line,
// and (only when favorite state differs) the top-bar favorite caption.
// Skips full-screen clear, untouched rows, right option pane, and footer.
// Pixel output is bit-for-bit identical to a full render_menu() call.
inline bool render_menu_selection_patch(uint32_t* frame, size_t pitch,
                                        const std::vector<std::string>& labels,
                                        int prev_sel, int sel,
                                        Focus focus, const std::string& status,
                                        const Text& text,
                                        const CenteredText& centered,
                                        const std::vector<uint8_t>& saved,
                                        const std::function<int(const std::string&, int)>& advance,
                                        const std::vector<std::string>& details,
                                        bool status_error,
                                        bool status_neutral,
                                        const std::vector<uint8_t>& favorites,
                                        bool favorites_tab,
                                        int favorite_count,
                                        int total_count,
                                        const std::function<game_icons::Ptr(size_t)>& icon,
                                        const std::function<int(const std::string&, int)>& ink_right,
                                        const std::vector<playtime_display::Info>& history,
                                        const Text& history_text,
                                        const std::function<int(const std::string&, int)>& history_advance,
                                        uint16_t& dirty_y0, uint16_t& dirty_y1) {
    dirty_y0 = 0; dirty_y1 = 0;
    if (!frame || pitch < size_t(width) || !text || labels.empty() || focus != Focus::Games) return false;
    const size_t count = labels.size();
    if (prev_sel < 0 || size_t(prev_sel) >= count || sel < 0 || size_t(sel) >= count || prev_sel == sel) return false;
    const size_t prev_index = size_t(prev_sel);
    const size_t selected_index = size_t(sel);
    const size_t first = (selected_index / visible_rows) * visible_rows;
    if ((prev_index / visible_rows) * visible_rows != first) return false;

    const uint32_t background = color(0xf3f3f3);
    const uint32_t selected = color(0xf4dddd);
    const uint32_t foreground = color(0x262626);
    const uint32_t secondary = color(0x696969);
    const uint32_t accent = color(0xd91526);
    const uint32_t on_accent = color(0xffffff);
    const auto label = [&](int x, int y, const std::string& s, uint32_t c, int px, int max_width) {
        if (text && !s.empty()) text(x, y, s, c, px, max_width);
    };
    struct WidthEntry { int px; std::string s; int adv; };
    std::vector<WidthEntry> width_cache;
    width_cache.reserve(24);
    const auto measure = [&](const std::string& s, int px) {
        for (const auto& e : width_cache)
            if (e.px == px && e.s == s) return e.adv;
        int adv = advance ? advance(s, px) : text_advance(s, px);
        if (adv < 0) adv = 0;
        width_cache.push_back({px, s, adv});
        return adv;
    };
    const auto pixel = [&](int x, int y, uint32_t c, float coverage) {
        if (x < 0 || x >= width || y < 0 || y >= height || coverage <= 0) return;
        uint32_t& dst = frame[size_t(y) * pitch + size_t(x)];
        if (coverage >= 1) { dst = c; return; }
        uint32_t mixed = 0xff000000u;
        for (int shift = 0; shift < 24; shift += 8) {
            const float from = float((dst >> shift) & 255u);
            const float to = float((c >> shift) & 255u);
            mixed |= uint32_t(from + (to - from) * coverage + 0.5f) << shift;
        }
        dst = mixed;
    };
    const auto rounded = [&](int x, int y, int w, int h, float radius, uint32_t c) {
        if (w <= 0 || h <= 0) return;
        const int x0 = std::max(0, x), x1 = std::min(width, x + w);
        const int y0 = std::max(0, y), y1 = std::min(height, y + h);
        if (x0 >= x1 || y0 >= y1) return;
        const float cx = float(x) + float(w) * 0.5f;
        const float cy = float(y) + float(h) * 0.5f;
        const float inner_x = float(w) * 0.5f - radius;
        const float inner_y = float(h) * 0.5f - radius;
        const float r_in = std::max(0.0f, radius - 0.51f);
        const float r_out = radius + 0.51f;
        const float r_in_sq = r_in * r_in;
        const float r_out_sq = r_out * r_out;
        if (inner_x >= 0.0f && inner_y >= 0.0f) {
            const int r_int = std::max(0, int(std::ceil(radius)));
            const int mid_y0 = std::min(y1, std::max(y0, y + r_int));
            const int mid_y1 = std::max(mid_y0, std::min(y1, y + h - r_int));
            const int mid_x0 = std::min(x1, std::max(x0, x + r_int));
            const int mid_x1 = std::max(mid_x0, std::min(x1, x + w - r_int));
            for (int yy = mid_y0; yy < mid_y1; ++yy) {
                uint32_t* row_ptr = frame + size_t(yy) * pitch;
                std::fill(row_ptr + size_t(x0), row_ptr + size_t(x1), c);
            }
            const auto paint_band_row = [&](int yy) {
                const float dy = std::max(0.0f, std::fabs(float(yy) + 0.5f - cy) - inner_y);
                const float dy2 = dy * dy;
                uint32_t* row_ptr = frame + size_t(yy) * pitch;
                if (mid_x0 < mid_x1) {
                    if (dy <= r_in) std::fill(row_ptr + size_t(mid_x0), row_ptr + size_t(mid_x1), c);
                    else {
                        const float cov = std::min(1.0f, radius + 0.5f - dy);
                        for (int xx = mid_x0; xx < mid_x1; ++xx) pixel(xx, yy, c, cov);
                    }
                }
                const auto corner_span = [&](int sx, int ex) {
                    for (int xx = sx; xx < ex; ++xx) {
                        const float dx = std::max(0.0f, std::fabs(float(xx) + 0.5f - cx) - inner_x);
                        const float d2 = dx * dx + dy2;
                        if (d2 <= r_in_sq) row_ptr[size_t(xx)] = c;
                        else if (d2 < r_out_sq) {
                            const float coverage = std::min(1.0f, radius + 0.5f - std::sqrt(d2));
                            pixel(xx, yy, c, coverage);
                        }
                    }
                };
                corner_span(x0, mid_x0);
                corner_span(mid_x1, x1);
            };
            for (int yy = y0; yy < mid_y0; ++yy) paint_band_row(yy);
            for (int yy = mid_y1; yy < y1; ++yy) paint_band_row(yy);
            return;
        }
        for (int yy = y0; yy < y1; ++yy) {
            const float dy = std::max(0.0f, std::fabs(float(yy) + 0.5f - cy) - inner_y);
            const float dy2 = dy * dy;
            uint32_t* row_ptr = frame + size_t(yy) * pitch;
            for (int xx = x0; xx < x1; ++xx) {
                const float dx = std::max(0.0f, std::fabs(float(xx) + 0.5f - cx) - inner_x);
                const float d2 = dx * dx + dy2;
                if (d2 <= r_in_sq) row_ptr[size_t(xx)] = c;
                else if (d2 < r_out_sq) {
                    const float coverage = std::min(1.0f, radius + 0.5f - std::sqrt(d2));
                    pixel(xx, yy, c, coverage);
                }
            }
        }
    };

    constexpr int header_center_y = 57;
    const int favorite_total = favorite_count >= 0 ? favorite_count :
        favorites_tab ? int(labels.size()) :
        int(std::count_if(favorites.begin(), favorites.end(), [](uint8_t v){ return v != 0; }));
    const int all_total = total_count >= 0 ? total_count : int(labels.size());
    const auto header = library_header_layout(favorite_total, all_total, advance);
    const int tab_px = header.tab_px;
    const auto header_ink_right = [&](const std::string& s){ return ink_right ? ink_right(s, tab_px) : measure(s, tab_px); };
    const int header_origin = centered ? int(std::lround(62 + measure(header.tabs[0], tab_px) / 2 - (header_ink_right(header.tabs[0]) - 1) * 0.5)) : 62;
    auto columns = game_columns(count, advance, header_origin + header_ink_right("收藏"));
    int widest_number = 0;
    const size_t number_digits = std::to_string(std::max(size_t(1), count)).size();
    const auto number_extent = [&](const std::string& s){ return ink_right ? ink_right(s, row_number_px) : measure(s, row_number_px); };
    for (char digit = '0'; digit <= '9'; ++digit) {
        const std::string probe = std::string(number_digits, digit) + ".";
        widest_number = std::max(widest_number, number_extent(probe));
    }
    const int char_gap = std::max(1, number_extent("0"));
    reserve_row_marker(columns, widest_number, char_gap);
    const int marker_leftmost = row_marker_x(columns.number_right, widest_number, char_gap);
    int highlight_x = row_marker_highlight_x, highlight_w = row_marker_highlight_w;
    row_highlight_rect(marker_leftmost, highlight_x, highlight_w);

    int min_y = height, max_y = 0;
    const auto include_band = [&](int y0, int y1) {
        if (y0 < min_y) min_y = std::max(0, y0);
        if (y1 > max_y) max_y = std::min(height, y1);
    };

    const bool prev_fav = favorites_tab || (prev_index < favorites.size() && favorites[prev_index]);
    const bool next_fav = favorites_tab || (selected_index < favorites.size() && favorites[selected_index]);
    if (prev_fav != next_fav) {
        const int cap_x = std::max(0, header.minus_caption_x - 2);
        const int cap_w = std::max(1, std::min(912, header.minus_caption_x + 114) - cap_x);
        const int64_t c0 = g_compose_split_on ? compose_now_us() : 0;
        rect(frame, pitch, cap_x, 40, cap_w, 34, background);
        if (g_compose_split_on) g_compose_split.clear_us += compose_now_us() - c0;
        const std::string favorite_action = next_fav ? "取消收藏" : "收藏游戏";
        const int64_t t0 = g_compose_split_on ? compose_now_us() : 0;
        if (centered) centered(header.minus_caption_x + measure(favorite_action, 18) / 2, header_center_y, favorite_action, secondary, 18, 110);
        else label(header.minus_caption_x, header_center_y - 9, favorite_action, secondary, 18, 110);
        if (g_compose_split_on) g_compose_split.text_us += compose_now_us() - t0;
        include_band(40, 74);
    }

    const int row_clear_w = std::max(highlight_w, 888 - highlight_x);
    const auto history_width = [&](const std::string& s){ return history_advance ? history_advance(s, 14) : measure(s, 14); };
    const auto history_label = [&](int x, int yy, const std::string& s, int w) {
        if (history_text) history_text(x, yy, s, secondary, 14, w);
        else label(x, yy, s, secondary, 14, w);
    };
    const auto repaint_row = [&](size_t index) {
        const int row = int(index - first);
        const int y = 91 + row * 50;
        const int64_t c0 = g_compose_split_on ? compose_now_us() : 0;
        rect(frame, pitch, highlight_x, y, row_clear_w, 46, background);
        if (g_compose_split_on) g_compose_split.clear_us += compose_now_us() - c0;
        const std::string number = std::to_string(index + 1) + ".";
        const int number_width = std::max(1, number_extent(number));
        if (index == selected_index) {
            rounded(highlight_x, y, highlight_w, 46, 12.0f, selected);
            const int marker_x = row_marker_x(columns.number_right, number_width, char_gap);
            rounded(marker_x, y + 19, row_marker_size, row_marker_size, 4.0f, accent);
        }
        const playtime_display::Info info = index < history.size() ? history[index] : playtime_display::Info{};
        const int64_t oblique_started = g_compose_split_on ? compose_now_us() : 0;
        const std::string recent = info.recent.size() <= 64 ? info.recent : "记录不可用";
        const std::string total = info.duration.size() <= 64 ? info.duration : "—";
        const int rw = history_width(recent);
        std::vector<std::pair<std::string, int>> pieces; size_t begin = 0;
        while (begin < total.size()) {
            const auto unit = total.find_first_of("hm", begin);
            if (unit == std::string::npos) { pieces.push_back({total.substr(begin), pieces.empty() ? 0 : 6}); break; }
            if (unit > begin) pieces.push_back({total.substr(begin, unit - begin), pieces.empty() ? 0 : 6});
            pieces.push_back({total.substr(unit, 1), 2}); begin = unit + 1;
        }
        int tw = 0; for (const auto& p : pieces) tw += p.second + history_width(p.first);
        int tx = 758 - tw / 2;
        for (const auto& p : pieces) { tx += p.second; const int w = history_width(p.first); history_label(tx, y + 3, p.first, w); tx += w; }
        history_label(758 - rw / 2, y + 25, recent, rw);
        if (g_compose_split_on) g_compose_split.oblique_us += compose_now_us() - oblique_started;
        const bool mark = index < saved.size() && saved[index];
        const bool favorite = !favorites_tab && index < favorites.size() && favorites[index];
        constexpr int badge = 28, gap = 8, star = 24;
        const int64_t rows_started = g_compose_split_on ? compose_now_us() : 0;
        label(columns.number_right - number_width, y + 11, number, foreground, 24, number_width);
        if (g_compose_split_on) g_compose_split.rows_us += compose_now_us() - rows_started;
        const int64_t icons_started = g_compose_split_on ? compose_now_us() : 0;
        game_icon(frame, pitch, columns.icon_x, y + (46 - game_icons::side) / 2, icon ? icon(index) : game_icons::Ptr{});
        if (g_compose_split_on) g_compose_split.icons_us += compose_now_us() - icons_started;
        const int name_x = columns.title_x;
        const int name_limit = std::max(1, 648 - name_x - (mark ? badge + gap : 0) - (favorite ? star + gap : 0));
        const int64_t text_started = g_compose_split_on ? compose_now_us() : 0;
        label(name_x, y + 11, labels[index], foreground, 24, name_limit);
        if (g_compose_split_on) g_compose_split.text_us += compose_now_us() - text_started;
        int tail = name_x + std::min(measure(labels[index], 24), name_limit) + gap;
        if (favorite) { favorite_star(frame, pitch, tail + star / 2, y + 23, star); tail += star + gap; }
        if (mark) {
            rounded(tail, y + 9, badge, 28, 8.0f, accent);
            label(tail + 6, y + 15, "存", on_accent, 16, badge - 8);
        }
        include_band(y, y + 46);
    };
    repaint_row(prev_index);
    repaint_row(selected_index);

    const int64_t c1 = g_compose_split_on ? compose_now_us() : 0;
    rect(frame, pitch, 48, 588, status_width + 4, 35, background);
    if (g_compose_split_on) g_compose_split.clear_us += compose_now_us() - c1;
    const int64_t t1 = g_compose_split_on ? compose_now_us() : 0;
    if (!status.empty()) {
        label(48, 593, status, color(status_error ? 0xc81e41 : status_neutral ? 0x718094 : 0x208351), status_px, status_width);
    } else {
        const std::string& detail = (selected_index < details.size() && !details[selected_index].empty())
            ? details[selected_index] : labels[selected_index];
        label(48, 593, detail, secondary, 20, status_width);
    }
    if (g_compose_split_on) g_compose_split.text_us += compose_now_us() - t1;
    include_band(588, 623);

    if (min_y >= max_y) return false;
    dirty_y0 = uint16_t(min_y);
    dirty_y1 = uint16_t(max_y);
    return true;
}

inline void render_delete(uint32_t* frame,size_t pitch,const menu_actions::Deletion& deletion,
                          const Text& text,const CenteredText& centered) {
    if(!frame || pitch<size_t(width) || !deletion.open)return;
    // Reuse the launcher's rounded cards and controller icons.
    rect(frame,pitch,292,180,696,360,color(0xe4e9ee));
    rect(frame,pitch,296,184,688,352,color(0xffffff));
    const auto ink=color(0x26313e),muted=color(0x718094),red=color(0xc81e41);
    if(text){
        text(330,208,deletion.confirming?"确认删除":"游戏选项",ink,26,620);
        text(330,250,deletion.label,muted,20,620);
        if(deletion.confirming){
            text(330,305,deletion.selection==0?"删除此游戏 JAR？":"删除此游戏的即时存档？",red,23,620);
            text(330,350,deletion.selection==0?"游戏存档、映射和设置将保留。":"删除后将无法继续此即时存档。",muted,17,620);
            text(330,383,"此操作无法撤销，请确认后执行。",muted,17,620);
        }else{
            for(int i=0;i<3;++i){
                rect(frame,pitch,326,293+i*62,628,50,color(i==deletion.selection?0xffe7ed:0xf2f4f7));
                text(344,306+i*62,i==0?"删除游戏":i==1?"删除即时存档":"继承存档",i==deletion.selection?red:ink,23,588);
            }
        }
        text(330,479,"A 确认    B 返回",ink,18,620);
    }
}

inline void render_exit_sheet(uint32_t* frame, size_t pitch, const Text& text,
                              const CenteredText& centered, const std::string& note) {
    if (!frame || pitch < size_t(width)) return;
    (void)centered;
    const uint32_t card = color(0xf7f7f7);
    const uint32_t ink = color(0x262626);
    const uint32_t muted = color(0x696969);
    constexpr int w = 360;
    constexpr int h = 266;
    const int x = (width - w) / 2;
    const int y = (height - h) / 2;
    rect(frame, pitch, x, y, w, h, card);
    if (text) text(x + 28, y + 18, "即时存档", ink, 26, w - 56);
    const char* names[] = {"保存即时存档", "删除即时存档", "返回游戏", "退出游戏"};
    const char keys[] = {'A', 'X', 'Y', 'B'};
    for (int i = 0; i < 4; ++i) {
        const int cy = y + 72 + i * 46;
        const int cx = x + 44;
        constexpr int n = kSwitchButtonN;
        const uint32_t* icon = switch_button_icon(keys[i]);
        const int left = cx - n / 2, top = cy - n / 2;
        for (int row = 0; row < n; ++row) for (int col = 0; col < n; ++col) {
            const uint32_t sample = icon[row * n + col];
            const unsigned alpha = sample >> 24;
            if (!alpha) continue;
            const int xx = left + col, yy = top + row;
            if ((unsigned)xx >= (unsigned)width || (unsigned)yy >= (unsigned)height) continue;
            uint32_t& dst = frame[size_t(yy) * pitch + xx];
            if (alpha >= 255) { dst = sample | 0xff000000u; continue; }
            uint32_t mixed = 0xff000000u;
            for (int shift = 0; shift < 24; shift += 8) {
                const float from = float((dst >> shift) & 255u);
                const float to = float((sample >> shift) & 255u);
                mixed |= uint32_t(from + (to - from) * (alpha / 255.0f) + 0.5f) << shift;
            }
            dst = mixed;
        }
        if (text) text(x + 72, cy - 12, names[i], ink, 24, w - 96);
    }
    if (text && !note.empty()) text(x + 28, y + h - 24, note, muted, 16, w - 56);
}

struct BezelPalette { uint32_t body, edge, accent, key, background, panel, detail, ink; };

inline const BezelPalette& bezel_palette(int bezel) {
    static constexpr BezelPalette palettes[] = {
        {0, 0, 0, 0, 0, 0, 0, 0xffffff},
        {0xb5c2d0, 0x6e839b, 0x365778, 0xd5dde4, 0x293e55, 0x304860, 0x8199b0, 0xe7edf4},
        {0x2e3339, 0xa4abb2, 0x707983, 0xc2c8cd, 0x202932, 0x2b3540, 0x8995a1, 0xe9eef3},
        {0xd4d0c1, 0x969589, 0x646962, 0xe8e4d6, 0x4c5048, 0x5a5e54, 0xa3a692, 0xf1eee1}
    };
    if(bezel>=4&&bezel<=6)bezel=bezel==4?3:bezel==5?1:2;
    return palettes[bezel > 0 && bezel < 4 ? bezel : 0];
}

// Cached projection of the unchanged black controller's two 352x720 side
// panes. The game remains aspect-fit; narrow sidebars deliberately stay black.
struct UniversalPane {
    int source_x=0,x=0,y=0,w=0,h=0;
    int project_x(int source)const{return x+(source-source_x)*w/352;}
    int project_y(int source)const{return y+source*w/352;}
};
struct UniversalLayout {
    int source_w=0,source_h=0;
    j2me_present::Viewport viewport{0,0,0,0};
    std::array<UniversalPane,2> panes{};
    UniversalLayout(){update(240,320);}
    bool update(int w,int h){
        if(w==source_w&&h==source_h)return false;
        source_w=w;source_h=h;
        viewport=j2me_present::game_viewport(w,h,true);
        panes={};
        if(!j2me_present::valid_viewport(viewport))return true;
        for(int side=0;side<2;++side){
            auto& pane=panes[size_t(side)];pane.source_x=side?928:0;
            const int start=side?viewport.x+viewport.w:0;
            const int sidebar=side?width-start:viewport.x;
            if(sidebar<96)continue;
            pane.w=std::min(352,sidebar);pane.h=pane.w*height/352;
            pane.x=start+(sidebar-pane.w)/2;pane.y=(height-pane.h)/2;
        }
        return true;
    }
};

// Static decoration is painted only when entering a game / clearing the
// framebuffer ring. The exact 480x640 game viewport remains unobstructed.
inline void render_bezel(uint32_t* frame, size_t pitch, int bezel, const Text& text,
                         const uint32_t* texture = nullptr, size_t texture_count = 0,
                         const UniversalLayout* universal = nullptr) {
    if (!frame || pitch < size_t(width)) return;
    (void)text;
    if(bezel==j2me_present::adaptive_bezel){
        rect(frame,pitch,0,0,width,height,color(0));
        return;
    }
    const BezelPalette& p = bezel_palette(bezel);
    // Only a complete active skin can use a texture. In particular, no-bezel
    // remains black even if a caller accidentally passes an earlier skin.
    if (bezel > 0 && bezel < bezel_count && texture &&
        texture_count == size_t(width) * height) {
        for (int y = 0; y < height; ++y) {
            uint32_t* dst = frame + size_t(y) * pitch;
            const uint32_t* src = texture + size_t(y) * width;
            if (y < game_y || y >= game_y + game_height) {
                std::copy(src, src + width, dst);
            } else {
                std::copy(src, src + game_x, dst);
                std::fill(dst + game_x, dst + game_x + game_width, color(0));
                std::copy(src + game_x + game_width, src + width, dst + game_x + game_width);
            }
        }
        return;
    }
    rect(frame, pitch, 0, 0, width, height, color(p.background));
    if (bezel <= 0 || bezel >= bezel_count) return;
    const auto block = [&](int x, int y, int w, int h, uint32_t rgb) {
        rect(frame, pitch, x, y, w, h, color(rgb));
    };
    const auto rounded = [&](int x, int y, int w, int h, float radius, uint32_t rgb) {
        const uint32_t c = color(rgb);
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        for (int yy = y; yy < y + h; ++yy) for (int xx = x; xx < x + w; ++xx) {
            if (xx < 0 || xx >= width || yy < 0 || yy >= height) continue;
            const float dx = std::max(0.0f, std::fabs(xx + 0.5f - cx) - (w * 0.5f - radius));
            const float dy = std::max(0.0f, std::fabs(yy + 0.5f - cy) - (h * 0.5f - radius));
            const float a = std::min(1.0f, radius + 0.5f - std::sqrt(dx * dx + dy * dy));
            if (a <= 0) continue;
            uint32_t& dst = frame[size_t(yy) * pitch + size_t(xx)];
            uint32_t out = 0xff000000u;
            for (int shift = 0; shift < 24; shift += 8) {
                const float from = float((dst >> shift) & 255u), to = float((c >> shift) & 255u);
                out |= uint32_t(from + (to - from) * a + 0.5f) << shift;
            }
            dst = out;
        }
    };
    // Native geometry is the bounded fallback for a missing/malformed asset.
    // It uses only the three current palettes and keeps the game area black.
    block(348, 0, 584, height, p.edge);
    block(354, 0, 572, height, p.body);
    rounded(384, 25, 512, 670, 14, p.accent);
    block(396, 36, 488, 648, 0x151719);
    block(game_x, game_y, game_width, game_height, 0);
    rounded(604, 15, 72, 6, 3, p.edge);
    rounded(604, 701, 72, 6, 3, p.edge);
    rounded(366, 280, 12, 160, 6, p.key);
    rounded(902, 280, 12, 160, 6, p.key);
    for (int x : {40, 972}) {
        block(x, 152, 268, 1, p.panel);
        block(x, 568, 268, 1, p.panel);
        for (int i = 0; i < 3; ++i) rounded(x + 108 + i * 18, 588, 10, 3, 1.5f, p.detail);
    }
    rounded(115, 302, 118, 118, 24, p.edge);
    rounded(119, 306, 110, 110, 22, p.panel);
    rounded(158, 322, 32, 78, 6, p.key);
    rounded(135, 345, 78, 32, 6, p.key);
    rounded(164, 351, 20, 20, 4, p.accent);
    for (int row = 0; row < 4; ++row) for (int col = 0; col < 3; ++col) {
        const int x = 1046 + col * 44, y = 310 + row * 30;
        rounded(x, y, 32, 20, 6, p.edge);
        rounded(x + 2, y + 2, 28, 16, 5, p.panel);
        block(x + 11, y + 8, 10, 2, p.detail);
    }
}

constexpr int fps_font = 24;
constexpr int fps_margin = 4;
constexpr int fps_pad = 2;

struct FpsPlace {
    int x = 0, y = 0, w = 0, h = 0;
    int prefix_x = 0, number_x = 0, text_y = 0, max_width = 1;
};

inline int fps_fallback_width(const std::string& label) {
    int w = 0;
    for (unsigned char ch : label) w += ch < 128 ? fps_font / 2 : fps_font;
    return w;
}

// Background width is the ink of "FPS 88" and does not change for one digit.
// "FPS" stays on that two-digit origin. A single digit is drawn in the ones column.
inline FpsPlace place_fps(const std::string& value, int value_bearing, int prefix_advance,
                          int tens_advance, int slot_w, int slot_h, int slot_x, int slot_y) {
    if (prefix_advance <= 0 || tens_advance <= 0 || slot_w <= 0 || slot_h <= 0) {
        prefix_advance = fps_fallback_width("FPS ");
        tens_advance = fps_fallback_width("8");
        slot_w = fps_fallback_width("FPS 88");
        slot_h = fps_font;
        slot_x = 0;
        slot_y = 0;
        value_bearing = 0;
    }
    FpsPlace p;
    p.x = fps_margin;
    p.y = fps_margin;
    p.w = slot_w + fps_pad * 2;
    p.h = slot_h + fps_pad * 2;
    p.prefix_x = p.x + fps_pad - slot_x;
    p.text_y = p.y + fps_pad - slot_y;
    const int ones = value.size() == 1 ? tens_advance : 0;
    p.number_x = p.prefix_x + prefix_advance + ones - value_bearing;
    const int left = std::min(p.prefix_x, p.number_x);
    p.max_width = std::max(1, width - std::max(p.prefix_x, p.number_x));
    (void)left;
    return p;
}

inline void render_fps(uint32_t* frame, size_t pitch, int bezel,
                       const std::string& value, const Text& text,
                       int value_bearing = 0, int prefix_advance = 0, int tens_advance = 0,
                       int slot_w = 0, int slot_h = 0, int slot_x = 0, int slot_y = 0) {
    if (!frame || pitch < size_t(width)) return;
    const BezelPalette& p = bezel_palette(bezel);
    const FpsPlace box = place_fps(value, value_bearing, prefix_advance, tens_advance,
                                   slot_w, slot_h, slot_x, slot_y);
    rect(frame, pitch, box.x, box.y, box.w, box.h, color(p.panel));
    if (!text) return;
    text(box.prefix_x, box.text_y, "FPS ", color(p.ink), fps_font, box.max_width);
    text(box.number_x, box.text_y, value, color(p.ink), fps_font, box.max_width);
}

} // namespace host_menu
