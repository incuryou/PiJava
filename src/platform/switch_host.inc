// Horizon frontend, input, layered presenter and application lifecycle.
#include "../present_fps.h"
#include "../menu_diagnostics.h"
#include "../host_render_lifecycle.h"
#include "../host_menu_motion.h"
#include <switch.h>
#include <dirent.h>
#include "../n1_paths.h"
#include "../menu_scan_policy.h"
#include "../menu_saved_marks.h"
#include "../menu_present_pace.h"
#include "../menu_ui_pace.h"
#include "../ui/menu_io_broker.h"
#include "../ui/input_router.h"
#include "../ui/host_ui_runtime.h"
#include "../ui/progressive_boot.h"
#include "../menu_submit_policy.h"
#include "../menu_acquire_log.h"
#include "../menu_io.h"
#include "../menu_pack.h"
#include "../menu_pack_host.h"
#include "../menu_compose_inputs.h"
#include "../host_menu.h"
#include "../game_names.h"
#include "../game_aliases.h"
#include "../game_favorites.h"
#include "../launcher_library.h"
#include "../menu_sort_settings.h"
#include "../menu_catalog.h"
#include "../launch_archive_status.h"
#include "../game_title_cache.h"
#include "../host_menu_settings.h"
#include "../host_display_preferences.h"
#include "../host_display_menu.h"
#include "../ordinary_retry.h"
#include "../game_failure_notice.h"
#include "../host_keymap_ui.h"
#include "../instant_reload_request.h"
#include "../host_data_editor.h"
#include "../controller_skin_labels.h"
#include "../presentation/orientation.h"
static presentation::orientation::Cache g_orientation;
static const std::vector<uint8_t>* g_display_pixels=nullptr;
static int g_display_w=240,g_display_h=320;
static host_keymap::Store g_keymaps;
static host_keymap::Editor g_keymap_editor;
static instant_reload::Request g_instant_reload;
static u64 g_instant_reload_swallow=0;
static host_data::Editor g_data_editor;
static game_data::Session g_data_session;
static host_pro::Preview g_keymap_pro;
static host_keymap::Config g_keymap_active;
static host_controller::Legends g_controller_legends;
static host_menu::UniversalLayout g_universal_layout;
static auto g_universal_legend_layout=host_controller::universal_game_layout(g_universal_layout);
static bool standard_game_keys();
static bool l3_host_resume_available();
static host_keymap::Tracker g_keymap_tracker;
static std::string g_keymap_id, g_keymap_name;
static bool g_keymap_pro_attempted=false;
static u64 g_keymap_blocked=0;
static const char* g_keymap_path="sdmc:/switch/j2me/keymap.cfg";
#include "../host_speed.h"
#include "../speed_keys.h"
static speed_keys::State g_speed_keys; // P8.3: SHA256-keyed speed.cfg
#include "../host_skin.h"
#include "../host_font.h"
#include "../playtime.h"
#include "../chapter_save_ui.h"
#include "../chapter_save_worker.h"
#ifdef J2ME_ENABLE_DEKO3D
#include "../switch_gpu_present.h"
#include "../switch_gpu_owner.h"
#include "../presentation/backend_policy.h"
static void menu_gpu_stage(SwitchGpuPresent::Stage stage){
    using G=SwitchGpuPresent::Stage;using M=menu_stall::Stage;M value=M::GpuCommands;
    switch(stage){case G::Acquire:value=M::GpuAcquire;break;case G::AcquireDone:value=M::GpuAcquireDone;break;
    case G::Fence:value=M::GpuFence;break;case G::Upload:value=M::GpuUpload;break;case G::Commands:value=M::GpuCommands;break;
    case G::Submit:value=M::GpuSubmit;break;case G::Present:value=M::GpuPresent;break;case G::Done:value=M::GpuDone;break;
    case G::Finish:value=M::GpuFinish;break;case G::Close:value=M::GpuClose;break;default:break;}
    if(p7::t_slot==p7::RenderSlot)menu_stall::gpu(value);else menu_stall::main(value);
}
// Host lifetime is explicit; __appExit can run after ordinary C++ destructors.
static SwitchGpuOwner* g_render_owner=nullptr;
static bool g_render_async=false;
static bool switch_present_is_async(){return g_render_async;}
static uint64_t g_render_sequence=0,g_render_epoch=0,g_render_credit_us=0;
static render_owner::MenuSubmission g_menu_submission;
static render_owner::ChromeSnapshot& render_chrome(){static auto* value=new render_owner::ChromeSnapshot;return *value;}
static render_owner::RgbSnapshot& render_rgb(){static auto* value=new render_owner::RgbSnapshot;return *value;}
static bool render_owner_barrier();
static bool render_owner_epoch(uint64_t epoch);
static m3g_gpu::GeometryResult render_gpu_geometry(m3g_gpu::GeometryRequest&& request);
static m3g_gpu::SkinResult render_gpu_skin(m3g_gpu::SkinRequest&& request);
static void render_owner_report(bool force=false);
 VMS_PLAT_ACCESSOR(g_gpu_present, SwitchGpuPresent)
struct GpuHostLayerCache {
    std::vector<uint32_t> rgba,canvas,raw; uint64_t generation=0;
    uint64_t fps_revision=0;
    std::shared_ptr<const j2me_present::FpsBand> fps_band;
    j2me_present::Viewport fps_box{0,0,0,0};
    j2me_present::gpu_filter::FrameCache raw_frame;
    host_menu::VisiblePage menu_page;
    int logged_path=-1,logged_filter=-1,logged_w=0,logged_h=0;uint64_t logged_epoch=0;
    int bezel=-1,fps=-1,source_w=0,source_h=0; uint64_t mapping_generation=0; uint32_t ui_surface_tag=0; uint64_t canvas_content_rev=0; uint64_t canvas_page_rev=0; int rendered_sel=-1; host_menu::Focus rendered_focus=host_menu::Focus::Games; bool rendered_scrolled_nonzero=false; int rendered_bezel=-1,rendered_filter=-1,rendered_rotation=-1,rendered_speed=-1,rendered_order=-1,rendered_fav_count=-1,rendered_total_count=-1; bool rendered_fps=false,rendered_favorites_tab=false,rendered_search_empty=true; render_owner::DirtyBand last_dirty_band{}; bool was_layered=false,was_menu=false; std::string previous_label;
    void clear(){*this=GpuHostLayerCache{};}
};
 VMS_PLAT_ACCESSOR(g_gpu_layers, GpuHostLayerCache)
#endif
 VMS_PLAT_ACCESSOR(g_win, Framebuffer)
 VMS_PLAT_ACCESSOR(g_win_ready, bool)
 VMS_PLAT_ACCESSOR(g_gpu_active, bool)
 VMS_PLAT_ACCESSOR(g_cpu_cleared, int)
 VMS_PLAT_ACCESSOR(g_chrome_bezel, int)
 VMS_PLAT_ACCESSOR(g_chrome_fps, int)
 VMS_PLAT_ACCESSOR(g_cpu_frame, u32*)
 VMS_PLAT_ACCESSOR(g_cpu_stride, u32)
 VMS_PLAT_ACCESSOR(g_cpu_acquire_us, int64_t)
 VMS_PLAT_ACCESSOR(report_cpu_clock_last_ms, int64_t) VMS_PLAT_ACCESSOR(present_fps_shown, int) VMS_PLAT_ACCESSOR(present_fps_seen, uint64_t) VMS_PLAT_ACCESSOR(present_fps_t0, int64_t) VMS_PLAT_ACCESSOR(main_sel, int) VMS_PLAT_ACCESSOR(main_in_game, int) VMS_PLAT_ACCESSOR(main_last_ks, int) VMS_PLAT_ACCESSOR(main_import_prompt, bool)
// Read the effective clock, independently of presentation backend. Do not
// change the device clock while comparing scheduling improvements.
static void report_cpu_clock(bool force) {
    VMS_PLAT_LOCAL(last_ms, report_cpu_clock_last_ms, static int64_t last_ms=0;)
    const int64_t now=monotonic_ms();
    if(!force && now-last_ms<5000)return;
    last_ms=now;
    u32 hz=0;
    Result rc=clkrstInitialize();
    if(R_SUCCEEDED(rc)) {
        ClkrstSession cpu{};
        rc=clkrstOpenSession(&cpu,PcvModuleId_CpuBus,3);
        if(R_SUCCEEDED(rc)) {
            rc=clkrstGetClockRate(&cpu,&hz);
            clkrstCloseSession(&cpu);
        }
        clkrstExit();
    }
    if(R_SUCCEEDED(rc) && hz)log_line("CPU hz="+std::to_string(hz)+" source=clkrst available=1 query_only=1");
    else log_line("CPU unavailable=1 result="+std::to_string(rc)+" reason="+(R_SUCCEEDED(rc)?std::string("zero_rate"):std::string("query_failed"))+" source=clkrst query_only=1");
}
enum class HostSurface { Game, Menu, Import };
 VMS_PLAT_ACCESSOR(g_host_surface, HostSurface)
 VMS_PLAT_ACCESSOR(g_exit_sheet, bool)
 VMS_PLAT_ACCESSOR(g_sheet_paused_here, bool)
 VMS_PLAT_ACCESSOR(g_sheet_swallow, u64)
 VMS_PLAT_ACCESSOR(g_exit_sheet_note, std::string)
 VMS_PLAT_ACCESSOR(g_menu_settings, host_menu::Settings)
 VMS_PLAT_ACCESSOR(g_launched_path, std::string)
 VMS_PLAT_ACCESSOR(g_host_skin, host_skin::Cache)
 VMS_PLAT_ACCESSOR(g_menu_focus, host_menu::Focus)
 VMS_PLAT_ACCESSOR(g_menu_option_focus, host_menu::Focus)
 VMS_PLAT_ACCESSOR(g_menu_labels, std::vector<std::string>)
 VMS_PLAT_ACCESSOR(g_menu_paths, std::vector<std::string>)
 VMS_PLAT_ACCESSOR(g_menu_saved, std::vector<uint8_t>)
 VMS_PLAT_ACCESSOR(g_game_speeds, std::map<std::string, int>)
 VMS_PLAT_ACCESSOR(g_menu_selected, int)
 VMS_PLAT_ACCESSOR(g_menu_status, std::string) VMS_PLAT_ACCESSOR(g_import_label, std::string)
 VMS_PLAT_ACCESSOR(g_fps_reset, bool)
 VMS_PLAT_ACCESSOR(g_host_font, host_font::Font)
 VMS_PLAT_ACCESSOR(g_host_font_service, bool)
// P8.11 host-only menu UI state (display text and scroll clock; never keys or saves).
struct MenuNameUi { menu_catalog::State catalog; int64_t scroll_t0 = 0; int last_sel = -1; bool scrolling = false; int64_t last_tick = -1; menu_ui_pace::ScrollState scroll_state; uint64_t content_rev = 0; uint64_t page_rev = 0; bool scroll_patch_only = false; };
static MenuNameUi g_menu_name_ui;
static host_io::Broker g_io_broker;
static host_ui::RuntimeCoordinator g_ui_runtime;
static host_ui::ProgressiveBoot g_progressive_boot;
static std::vector<game_titles::Service::PageRowSnapshot> g_visible_page_snap;
static size_t g_visible_page_first = size_t(-1);
static menu_present_pace::FpsLog g_menu_fps;
static int64_t g_menu_last_input_ms=-1;
static bool g_menu_input_edge=false;
static const char* k_menu_pack_path="sdmc:/switch/j2me/menu-pack.cache";
static std::vector<menu_pack::Identity> g_menu_identities;
static menu_pack::File g_menu_pack_ram;
static bool g_menu_pack_dirty=false;
static bool g_page_assets=false;
static menu_saved_marks::Index g_saved_marks;
static bool g_save_probe_available=false;
static bool g_menu_pack_refresh_pending=false;
static int64_t g_menu_pack_first_change_ms=-1,g_menu_pack_last_change_ms=-1,g_menu_pack_retry_ms=0;
static size_t g_idle_fill_cursor=0;
static void menu_frame_yield(bool scrolling, int64_t already_us, bool just_submitted_input = false) {
    const int64_t ns = menu_ui_pace::interactive_yield_ns(scrolling, already_us, just_submitted_input);
    if (ns > 0) { P7_SCOPE(Idle); svcSleepThread(ns); }
}
static game_titles::Service g_title_service({},[]{game_titles::Limits limits;
    limits.interactive_icon_writes=true;limits.icon_quiet_ms=200;limits.icon_spacing_ms=100;
    limits.icon_disk=game_icon_cache::menu_disk_limits;
    limits.browse_idle_ms=400;limits.background_icon_fill=true;return limits;}());
static bool g_title_worker_available=false;
static std::unordered_map<std::string,size_t> g_title_indices;
static menu_actions::Deletion g_menu_delete;
static host_display_menu::Model g_display_menu;
static host_startup_ui::Confirmation g_startup_confirmation;
static OrdinaryRetry g_ordinary_retry;
static bool g_switch_exit_requested=false;
// Host history has a lifetime independent of VM resets and instant snapshots.
static playtime::Store& history_store(){
    static auto* value=new playtime::Store("sdmc:/switch/j2me/playtime",[](){
        return g_io_broker.flush_domain(host_io::Domain::PlaytimeSuspend);
    });
    return *value;
}
static playtime::Session& history_session(){static auto* value=new playtime::Session(history_store());return *value;}
static std::vector<uint8_t> g_history_font_bytes;
static host_font::Font g_history_font;
static bool g_history_time_ready=false;
static std::map<std::string,playtime_display::Info> g_history_views;
static std::vector<playtime_display::Info> g_menu_history;
static std::vector<std::string> g_history_page_paths;
static std::vector<uint8_t> g_history_page_retries;
static size_t g_history_page_first=0;
static int64_t g_history_page_retry_at=-1;
static bool g_history_order_primed=false;
static std::string g_history_session_path;
static menu_scan_policy::Stamp g_games_dir_stamp;
static bool g_catalog_scan_pending=false;
static const char* k_games_dir="sdmc:/switch/j2me/games";
static void refresh_history_one(const std::string& path);
static void history_note(bool ok){if(!ok)log_line("PLAYTIME save_failed=1 preserved_previous=1");}
static void history_suspend(){
    if(g_io_broker.running()){
        std::string p,t;
        if(history_session().suspend_async(playtime::real_ms(),playtime::utc_seconds(),p,t)){
            if(p.empty()||g_io_broker.submit_p1(host_io::Domain::PlaytimeSuspend,
                [p=std::move(p),t=std::move(t)](){return host_menu::save_record(p,t);},
                "游玩记录保存失败",250))return;
            // Queue closed after running(): the timer is already suspended.
            history_note(history_session().flush_suspended());
            return;
        }
    }
    history_note(history_session().update(false,playtime::real_ms(),playtime::utc_seconds()));
}
static void history_finish(){
    const std::string path=g_history_session_path;
    history_note(history_session().finish(playtime::real_ms(),playtime::utc_seconds()));
    // Exit requests can finish the session before the retirement turn copies
    // its path. Refresh now so both normal exit and failed reload keep the
    // committed duration visible even when retirement receives an empty path.
    if(!path.empty())refresh_history_one(path);
    g_history_session_path.clear();
}
static playtime::Activity history_activity(){
    const auto state=VMS_EXEC(g_midlet_state);
    const bool runnable=state==MidletState::Active || (startup_live()&&startup_ui_allowed(VMS_RS(g_current)));
    return {appletGetFocusState()==AppletFocusState_InFocus,VMS_PLAT(g_host_surface)==HostSurface::Game,runnable,
        VMS_PLAT(g_host_paused),VMS_PLAT(g_exit_sheet)||g_keymap_editor.open,
        g_switch_exit_requested||VMS_EXEC(g_notify_destroyed)||g_instant_reload.hold_surface()||startup_runtime().state.cleanup_pending};
}
static void history_update(){history_note(history_session().update(history_activity().active(),playtime::real_ms(),playtime::utc_seconds()));}
static void history_prepare(const std::string& path,const std::string& id){
    history_finish();g_history_session_path=path;struct stat st{};
    if(stat(path.c_str(),&st)==0&&S_ISREG(st.st_mode))history_note(history_store().bind(path,id,{uint64_t(st.st_size),int64_t(st.st_mtime)}));
    if(!history_session().prepare(id))log_line("PLAYTIME unavailable=1 existing_record_preserved=1");
    history_update();
}
static std::string history_date(int64_t utc){
    TimeCalendarTime calendar{};TimeCalendarAdditionalInfo info{};
    if(utc<=0||!g_history_time_ready||R_FAILED(timeToCalendarTimeWithMyRule(uint64_t(utc),&calendar,&info)))return "日期不可用";
    char value[32];std::snprintf(value,sizeof(value),"%04u-%02u-%02u %02u:%02u",unsigned(calendar.year),unsigned(calendar.month),unsigned(calendar.day),unsigned(calendar.hour),unsigned(calendar.minute));return value;
}
static playtime::Record history_record(const std::string& path,playtime::Refresh refresh) {
    auto& store=history_store();
    if(!store.known_path(path))return {false,0,0,store.mapping_available()};
    // A replaced JAR must first establish its own identity at launch.
    struct stat st{};
    if(stat(path.c_str(),&st)!=0||!S_ISREG(st.st_mode))return {false,0,0,false,true};
    return store.lookup(path,{uint64_t(st.st_size),int64_t(st.st_mtime)},refresh);
}
static playtime_display::Info history_prefetch(const std::string& path,menu_sort::Key* key=nullptr,
                                               bool refresh=false,bool* retry=nullptr){
    const auto found=g_history_views.find(path);if(found!=g_history_views.end()&&!key&&!refresh)return found->second;
    const auto record=history_record(path,refresh?playtime::Refresh::IfChanged:playtime::Refresh::Cached);
    if(key)*key={record.available,record.played,record.last_utc,record.elapsed_ms,record.retry};
    if(retry)*retry=record.retry;
    playtime_display::Info view;
    if(!record.available)view={"—","记录不可用"};
    else {view.duration=playtime::duration(record.elapsed_ms,record.played);if(record.played)view.recent=history_date(record.last_utc);}
    g_history_views[path]=view;return view;
}
// Read an already prepared view without touching SD storage.
static playtime_display::Info history_view(const std::string& path){
    const auto found=g_history_views.find(path);if(found!=g_history_views.end())return found->second;
    return history_store().mapping_available()?playtime_display::Info{}:playtime_display::Info{"—","记录不可用"};
}
static int history_advance(const std::string& text,int px){
    auto& font=g_history_font.ready()?g_history_font:VMS_PLAT(g_host_font);const auto m=font.measure(text,px);return m.ok?m.advance:host_menu::text_advance(text,px);
}
static unsigned switch_startup_notice() {
    const auto& s=startup_runtime().state;
    return (startup_live()?1u:0u) | ((g_switch_exit_requested||s.exit_requested||s.self_destroy_requested||s.cleanup_pending)?2u:0u);
}
static game_aliases::Store g_game_aliases;
static bool g_game_aliases_loaded=false;
static const char* g_game_aliases_path="sdmc:/switch/j2me/game-names.cfg";
static game_favorites::Store g_game_favorites;
static bool g_game_favorites_loaded=false;
static const char* g_game_favorites_path="sdmc:/switch/j2me/favorites.cfg";
static std::vector<uint8_t> g_menu_favorite_marks;
static launcher_library::View g_launcher_view;
static menu_sort::Index g_menu_sort_index;
static menu_sort::Order g_menu_order=menu_sort::Order::Default;
static bool g_menu_interacted=false;
static const char* g_menu_order_path="sdmc:/switch/j2me/order.cfg";
static std::string menu_order_label(){return menu_sort::name(g_menu_order);}

static int g_launcher_total_count=0,g_launcher_favorite_count=0;
static menu_actions::Repeat g_menu_repeat;
static chapter_ui::State g_chapter_import;
static chapter_ui::DiscoveryWorker g_chapter_discovery;
static u64 g_chapter_blocked=0;
static const char* g_chapter_rms_root="sdmc:/switch/j2me/rms";
static bool g_menu_note_error=false,g_menu_note_neutral=true;
static void invalidate_display_preferences() {
    g_display_pixels=nullptr;
    g_orientation=presentation::orientation::Cache{};
    VMS_PLAT(g_cpu_cleared)=0;
    VMS_RS(g_fb_dirty)=true;
#ifdef J2ME_ENABLE_DEKO3D
    VMS_PLAT(g_gpu_layers).raw_frame.invalidate();
    if(!g_render_async)VMS_PLAT(g_gpu_present).invalidate_game();
    render_chrome()={};
#endif
}
static bool select_presenter();
static host_menu::Settings g_menu_defaults;
static constexpr char g_menu_defaults_path[]="sdmc:/switch/j2me/game-defaults.cfg";
static constexpr char g_speed_overrides_path[]="sdmc:/switch/j2me/speed.cfg";
static void apply_display_preferences(const host_menu::Settings& choice);
static bool refresh_menu_defaults() {
    host_menu::Settings current;
    if(!host_menu::load_settings(g_menu_defaults_path,current,true))return false;
    g_menu_defaults=current;
    return true;
}
static bool select_display_preferences(const std::string& path) {
    if(!host_render_lifecycle::barrier())return false;
    // An immediate launch must not reload the previous defaults while the
    // option is still in the broker debounce window. Reads remain durable.
    host_io_hook::flush_domain(host_io_hook::GlobalDefaults);
    refresh_menu_defaults();
    auto choice=g_menu_defaults;
    host_display::load_into(path,choice,true,g_menu_defaults);
    apply_display_preferences(choice);
    log_line("DISPLAY preferences path="+path+" rotation="+std::to_string(choice.rotation*90)+
             " canvas="+std::to_string(choice.canvas)+" bezel="+std::to_string(choice.bezel)+
             " filter="+std::to_string(int(choice.filter))+" show_fps="+std::to_string(choice.show_fps)+" source=per_game_sidecars");
    return true;
}
static void close_host_fonts() {
    if (VMS_PLAT(g_host_font_service)) { plExit(); VMS_PLAT(g_host_font_service) = false; }
}
static void init_host_fonts() {
    if(read_whole("romfs:/ui/history-font.otf",g_history_font_bytes)&&g_history_font.add_font(g_history_font_bytes.data(),g_history_font_bytes.size()))
        log_line("FONT history=bundled_noto_subset px=14 oblique_degrees=12");
    else log_line("FONT history_asset_unavailable=1 fallback=shared_or_bitmap");
    Result rc = plInitialize(PlServiceType_User);
    if (R_FAILED(rc)) { log_line("FONT shared service unavailable result=" + std::to_string(rc) + " fallback=bitmap"); return; }
    VMS_PLAT(g_host_font_service) = true;
    int loaded = 0;
    for (PlSharedFontType type : {PlSharedFontType_Standard, PlSharedFontType_ChineseSimplified,
                                  PlSharedFontType_ExtChineseSimplified}) {
        PlFontData data{};
        rc = plGetSharedFontByType(&data, type);
        if (R_SUCCEEDED(rc) && VMS_PLAT(g_host_font).add_font(data.address, data.size)) ++loaded;
    }
    log_line("FONT menu=shared-font grayscale=1 faces=" + std::to_string(loaded) +
             " fallback=" + (VMS_PLAT(g_host_font).ready() ? std::string("none") : std::string("bitmap")));
}
static void host_text_bitmap(u32* frame, u32 pitch, int x, int y, const std::string& text,
                           u32 color, int size, int max_width,int screen_height=720) {
    if (size <= 0 || max_width <= 0) return;
    int cx = x;
    size_t offset = 0;
    while (offset < text.size()) {
        int cp = utf8_next(text, offset);
        int width = cp < 128 ? size / 2 : size;
        if (cx - x + width > max_width) break;
        const uint8_t* cjk = cp >= 128 ? find_cjk(cp) : nullptr;
        for (int row = 0; row < size; ++row) {
            int sy = row * 16 / size;
            unsigned bits = cp >= 32 && cp < 127 ? latin16[cp - 32][sy] :
                cp < 128 ? 0 : cjk ? (unsigned(cjk[sy * 2]) << 8) | cjk[sy * 2 + 1] :
                (sy == 0 || sy == 15 ? 0xffff : 0x8001);
            for (int col = 0; col < width; ++col) {
                int sx = col * (cp < 128 ? 8 : 16) / width;
                int xx = cx + col, yy = y + row;
                if ((bits & (0x8000u >> sx)) && (unsigned)xx < 1280 && (unsigned)yy < unsigned(screen_height))
                    frame[size_t(yy) * pitch + xx] = color;
            }
        }
        cx += width;
    }
}
static void host_text_utf8(u32* frame, u32 pitch, int x, int y, const std::string& text,
                           u32 color, int size, int max_width) {
    if (!VMS_PLAT(g_host_font).draw(frame, pitch, x, y, text, color, size, max_width))
        host_text_bitmap(frame, pitch, x, y, text, color, size, max_width);
}
static host_menu::Text history_text_callback(u32* frame,u32 pitch){
    return [frame,pitch](int x,int y,const std::string& text,u32 color,int px,int maxwidth){
        auto& font=g_history_font.ready()?g_history_font:VMS_PLAT(g_host_font);
        if(!font.draw_oblique(frame,pitch,x,y,text,color,px,maxwidth,1280,720,4))host_text_bitmap(frame,pitch,x,y,text,color,px,maxwidth);
    };
}
static host_menu::Text host_text_callback(u32* frame, u32 pitch, bool centered = false) {
    return [frame, pitch, centered](int x, int y, const std::string& text, u32 color, int size, int max_width) {
        if (centered) {
            if (!VMS_PLAT(g_host_font).draw_centered(frame, pitch, x, y, text, color, size, max_width))
                host_text_bitmap(frame, pitch, x - std::min(max_width, text_width(text)*size/16)/2,
                                 y-size/2, text, color, size, max_width);
        } else host_text_utf8(frame, pitch, x, y, text, color, size, max_width);
    };
}
static host_menu::ClipText host_clip_text_callback(u32* frame, u32 pitch) {
    return [frame, pitch](int origin_x, int y, const std::string& text, u32 color, int size,
                          int clip_left, int clip_right) {
        if (!VMS_PLAT(g_host_font).draw_clipped(frame, pitch, origin_x, y, text, color, size,
                                               clip_left, clip_right))
            host_text_bitmap(frame, pitch, origin_x, y, text, color, size, std::max(0, clip_right - origin_x));
    };
}
static host_menu::dialog::Game menu_dialog_game(const std::string& path, const std::string& label) {
    host_menu::dialog::Game game{label, {}, {}};
    game_titles::Record record;
    if (g_title_service.find(path, record)) {
        const auto end = record.detail.rfind(" · ");
        const auto split = end == std::string::npos || !end ? std::string::npos :
            record.detail.rfind(" · ", end - 1);
        game.details = split == std::string::npos ? record.detail : record.detail.substr(split + 4);
    }
    game.icon = g_title_service.find_icon(path);
    return game;
}
static void sync_controller_legends() {
    // Check source geometry before the GPU decides whether to reuse its chrome.
    // Dimensions are a key even when their aspect ratio and frame ID repeat.
    const int layout_w=g_display_pixels?g_display_w:VMS_RS(g_screen_w);
    const int layout_h=g_display_pixels?g_display_h:VMS_RS(g_screen_h);
    if(g_universal_layout.update(layout_w,layout_h)){
        g_universal_legend_layout=host_controller::universal_game_layout(g_universal_layout);
        if(VMS_PLAT(g_menu_settings).bezel==j2me_present::adaptive_bezel)g_controller_legends.invalidate();
        VMS_PLAT(g_cpu_cleared)=0;
    }
    if(g_controller_legends.update(g_keymap_active,standard_game_keys(),VMS_PLAT(g_menu_settings).bezel,
        [](const std::string& text,int size){
            const auto measured=VMS_PLAT(g_host_font).measure(text,size);
            return measured.ok?measured.advance:host_menu::text_advance(text,size);
        },VMS_PLAT(g_menu_settings).bezel==j2me_present::adaptive_bezel?&g_universal_legend_layout:nullptr))VMS_PLAT(g_cpu_cleared)=0;
}
static void apply_display_preferences(const host_menu::Settings& choice) {
    const bool filter_changed=choice.filter!=VMS_PLAT(g_menu_settings).filter;
    VMS_PLAT(g_menu_settings)=choice;
    invalidate_display_preferences();
    if(filter_changed)select_presenter();
}
static bool change_global_default(host_menu::Focus focus) {
    const auto async_commit = host_io_hook::submit_p1();
    host_menu::Settings choice = g_menu_defaults;
    if(!async_commit) {
        if(!host_menu::load_settings(g_menu_defaults_path,choice,true))return false;
    }
    switch(focus) {
    case host_menu::Focus::Bezel: choice.bezel=host_menu::next_bezel(choice.bezel);break;
    case host_menu::Focus::Filter: host_menu::change_filter(choice,1);break;
    case host_menu::Focus::Rotation: host_menu::change_rotation(choice,1);break;
    case host_menu::Focus::Speed: choice.default_speed=host_speed::next(choice.default_speed);break;
    case host_menu::Focus::Fps: choice.show_fps=!choice.show_fps;break;
    default: return false;
    }
    if(async_commit){
        const std::string path=g_menu_defaults_path;
        if(!async_commit(host_io_hook::GlobalDefaults,
            [path,choice](){
                // Match the synchronous path: an existing unreadable or
                // future-version config must not be overwritten by defaults.
                host_menu::Settings durable;
                return host_menu::load_settings(path,durable,true)&&host_menu::save_settings(path,choice,true);
            },"全局默认设置保存失败，已保留原配置，请检查 SD 卡",250))return false;
        g_menu_defaults=choice;
        return true;
    }
    if(!host_menu::save_settings(g_menu_defaults_path,choice,true))return false;
    g_menu_defaults=choice;
    return true;
}
static void close_presenter() {
#ifdef J2ME_ENABLE_DEKO3D
    m3g_gpu::geometry_executor=nullptr;m3g_gpu::skin_executor=nullptr;
    if(g_render_owner){g_render_owner->queue.close();if(g_render_async)render_owner_report(true);}
    g_render_async=false;render_chrome()={};render_rgb()={};g_render_credit_us=0;g_menu_submission={};
    VMS_PLAT(g_gpu_present).close();VMS_PLAT(g_gpu_layers).clear();
#endif
    VMS_PLAT(g_gpu_active) = false;
    if(VMS_PLAT(g_cpu_frame) && VMS_PLAT(g_win_ready)) {framebufferEnd(&VMS_PLAT(g_win));VMS_PLAT(g_cpu_frame)=nullptr;}
    VMS_PLAT(g_cpu_stride)=0;VMS_PLAT(g_cpu_acquire_us)=0;
    if(VMS_PLAT(g_win_ready)) { framebufferClose(&VMS_PLAT(g_win)); VMS_PLAT(g_win_ready)=false; }
    VMS_PLAT(g_cpu_cleared)=0;
    VMS_PLAT(g_present_stats)={};
}
#ifdef J2ME_ENABLE_DEKO3D
static void render_owner_report(bool force) {
    if(!g_render_owner)return;
    static int64_t reported=0;
    render_owner::Completion error;
    if(g_render_owner->queue.poll_error(error))
        log_line("RENDEROWNER error sequence="+std::to_string(error.sequence)+" epoch="+std::to_string(error.epoch)+" reason="+error.error);
    const auto now=paint_clock_us();
    if(!force&&now-reported<1000000)return;
    reported=now;
    const auto stats=g_render_owner->queue.stats();
    render_owner::Completion completed;
    const bool has_completion=g_render_owner->queue.poll_completion(completed);
    const auto counts=g_render_owner->backend.counts();
    log_line("RENDEROWNER accepted_commands="+std::to_string(stats.accepted)+" completed_commands="+std::to_string(stats.submitted)+
        " present_submitted="+std::to_string(counts.presents)+" gpu_geometry_completed="+std::to_string(counts.geometry)+
        " gpu_skin_completed="+std::to_string(counts.skin)+" geometry_skin_declines="+std::to_string(counts.declines)+
        " m3g_allocations="+std::to_string(counts.allocations)+" m3g_reuses="+std::to_string(counts.reuses)+
        " m3g_resident_bytes="+std::to_string(counts.resident_bytes)+" m3g_peak_bytes="+std::to_string(counts.peak_bytes)+
        " fence_completed_at_barrier="+std::to_string(stats.fence_completed)+" cancelled="+std::to_string(stats.cancelled)+
        " producer_credit_wait_us="+std::to_string(g_render_credit_us)+" latest_sequence="+std::to_string(has_completion?completed.sequence:0)+
        " rgb_snapshot_copies="+std::to_string(render_rgb().copies)+" rgb_snapshot_bytes="+std::to_string(render_rgb().copy_bytes)+
        " rgb_snapshot_reuses="+std::to_string(render_rgb().reuses)+
        " rgb_identical_redraws="+std::to_string(render_rgb().identical)+
        " latest_epoch="+std::to_string(has_completion?completed.epoch:0)+" latest_owner_us="+std::to_string(has_completion?completed.total_us:0)+
        " latest_gpu_acquire_us="+std::to_string(has_completion?completed.acquire_wait_us:0)+
        " latest_slot_fence_wait_us="+std::to_string(has_completion?completed.gpu_wait_us:0)+
        " latest_upload_us="+std::to_string(has_completion?completed.upload_us:0)+
        " scanout_verified=0 gpu_slots=3 cpu_pending_limit=1"+
        std::string(" acquire_max_us=")+std::to_string(stats.acquire.max_acquire_us)+
        " acquire_reason="+std::string(stats.acquire.max_reason)+
        " slot_fence_max_us="+std::to_string(stats.acquire.max_fence_us)+
        " acquire_slow="+std::to_string(stats.acquire.slow_count));
}
static bool render_owner_barrier() {
    if(!VMS_PLAT(g_gpu_active))return true;
    if(g_render_async?g_render_owner->queue.drain():VMS_PLAT(g_gpu_present).finish())return true;
    log_line("RENDEROWNER lifecycle drain failed; closing before CPU fallback");
    close_presenter();return true; // Joined and released; CPU fallback is safe.
}
static bool render_owner_epoch(uint64_t epoch) {
    render_rgb().clear();
    if(!g_render_async){const bool ok=render_owner_barrier();VMS_PLAT(g_gpu_present).invalidate_game();return ok;}
    g_render_owner->queue.cancel_before_epoch(epoch);
    if(!g_render_owner->queue.drain()||!g_render_owner->queue.resume(epoch)){
        close_presenter();return true; // Old epoch cannot reach the window now.
    }
    g_render_epoch=epoch;render_chrome()={};return true;
}
static m3g_gpu::GeometryResult render_gpu_geometry(m3g_gpu::GeometryRequest&& request) {
    using namespace m3g_gpu;
    if(!g_render_async||!g_render_owner)return {Code::Unavailable,"owner_unavailable",{}, {}};
    if(request.epoch!=resver::g_epoch)return {Code::Cancelled,"stale_epoch",{}, {}};
    if(g_render_epoch!=request.epoch&&!render_owner_epoch(request.epoch))return {Code::Unavailable,"owner_epoch",{}, {}};
    auto result=std::make_shared<ResultState<GeometryResult>>();
    render_owner::FrameRequest frame;frame.kind=render_owner::FrameRequest::Kind::Geometry;
    frame.sequence=++g_render_sequence;frame.epoch=request.epoch;
    frame.geometry.reset(new GeometryJob(std::move(request),result));
    // Java paint may already hold the sole producer credit. Reuse it.
    if(!render_owner::acquire_for_present(g_render_owner->queue)||!g_render_owner->queue.submit(std::move(frame)))
        return {Code::Unavailable,"owner_rejected",{}, {}};
    return result->wait(); // prototype CPU visibility barrier, not a throughput claim
}
static m3g_gpu::SkinResult render_gpu_skin(m3g_gpu::SkinRequest&& request) {
    using namespace m3g_gpu;
    if(!g_render_async||!g_render_owner)return {Code::Unavailable,"owner_unavailable",{}, {}};
    if(request.epoch!=resver::g_epoch)return {Code::Cancelled,"stale_epoch",{}, {}};
    if(g_render_epoch!=request.epoch&&!render_owner_epoch(request.epoch))return {Code::Unavailable,"owner_epoch",{}, {}};
    auto result=std::make_shared<ResultState<SkinResult>>();
    render_owner::FrameRequest frame;frame.kind=render_owner::FrameRequest::Kind::Skin;
    frame.sequence=++g_render_sequence;frame.epoch=request.epoch;
    frame.skin.reset(new SkinJob(std::move(request),result));
    if(!render_owner::acquire_for_present(g_render_owner->queue)||!g_render_owner->queue.submit(std::move(frame)))
        return {Code::Unavailable,"owner_rejected",{}, {}};
    return result->wait();
}
#endif
// Called after loading menu.cfg and on explicit filter changes, never per frame.
// Backend selection also selects the existing CPU/GPU scheduling branch.
static bool select_presenter() {
    bool request_gpu=false;
#ifdef J2ME_ENABLE_DEKO3D
    host_render_lifecycle::set_callbacks(render_owner_barrier,render_owner_epoch);
    VMS_PLAT(g_gpu_present).set_stage_callback(menu_gpu_stage);
    struct stat m3g_flag{};
    const bool m3g_requested=stat("sdmc:/switch/j2me/m3g-gpu.enable",&m3g_flag)==0;
    std::string owner_source;
    const bool owner_requested=m3g_requested||p810_switch("render-owner","J2ME_RENDER_OWNER",owner_source);
    request_gpu=j2me_present::request_gpu_backend(VMS_PLAT(g_menu_settings).filter,owner_requested,VMS_DIAG(g_p1_profile).active);
#endif
    if(request_gpu!=VMS_PLAT(g_gpu_active)) {
        log_drain();
        close_presenter(); // Release the old window owner before creating the next.
#ifdef J2ME_ENABLE_DEKO3D
        if(request_gpu) {
            if(owner_requested){
                static bool exit_registered=false;
                if(!exit_registered){
                    std::atexit([]{if(g_render_owner)g_render_owner->queue.close();g_render_async=false;});
                    exit_registered=true;
                }
                delete g_render_owner;g_render_owner=new SwitchGpuOwner;
                g_render_owner->backend.set_stage_callback(menu_gpu_stage);
                g_render_async=g_render_owner->queue.start();
                if(g_render_async){
                    g_render_epoch=resver::g_epoch;g_render_owner->queue.resume(g_render_epoch);
                    m3g_gpu::geometry_executor=render_gpu_geometry;m3g_gpu::skin_executor=render_gpu_skin;
                }
                VMS_PLAT(g_gpu_active)=g_render_async;
                // A failed owner init has already destroyed its window resources
                // on the owner; choose CPU rather than creating a second device.
                if(!g_render_async)render_owner_report(true);
                log_line("RENDEROWNER requested=1 enabled="+std::to_string(g_render_async)+" core=1 priority=45 audio_priority=44 producer_acquire=credit gpu_acquire=owner cpu_pending_limit=1 gpu_slots=3 sdk_acquire_cancel=unsupported");
            }else VMS_PLAT(g_gpu_active)=VMS_PLAT(g_gpu_present).init();
            if(!VMS_PLAT(g_gpu_active))log_line("RENDER GPU initialization returned failure; CPU selected");
        }
#endif
    }
    log_line(std::string("RENDER policy=filter_or_owner filter=")+std::to_string(int(VMS_PLAT(g_menu_settings).filter))+
        " requested="+(request_gpu?"gpu":"cpu")+" effective="+(VMS_PLAT(g_gpu_active)?"gpu":"cpu")+
        " p1_cpu="+std::to_string(VMS_DIAG(g_p1_profile).active));
    return VMS_PLAT(g_gpu_active);
}
// libnx calls __appExit after C++ destructors and the logger's atexit join.
// Use a local stream here; the normal logger's globals no longer exist.
static void elog(const char* s) {std::ofstream o("sdmc:/switch/j2me/logs/j2me-vm.log",std::ios::app);if(o)o<<s<<"\n";}
extern "C" void __nx_win_exit(void);
extern "C" void __appExit(void) {
    p8_exit_summary(); // P8.2: last game's P7COUNT when the program exits without a stop
    elog("appExit: close");
    close_presenter();
    close_host_fonts();
    __nx_win_exit(); hidExit(); appletExit(); romfsExit();
    elog("appExit: svcExitProcess");
    svcExitProcess();
}
static void host_text_size(u32* frame, u32 pitch, int x, int y, const std::string& s, u32 color, int size, int width=1280, int height=720) {
    int cx = x;
    for (unsigned char ch : s) {
        const uint8_t* g = font8x8_basic[ch & 127];
        for (int row = 0; row < size; ++row) {
            int srcRow = row * 8 / size;
            for (int col = 0; col < size; ++col) {
                if (!(g[srcRow] & (1 << (col * 8 / size)))) continue;
                int xx = cx + col, yy = y + row;
                if ((unsigned)xx < (unsigned)width && (unsigned)yy < (unsigned)height) frame[(u32)yy * pitch + (u32)xx] = color;
            }
        }
        cx += size;
    }
}
static void acquire_cpu_frame() {
    if(VMS_PLAT(g_gpu_active) || VMS_PLAT(g_cpu_frame))return;
    if (!VMS_PLAT(g_win_ready)) {
        Result rc = framebufferCreate(&VMS_PLAT(g_win), nwindowGetDefault(), 1280, 720, PIXEL_FORMAT_RGBA_8888, 3);
        if (R_FAILED(rc)) rc=framebufferCreate(&VMS_PLAT(g_win), nwindowGetDefault(), 1280, 720, PIXEL_FORMAT_RGBA_8888, 2);
        if (R_FAILED(rc)) die("CPU framebufferCreate failed " + std::to_string(rc));
        rc=framebufferMakeLinear(&VMS_PLAT(g_win));
        if (R_FAILED(rc)) { framebufferClose(&VMS_PLAT(g_win)); die("CPU framebufferMakeLinear failed " + std::to_string(rc)); }
        VMS_PLAT(g_win_ready) = true;
    }
    const int64_t acquire_start=paint_clock_us();
    VMS_PLAT(g_cpu_stride)=0;
    VMS_PLAT(g_cpu_frame)=(u32*)framebufferBegin(&VMS_PLAT(g_win),&VMS_PLAT(g_cpu_stride));
    VMS_PLAT(g_cpu_acquire_us)=paint_clock_us()-acquire_start;
    if(!VMS_PLAT(g_cpu_frame) || VMS_PLAT(g_cpu_stride)<1280*4 || VMS_PLAT(g_cpu_stride)%4 != 0) {
        if(VMS_PLAT(g_cpu_frame)) {framebufferEnd(&VMS_PLAT(g_win));VMS_PLAT(g_cpu_frame)=nullptr;}
        die("CPU framebufferBegin failed");
    }
}

static void acquire_game_frame() {
    if(g_switch_exit_requested||g_instant_reload.hold_surface())return;
#ifdef J2ME_ENABLE_DEKO3D
    if(VMS_PLAT(g_gpu_active)) {
        if(g_render_async){
            const auto start=paint_clock_us();
            const bool ok=render_owner::acquire_for_present(g_render_owner->queue);
            g_render_credit_us+=uint64_t(std::max<int64_t>(0,paint_clock_us()-start));
            if(ok)return;
        }else if(VMS_PLAT(g_gpu_present).acquire_frame())return;
        log_line("RENDER GPU acquire returned failure; falling back to CPU");
        close_presenter();
    }
#endif
    acquire_cpu_frame();
}

// Shared host chrome and overlay implementation: CPU and GPU use the same
// menus, phone skins, FPS placement, text metrics and pause sheet.
static j2me_present::Viewport draw_host_fps(u32* frame,u32 pitch,const std::string& label,std::vector<u32>* band=nullptr) {
    auto& font=VMS_PLAT(g_host_font);
    const auto prefix=font.measure("FPS ",host_menu::fps_font),tens=font.measure("8",host_menu::fps_font);
    const auto slot=font.measure("FPS 88",host_menu::fps_font),num=font.measure(label,host_menu::fps_font);
    const auto box=host_menu::place_fps(label,num.ok?num.x:0,prefix.ok?prefix.advance:0,tens.ok?tens.advance:0,
        slot.ok?slot.w:0,slot.ok?slot.h:0,slot.ok?slot.x:0,slot.ok?slot.y:0);
    int rows=720;
    if(band){
        // Include overhanging font ink and the bitmap fallback's line height.
        rows=std::clamp(std::max({box.y+box.h,box.text_y+host_menu::fps_font,
            box.text_y+prefix.y+prefix.h,box.text_y+num.y+num.h}),1,720);
        band->assign(frame,frame+size_t(pitch)*rows);
        frame=band->data();
    }
    const auto text=[&](int x,int y,const std::string& value,u32 ink,int size,int max_width){
        if(!font.draw(frame,pitch,x,y,value,ink,size,max_width,1280,rows))
            host_text_bitmap(frame,pitch,x,y,value,ink,size,max_width,rows);
    };
    host_menu::render_fps(frame,pitch,VMS_PLAT(g_menu_settings).bezel,label,text,
        num.ok?num.x:0,prefix.ok?prefix.advance:0,tens.ok?tens.advance:0,
        slot.ok?slot.w:0,slot.ok?slot.h:0,slot.ok?slot.x:0,slot.ok?slot.y:0);
    return {box.x,box.y,std::min(box.w,1280-box.x),std::min(box.h,720-box.y)};
}
// Selection effects are sampled from the already-updated UI model. Only the
// painted rectangle interpolates; the A/B/hold handlers stay synchronous.
static host_menu_motion::Target switch_selection_target(){
    using host_menu_motion::Lane;
    if(g_keymap_editor.open){
        using host_keymap::Page;using host_keymap::Phase;
        if(g_keymap_editor.page==Page::GameSettings){
            const int row=int(g_keymap_editor.game_setting);
            if(row>=0&&row<int(host_keymap::GameSetting::Count))return {Lane::GameSettings,0,row,191+row*85};
        }else if(g_data_editor.open){
            if(!g_data_session.busy()&&g_data_editor.selection<g_data_session.count()){
                const int row=int(g_data_editor.selection-g_data_editor.first());
                return {Lane::Data,int(g_data_editor.first()/host_data::visible_rows),row,160+row*44};
            }
        }else if(g_keymap_editor.page==Page::SaveExit&&g_keymap_editor.pending==host_keymap::Pending::None){
            const int row=g_keymap_editor.save_selection;
            if(row>=0&&row<4)return {Lane::SaveExit,0,row,191+row*106};
        }else if(g_keymap_editor.page==Page::Keymap){
            if(g_keymap_editor.phase==Phase::Phone&&g_keymap_editor.phone>=0&&g_keymap_editor.phone<host_keymap::PhoneCount){
                const auto pos=host_keymap::position(g_keymap_editor.phone);
                return {Lane::KeymapList,pos.first,pos.second,155+pos.second*62};
            }
            if(g_keymap_editor.phase==Phase::Choice){
                const int choice=g_keymap_editor.choice;
                if(choice>=0&&choice<=host_keymap::InputCount){
                    const int first=std::max(0,std::min(choice-2,host_keymap::InputCount-5));
                    return {Lane::KeymapChoice,g_keymap_editor.slot,choice,310+(choice-first)*48};
                }
            }
        }
        return {};
    }
    if(VMS_PLAT(g_host_surface)!=HostSurface::Menu)return {};
    if(g_menu_delete.open){
        const int row=g_menu_delete.selection;
        if(!g_menu_delete.confirming&&row>=0&&row<3)return {Lane::Delete,0,row,207+row*57};
        return {};
    }
    if(g_display_menu.open){
        const int row=g_display_menu.selection;
        if(row>=0&&row<host_display_menu::option_count)return {Lane::More,0,row,207+row*49};
        return {};
    }
    if(g_chapter_import.open){
        const int selected=g_chapter_import.selected,rows=chapter_ui::State::rows;
        if(!g_chapter_import.confirming&&selected>=0&&size_t(selected)<g_chapter_import.sources.size())
            return {Lane::Chapter,selected/rows,selected,215+(selected%rows)*52};
        return {};
    }
    if(g_startup_confirmation.open){
        const int row=g_startup_confirmation.application;
        if(!g_startup_confirmation.choosing_mode&&g_startup_confirmation.reason.empty()&&
           g_startup_confirmation.applications.size()>1&&row>=0&&size_t(row)<g_startup_confirmation.applications.size())
            return {Lane::Startup,row/4,row,215+(row%4)*53};
        return {};
    }
    if(VMS_PLAT(g_menu_focus)==host_menu::Focus::Games){
        const int row=VMS_PLAT(g_menu_selected);
        if(row>=0&&size_t(row)<VMS_PLAT(g_menu_labels).size()){
            const int page=row/host_menu::visible_rows;
            const int kind=int(g_launcher_view.favorites_only)*2+int(!g_launcher_view.query.empty());
            return {Lane::Library,page*4+kind,row,91+(row%host_menu::visible_rows)*50};
        }
        return {};
    }
    constexpr host_menu::Focus focus[]={host_menu::Focus::Bezel,host_menu::Focus::Filter,host_menu::Focus::Rotation,
                                      host_menu::Focus::Speed,host_menu::Focus::Fps,host_menu::Focus::Order};
    constexpr int y[]={93,176,264,352,440,528};
    for(int i=0;i<6;++i)if(VMS_PLAT(g_menu_focus)==focus[i])return {Lane::Options,0,i,y[i]};
    return {};
}
static host_menu_motion::Cursor g_selection_cursor;
static host_menu_motion::Frame g_selection_frame;
static host_menu_motion::Target g_selection_requested;
static bool g_selection_paint_pending=false;
static int64_t g_selection_tick=-1;
static void step_selection_effect(){
    const auto target=switch_selection_target();
    const bool same=target.lane==g_selection_requested.lane&&target.group==g_selection_requested.group&&
        target.index==g_selection_requested.index&&target.y==g_selection_requested.y;
    if(same&&!g_selection_frame.delta)return; // no clock or redraw during steady play/browse
    const auto now=monotonic_ms();
    if(same&&g_selection_tick>=0&&now>=g_selection_tick&&now-g_selection_tick<16)return;
    g_selection_requested=target;g_selection_tick=now;
    const auto next=g_selection_cursor.sample(target,now);
    if(next!=g_selection_frame&&(next.delta||g_selection_frame.delta)){
        // Also repaint exactly once when the highlight reaches zero.
        VMS_PLAT(g_cpu_cleared)=0;
        g_selection_paint_pending=true;
    }
    g_selection_frame=next;
}

static void compose_host_surface(u32* frame,u32 pitch,const std::string& label,
                                 bool include_game,bool force_chrome,bool include_fps=true,
                                 host_menu::VisiblePage* menu_page=nullptr) {
    const host_menu_motion::Scope selection_scope(g_selection_frame.lane,g_selection_frame.delta);
    MENU_DIAG_SCOPE_IF(menu_compose,Compose,VMS_PLAT(g_host_surface)==HostSurface::Menu);
    if (g_keymap_editor.open) {
        const auto text_right=[](const std::string& label,int size) {
            const auto measured=VMS_PLAT(g_host_font).measure(label,size);
            return measured.ok?measured.x+measured.w:host_menu::text_advance(label,size);
        };
        if(g_keymap_editor.page==host_keymap::Page::GameSettings) {
            host_keymap::render_game_settings(frame,pitch,g_keymap_editor,VMS_PLAT(g_menu_settings),
                VMS_EXEC(g_speed_cap),host_text_callback(frame,pitch),host_text_callback(frame,pitch,true),
                text_right);
            return;
        }
        if(g_data_editor.open) {
            host_data::View view;view.count=g_data_session.count();view.ready=g_data_session.ready();
            view.busy=g_data_session.busy();view.note=g_data_session.note;view.type=g_data_session.type();
            for(size_t i=g_data_editor.first();!view.busy&&i<view.count&&view.rows.size()<host_data::visible_rows;++i) {
                int64_t value=0;const bool readable=g_data_session.read(i,value);
                view.rows.push_back({g_data_session.label(i),readable?std::to_string(value):"位置已失效"});
            }
            host_data::render(frame,pitch,g_data_editor,view,host_text_callback(frame,pitch),host_text_callback(frame,pitch,true),text_right);
            return;
        }
        host_keymap::render(frame,pitch,g_keymap_editor,host_text_callback(frame,pitch),host_text_callback(frame,pitch,true),
            text_right,&g_keymap_pro,[](const std::string& label,int size){const auto m=VMS_PLAT(g_host_font).measure(label,size);return host_controller::Ink{m.w,m.h,m.ok};},
            l3_host_resume_available());
        return;
    }
    if (VMS_PLAT(g_host_surface) == HostSurface::Menu) {
        const auto& menu_paths=VMS_PLAT(g_menu_paths);
        const size_t vis_first=menu_paths.empty()?0:(size_t(std::max(0,VMS_PLAT(g_menu_selected)))/host_menu::visible_rows)*host_menu::visible_rows;
        if(g_title_worker_available&&!menu_paths.empty()){
            g_title_service.snapshot_visible_page(menu_paths,vis_first,host_menu::visible_rows,g_visible_page_snap);
            g_visible_page_first=vis_first;
        }else{
            g_visible_page_snap.clear();
            g_visible_page_first=size_t(-1);
        }
        const bool menu_fps_plain=!(g_menu_delete.open||g_display_menu.open||g_chapter_import.open||g_startup_confirmation.open);
        host_menu::g_compose_split={};host_menu::g_compose_split_on=menu_fps_plain;
        host_menu::render_menu(frame, pitch, VMS_PLAT(g_menu_labels), VMS_PLAT(g_menu_selected), VMS_PLAT(g_menu_focus),
                               g_menu_defaults, VMS_PLAT(g_menu_status), host_text_callback(frame, pitch),
                               host_text_callback(frame, pitch, true),
                               host_speed::label(g_menu_defaults.default_speed),
                               VMS_PLAT(g_menu_saved),
                               [&](const std::string& s, int px) {
                                   const auto measured = VMS_PLAT(g_host_font).measure(s, px);
                                   return measured.ok && measured.advance > 0 ? measured.advance
                                                                              : host_menu::text_advance(s, px);
                               },
                               g_menu_name_ui.catalog.details, monotonic_ms() - g_menu_name_ui.scroll_t0, &g_menu_name_ui.scrolling,
                               g_menu_note_error,g_menu_note_neutral,g_menu_favorite_marks,
                               g_launcher_view.favorites_only,g_launcher_view.query,g_launcher_favorite_count,g_launcher_total_count,
                               [vis_first](size_t index)->game_icons::Ptr{
                                   if(g_visible_page_first==vis_first&&index>=vis_first&&index-vis_first<g_visible_page_snap.size())
                                       return g_visible_page_snap[index-vis_first].icon;
                                   const auto& paths=VMS_PLAT(g_menu_paths);
                                   return index<paths.size()?g_title_service.find_icon(paths[index]):game_icons::Ptr{};
                               },[](const std::string& s,int px){const auto m=VMS_PLAT(g_host_font).measure(s,px);return m.ok?m.x+m.w:host_menu::text_advance(s,px);},g_menu_history,history_text_callback(frame,pitch),history_advance,menu_order_label(),host_clip_text_callback(frame,pitch),menu_page);
        host_menu::g_compose_split_on=false;
        if(menu_fps_plain)g_menu_fps.add_split(host_menu::g_compose_split.clear_us,host_menu::g_compose_split.rows_us,
            host_menu::g_compose_split.text_us,host_menu::g_compose_split.icons_us,host_menu::g_compose_split.oblique_us);
        if (!menu_fps_plain) {
            const auto text = host_text_callback(frame, pitch);
            const auto centered = host_text_callback(frame, pitch, true);
            if (g_menu_delete.open) {
                host_menu::render_delete(frame, pitch, g_menu_delete, text, centered,
                                         menu_dialog_game(g_menu_delete.path, g_menu_delete.label));
            } else if (g_display_menu.open) {
                const size_t selected = size_t(std::max(0, VMS_PLAT(g_menu_selected)));
                const auto& labels = VMS_PLAT(g_menu_labels);
                const auto game = selected < menu_paths.size() && selected < labels.size() ?
                    menu_dialog_game(menu_paths[selected], labels[selected]) : host_menu::dialog::Game{};
                host_display_menu::render(frame, pitch, g_display_menu, VMS_PLAT(g_menu_settings),
                                          text, centered, game, g_launcher_total_count);
            } else if (g_chapter_import.open) {
                chapter_ui::render(frame, pitch, g_chapter_import, text, centered,
                                   menu_dialog_game(g_chapter_import.target_path, g_chapter_import.target_label),
                                   [](const std::string& path) { return g_title_service.find_icon(path); });
            } else if (g_startup_confirmation.open) {
                host_startup_ui::render_confirmation(frame, pitch, g_startup_confirmation, text, centered,
                    menu_dialog_game(g_startup_confirmation.path, g_startup_confirmation.label));
            }
        }
    } else if (VMS_PLAT(g_host_surface) == HostSurface::Import) {
        host_menu::rect(frame, pitch, 0, 0, 1280, 720, host_menu::color(0x1c201f));
        const auto text = host_text_callback(frame, pitch);
        const u32 white = host_menu::color(0xe4e9e5), muted = host_menu::color(0xa3afa7);
        text(64, 60, "导入旧存档", white, 32, 1152);
        text(64, 140, VMS_PLAT(g_import_label), white, 24, 1152);
        text(64, 232, "旧存档没有游戏标识，请确认属于当前游戏。", white, 24, 1152);
        text(64, 304, "仅复制游戏实际请求的存档；保留当前已有存档。", muted, 24, 1152);
        text(64, 360, "旧文件不移动、不删除、不改写。", muted, 24, 1152);
        text(64, 596, "X 导入并启动       B 取消", white, 24, 1152);
    } else {
    // Phone skin and the FPS badge are host chrome. Repaint them when the menu
    // selection changes so a continued game follows the current 遮罩 and 显示帧数.
    sync_controller_legends();
    const int display_w=g_display_pixels?g_display_w:VMS_RS(g_screen_w),display_h=g_display_pixels?g_display_h:VMS_RS(g_screen_h);
    const auto& display_rgb=g_display_pixels?*g_display_pixels:VMS_RS(g_fb);
    // Pending notices write into reusable host output buffers, not a layer.
    // A transition must repaint all three CPU buffers, including viewport edges.
    static unsigned previous_startup_notice=0;
    const auto startup_notice=switch_startup_notice();
    if(previous_startup_notice!=startup_notice){previous_startup_notice=startup_notice;VMS_PLAT(g_cpu_cleared)=0;}
    const int fps_bit = VMS_PLAT(g_menu_settings).show_fps ? 1 : 0;
    const auto viewport=j2me_present::game_viewport(display_w,display_h,VMS_PLAT(g_menu_settings).bezel==j2me_present::adaptive_bezel);
    static j2me_present::Viewport previous_viewport;
    static int logged_w=0,logged_h=0,logged_rotation=-1;
    if(viewport.x!=previous_viewport.x||viewport.y!=previous_viewport.y||viewport.w!=previous_viewport.w||viewport.h!=previous_viewport.h){
        previous_viewport=viewport;VMS_PLAT(g_cpu_cleared)=0;
    }
    if (VMS_PLAT(g_chrome_bezel) != VMS_PLAT(g_menu_settings).bezel || VMS_PLAT(g_chrome_fps) != fps_bit || logged_w!=display_w || logged_h!=display_h || logged_rotation!=VMS_PLAT(g_menu_settings).rotation) {
        logged_w=display_w;logged_h=display_h;logged_rotation=VMS_PLAT(g_menu_settings).rotation;
        VMS_PLAT(g_chrome_bezel) = VMS_PLAT(g_menu_settings).bezel;
        VMS_PLAT(g_chrome_fps) = fps_bit;
        VMS_PLAT(g_cpu_cleared) = 0;
        log_line("HOST chrome bezel=" + std::to_string(VMS_PLAT(g_menu_settings).bezel) +
                 " show_fps=" + std::to_string(fps_bit) +
                 " speed=" + host_speed::log_name(VMS_EXEC(g_speed_cap)) +
                 " source=" + std::to_string(VMS_RS(g_screen_w)) + "x" + std::to_string(VMS_RS(g_screen_h)) +
                 " rotation="+std::to_string(VMS_PLAT(g_menu_settings).rotation*90)+" oriented="+std::to_string(display_w)+"x"+std::to_string(display_h)+" output=" + std::to_string(viewport.x) + "," + std::to_string(viewport.y) + "," + std::to_string(viewport.w) + "," + std::to_string(viewport.h));
    }
    if (force_chrome || VMS_PLAT(g_cpu_cleared) < 3) {
        VMS_PLAT(g_host_skin).select(VMS_PLAT(g_menu_settings).bezel, [](const std::string& message) { log_line(message); });
        host_menu::render_bezel(frame, pitch, VMS_PLAT(g_menu_settings).bezel, host_text_callback(frame, pitch),
                                VMS_PLAT(g_host_skin).data(), VMS_PLAT(g_host_skin).size(),&g_universal_layout);
        if(VMS_PLAT(g_host_skin).data())g_controller_legends.render(frame,pitch,VMS_PLAT(g_menu_settings).bezel,host_text_callback(frame,pitch),host_controller::Context::Game,host_text_callback(frame,pitch,true));
        ++VMS_PLAT(g_cpu_cleared);
    }
    const uint8_t* src = display_rgb.data();
    const size_t fb_need = (size_t)display_w * (size_t)display_h * 3;
    if (include_game && logical_screen::valid_extent(display_w,display_h) && display_rgb.size() >= fb_need) {
    p7present::blit_game(reinterpret_cast<uint32_t*>(frame), uint32_t(pitch), src, display_w, display_h, VMS_PLAT(g_menu_settings).filter,viewport); // legacy retains P7.5 row split
    }
    if(include_fps && VMS_PLAT(g_menu_settings).show_fps)draw_host_fps(frame,pitch,label);
    host_startup_ui::render_pending(frame,pitch,startup_notice&1u,startup_notice&2u,host_text_callback(frame,pitch));
    if (VMS_PLAT(g_exit_sheet)) {
        host_menu::render_exit_sheet(frame, pitch, host_text_callback(frame, pitch),
                                     host_text_callback(frame, pitch, true), VMS_PLAT(g_exit_sheet_note));
    }
    }
}

static void present_impl();
static void present(){
    // Keep the last submitted window frame through ordinary retirement. This
    // borrows no Java pixels and requires no screenshot cache across restore.
    if(g_switch_exit_requested||g_instant_reload.hold_surface())return;
    step_selection_effect();
    MENU_DIAG_SCOPE_IF(menu_present,HostPresent,VMS_PLAT(g_host_surface)==HostSurface::Menu);
    menu_stall::main(menu_stall::Stage::Present);const auto phase=diag_phase_enter(runtime_diag::Phase::Present);present_impl();diag_native_leave(phase);menu_stall::main(menu_stall::Stage::PresentDone);
#if J2ME_MENU_DIAGNOSTICS
    if(VMS_PLAT(g_host_surface)==HostSurface::Menu)MENU_DIAG_PRESENTED();
#endif
}
static void present_impl() {
    const int64_t present_started=paint_clock_us();
    g_display_pixels=nullptr;
    g_display_w=VMS_RS(g_screen_w);g_display_h=VMS_RS(g_screen_h);
    if(VMS_PLAT(g_host_surface)==HostSurface::Game) {
        static int previous_w=0,previous_h=0,previous_rotation=-1;
        const int rotation=VMS_PLAT(g_menu_settings).rotation;
        if(previous_w!=VMS_RS(g_screen_w)||previous_h!=VMS_RS(g_screen_h)||previous_rotation!=rotation) {
            log_line("DISPLAY source_size="+std::to_string(VMS_RS(g_screen_w))+"x"+std::to_string(VMS_RS(g_screen_h))+
                " previous="+std::to_string(previous_w)+"x"+std::to_string(previous_h)+" rotation="+std::to_string(rotation*90));
            previous_w=VMS_RS(g_screen_w);previous_h=VMS_RS(g_screen_h);previous_rotation=rotation;
            invalidate_display_preferences(); // Also covers 180 degrees and square buffers.
        }
        g_display_pixels=&g_orientation.apply(VMS_RS(g_fb),VMS_RS(g_screen_w),VMS_RS(g_screen_h),rotation,resver::g_epoch,uint64_t(uint32_t(VMS_RS(g_game_frames))),VMS_RS(g_fb_dirty));
        g_display_w=g_orientation.width();g_display_h=g_orientation.height();
    }
    VMS_PLAT_LOCAL(fps_shown, present_fps_shown, static int fps_shown = 0;)
    VMS_PLAT_LOCAL(fps_seen, present_fps_seen, static uint64_t fps_seen = 0;)
    VMS_PLAT_LOCAL(fps_t0, present_fps_t0, static int64_t fps_t0 = 0;)
    update_present_fps(VMS_RS(g_present_frames), paint_clock_us(), VMS_PLAT(g_fps_reset), fps_seen, fps_t0, fps_shown);
    std::string label = std::to_string(fps_shown);
    sync_controller_legends();
    const bool is_menu_surface = VMS_PLAT(g_host_surface)==HostSurface::Menu;
    const bool is_import_surface = VMS_PLAT(g_host_surface)==HostSurface::Import;
    const bool modal_overlay = g_menu_delete.open || g_display_menu.open || g_chapter_import.open || g_startup_confirmation.open;
    const bool plain_menu_surface = is_menu_surface && !g_keymap_editor.open && !modal_overlay;
    const bool ui_cacheable = menu_ui_pace::is_cacheable_host_ui(
        is_menu_surface, is_import_surface, g_keymap_editor.open, VMS_PLAT(g_exit_sheet));
    const uint32_t ui_tag = menu_ui_pace::surface_tag(
        int(VMS_PLAT(g_host_surface)), VMS_PLAT(g_exit_sheet), g_keymap_editor.open,
        int(g_keymap_editor.page), g_data_editor.open, g_menu_delete.open,
        g_display_menu.open, g_chapter_import.open, g_startup_confirmation.open);
#ifdef J2ME_ENABLE_DEKO3D
    if(VMS_PLAT(g_gpu_active)) {
        auto& cache=VMS_PLAT(g_gpu_layers);auto& rgba=cache.rgba;auto& canvas=cache.canvas;
        auto& generation=cache.generation;auto& bezel=cache.bezel;auto& fps=cache.fps;
        auto& was_layered=cache.was_layered;auto& previous_label=cache.previous_label;
        const bool layered=VMS_PLAT(g_host_surface)==HostSurface::Game && !VMS_PLAT(g_exit_sheet) && !g_keymap_editor.open && !switch_startup_notice();
        const bool ui_frame=ui_cacheable;
        // Skip composing a host UI frame (main menu, modal, or L3) when the
        // owner already holds a pending frame and no game credit is reserved.
        if(g_render_async&&g_render_owner&&ui_frame){
            const auto st=g_render_owner->queue.stats();
            if(st.accepting&&!st.credit_reserved&&!menu_submit_policy::should_submit(st.pending,st.accepting)){
                VMS_PLAT(g_cpu_cleared)=0;
                if(plain_menu_surface){
                    menu_frame_yield(g_menu_name_ui.scroll_state.moving,
                        menu_present_pace::elapsed_since_tick_us(monotonic_ms(),g_menu_name_ui.last_tick));
                }
                return;
            }
        }
        const bool surface_switched = ui_cacheable && (!cache.was_menu || cache.ui_surface_tag != ui_tag);
        const bool rebuild=(!layered && (!ui_cacheable || surface_switched)) ||
            (layered && !was_layered) || canvas.size()!=j2me_present::canvas_pixels ||
            bezel!=VMS_PLAT(g_menu_settings).bezel || fps!=int(VMS_PLAT(g_menu_settings).show_fps) ||
            cache.mapping_generation!=g_controller_legends.generation() ||
            cache.source_w!=g_display_w || cache.source_h!=g_display_h ||
            VMS_PLAT(g_cpu_cleared)==0;
        if(rebuild) {
            canvas.resize(j2me_present::canvas_pixels);
            const auto compose_started=paint_clock_us();
            render_owner::DirtyBand patch_band{};
            bool patched=false;
            const bool can_scroll_patch=!g_selection_paint_pending&&!g_selection_frame.delta&&plain_menu_surface&&!surface_switched&&cache.was_menu&&!layered&&
                g_menu_name_ui.scroll_patch_only&&cache.canvas_content_rev==g_menu_name_ui.content_rev;
            const bool can_sel_patch=!g_selection_paint_pending&&!g_selection_frame.delta&&!can_scroll_patch&&plain_menu_surface&&!surface_switched&&cache.was_menu&&!layered&&
                !cache.rendered_scrolled_nonzero&&cache.canvas_page_rev==g_menu_name_ui.page_rev&&
                cache.rendered_focus==host_menu::Focus::Games&&VMS_PLAT(g_menu_focus)==host_menu::Focus::Games&&
                cache.rendered_sel>=0&&cache.rendered_sel!=VMS_PLAT(g_menu_selected)&&
                size_t(cache.rendered_sel)<VMS_PLAT(g_menu_labels).size()&&
                size_t(VMS_PLAT(g_menu_selected))<VMS_PLAT(g_menu_labels).size()&&
                (cache.rendered_sel/host_menu::visible_rows)==(VMS_PLAT(g_menu_selected)/host_menu::visible_rows)&&
                cache.rendered_bezel==g_menu_defaults.bezel&&cache.rendered_filter==int(g_menu_defaults.filter)&&
                cache.rendered_rotation==g_menu_defaults.rotation&&cache.rendered_fps==g_menu_defaults.show_fps&&
                cache.rendered_speed==g_menu_defaults.default_speed&&cache.rendered_order==int(g_menu_order)&&
                cache.rendered_favorites_tab==g_launcher_view.favorites_only&&
                cache.rendered_fav_count==g_launcher_favorite_count&&
                cache.rendered_total_count==g_launcher_total_count&&
                cache.rendered_search_empty==g_launcher_view.query.empty();
            g_menu_name_ui.scroll_patch_only=false;
            menu_stall::main(menu_stall::Stage::Compose);
            if(can_scroll_patch){
                uint16_t dy0=0,dy1=0;
                patched=host_menu::render_menu_scroll_patch(
                    canvas.data(),1280,VMS_PLAT(g_menu_labels),VMS_PLAT(g_menu_selected),VMS_PLAT(g_menu_focus),
                    VMS_PLAT(g_menu_status),host_text_callback(canvas.data(),1280),host_text_callback(canvas.data(),1280,true),
                    VMS_PLAT(g_menu_saved),
                    [&](const std::string& s,int px){
                        const auto measured=VMS_PLAT(g_host_font).measure(s,px);
                        return measured.ok&&measured.advance>0?measured.advance:host_menu::text_advance(s,px);
                    },
                    g_menu_name_ui.catalog.details,monotonic_ms()-g_menu_name_ui.scroll_t0,
                    g_menu_favorite_marks,g_launcher_view.favorites_only,g_launcher_favorite_count,g_launcher_total_count,
                    [](const std::string& s,int px){const auto m=VMS_PLAT(g_host_font).measure(s,px);return m.ok?m.x+m.w:host_menu::text_advance(s,px);},
                    host_clip_text_callback(canvas.data(),1280),dy0,dy1);
                if(patched){patch_band={dy0,dy1,true};cache.rendered_scrolled_nonzero=true;}
            }else if(can_sel_patch){
                const auto& menu_paths=VMS_PLAT(g_menu_paths);
                const size_t vis_first=menu_paths.empty()?0:(size_t(std::max(0,VMS_PLAT(g_menu_selected)))/host_menu::visible_rows)*host_menu::visible_rows;
                if(g_title_worker_available&&!menu_paths.empty()&&g_visible_page_first!=vis_first){
                    g_title_service.snapshot_visible_page(menu_paths,vis_first,host_menu::visible_rows,g_visible_page_snap);
                    g_visible_page_first=vis_first;
                }
                uint16_t dy0=0,dy1=0;
                host_menu::g_compose_split={};host_menu::g_compose_split_on=true;
                patched=host_menu::render_menu_selection_patch(
                    canvas.data(),1280,VMS_PLAT(g_menu_labels),cache.rendered_sel,VMS_PLAT(g_menu_selected),
                    VMS_PLAT(g_menu_focus),VMS_PLAT(g_menu_status),host_text_callback(canvas.data(),1280),
                    host_text_callback(canvas.data(),1280,true),VMS_PLAT(g_menu_saved),
                    [&](const std::string& s,int px){
                        const auto measured=VMS_PLAT(g_host_font).measure(s,px);
                        return measured.ok&&measured.advance>0?measured.advance:host_menu::text_advance(s,px);
                    },
                    g_menu_name_ui.catalog.details,g_menu_note_error,g_menu_note_neutral,
                    g_menu_favorite_marks,g_launcher_view.favorites_only,g_launcher_favorite_count,g_launcher_total_count,
                    [vis_first](size_t index)->game_icons::Ptr{
                        if(g_visible_page_first==vis_first&&index>=vis_first&&index-vis_first<g_visible_page_snap.size())
                            return g_visible_page_snap[index-vis_first].icon;
                        const auto& paths=VMS_PLAT(g_menu_paths);
                        return index<paths.size()?g_title_service.find_icon(paths[index]):game_icons::Ptr{};
                    },
                    [](const std::string& s,int px){const auto m=VMS_PLAT(g_host_font).measure(s,px);return m.ok?m.x+m.w:host_menu::text_advance(s,px);},
                    g_menu_history,history_text_callback(canvas.data(),1280),history_advance,dy0,dy1);
                host_menu::g_compose_split_on=false;
                if(patched){
                    g_menu_fps.add_split(host_menu::g_compose_split.clear_us,host_menu::g_compose_split.rows_us,
                        host_menu::g_compose_split.text_us,host_menu::g_compose_split.icons_us,host_menu::g_compose_split.oblique_us);
                    patch_band={dy0,dy1,true};
                    cache.rendered_sel=VMS_PLAT(g_menu_selected);
                    cache.rendered_scrolled_nonzero=false;
                }
            }
            // Only an uninterrupted plain-menu composition owns this snapshot.
            // Selection/marquee code writes directly to canvas; never reuse a
            // previous row snapshot across those writers or a modal/surface change.
            if(patched||!plain_menu_surface||surface_switched)cache.menu_page.invalidate();
            if(!patched){
                compose_host_surface(canvas.data(),1280,label,!layered,true,!layered,
                                     plain_menu_surface?&cache.menu_page:nullptr);
                if(cache.menu_page.y1>cache.menu_page.y0)
                    patch_band={cache.menu_page.y0,cache.menu_page.y1,true};
                if(plain_menu_surface){
                    cache.rendered_sel=VMS_PLAT(g_menu_selected);
                    cache.rendered_focus=VMS_PLAT(g_menu_focus);
                    cache.rendered_scrolled_nonzero=g_menu_name_ui.scrolling&&(monotonic_ms()-g_menu_name_ui.scroll_t0>=host_menu::scroll_pause_ms);
                    cache.rendered_bezel=g_menu_defaults.bezel;
                    cache.rendered_filter=int(g_menu_defaults.filter);
                    cache.rendered_rotation=g_menu_defaults.rotation;
                    cache.rendered_fps=g_menu_defaults.show_fps;
                    cache.rendered_speed=g_menu_defaults.default_speed;
                    cache.rendered_order=int(g_menu_order);
                    cache.rendered_favorites_tab=g_launcher_view.favorites_only;
                    cache.rendered_fav_count=g_launcher_favorite_count;
                    cache.rendered_total_count=g_launcher_total_count;
                    cache.rendered_search_empty=g_launcher_view.query.empty();
                    cache.canvas_page_rev=g_menu_name_ui.page_rev;
                }else{
                    cache.rendered_sel=-1;
                    cache.rendered_scrolled_nonzero=false;
                }
            }
            g_selection_paint_pending=false;
            menu_stall::main(menu_stall::Stage::ComposeDone);
            if(plain_menu_surface)g_menu_fps.add_compose(paint_clock_us()-compose_started);
            ++generation;bezel=VMS_PLAT(g_menu_settings).bezel;fps=int(VMS_PLAT(g_menu_settings).show_fps);
            cache.mapping_generation=g_controller_legends.generation();
            cache.source_w=g_display_w;cache.source_h=g_display_h;
            cache.ui_surface_tag=ui_tag;
            cache.canvas_content_rev=g_menu_name_ui.content_rev;
            cache.last_dirty_band=patch_band;
        }
        if(layered && fps){
            if(rebuild || previous_label!=label){
                auto band=std::make_shared<j2me_present::FpsBand>();
                band->revision=++cache.fps_revision;
                cache.fps_box=draw_host_fps(canvas.data(),1280,label,&band->pixels);
                cache.fps_band=std::move(band);previous_label=label;
            }
        }else cache.fps_band.reset();
        was_layered=layered;cache.was_menu=ui_cacheable;
        const auto filter=VMS_PLAT(g_menu_settings).filter;
        const bool shader=layered&&display_filter::valid(filter);
        const bool adaptive=VMS_PLAT(g_menu_settings).bezel==j2me_present::adaptive_bezel;
        const j2me_present::gpu_filter::FrameKey frame_key{resver::g_epoch,uint64_t(uint32_t(VMS_RS(g_game_frames))),g_display_w,g_display_h,filter,adaptive};
        bool valid=true;
        if(g_render_async){
            valid=!layered||(g_display_pixels&&logical_screen::valid(frame_key.w,frame_key.h));
        }else if(shader){
            // Dirty is also an explicit refresh signal (for example host-side
            // restored pixels), even if a completed-frame counter repeats.
            const bool changed=cache.raw_frame.needs_upload(frame_key);
            if(VMS_RS(g_fb_dirty)&&!changed)VMS_PLAT(g_gpu_present).invalidate_game();
            if(changed||VMS_RS(g_fb_dirty)){
                valid=g_display_pixels&&logical_screen::valid(frame_key.w,frame_key.h)&&j2me_present::gpu_filter::pack(*g_display_pixels,frame_key.w,frame_key.h,filter,cache.raw,adaptive,true);
                if(valid)cache.raw_frame.committed(frame_key);
            }
        }else{
            cache.raw_frame.invalidate();VMS_PLAT(g_gpu_present).invalidate_game();
            valid=!layered||(g_display_pixels&&j2me_present::game_rgba(*g_display_pixels,g_display_w,g_display_h,rgba,filter));
        }
        const int path=shader?2:layered?1:0;
        if(cache.logged_path!=path||cache.logged_filter!=int(filter)||cache.logged_w!=frame_key.w||cache.logged_h!=frame_key.h||cache.logged_epoch!=frame_key.epoch){
            log_line(std::string("GPUFILTER path=")+(shader?"fragment_raw":layered?"cpu_prepared_blit":"composed_overlay")+
                " filter="+std::to_string(int(filter))+" source="+std::to_string(frame_key.w)+"x"+std::to_string(frame_key.h)+" epoch="+std::to_string(frame_key.epoch));
            cache.logged_path=path;cache.logged_filter=int(filter);cache.logged_w=frame_key.w;cache.logged_h=frame_key.h;cache.logged_epoch=frame_key.epoch;
        }
        const int64_t prepared=paint_clock_us();
        const auto fps_overlay=adaptive&&cache.fps_band?cache.fps_box:j2me_present::Viewport{0,0,0,0};
        if(g_render_async){
            if(g_render_epoch!=frame_key.epoch)valid=render_owner_epoch(frame_key.epoch)&&valid;
            if(!g_render_async||!g_render_owner){VMS_PLAT(g_cpu_cleared)=0;return;}
            render_owner_report();
            const auto queue_st=g_render_owner->queue.stats();
            if(ui_frame&&ui_cacheable&&queue_st.accepting&&
               g_menu_submission.same(generation,frame_key.epoch)){
                if(plain_menu_surface){
                    menu_frame_yield(g_menu_name_ui.scroll_state.moving,
                        menu_present_pace::elapsed_since_tick_us(monotonic_ms(),g_menu_name_ui.last_tick));
                }
                return;
            }
            const bool use_menu_lane=ui_frame&&!queue_st.credit_reserved;
            render_owner::FrameRequest frame;
            frame.sequence=++g_render_sequence;frame.epoch=frame_key.epoch;frame.generation=generation;
            frame.chrome=render_chrome().freeze(canvas,generation);
            frame.fps_band=cache.fps_band;
            frame.key=frame_key;frame.layered=layered;frame.shader=shader;frame.adaptive=adaptive;frame.menu=use_menu_lane;
            frame.dirty_band=rebuild?cache.last_dirty_band:render_owner::DirtyBand{};
            frame.rotation=VMS_PLAT(g_menu_settings).rotation;frame.overlay=fps_overlay;
            if(layered&&g_display_pixels)
                render_rgb().stage(frame,*g_display_pixels,VMS_RS(g_fb_dirty));
            else frame.invalidate=true;
            const auto credit_started=paint_clock_us();
            menu_stall::main(menu_stall::Stage::OwnerCredit);
            const bool credit=valid&&(use_menu_lane||render_owner::acquire_for_present(g_render_owner->queue));
            const uint64_t submit_wait=uint64_t(std::max<int64_t>(0,paint_clock_us()-credit_started));
            g_render_credit_us+=submit_wait;
            menu_stall::main(menu_stall::Stage::OwnerSubmit);
            const bool accepted=credit&&(use_menu_lane
                ?g_render_owner->queue.submit_menu_when_idle(std::move(frame),[](const render_owner::FrameRequest& f){
                    return f.kind==render_owner::FrameRequest::Kind::Present&&f.menu&&!f.layered;})
                :g_render_owner->queue.submit(std::move(frame)));
            const auto done=paint_clock_us();
            // Main timing describes this submission only. Owner completion N-1
            // never becomes Java N's deadline budget or synchronous GPU wait.
            const uint64_t total=uint64_t(done-present_started);
            VMS_PLAT(g_present_stats).add(total,submit_wait,total>submit_wait?total-submit_wait:0,0,0);
            if(accepted){
                if(ui_frame)g_menu_submission.accepted(generation,frame_key.epoch);
                else g_menu_submission={};
                VMS_PLAT(g_cpu_cleared)=3;
                if(VMS_EXEC(g_frame_work_finished_us)){
                    VMS_EXEC(g_frame_wait_budget).observe(VMS_EXEC(g_frame_work_us),std::max<int64_t>(0,done-VMS_EXEC(g_frame_work_finished_us)-int64_t(submit_wait)));
                    VMS_EXEC(g_frame_work_finished_us)=0;
                }
                if(plain_menu_surface){
                    g_menu_fps.add_submit(int64_t(done-credit_started));
                    g_menu_fps.finish_present(monotonic_ms(),g_menu_name_ui.scroll_state.moving);
                    g_menu_fps.begin_frame();
                    const bool input_edge=g_menu_input_edge;g_menu_input_edge=false;
                    menu_frame_yield(g_menu_name_ui.scroll_state.moving,int64_t(total),input_edge);
                }
                return; // Java N+1 can execute while owner renders N.
            }
            if(use_menu_lane&&valid&&g_render_owner->queue.stats().accepting){
                VMS_PLAT(g_cpu_cleared)=0;
                if(plain_menu_surface){
                    menu_frame_yield(g_menu_name_ui.scroll_state.moving,
                        menu_present_pace::elapsed_since_tick_us(monotonic_ms(),g_menu_name_ui.last_tick));
                }
                return;
            }
            log_line("RENDEROWNER accept failed; draining owner and selecting CPU");close_presenter();
        }else{
        if(ui_frame&&ui_cacheable&&!rebuild&&VMS_PLAT(g_cpu_cleared)>=3){
            if(plain_menu_surface){
                menu_frame_yield(g_menu_name_ui.scroll_state.moving,
                    menu_present_pace::elapsed_since_tick_us(monotonic_ms(),g_menu_name_ui.last_tick));
            }
            return;
        }
        const bool ok=valid && VMS_PLAT(g_gpu_present).present_layers(reinterpret_cast<const uint8_t*>(canvas.data()),generation,
                        layered&&!shader?reinterpret_cast<const uint8_t*>(rgba.data()):nullptr,
                        shader?cache.raw.data():nullptr,shader?&frame_key:nullptr,
                        fps_overlay.w>0?&fps_overlay:nullptr,cache.fps_band.get(),
                        rebuild&&cache.last_dirty_band.valid()?cache.last_dirty_band.y0:uint16_t(0),
                        rebuild&&cache.last_dirty_band.valid()?cache.last_dirty_band.y1:uint16_t(0));
        const int64_t done=paint_clock_us();const auto timing=VMS_PLAT(g_gpu_present).lastTimings();
        const uint64_t prepare=uint64_t(prepared-present_started)+timing.upload_us;
        const uint64_t total=uint64_t(done-present_started)+timing.acquire_before_present_us;
        const uint64_t accounted=timing.acquire_wait_us+prepare+timing.gpu_wait_us;
        VMS_PLAT(g_present_stats).add(total,timing.acquire_wait_us,prepare,total>accounted?total-accounted:0,timing.gpu_wait_us);
        if(ok) {
            // One cached chrome canvas feeds all GPU slots; each slot's
            // generation still controls its upload. No three-pass CPU clear.
            VMS_PLAT(g_cpu_cleared)=3;
            // Same scheduler feedback contract as CPU presentation.
            if(VMS_EXEC(g_frame_work_finished_us)){
                const int64_t blocking_acquire=int64_t(timing.acquire_wait_us-timing.acquire_before_present_us);
                VMS_EXEC(g_frame_wait_budget).observe(VMS_EXEC(g_frame_work_us),std::max<int64_t>(0,done-VMS_EXEC(g_frame_work_finished_us)-blocking_acquire));
                VMS_EXEC(g_frame_work_finished_us)=0;
            }
            return;
        }
        log_line("RENDER GPU submission returned failure; falling back to CPU");close_presenter();
        }
        if(VMS_PLAT(g_host_surface)==HostSurface::Menu){VMS_PLAT(g_menu_status)="GPU 运行失败，已回退 CPU";g_menu_note_error=true;g_menu_note_neutral=false;}
    }
#endif
    static uint32_t s_cpu_ui_tag=0;
    if(ui_cacheable){
        if(s_cpu_ui_tag!=ui_tag){s_cpu_ui_tag=ui_tag;VMS_PLAT(g_cpu_cleared)=0;}
        if(VMS_PLAT(g_cpu_cleared)>=3){
            if(plain_menu_surface){
                menu_frame_yield(g_menu_name_ui.scroll_state.moving,
                    menu_present_pace::elapsed_since_tick_us(monotonic_ms(),g_menu_name_ui.last_tick));
            }
            return;
        }
    }else s_cpu_ui_tag=0;
    menu_stall::main(menu_stall::Stage::CpuAcquire);
    { P7_SCOPE(PresentWait); acquire_cpu_frame(); }
    P7_SCOPE(Present);
    const int64_t copy_started=paint_clock_us();
    u32* frame=VMS_PLAT(g_cpu_frame);
    const u32 stride_bytes=VMS_PLAT(g_cpu_stride);
    u32 pitch = stride_bytes / 4;
    menu_stall::main(menu_stall::Stage::Compose);compose_host_surface(frame,pitch,label,true,false);menu_stall::main(menu_stall::Stage::ComposeDone);
    g_selection_paint_pending=false;
    if(ui_cacheable && VMS_PLAT(g_cpu_cleared)<3) ++VMS_PLAT(g_cpu_cleared);
    const int64_t prepared=paint_clock_us();
    menu_stall::main(menu_stall::Stage::CpuPresent);framebufferEnd(&VMS_PLAT(g_win));VMS_PLAT(g_cpu_frame)=nullptr;VMS_PLAT(g_cpu_stride)=0;
    const int64_t done=paint_clock_us();
    // Keep Java work between acquire and copy out of presentation timings.
    VMS_PLAT(g_present_stats).add(VMS_PLAT(g_cpu_acquire_us)+done-copy_started,VMS_PLAT(g_cpu_acquire_us),prepared-copy_started,done-prepared);
    // Include diagnostics and preparation after advance, but exclude framebuffer
    // acquisition, Java work already measured above, and the optional wake wait.
    if(VMS_EXEC(g_frame_work_finished_us)) {
        VMS_EXEC(g_frame_wait_budget).observe(VMS_EXEC(g_frame_work_us),done-VMS_EXEC(g_frame_work_finished_us));
        VMS_EXEC(g_frame_work_finished_us)=0;
    }
    VMS_PLAT(g_cpu_acquire_us)=0;
}
struct Entry { std::string label, path; };
static void apply_menu_pack_ram() {
    if(g_page_assets)return;
    menu_pack::apply_icons(g_title_service,g_menu_pack_ram);
    menu_pack::apply_absents(g_title_service,g_menu_pack_ram);
    menu_pack::apply_display(g_menu_pack_ram);
    menu_pack::apply_speed(g_speed_keys,g_menu_pack_ram);
}
// Notifications also include RAM installation/eviction. Debounce a refresh,
// then compare actual pack content before declaring a durable change.
static void queue_menu_pack_refresh(int64_t now_ms) {
    if(g_page_assets)return;
    if(g_menu_pack_first_change_ms<0)g_menu_pack_first_change_ms=now_ms;
    g_menu_pack_last_change_ms=now_ms;g_menu_pack_refresh_pending=true;
}
static bool same_menu_pack(const menu_pack::File& a,const menu_pack::File& b) {
    if(a.entries.size()!=b.entries.size())return false;
    for(size_t i=0;i<a.entries.size();++i){
        const auto& x=a.entries[i];const auto& y=b.entries[i];
        if(!menu_pack::identity_match(x.id,y.id)||x.icon_status!=y.icon_status||
           x.has_icon!=y.has_icon||(x.has_icon&&x.icon!=y.icon)||
           x.has_display!=y.has_display||x.has_speed!=y.has_speed||x.speed_sha!=y.speed_sha)return false;
        const auto& p=x.display;const auto& q=y.display;
        if(x.has_display&&(p.rotation!=q.rotation||p.screen_state!=q.screen_state||
           p.w!=q.w||p.h!=q.h||p.has_view!=q.has_view||p.bezel!=q.bezel||
           p.filter!=q.filter||p.show_fps!=q.show_fps))return false;
    }
    return true;
}
static void capture_menu_pack_ram(int64_t now_ms) {
    if(g_page_assets)return;
    if(menu_pack::update_in_place(g_menu_pack_ram,g_title_service,g_speed_keys,g_menu_identities)){
        if(g_menu_pack_first_change_ms<0)g_menu_pack_first_change_ms=now_ms;
        g_menu_pack_last_change_ms=now_ms;g_menu_pack_dirty=true;
    }
    g_menu_pack_refresh_pending=false;
}
static bool gather_and_save_menu_pack(int64_t now_ms,const char* reason) {
    if(g_page_assets)return true;
    capture_menu_pack_ram(now_ms);
    const bool write_needed=g_menu_pack_dirty;
    const bool ok=!write_needed||menu_pack::save_path(k_menu_pack_path,g_menu_pack_ram,now_ms);
    g_menu_pack_dirty=!ok;
    if(ok){g_menu_pack_first_change_ms=-1;g_menu_pack_last_change_ms=-1;g_menu_pack_retry_ms=0;}
    else g_menu_pack_retry_ms=now_ms+2000;
    log_line(std::string("MENU_PACK save=")+(ok?"1":"0")+" wrote="+(write_needed&&ok?"1":"0")+" reason="+reason+
        " entries="+std::to_string(g_menu_pack_ram.entries.size())+
        " icons="+std::to_string(g_menu_pack_ram.icon_bytes()/menu_pack::kIconBytes)+
        " bytes="+std::to_string(g_menu_pack_ram.memory_bytes()));
    return ok;
}
static void flush_menu_pack_if_due(int64_t now_ms) {
    if(!g_menu_pack_dirty&&!g_menu_pack_refresh_pending&&!g_speed_keys.cache_dirty)return;
    if(now_ms<g_menu_pack_retry_ms)return;
    const bool retry_due=g_menu_pack_retry_ms>0;
    if(g_menu_pack_first_change_ms<0){g_menu_pack_first_change_ms=now_ms;g_menu_pack_last_change_ms=now_ms;}
    if(!retry_due&&now_ms-g_menu_pack_last_change_ms<500&&now_ms-g_menu_pack_first_change_ms<2000)return;
    const bool pack_ok=gather_and_save_menu_pack(now_ms,"idle");
    const bool speed_ok=speed_keys::save_cache(g_speed_keys);
    if(!pack_ok||!speed_ok)g_menu_pack_retry_ms=now_ms+2000;
}
// Apply the loaded digest only to a stable path incarnation. Exact-byte speed
// lookup below remains correct even if a file changes during its archive read.
static void remember_launch_identity(const std::string& path,size_t size,const std::string& sha,
                                     const speed_keys::CacheEntry* before) {
    const bool stable = speed_keys::remember_loaded(g_speed_keys,path,size,sha,before);
    g_saved_marks.bind(path,stable ? sha : "");
    if(g_page_assets)return;
    if(!stable){
        auto* packed=menu_pack::find(g_menu_pack_ram,path);
        if(packed&&packed->has_speed){packed->has_speed=false;packed->speed_sha.clear();g_menu_pack_dirty=true;}
        queue_menu_pack_refresh(monotonic_ms());return;
    }
    for(auto& id:g_menu_identities)if(id.path==path){
        if(id.size!=before->size||id.mtime!=before->mtime){
            id.size=before->size;id.mtime=before->mtime;
            auto* packed=menu_pack::find(g_menu_pack_ram,path);
            if(packed){packed->id=id;packed->set_unloaded();packed->has_display=false;packed->has_speed=false;}
        }
        break;
    }
    auto* packed=menu_pack::find(g_menu_pack_ram,path);
    if(packed&&(!packed->has_speed||packed->speed_sha!=sha)){
        packed->has_speed=true;packed->speed_sha=sha;g_menu_pack_dirty=true;
    }
    queue_menu_pack_refresh(monotonic_ms());
}
static void load_menu_pack_at_start(int64_t now_ms) {
    const auto t0=std::chrono::steady_clock::now();
    menu_pack::File pack;std::string err;
    const bool ok=menu_pack::load_path(k_menu_pack_path,pack,&err,now_ms,2*1024*1024,n1paths::eager_pack_limit);
    const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
    if(!ok){
        log_line(std::string("MENU_PACK loaded=0 stale=0 missing=")+std::to_string(g_menu_identities.size())+
            " reason="+(err.empty()?"absent":err)+" us="+std::to_string(us));
        return;
    }
    const auto valid=menu_pack::filter_valid(pack,g_menu_identities);
    const size_t stale=pack.entries.size()-valid.entries.size();
    const size_t missing=menu_pack::missing_icons(valid,g_menu_identities);
    g_menu_pack_ram=valid;
    const size_t icons=menu_pack::apply_icons(g_title_service,valid);
    menu_pack::apply_absents(g_title_service,valid);
    const size_t displays=menu_pack::apply_display(valid);
    const size_t speeds=menu_pack::apply_speed(g_speed_keys,valid);
    log_line(menu_pack::load_log(valid.entries.size(),stale,missing,icons,displays,speeds,
        pack.memory_bytes(),int64_t(us)));
    g_menu_pack_dirty=stale>0||missing>0;
}
static void pump_idle_fill(int64_t now_ms) {
    // Large catalogs use immutable per-icon records. Display choices are
    // loaded for the game actually opened; no list-wide idle scan or write.
    if(g_page_assets)return;
    flush_menu_pack_if_due(now_ms);
    // Use the catalog cursor once, independent of tabs and filters.
    if(g_idle_fill_cursor>=g_menu_identities.size())return;
    const auto& path=g_menu_identities[g_idle_fill_cursor++].path;
    if(host_display::valid_path(path)&&!host_display::cached(path)){
        host_menu::Settings tmp=VMS_PLAT(g_menu_settings);
        host_display::load_into(path,tmp,true,g_menu_defaults);
        if(host_display::cached(path))queue_menu_pack_refresh(now_ms);
    }
}

// Values for the automatic read live outside the individual host turn.
// Clear them on normal completion, another launch, error and applet exit.
static instant_reload::Value g_instant_reload_reading;
static std::vector<Entry> g_launcher_catalog;
static std::unordered_map<std::string,size_t> g_launcher_catalog_indices;
static void history_prefetch_catalog(const std::vector<Entry>& items){
    history_store().recover_mapping();
    const bool initial=!g_menu_sort_index.history_ready();
    const bool resync=g_menu_sort_index.history_resync_needed();
    if(initial||resync)history_store().invalidate_record_stamps();
    g_menu_sort_index.refresh_history(items.size(),[&](size_t i,menu_sort::Key& key){
        const auto* existing=g_menu_sort_index.history(i);
        const bool known=history_store().known_path(items[i].path);
        if(!initial&&!resync&&existing&&existing->available&&!existing->retry&&!known)return false;
#ifdef __SWITCH__
        const auto record=(!resync&&known)?history_store().lookup_stored(items[i].path)
            :history_record(items[i].path,playtime::Refresh::IfChanged);
#else
        const auto record=history_record(items[i].path,playtime::Refresh::IfChanged);
#endif
        key={record.available,record.played,record.last_utc,record.elapsed_ms,record.retry};
        return true;
    });
    g_menu_sort_index.clear_history_resync();
    g_history_order_primed=true;
}
static void rebuild_launcher(std::vector<Entry>& items,int& selected){
    const bool need_hist=menu_sort::needs_history(g_menu_order)&&
#ifdef __SWITCH__
        (!g_menu_sort_index.history_ready()||g_menu_sort_index.history_resync_needed()||g_menu_sort_index.has_retry_history());
#else
        g_menu_sort_index.needs_history_read(g_menu_order);
#endif
    if(need_hist){
        history_prefetch_catalog(g_launcher_catalog);
        g_history_page_paths.clear();
    }
    g_menu_sort_index.apply(g_menu_order);
    g_launcher_total_count=int(g_launcher_catalog.size());g_launcher_favorite_count=0;
    // A favorite can outlive its JAR. Count the intersection, not the
    // persisted size. Sparse favorite views can use that same walk: order
    // the matches by the current inverse permutation, never by saved rank.
    const auto& favorites=g_game_favorites.favorite_paths();
    const auto& order=g_menu_sort_index.indices();
    const bool sparse=g_launcher_view.favorites_only&&favorites.size()<=g_launcher_catalog.size()/8;
    std::vector<size_t> subset;
    if(sparse)subset.reserve(favorites.size());
    if(favorites.size()<=g_launcher_catalog.size()){
        for(const auto& path:favorites){
            const auto at=g_launcher_catalog_indices.find(path);
            if(at==g_launcher_catalog_indices.end())continue;
            ++g_launcher_favorite_count;
            if(sparse)subset.push_back(at->second);
        }
    }else{
        for(const auto& item:g_launcher_catalog)if(g_game_favorites.contains(item.path))++g_launcher_favorite_count;
    }
    if(sparse)std::sort(subset.begin(),subset.end(),[](size_t a,size_t b){
        return g_menu_sort_index.position_of(a)<g_menu_sort_index.position_of(b);
    });
    g_launcher_view.rebuild(g_launcher_catalog,[](const std::string& path){return g_game_favorites.contains(path);},
                            items,selected,sparse?&subset:&order,g_menu_interacted);
    g_menu_sort_index.take_changed();
    g_menu_name_ui.catalog.preserve_cache=true;
    // Background title/history refreshes run between input samples. Only
    // the input owner may reset repeat, double-tap or the release barrier.
    g_menu_name_ui.catalog.dirty=true;
}
static bool begin_chapter_import(const std::vector<Entry>& items,int selected){
    if(selected<0||size_t(selected)>=items.size())return false;
    for(size_t i=0;i<g_launcher_catalog.size();++i)if(g_launcher_catalog[i].path==items[size_t(selected)].path)
        return g_chapter_import.begin(g_launcher_catalog,int(i));
    return false;
}
static void remember_launcher_title(const std::string& path,const std::string& label){
    const auto found=g_launcher_catalog_indices.find(path);if(found==g_launcher_catalog_indices.end())return;
    if(found->second>=g_launcher_catalog.size()||g_launcher_catalog[found->second].path!=path)return;
    auto& item=g_launcher_catalog[found->second];if(item.label!=label){item.label=label;g_menu_sort_index.stage_label(found->second,label);}
}

static std::string filename_label(const std::string& path) {
    const auto at=path.find_last_of("/\\");return at==std::string::npos?path:path.substr(at+1);
}
// Result notifications are bounded and may coalesce. When the user asks
// for a fresh search/name order, include every already-resident title.
template<class Svc,class Fn>
static auto collect_known_titles_dispatch(Svc& svc,Fn&& fn,int)
    -> decltype(svc.for_each_known_title(std::forward<Fn>(fn)),void()) {
    svc.for_each_known_title(std::forward<Fn>(fn));
}
template<class Svc,class Fn>
static void collect_known_titles_dispatch(Svc& svc,Fn&& fn,long) {
    for(const auto& game:g_launcher_catalog){
        game_titles::Record record;
        if(svc.find(game.path,record))fn(game.path,record.name);
    }
}
template<class Svc>
static auto known_title_version_dispatch(const Svc& svc,int)
    -> decltype(svc.known_title_version(),uint64_t(0)) {
    return svc.known_title_version();
}
template<class Svc>
static uint64_t known_title_version_dispatch(const Svc&,long) { return 0; }
static uint64_t g_collected_title_ver=0;
static void collect_cached_menu_names() {
    if(!g_title_worker_available)return;
    const uint64_t ver=known_title_version_dispatch(g_title_service,0);
    if(ver&&ver==g_collected_title_ver)return;
    collect_known_titles_dispatch(g_title_service,[&](const std::string& path,const std::string& name){
        const auto label=g_game_aliases.label(path,name.empty()?filename_label(path):name);
        remember_launcher_title(path,label);
    },0);
    if(ver)g_collected_title_ver=ver;
}
static void install_launcher_aliases(game_aliases::Store aliases) {
    for(const auto& old:g_game_aliases.values)if(!aliases.values.count(old.first)){
        game_titles::Record record;
        const auto label=g_title_worker_available&&g_title_service.find(old.first,record)&&!record.name.empty()
            ?record.name:g_menu_name_ui.catalog.title(old.first,filename_label(old.first));
        remember_launcher_title(old.first,label);
    }
    for(const auto& alias:aliases.values)remember_launcher_title(alias.first,alias.second);
    g_game_aliases=std::move(aliases);g_game_aliases_loaded=true;
}
static bool retry_launcher_config() {
    bool recovered=false;
    if(!g_game_aliases_loaded) {
        game_aliases::Store aliases;
        if(aliases.load(g_game_aliases_path)){install_launcher_aliases(std::move(aliases));recovered=true;}
    }
    if(!g_game_favorites_loaded) {
        g_game_favorites_loaded=g_game_favorites.load(g_game_favorites_path);
        recovered=g_game_favorites_loaded||recovered;
    }
    return recovered;
}
static bool apply_game_title(size_t i,const game_titles::Record& record) {
    auto& paths=VMS_PLAT(g_menu_paths);auto& labels=VMS_PLAT(g_menu_labels);auto& catalog=g_menu_name_ui.catalog;
    const auto label=g_game_aliases.label(record.path,record.name.empty()?filename_label(record.path):record.name);
    remember_launcher_title(record.path,label);
    if(i>=paths.size()||i>=labels.size()||i>=catalog.details.size()||paths[i]!=record.path)return false;
    const bool changed=labels[i]!=label||catalog.details[i]!=record.detail;
    if (changed) {
        catalog.names.names[record.path]=record.name;
        catalog.names.details[record.path]=record.detail;
    }
    labels[i]=label;catalog.details[i]=record.detail;
    if(int(i)==VMS_PLAT(g_menu_selected)){catalog.name_pending=false;if(changed)g_menu_name_ui.scroll_t0=monotonic_ms();}
    return changed;
}
static bool refresh_visible_titles(std::vector<Entry>* items=nullptr) {
    if(!g_title_worker_available){MENU_DIAG_PAGE_LEFT();return false;}
    const auto& paths=VMS_PLAT(g_menu_paths);if(paths.empty()){MENU_DIAG_PAGE_LEFT();return false;}
    const size_t selected=std::min(size_t(std::max(0,VMS_PLAT(g_menu_selected))),paths.size()-1);
    const size_t first=selected/host_menu::visible_rows*host_menu::visible_rows;
    bool changed=false;
#if J2ME_MENU_DIAGNOSTICS
    size_t title_missing=0,icon_missing=0;uint64_t page_key=1469598103934665603ull;
#endif
    g_title_service.snapshot_visible_page(paths,first,host_menu::visible_rows,g_visible_page_snap);
    g_visible_page_first=first;
    for(size_t offset=0;offset<g_visible_page_snap.size();++offset){
        const size_t i=first+offset;
        const auto& row=g_visible_page_snap[offset];
        if(row.known){
            changed=apply_game_title(i,row.record)||changed;
            if(items&&i<items->size()&&(*items)[i].label!=VMS_PLAT(g_menu_labels)[i])
                (*items)[i].label=VMS_PLAT(g_menu_labels)[i];
        }
#if J2ME_MENU_DIAGNOSTICS
        title_missing+=!row.known;icon_missing+=!row.icon_ready;
        for(unsigned char c:paths[i]){page_key^=c;page_key*=1099511628211ull;}page_key^=0xff;page_key*=1099511628211ull;
#endif
    }
#if J2ME_MENU_DIAGNOSTICS
    menu_diag::recorder.page_at(page_key,title_missing,icon_missing,menu_diag::now_us(),menu_diag::thread_id());
#endif
    return changed;
}
static std::vector<Entry> scan_games(n1paths::MenuListing listing=n1paths::list_for_menu("sdmc:/switch/j2me")) {
    if(!listing.complete) {
        if(!g_catalog_scan_pending)log_line("GAMES scan=unavailable kept_previous=1");
        g_catalog_scan_pending=true;
        return {};
    }
    g_catalog_scan_pending=false;
    history_store().invalidate_record_stamps();
    g_history_views.clear();
    g_history_page_paths.clear();g_history_page_retries.clear();g_history_page_retry_at=-1;
    g_history_order_primed=false;
    host_display::clear_cache();
    if(!g_game_aliases_loaded)g_game_aliases_loaded=g_game_aliases.load(g_game_aliases_path);
    if(!g_game_favorites_loaded)g_game_favorites_loaded=g_game_favorites.load(g_game_favorites_path);
    std::vector<Entry> items;
    std::vector<std::string> paths;
    g_page_assets=listing.page_assets;
    g_menu_pack_ram={};g_menu_pack_dirty=false;g_menu_pack_refresh_pending=false;
    g_menu_pack_first_change_ms=g_menu_pack_last_change_ms=-1;g_menu_pack_retry_ms=0;
    g_idle_fill_cursor=0;
    g_menu_identities.clear();
    items.reserve(listing.games.size());paths.reserve(listing.games.size());
    for (auto& game : listing.games) {
        game_titles::Record record;
        const bool known=g_title_worker_available&&g_title_service.find(game.path,record);
        paths.push_back(game.path);
        if(!g_page_assets)g_menu_identities.push_back({game.path,game.size,game.mtime});
        auto& label=known&&!record.name.empty()?record.name:game.label;
        if(!g_game_aliases.values.empty())label=g_game_aliases.label(game.path,label);
        items.push_back({std::move(label),std::move(game.path)});
    }
    g_title_service.reset(paths,g_page_assets);
    if(!g_page_assets)load_menu_pack_at_start(monotonic_ms());
    // Leave first-frame browsing free of save-directory I/O even if worker
    // creation failed. Explicit continue/delete still use full validation.
    if(!g_save_probe_available&&g_saved_marks.complete())g_saved_marks.refresh("sdmc:/switch/j2me/state");
    g_saved_marks.clear_bindings();
    g_games_dir_stamp=listing.stamp;
    log_line("MENU_CATALOG rows="+std::to_string(items.size())+" complete="+std::to_string(listing.complete)+
             " assets="+(g_page_assets?"page":"compact_pack")+
             " icon_disk_entries="+std::to_string(game_icon_cache::menu_disk_limits.entries)+
             " icon_disk_mib="+std::to_string(game_icon_cache::menu_disk_limits.live_bytes/(1024*1024)));
    log_line("GAMES scan=games_only dir=sdmc:/switch/j2me/games count=" + std::to_string(items.size()));
    // rebuild_launcher materializes the visible view. Transfer ownership of
    // the scan instead of copying every path and label to a third vector.
    g_launcher_catalog=std::move(items);items.clear();
    g_launcher_catalog_indices.clear();g_launcher_catalog_indices.reserve(g_launcher_catalog.size());
    for(size_t i=0;i<g_launcher_catalog.size();++i)g_launcher_catalog_indices.emplace(g_launcher_catalog[i].path,i);
    g_collected_title_ver=0;
    g_menu_sort_index.reset(g_launcher_catalog);
    int selected=0;rebuild_launcher(items,selected);
    g_menu_name_ui.catalog.preserve_cache=false;
    return items;
}
static void refresh_history_one(const std::string& path){
    if(path.empty())return;
    g_history_views.erase(path);
    g_history_page_paths.clear();
    menu_sort::Key key{history_store().mapping_available(),false,0,0};
    if(history_store().known_path(path))history_prefetch(path,&key);
    const auto found=g_launcher_catalog_indices.find(path);
    if(found!=g_launcher_catalog_indices.end())g_menu_sort_index.set_history(found->second,key);
}
static bool prepare_history_page(const std::vector<Entry>& items,int selected,int64_t now){
    const size_t first=size_t(std::max(0,selected))/host_menu::visible_rows*host_menu::visible_rows;
    const size_t count=first<items.size()?std::min(items.size()-first,size_t(host_menu::visible_rows)):0;
    bool same=g_history_page_first==first&&g_history_page_paths.size()==count;
    for(size_t i=0;same&&i<count;++i)if(g_history_page_paths[i]!=items[first+i].path)same=false;
    g_menu_history.resize(items.size());
    if(same&&(g_history_page_retry_at<0||now<g_history_page_retry_at))return false;
    if(!same){
        g_history_page_first=first;
        g_history_page_paths.clear();
        g_history_page_retries.assign(count,0);
        for(size_t i=0;i<count;++i)g_history_page_paths.push_back(items[first+i].path);
    }
    bool changed=!same,retry_page=false;
#ifdef __SWITCH__
    const bool refresh=!g_history_order_primed&&(!g_menu_sort_index.history_ready()||g_menu_sort_index.history_resync_needed());
#else
    const bool refresh=!g_history_order_primed;
#endif
    g_history_order_primed=false;
    for(size_t i=0;i<count;++i)if(!same||g_history_page_retries[i]){
        const auto& path=items[first+i].path;
        bool retry=false;menu_sort::Key key;
#ifdef __SWITCH__
        playtime_display::Info info;
        if(!refresh&&g_history_views.count(path)){
            info=g_history_views[path];
            const auto found_cat=g_launcher_catalog_indices.find(path);
            if(found_cat!=g_launcher_catalog_indices.end()){
                if(const auto* hk=g_menu_sort_index.history(found_cat->second))key=*hk;
            }
        }else if(!refresh&&history_store().known_path(path)){
            const auto rec=history_store().lookup_stored(path);
            key={rec.available,rec.played,rec.last_utc,rec.elapsed_ms,rec.retry};
            retry=rec.retry;
            if(!rec.available)info={"—","记录不可用"};
            else {info.duration=playtime::duration(rec.elapsed_ms,rec.played);if(rec.played)info.recent=history_date(rec.last_utc);}
            g_history_views[path]=info;
        }else{
            info=history_prefetch(path,&key,refresh,&retry);
        }
#else
        auto info=history_prefetch(path,&key,refresh,&retry);
#endif
        g_history_page_retries[i]=retry;retry_page=retry_page||retry;
        const auto found=g_launcher_catalog_indices.find(path);
        if(found!=g_launcher_catalog_indices.end())g_menu_sort_index.set_history(found->second,key);
        auto& old=g_menu_history[first+i];
        changed=changed||old.duration!=info.duration||old.recent!=info.recent;
        old=std::move(info);
    }
    g_history_page_retry_at=retry_page?now+1500:-1;
    return changed;
}
// Reuse the current catalog when the games directory has not changed; otherwise
// fall through to a full scan_games(). Never stats every JAR just to refresh
// the game we just played, and does not title_service.reset on the reuse path.
static void return_items_to_menu(std::vector<Entry>& items,int& sel,const std::string& retired_path,bool returning=true){
    if(returning)g_menu_repeat.block();
    const int64_t started=paint_clock_us();
    const auto now=g_catalog_scan_pending||g_launcher_catalog.empty()?menu_scan_policy::Stamp{}:
        menu_scan_policy::inspect(k_games_dir,&g_games_dir_stamp);
    const int64_t checked=paint_clock_us();
    const auto timing=[&](const char* result,int64_t discovered){
        if(returning)log_line(std::string("MENU_RETURN_CATALOG result=")+result+
            " inspect_us="+std::to_string(checked-started)+
            " discover_us="+std::to_string(discovered-checked)+
            " apply_us="+std::to_string(paint_clock_us()-discovered)+
            " rows="+std::to_string(g_launcher_catalog.size()));
    };
    if(menu_scan_policy::should_reuse(g_games_dir_stamp,now,!g_launcher_catalog.empty())){
        if(returning){history_store().invalidate_record_stamps();g_history_page_paths.clear();}
        refresh_history_one(retired_path);
        if(g_menu_sort_index.take_changed())rebuild_launcher(items,sel);
        timing("reuse",checked);
        log_line(std::string("GAMES reuse dir=")+k_games_dir+" count="+std::to_string(g_launcher_catalog.size())+
                 " jars="+std::to_string(now.jars)+" skipped_scan=1");
        return;
    }
    auto listing=n1paths::list_for_menu("sdmc:/switch/j2me");
    const int64_t discovered=paint_clock_us();
    if(!listing.complete){
        if(!g_catalog_scan_pending)log_line("GAMES rescan=unavailable kept_previous=1");
        g_catalog_scan_pending=true;
        timing("unavailable",discovered);
        return;
    }
    const std::string anchor=sel>=0&&size_t(sel)<items.size()?items[sel].path:std::string{};
    items=scan_games(std::move(listing));
    sel=std::max(0,std::min(sel,std::max(0,int(items.size())-1)));
    if(!anchor.empty())for(size_t i=0;i<items.size();++i)if(items[i].path==anchor){sel=int(i);break;}
    timing("rescan",discovered);
}
// Start the existing bounded visible-page worker while startup loads settings.
// This never waits for metadata and does not gate the original menu/input path.
static void prewarm_first_menu_page(const std::vector<Entry>& items) {
    if(!g_title_worker_available||items.empty())return;
    g_menu_name_ui.catalog.request_page(g_title_service,items,0,host_menu::visible_rows,g_page_assets);
    g_title_service.enable(true);
}
static std::string instant_state_path(const std::string& jar) {
    std::string base = jar;
    const auto slash = base.find_last_of('/');
    if (slash != std::string::npos) base = base.substr(slash + 1);
    return "sdmc:/switch/j2me/state/" + base + ".sav";
}
static const instant_slots::LegacyCandidates* current_legacy_index();
static const instant_slots::LegacyCandidates* current_delete_index();
static instant_slots::Result indexed_delete_wait();
static void publish_indexed_delete(const instant_slots::Paths&,const std::string&,instant_slots::Result,
                                   const std::vector<std::string>&);
static bool g_legacy_save_wait=false;
#include "../instant_state.inc"
#include "../menu_save_probe_worker.h"

static menu_save_probe::Worker g_save_probe;
static bool g_save_index_queued=false,g_save_index_ready=false,g_save_index_failed=false;
static const char* k_save_dir="sdmc:/switch/j2me/state";
static void refresh_saved_mark(const std::string&);
// Owner-thread only. A successful queue operation is not a disk commit.
// There is one report slot, so consume it before another L3 save can start.
struct PendingL3Save {
    uint64_t request=0;
    std::string path, suite, midlet;
};
static PendingL3Save g_pending_l3_save;
static const char* g_l3_write_error=nullptr;
static constexpr const char* k_l3_saving="正在写入即时存档";
static constexpr const char* k_l3_save_error="上次即时存档写入失败，请检查 SD 卡";
static constexpr const char* k_l3_save_changed="即时存档已变化，本次未写入";
static const char* take_l3_write_error(){
    const auto* message=g_l3_write_error;
    g_l3_write_error=nullptr;
    return message;
}
static void mark_committed_l3_save(const std::string& path,const std::string& suite){
    if(g_save_index_ready&&api_state_envelope::fingerprint(suite)){
        g_saved_marks.note_saved_identity(path,suite);
        g_saved_marks.note_internal_write(k_save_dir);
    }else refresh_saved_mark(path);
    g_menu_name_ui.catalog.invalidate_saved();
}
static uint64_t g_instant_save_seen_gen=0;
static void poll_async_instant_save_report() {
    const uint64_t gen=g_instant_save_commit_gen.load(std::memory_order_acquire);
    if(gen!=g_instant_save_seen_gen){
        g_instant_save_seen_gen=gen;
        if(g_save_index_ready)g_saved_marks.note_internal_write(k_save_dir);
    }
    AsyncInstantSaveReport rep;
    if(take_async_instant_save_report(rep)){
        if(rep.request&&rep.request==g_pending_l3_save.request){
            auto job=std::move(g_pending_l3_save);
            g_pending_l3_save={};
            if(rep.ok&&rep.path==instant_slot_paths(job.path,job.suite).keyed){
                mark_committed_l3_save(job.path,job.suite);
                if(g_keymap_editor.open&&(g_keymap_editor.save_note==k_l3_saving||g_keymap_editor.save_note.empty())&&
                   VMS_PLAT(g_launched_path)==job.path&&g_keymap_id==job.suite&&
                   VMS_PLAT(g_rms_suite)==job.suite&&live_instant_midlet()==job.midlet){
                    g_keymap_editor.save_note="已保存即时存档";
                    g_keymap_editor.save_note_error=g_keymap_editor.save_note_neutral=false;
                    VMS_PLAT(g_cpu_cleared)=0;
                }
            }else{
                g_l3_write_error=rep.slot_changed?k_l3_save_changed:k_l3_save_error;
                refresh_saved_mark("");
            }
        }else if(!rep.ok&&!g_pending_l3_save.request){
            g_l3_write_error=rep.slot_changed?k_l3_save_changed:k_l3_save_error;
            refresh_saved_mark("");
        }
        log_line("SAVE_ASYNC_DONE ok="+std::to_string(rep.ok?1:0)+
                 (rep.slot_changed?" reason=slot_changed":"")+
                 " raw_bytes="+std::to_string(rep.raw_bytes)+
                 " stored_bytes="+std::to_string(rep.stored_bytes)+
                 " compress_sha_us="+std::to_string(rep.compress_sha_us)+
                 " io_us="+std::to_string(rep.io_us)+
                 " path="+rep.path);
    }
}
static const instant_slots::LegacyCandidates* current_legacy_index() {
    poll_async_instant_save_report();
    if(g_save_index_ready&&!g_saved_marks.current(k_save_dir))refresh_saved_mark("");
    return g_save_index_ready?&g_saved_marks.legacy():nullptr;
}
static std::string g_save_x_pending;
static menu_save_probe::Digest g_save_x_result,g_save_x_cached;
static std::optional<std::string> read_old_slot_identity(const std::string& path) {
    // Bare J2S5 stores the suite in its payload, not the first 136 bytes.
    // Use the same parser, without API decisions: this is candidate discovery.
    struct stat st{};
    if(stat(path.c_str(),&st)!=0||!S_ISREG(st.st_mode)||st.st_size<4||
       uint64_t(st.st_size)>16u*1024u*1024u)return std::nullopt;
    std::string bytes;bool missing=false;
    if(!instant_state_file::read(path,bytes,missing))return std::nullopt;
    j2s5::InspectSummary info;
    if(!j2s5::inspect_state_payload(bytes.data(),bytes.size(),int(ThreadState::Terminated),false,
        [](const std::string&,const std::string&,const std::string&,int,int){return false;},
        [](const std::string&){return false;},info))return std::nullopt;
    if(!api_state_envelope::fingerprint(info.rms))return std::nullopt;
    return info.rms;
}
static void probe_save_jar(menu_save_probe::Digest& out) {
    speed_keys::CacheEntry before,after;
    if(!speed_keys::file_stamp(out.path,before)||before.size>kJarLoadLimits.input_bytes)return;
    FILE* file=std::fopen(out.path.c_str(),"rb");
    if(!file)return;
    rms_suite_identity_detail::Sha256 digest;
    uint8_t buf[32768];uint64_t size=0;size_t n;
    while((n=std::fread(buf,1,sizeof(buf),file))!=0){
        size+=n;if(size>before.size)break;
        digest.update(buf,n);
    }
    const bool read_ok=!std::ferror(file);
    if(std::fclose(file)!=0||!read_ok||size!=before.size||!speed_keys::file_stamp(out.path,after)||
       before.size!=after.size||before.mtime!=after.mtime)return;
    out.sha=digest.finish();out.stamp=after;
}
static void refresh_saved_mark(const std::string&) {
    if(!g_save_probe_available){
        g_save_index_queued=true;
        g_saved_marks.refresh("sdmc:/switch/j2me/state");
        g_menu_name_ui.catalog.invalidate_saved();g_title_service.clear_hash_seen();
        return;
    }
    g_save_x_pending.clear();g_save_x_result={};g_save_x_cached={};g_save_index_ready=false;g_save_index_failed=false;
    g_save_index_queued=g_save_probe_available;
    if(g_save_probe_available)g_save_probe.refresh();
}
static const instant_slots::LegacyCandidates* current_delete_index(){
    return current_legacy_index()?&g_saved_marks.erase_candidates():nullptr;
}
static instant_slots::Result indexed_delete_wait(){
    using R=instant_slots::Result;
    const bool failed=g_save_index_failed;
    if(failed||!g_save_index_queued)refresh_saved_mark("");
    return failed?R::Unreadable:R::Checking;
}
static void publish_indexed_delete(const instant_slots::Paths& paths,const std::string& identity,
                                   instant_slots::Result result,const std::vector<std::string>& removed){
    if(removed.empty())return; // Missing/refused does not change any file or badge.
    g_save_x_pending.clear();g_save_x_result={};g_save_x_cached={};
    if(result==instant_slots::Result::Ready&&g_save_index_ready&&
       g_saved_marks.note_erased(k_save_dir,paths,identity,removed)){
        g_menu_name_ui.catalog.invalidate_saved();
        return;
    }
    // An unexpected partial write or directory change needs a fresh snapshot.
    refresh_saved_mark("");
}
static bool poll_save_index(){
    if(!g_save_probe_available)return false;
    auto batch=g_save_probe.poll(&g_saved_marks);
    if(!batch.digest.path.empty()&&batch.digest.path==g_save_x_pending)
        g_save_x_result=std::move(batch.digest);
    if(!batch.scanned)return false;
    g_save_index_failed=!batch.success;
    if(!batch.success)return false;
    g_save_index_ready=true;
    g_menu_name_ui.catalog.invalidate_saved();
    g_title_service.clear_hash_seen();
    log_line("SAVE_INDEX ready=1 scan_us="+std::to_string(batch.scan_us)+
             " cache_hits="+std::to_string(batch.cache_hits)+
             " cache_misses="+std::to_string(batch.cache_misses));
    return true;
}
static std::unique_ptr<PreparedInstantState> g_instant_reload_state;
struct L3ReloadPreflight {
    std::mutex mu;
    bool active = false, done = false;
    uint64_t token = 0, generation = 0;
    std::string path, id, midlet, diagnostic;
    InstantStateReadiness readiness = InstantStateReadiness::Missing;
    std::unique_ptr<PreparedInstantState> state;
};
static L3ReloadPreflight g_l3_reload_preflight;

static bool cancel_l3_preflight() {
    auto& job=g_l3_reload_preflight;
    std::lock_guard<std::mutex> lk(job.mu);
    if(!job.active)return false;
    if(job.token)g_io_broker.cancel_p0_through(job.token);
    job.token=0;job.active=false;job.done=false;
    job.state.reset();job.diagnostic.clear();
    return true;
}

// P0 may keep running after cancellation. It owns file bytes and a narrowed
// copy of the index only; no live VM hooks, log counters or broker waits.
static bool start_l3_preflight(const std::string& path,const std::string& id) {
    using R=InstantStateReadiness;
    if(!g_io_broker.running())return false;
    g_io_broker.flush_domain(host_io::Domain::InstantSave);
    const std::string midlet=live_instant_midlet();
    if(midlet.empty()||id.empty()||id!=VMS_PLAT(g_rms_suite)||startup_state_blocked()||r4::state.active)return false;
    const auto paths=instant_slot_paths(path,id);
    std::shared_ptr<instant_slots::LegacyCandidates> index;
    if(const auto* live=current_legacy_index()){
        index=std::make_shared<instant_slots::LegacyCandidates>();
        index->unknown=live->candidates(id);
    }
    auto& job=g_l3_reload_preflight;
    (void)cancel_l3_preflight();
    std::lock_guard<std::mutex> lk(job.mu);
    const auto generation=++job.generation;
    job.active=true;job.done=false;
    job.path=path;job.id=id;job.midlet=midlet;
    job.state.reset();job.diagnostic.clear();
    job.token=g_io_broker.submit_p0([path,id,midlet,paths,index,generation](){
        auto prepared=std::make_unique<PreparedInstantState>();
        R rd=R::Unreadable;
        std::string diagnostic;
        bool matched=false;
        {
            std::vector<uint8_t> bytes;std::string err;
            if(read_jar(path,bytes,err)){
                matched=rms_jar_identity(bytes.data(),bytes.size())==id;
                if(!matched)rd=R::WrongGame;
            }
        }
        auto& result=g_l3_reload_preflight;
        if(matched){
            {
                std::lock_guard<std::mutex> guard(result.mu);
                if(!result.active||result.generation!=generation)return;
            }
            prepared->read_begin=paint_clock_us();
            rd=instant_slots::locate(paths,[&](const std::string& file){
                return inspect_instant_file(file,id,&prepared->state,&prepared->io,
                    instant_slots::other_basename(paths,file),midlet,SavReport{&diagnostic});
            },index.get(),id);
            prepared->decode_done=paint_clock_us();
        }
        std::lock_guard<std::mutex> guard(result.mu);
        if(!result.active||result.generation!=generation)return;
        result.readiness=rd;result.diagnostic=std::move(diagnostic);
        if(rd==R::Ready)result.state=std::move(prepared);
        result.done=true;
    });
    if(!job.token)job.active=false; // Fall through to synchronous preflight.
    return job.active;
}
enum class L3Poll { Idle, Waiting, Done };
static L3Poll poll_l3_preflight(InstantStateReadiness& rd,std::unique_ptr<PreparedInstantState>& state) {
    using R=InstantStateReadiness;
    auto& job=g_l3_reload_preflight;
    std::string path,id,midlet,diagnostic;
    {
        std::lock_guard<std::mutex> lk(job.mu);
        if(!job.active)return L3Poll::Idle;
        if(!job.done)return L3Poll::Waiting;
        path=job.path;id=job.id;midlet=job.midlet;diagnostic=std::move(job.diagnostic);
        rd=job.readiness;state=std::move(job.state);
        job.token=0;job.active=false;job.done=false;
    }
    if(!diagnostic.empty())log_line(diagnostic);
    // Only the owner may validate, and only for the exact still-live game.
    if(path!=VMS_PLAT(g_launched_path)||id!=g_keymap_id||id!=VMS_PLAT(g_rms_suite))rd=R::WrongGame;
    else if(midlet!=live_instant_midlet())rd=R::WrongMidlet;
    else if(rd==R::Ready)rd=state?validate_instant_reload(*state):R::Unreadable;
    if(rd!=R::Ready)state.reset();
    return L3Poll::Done;
}

static InstantStateReadiness prepare_game_reload(const std::string& path,const std::string& identity,
                                                 PreparedInstantState& out) {
    if(identity.empty()||identity!=VMS_PLAT(g_rms_suite))return InstantStateReadiness::WrongGame;
    {
        // Prove the file still matches the already loaded archive. Its unpacked
        // resources survive ordinary retirement, so restore needs no second SD read.
        std::vector<uint8_t> bytes;
        std::string error;
        if(!read_jar(path,bytes,error))return InstantStateReadiness::Unreadable;
        if(rms_jar_identity(bytes.data(),bytes.size())!=identity)return InstantStateReadiness::WrongGame;
    }
    const auto& midlet=live_instant_midlet();
    if(midlet.empty())return InstantStateReadiness::Unreadable;
    return prepare_instant_reload(path,identity,out,midlet);
}
static void draw_menu(const std::vector<Entry>& items, int sel, const std::string& status) {
    MENU_DIAG_SCOPE(menu_draw,Draw);
    menu_stall::menu(true);menu_stall::progress.context(sel,int(items.size()));menu_stall::main(menu_stall::Stage::Draw);
    VMS_PLAT(g_host_surface) = HostSurface::Menu;
    VMS_PLAT(g_cpu_cleared) = 0;
    ++g_menu_name_ui.content_rev;
    g_menu_name_ui.scroll_patch_only = false;
    const int prev_selected = VMS_PLAT(g_menu_selected);
    VMS_PLAT(g_menu_selected) = std::max(0, std::min(sel, std::max(0, int(items.size()) - 1)));
    VMS_PLAT(g_menu_status) = g_catalog_scan_pending?"游戏目录暂时无法读取，正在重试":status;
    // A late metadata result may populate an initially empty search.
    auto& note=VMS_PLAT(g_menu_status);
    if(!items.empty()&&(note=="没有匹配的游戏"||note=="暂无收藏游戏"))note.clear();
    const int selected=VMS_PLAT(g_menu_selected);
    auto& catalog = g_menu_name_ui.catalog;
    bool page_dirty = catalog.dirty || prev_selected < 0 ||
        (prev_selected / host_menu::visible_rows) != (selected / host_menu::visible_rows) ||
        VMS_PLAT(g_menu_focus) != host_menu::Focus::Games;
    if (catalog.dirty) {
        catalog.rebuild(items, VMS_PLAT(g_menu_labels), VMS_PLAT(g_menu_paths), VMS_PLAT(g_menu_saved));
        g_title_indices.clear();
        catalog.indices_dirty = true;
        g_menu_favorite_marks.assign(items.size(),0);
        if(!g_launcher_view.favorites_only&&!g_game_favorites.empty()){
            const auto& favorites=g_game_favorites.favorite_paths();
            bool sparse=g_launcher_view.query.empty()&&items.size()==g_launcher_catalog.size()&&favorites.size()<=items.size();
            if(sparse)for(const auto& path:favorites){
                const auto at=g_launcher_catalog_indices.find(path);
                if(at==g_launcher_catalog_indices.end())continue;
                const size_t row=g_menu_sort_index.position_of(at->second);
                if(row>=items.size()||items[row].path!=path){sparse=false;break;}
                g_menu_favorite_marks[row]=1;
            }
            if(!sparse)for(size_t i=0;i<items.size();++i)
                g_menu_favorite_marks[i]=g_game_favorites.contains(items[i].path)?1:0;
        }
        g_menu_name_ui.last_sel = -1;
    }
    if (VMS_PLAT(g_menu_selected) != g_menu_name_ui.last_sel) { g_menu_name_ui.last_sel = VMS_PLAT(g_menu_selected); g_menu_name_ui.scroll_t0 = monotonic_ms(); g_menu_name_ui.scroll_state.reset_offsets(); }
    menu_stall::main(menu_stall::Stage::Page);
    std::array<uint8_t, host_menu::visible_rows> prev_saved_page{};
    const size_t page_first = size_t(selected / host_menu::visible_rows) * host_menu::visible_rows;
    const size_t page_end = std::min(VMS_PLAT(g_menu_saved).size(), page_first + host_menu::visible_rows);
    for (size_t idx = page_first; idx < page_end; ++idx) prev_saved_page[idx - page_first] = VMS_PLAT(g_menu_saved)[idx];
    std::vector<std::string> need_hashes;
    catalog.prepare_page(VMS_PLAT(g_menu_paths), VMS_PLAT(g_menu_saved), VMS_PLAT(g_menu_selected), host_menu::visible_rows,
                         [&](const std::string& path){
                             bool need = false;
                             const bool ok = g_saved_marks.verified(path, g_speed_keys, &need);
                             if (need) need_hashes.push_back(path);
                             return ok;
                         });
    if (!page_dirty) {
        const size_t new_end = std::min(VMS_PLAT(g_menu_saved).size(), page_first + host_menu::visible_rows);
        if (new_end != page_end) page_dirty = true;
        else for (size_t idx = page_first; idx < new_end; ++idx)
            if (prev_saved_page[idx - page_first] != VMS_PLAT(g_menu_saved)[idx]) { page_dirty = true; break; }
    }
    if (!need_hashes.empty() && g_title_worker_available) g_title_service.request_hashes(need_hashes);
    if (prepare_history_page(items,selected,monotonic_ms())) page_dirty = true;

    menu_stall::main(menu_stall::Stage::Titles);
    if (refresh_visible_titles()) page_dirty = true;
    if (page_dirty) ++g_menu_name_ui.page_rev;
    menu_stall::main(menu_stall::Stage::Select);
    catalog.select(VMS_PLAT(g_menu_paths), VMS_PLAT(g_menu_selected), monotonic_ms());
    menu_stall::main(menu_stall::Stage::Prioritize);
    catalog.request_page(g_title_service,items,selected,host_menu::visible_rows,g_page_assets);
    menu_stall::main(menu_stall::Stage::DrawDone);
    MENU_DIAG_DRAWN();
}
static void search_launcher(std::vector<Entry>& items,int& selected,std::string& status){
    g_title_service.enable(false);
    SwkbdConfig keyboard{};Result rc=swkbdCreate(&keyboard,0);
    if(R_FAILED(rc)){g_title_service.enable(true);status="系统键盘不可用，请重试";g_menu_note_error=true;g_menu_note_neutral=false;draw_menu(items,selected,status);return;}
    swkbdConfigMakePresetDefault(&keyboard);swkbdConfigSetType(&keyboard,SwkbdType_All);
    swkbdConfigSetReturnButtonFlag(&keyboard,0);swkbdConfigSetHeaderText(&keyboard,"搜索游戏");
    swkbdConfigSetGuideText(&keyboard,"输入游戏名称；支持中文，英文不区分大小写；留空显示全部");
    swkbdConfigSetInitialText(&keyboard,g_launcher_view.query.c_str());
    swkbdConfigSetStringLenMax(&keyboard,game_aliases::max_chars);swkbdConfigSetStringLenMin(&keyboard,0);
    char answer[game_aliases::max_chars*4+1]{};
    const bool ready=host_render_lifecycle::barrier();
    if(ready){menu_stall::Pause modal;rc=swkbdShow(&keyboard,answer,sizeof(answer));host_ui::surface_input.resume();}
    swkbdClose(&keyboard);g_title_service.enable(true);g_menu_repeat.reset();
    if(!ready){status="显示切换尚未完成，请稍后重试";g_menu_note_error=true;g_menu_note_neutral=false;}
    else if(R_SUCCEEDED(rc)){
        std::string normalized;
        if(game_aliases::normalize(answer,normalized)){
            if(!normalized.empty())collect_cached_menu_names();
            g_launcher_view.query=std::move(normalized);rebuild_launcher(items,selected);
            status=items.empty()?"没有匹配的游戏":"";g_menu_note_error=false;g_menu_note_neutral=true;
        }else{status="搜索内容无效，请重新输入";g_menu_note_error=true;g_menu_note_neutral=false;}
    }else{status="未更改搜索条件";g_menu_note_error=false;g_menu_note_neutral=true;}
    draw_menu(items,selected,status);
}
static void toggle_launcher_favorite(std::vector<Entry>& items,int& selected,std::string& status){
    if(selected<0||size_t(selected)>=items.size())return;
    const std::string path=items[selected].path;
    game_favorites::Store favorites;
    const bool ready=favorites.load(g_game_favorites_path);
    const bool favorite=!favorites.contains(path);
    const bool ok=ready&&favorites.set(g_game_favorites_path,path,favorite);
    if(!ready)g_game_favorites_loaded=false;
    if(ok){
        g_game_favorites=std::move(favorites);g_game_favorites_loaded=true;
        rebuild_launcher(items,selected);
    }
    g_menu_repeat.reset();
    status=ok?(favorite?"已收藏游戏":"已取消收藏"):"收藏保存失败，请检查 SD 卡";
    g_menu_note_error=!ok;g_menu_note_neutral=false;draw_menu(items,selected,status);
}
// The main header has only favorite/all tabs; Search belongs to More Settings.
static bool update_launcher_navigation(u64 down,bool touch,int tx,int ty,std::vector<Entry>& items,int& selected,std::string& status,
        const std::function<int(const std::string&,int)>& advance={}){
    // Back owns an active search; never edit favorites while clearing it.
    if((down&HidNpadButton_B)&&!g_launcher_view.query.empty()){
        g_launcher_view.query.clear();rebuild_launcher(items,selected);g_menu_repeat.reset();
        VMS_PLAT(g_menu_focus)=host_menu::Focus::Games;
        status=items.empty()&&g_launcher_view.favorites_only?"暂无收藏游戏":"";
        g_menu_note_error=false;g_menu_note_neutral=true;draw_menu(items,selected,status);return true;
    }
    if(down&HidNpadButton_Minus){toggle_launcher_favorite(items,selected,status);return true;}
    const int tab=touch?host_menu::library_tab_hit(tx,ty):-1;
    if((down&HidNpadButton_Y)||tab>=0||(touch&&host_menu::library_toggle_hit(tx,ty,g_launcher_favorite_count,g_launcher_total_count,advance))){
        g_launcher_view.favorites_only=tab>=0?tab==0:!g_launcher_view.favorites_only;
        rebuild_launcher(items,selected);
        g_menu_repeat.reset();VMS_PLAT(g_menu_focus)=host_menu::Focus::Games;
        status=items.empty()?(g_launcher_view.favorites_only&&g_launcher_view.query.empty()?"暂无收藏游戏":"没有匹配的游戏"):"";
        g_menu_note_error=false;g_menu_note_neutral=true;draw_menu(items,selected,status);return true;
    }
    return false;
}
static void poll_menu_name(std::vector<Entry>& items,int& sel) {
    menu_stall::main(menu_stall::Stage::PollTitles);
    auto& catalog = g_menu_name_ui.catalog;
    bool changed=false;
    if(!g_title_worker_available){
        // The filename remains usable on large catalogs if the worker could
        // not start. Opening the game still performs its own full validation.
        if(!g_page_assets&&catalog.poll_name(VMS_PLAT(g_menu_paths),monotonic_ms(),g_menu_repeat.browsing)){
            const size_t i=size_t(std::max(0,sel));
            if(i<items.size()){
                auto& label=VMS_PLAT(g_menu_labels)[i];
                label=g_game_aliases.label(items[i].path,catalog.title(items[i].path,filename_label(items[i].path)));
                items[i].label=label;remember_launcher_title(items[i].path,label);changed=true;
            }
        }
    }else{
        const bool was_empty=items.empty();
        const auto polled_titles=g_title_service.poll(8);
        const auto polled_hashes=g_title_service.poll_hashes(8);
        // For an unfiltered view the existing inverse sort permutation is
        // already a path-to-row index. Check the row before use: history
        // updates can advance the permutation ahead of the displayed view.
        const auto row_for=[&](const std::string& path)->size_t{
            if(catalog.indices_dirty){
                if(!g_launcher_view.favorites_only&&g_launcher_view.query.empty()&&items.size()==g_launcher_catalog.size()){
                    const auto at=g_launcher_catalog_indices.find(path);
                    if(at!=g_launcher_catalog_indices.end()){
                        const size_t row=g_menu_sort_index.position_of(at->second);
                        if(row<items.size()&&items[row].path==path)return row;
                    }
                }
                catalog.indices_dirty=false;
                g_title_indices.clear();
                menu_catalog::reserve_index(g_title_indices,items.size(),0);
                for(size_t i=0;i<items.size();++i)g_title_indices.emplace(items[i].path,i);
            }
            const auto found=g_title_indices.find(path);
            return found==g_title_indices.end()?size_t(-1):found->second;
        };
        for(const auto& record:polled_titles){
            size_t index=row_for(record.path);
            // Newly discovered search matches join at the bottom. Existing
            // row numbers and the highlighted path stay fixed until the user
            // explicitly changes search, favorites or sort order.
            if(index==size_t(-1)&&!g_launcher_view.query.empty()){
                const auto it=g_launcher_catalog_indices.find(record.path);
                const auto label=g_game_aliases.label(record.path,record.name.empty()?filename_label(record.path):record.name);
                if(it!=g_launcher_catalog_indices.end()&&launcher_library::contains(label,g_launcher_view.query)&&
                   (!g_launcher_view.favorites_only||g_game_favorites.contains(record.path))){
                    index=items.size();
                    items.push_back({label,record.path});g_title_indices.emplace(record.path,index);
                    VMS_PLAT(g_menu_paths).push_back(record.path);VMS_PLAT(g_menu_labels).push_back(label);
                    VMS_PLAT(g_menu_saved).push_back(0);catalog.saved_known.push_back(0);
                    catalog.details.emplace_back();g_menu_history.push_back(history_view(record.path));
                    g_menu_favorite_marks.push_back(!g_launcher_view.favorites_only&&g_game_favorites.contains(record.path));
                    changed=true;
                }
            }
            if(apply_game_title(index,record)&&index<items.size()){
                items[index].label=VMS_PLAT(g_menu_labels)[index];
                const size_t first=size_t(std::max(0,sel))/host_menu::visible_rows*host_menu::visible_rows;
                changed=changed||(index>=first&&index<first+host_menu::visible_rows);
            }
        }
        bool visible_icons=false;
        if(g_title_service.poll_icons(&visible_icons))queue_menu_pack_refresh(monotonic_ms());
        changed=changed||visible_icons;
        for(const auto& hr:polled_hashes){
            speed_keys::install(g_speed_keys,hr.path,hr.size,hr.mtime,hr.sha);
            g_speed_keys.cache_dirty=true;
            g_saved_marks.bind(hr.path,hr.sha);
            const size_t idx=row_for(hr.path);
            if(idx<VMS_PLAT(g_menu_saved).size()){
                const uint8_t next_mark=g_saved_marks.verified(hr.path,g_speed_keys)?1:0;
                if(idx<catalog.saved_known.size())catalog.saved_known[idx]=1;
                if(VMS_PLAT(g_menu_saved)[idx]!=next_mark){
                    VMS_PLAT(g_menu_saved)[idx]=next_mark;
                    const size_t first=size_t(std::max(0,sel))/host_menu::visible_rows*host_menu::visible_rows;
                    if(idx>=first&&idx<first+host_menu::visible_rows)changed=true;
                }
            }
        }
        if(was_empty&&!items.empty())draw_menu(items,sel,VMS_PLAT(g_menu_status));
        // Coalesced results can drop old notifications. Recheck only this
        // page, including after the selected row was populated from RAM.
        changed=refresh_visible_titles(&items)||changed;
    }
    if(changed){++g_menu_name_ui.content_rev;++g_menu_name_ui.page_rev;g_menu_name_ui.scroll_patch_only=false;VMS_PLAT(g_cpu_cleared)=0;}
    if(prepare_history_page(items,sel,monotonic_ms())){++g_menu_name_ui.content_rev;++g_menu_name_ui.page_rev;g_menu_name_ui.scroll_patch_only=false;VMS_PLAT(g_cpu_cleared)=0;}
    if(menu_sort::needs_history(g_menu_order)&&g_menu_sort_index.take_changed()){
        rebuild_launcher(items,sel);
        draw_menu(items,sel,VMS_PLAT(g_menu_status));
    }
    menu_stall::main(menu_stall::Stage::PollDone);
}
static void draw_import_prompt(const Entry& entry) {
    VMS_PLAT(g_host_surface) = HostSurface::Import;
    VMS_PLAT(g_cpu_cleared) = 0;
    VMS_PLAT(g_import_label) = entry.label;
}
static void discover_chapter_sources() {
    chapter_ui::DiscoveryRequest request{g_chapter_rms_root, g_chapter_import.target_path, {},
                                         g_chapter_import.search_unmatched};
    request.candidates.reserve(g_launcher_catalog.size());
    for (const auto& entry : g_launcher_catalog) {
        chapter_ui::Candidate item{entry.label, entry.path, {}};
        if (const auto* existing = speed_keys::find_cached(g_speed_keys, entry.path)) item.cached = *existing;
        else {
            playtime::Fingerprint history;
            if (history_store().cached_binding(entry.path, history, item.cached.sha)) {
                item.cached.size = history.size;
                item.cached.mtime = history.mtime;
            }
        }
        request.candidates.push_back(std::move(item));
    }
    if (!g_chapter_discovery.submit(std::move(request))) {
        chapter_ui::Discovery failure;
        failure.error = "无法启动存档检查";
        g_chapter_import.publish(std::move(failure));
    }
}
static void refresh_chapter_icons() {
    if (!g_chapter_import.open || !g_title_worker_available) return;
    if (g_chapter_import.update_icon_page())
        g_title_service.prioritize(g_chapter_import.icon_page);
    // The modal input loop bypasses poll_menu_name. Consume the same
    // notifications here so thumbnails appear even if the user holds still.
    bool visible_changed = false;
    if (g_title_service.poll_icons(&visible_changed)) queue_menu_pack_refresh(monotonic_ms());
    if (visible_changed) VMS_PLAT(g_cpu_cleared) = 0;
}
static void update_chapter_import(u64 down,u64 held,const std::vector<Entry>& items,int sel,std::string& status) {
    g_chapter_blocked&=held;down&=~g_chapter_blocked;held&=~g_chapter_blocked;
    if (g_chapter_import.checking && !g_chapter_import.confirming && !(down & HidNpadButton_B)) {
        if (!g_chapter_import.scan_requested) {
            g_chapter_import.scan_requested = true;
            discover_chapter_sources();
        }
        if (auto result = g_chapter_discovery.poll()) {
            for (const auto& item : result->learned) {
                const auto& fresh = item.cached;
                const auto* old = speed_keys::find_cached(g_speed_keys, item.path);
                if (old && old->sha == fresh.sha && old->size == fresh.size && old->mtime == fresh.mtime) continue;
                speed_keys::install(g_speed_keys, item.path, fresh.size, fresh.mtime, fresh.sha);
                g_speed_keys.cache_dirty = true;
            }
            g_chapter_import.publish(std::move(*result));
            VMS_PLAT(g_cpu_cleared) = 0;
        }
    }
    const bool up=held&HidNpadButton_AnyUp,down_held=held&HidNpadButton_AnyDown;
    const bool left=held&(HidNpadButton_L|HidNpadButton_ZL),right=held&(HidNpadButton_R|HidNpadButton_ZR);
    const int64_t chapter_now=monotonic_ms();
    const u64 chapter_lr_mask=HidNpadButton_L|HidNpadButton_R;
    const int chapter_lr_jump=!g_chapter_import.confirming
        ?g_menu_repeat.detect_lr_double_tap((down&HidNpadButton_L)!=0,(down&HidNpadButton_R)!=0,(down&~chapter_lr_mask)!=0,
            (held&HidNpadButton_L)!=0,(held&HidNpadButton_R)!=0,(held&~chapter_lr_mask)!=0,chapter_now)
        :(g_menu_repeat.cancel_double_tap(),0);
    const int direction=g_chapter_import.confirming?0:up!=down_held?(down_held?1:-1):
        !up&&!down_held&&left!=right?(right?chapter_ui::State::rows:-chapter_ui::State::rows):0;
    const int repeated=g_menu_repeat.update(direction,chapter_now,up||down_held||left||right);
    using chapter_ui::Action;using chapter_ui::Event;
    if(down&(HidNpadButton_A|HidNpadButton_B)){g_chapter_blocked|=held;g_menu_repeat.reset();}
    Event event=Event::None;
    if(down&HidNpadButton_B)g_chapter_import.act(Action::Back);
    else if(down&HidNpadButton_A)event=g_chapter_import.act(Action::Confirm);
    else if(down&HidNpadButton_X)g_chapter_import.act(Action::SearchUnmatched);
    else if(chapter_lr_jump<0)g_chapter_import.act(Action::First);
    else if(repeated)g_chapter_import.act(repeated==chapter_ui::State::rows?Action::NextPage:
        repeated==-chapter_ui::State::rows?Action::PreviousPage:repeated>0?Action::Down:Action::Up);
    if (event == Event::Retry) begin_chapter_import(items, sel);
    if (event == Event::Prepare) g_chapter_import.prepare(g_chapter_rms_root, g_chapter_import.note);
    if(event==Event::Import){
        if (g_chapter_import.checking) {
            g_chapter_discovery.cancel();
            g_chapter_import.checking = false;
        }
        g_chapter_import.busy=true;VMS_PLAT(g_cpu_cleared)=0;present();
        const auto result=g_chapter_import.execute(g_chapter_rms_root);
        g_menu_note_error=!result.ok;g_menu_note_neutral=false;
        status=result.ok?"已继承游戏内存档；按 A 开始，勿用 X 继续旧即时存档":result.error;
        log_line("CHAPTER import ok="+std::to_string(result.ok)+" stores="+std::to_string(result.stores)+
            " source="+g_chapter_import.source_id+" target="+g_chapter_import.target_id+" backup="+result.backup+" error="+result.error);
    }
    if(down||repeated||event!=Event::None)VMS_PLAT(g_cpu_cleared)=0;
    if (!g_chapter_import.open) {
        if (event != Event::Import) {
            g_chapter_discovery.cancel();
            g_display_menu.reopen(host_display_menu::Action::Inherit);
        }
        g_menu_repeat.reset();
        if (held & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) g_menu_repeat.block();
        draw_menu(items, sel, status);
    }
}
// The selected JAR was unlinked successfully. Keep this update in RAM: a full
// scan here used to stat every JAR and reload/copy the entire menu pack while
// input and presentation were blocked (1573 games in the reported freeze).
static void remove_launcher_game(const std::string& path,std::vector<Entry>& items,int& sel) {
    const auto at=std::find_if(g_launcher_catalog.begin(),g_launcher_catalog.end(),
        [&](const Entry& entry){return entry.path==path;});
    if(at!=g_launcher_catalog.end()){
        g_menu_sort_index.erase(size_t(at-g_launcher_catalog.begin()));
        g_launcher_catalog.erase(at);
    }
    g_launcher_catalog_indices.clear();
    for(size_t i=0;i<g_launcher_catalog.size();++i)g_launcher_catalog_indices.emplace(g_launcher_catalog[i].path,i);
    g_title_service.erase(path);
    g_history_views.erase(path);host_display::cache().erase(path);
    g_speed_keys.memo.erase(path);
    if(g_speed_keys.cache.erase(path))g_speed_keys.cache_dirty=true;
    g_menu_identities.erase(std::remove_if(g_menu_identities.begin(),g_menu_identities.end(),
        [&](const menu_pack::Identity& id){return id.path==path;}),g_menu_identities.end());
    auto& packed=g_menu_pack_ram.entries;
    packed.erase(std::remove_if(packed.begin(),packed.end(),
        [&](const menu_pack::Entry& entry){return entry.id.path==path;}),packed.end());
    g_menu_pack_dirty=!g_page_assets;g_idle_fill_cursor=0;
    g_games_dir_stamp=menu_scan_policy::after_removal(g_games_dir_stamp,k_games_dir,path);
    rebuild_launcher(items,sel);
}
static void update_menu_delete(u64 down,std::vector<Entry>& items,int& sel,std::string& status,u64 held=0) {
    using menu_actions::Action;using menu_actions::Result;
    const u64 arrows=held|down;
    const bool up=arrows&HidNpadButton_AnyUp,downward=arrows&HidNpadButton_AnyDown;
    const bool command=down&(HidNpadButton_A|HidNpadButton_B);
    const int moved=g_menu_repeat.update(!g_menu_delete.confirming&&!command&&up!=downward?(downward?1:-1):0,monotonic_ms(),up||downward);
    down&=~(HidNpadButton_AnyUp|HidNpadButton_AnyDown);
    if(moved)down|=moved>0?HidNpadButton_AnyDown:HidNpadButton_AnyUp;
    if(command&&(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown)))g_menu_repeat.block();
    Result result=Result::None;
    if(down&HidNpadButton_B){
        const int selected=g_menu_delete.selection;
        g_menu_delete.open=false;g_menu_delete.confirming=false;
        using MoreAction = host_display_menu::Action;
        g_display_menu.reopen(selected == 2 ? MoreAction::Inherit :
                              selected == 0 ? MoreAction::DeleteGame : MoreAction::DeleteInstant);
    }
    else if(down&HidNpadButton_AnyUp)result=g_menu_delete.act(Action::Up);
    else if(down&HidNpadButton_AnyDown)result=g_menu_delete.act(Action::Down);
    else if(down&HidNpadButton_A)result=g_menu_delete.act(Action::Confirm);
    if(result==Result::InheritSave) {
        g_menu_repeat.reset();g_chapter_blocked=held;
        if(!begin_chapter_import(items,sel))status="先选择一款目标游戏";
        if(down)draw_menu(items,sel,status);
        return;
    }
    if(result!=Result::None) {
        const std::string path=g_menu_delete.path;
        bool ok=false;
        g_menu_note_neutral=false;
        if(result==Result::DeleteGame) {
            const int64_t started=monotonic_ms();
            log_line("MENUDELETE phase=begin kind=game path="+path);
            ok=menu_actions::remove_game(path,"sdmc:/switch/j2me");
            log_line("MENUDELETE phase=unlink kind=game ok="+std::to_string(ok)+" elapsed_ms="+std::to_string(monotonic_ms()-started));
            status=ok?"游戏删除成功":"删除游戏失败，请重试";
            if(ok)remove_launcher_game(path,items,sel);
            log_line("MENUDELETE phase=finish kind=game skipped_scan=1 elapsed_ms="+std::to_string(monotonic_ms()-started));
        }else {
            const auto result=delete_selected_instant_state(path);
            const bool checking=result==InstantStateReadiness::Checking;
            const bool exists=result!=InstantStateReadiness::Missing;
            ok=result==InstantStateReadiness::Ready;
            status=checking?"正在检查旧存档，稍后重新确认删除":
                result==InstantStateReadiness::Partial?"仅删除了部分即时存档文件，请重试":
                result==InstantStateReadiness::WrongGame?"即时存档不属于当前游戏，未删除":
                !exists?"没有即时存档":ok?"即时存档删除成功":"即时存档删除失败，请重试";
            g_menu_note_neutral=checking||!exists;
        }
        g_menu_note_error=!ok && !g_menu_note_neutral;
        log_line(std::string("MENUDELETE kind=")+(result==Result::DeleteGame?"game":"instant")+" ok="+std::to_string(ok)+" path="+path);
    }
    if(down)draw_menu(items,sel,status);
}
static bool begin_compat_launch(const Entry& entry,std::string& status);
static void edit_game_canvas(const std::string& path,std::string& status);
static void update_display_menu(u64 down,u64 held,std::vector<Entry>& items,int& sel,std::string& status) {
    using host_display_menu::Action;
    if(down&HidNpadButton_B){
        g_display_menu.open=false;g_menu_repeat.reset();
        if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown))g_menu_repeat.block();
        draw_menu(items,sel,status);return;
    }
    const bool up=(held|down)&HidNpadButton_AnyUp,downward=(held|down)&HidNpadButton_AnyDown;
    const int moved=g_menu_repeat.update(!(down&HidNpadButton_A)&&up!=downward?(downward?1:-1):0,monotonic_ms(),up||downward);
    if(moved)g_display_menu.move(moved);
    if (!(down & HidNpadButton_A)) {
        if (moved) VMS_PLAT(g_cpu_cleared) = 0;
        return;
    }
    g_menu_repeat.reset();
    if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown))g_menu_repeat.block();
    const auto action=g_display_menu.selected();
    if(action==Action::Back){g_display_menu.open=false;draw_menu(items,sel,status);return;}
    if(action==Action::Search){g_display_menu.open=false;search_launcher(items,sel,status);return;}
    if(sel<0||size_t(sel)>=items.size()){
        g_display_menu.open=false;status="先选择一款游戏";
        g_menu_note_error=false;g_menu_note_neutral=true;draw_menu(items,sel,status);return;
    }
    if(action==Action::Canvas) {
        g_display_menu.open=false;
        edit_game_canvas(items[sel].path,status);
    } else if(action==Action::StartupCompat) {
        g_display_menu.open=false;
        if(!begin_compat_launch(items[sel],status)){
            g_menu_note_error=true;g_menu_note_neutral=false;
        }
    } else if(action==Action::Rename) {
        g_display_menu.open=false;
        const std::string path=items[sel].path;
        game_aliases::Store aliases;
        if(!aliases.load(g_game_aliases_path)){
            g_game_aliases_loaded=false;
            status="名称配置无法读取，请检查 SD 卡";g_menu_note_error=true;g_menu_note_neutral=false;draw_menu(items,sel,status);return;
        }
        g_title_service.enable(false);
        SwkbdConfig keyboard{};Result rc=swkbdCreate(&keyboard,0);
        if(R_FAILED(rc)){g_title_service.enable(true);status="系统键盘不可用，请重试";g_menu_note_error=true;g_menu_note_neutral=false;draw_menu(items,sel,status);return;}
        swkbdConfigMakePresetDefault(&keyboard);
        swkbdConfigSetType(&keyboard,SwkbdType_All);
        swkbdConfigSetReturnButtonFlag(&keyboard,0);
        swkbdConfigSetHeaderText(&keyboard,"重命名游戏");
        swkbdConfigSetGuideText(&keyboard,"可切换中文输入；留空恢复自动名称");
        std::string initial;
        // A late page may already show an owned title from the full catalog
        // without an entry in the visible cache. Never seed from a removed alias.
        const auto& visible=items[sel].label;
        const auto current_name=aliases.label(path,g_menu_name_ui.catalog.title(path,
            visible.empty()||g_game_aliases.values.count(path)?filename_label(path):visible));
        if(!game_aliases::normalize(current_name,initial))initial.clear();
        swkbdConfigSetInitialText(&keyboard,initial.c_str());
        swkbdConfigSetStringLenMax(&keyboard,game_aliases::max_chars);
        swkbdConfigSetStringLenMin(&keyboard,0);
        char name[game_aliases::max_chars*4+1]={};
        const bool display_ready=host_render_lifecycle::barrier();
        if(display_ready){menu_stall::Pause modal;rc=swkbdShow(&keyboard,name,sizeof(name));host_ui::surface_input.resume();}
        swkbdClose(&keyboard);g_title_service.enable(true);
        if(!display_ready){
            status="显示切换尚未完成，请稍后重试";g_menu_note_error=true;g_menu_note_neutral=false;
        }else if(R_SUCCEEDED(rc)) {
            const bool ready=aliases.load(g_game_aliases_path);
            const bool ok=ready&&aliases.set(g_game_aliases_path,path,name);
            if(!ready)g_game_aliases_loaded=false;
            if(ok){install_launcher_aliases(std::move(aliases));rebuild_launcher(items,sel);g_menu_name_ui.scroll_t0=monotonic_ms();}
            status=ok?"游戏名称已更新":"保存名称失败，请检查名称长度或 SD 卡";
            g_menu_note_error=!ok;g_menu_note_neutral=false;
        }else {
            if(!g_game_aliases_loaded){install_launcher_aliases(std::move(aliases));rebuild_launcher(items,sel);}
            status="已取消或未完成重命名";g_menu_note_error=false;g_menu_note_neutral=true;
        }
        g_menu_repeat.reset();
    } else if(action==Action::Inherit) {
        g_display_menu.open=false;g_menu_repeat.reset();g_chapter_blocked=held;
        if(!begin_chapter_import(items,sel))status="先选择一款目标游戏";
    } else if(action==Action::DeleteGame||action==Action::DeleteInstant) {
        g_display_menu.open=false;
        g_menu_delete.begin(items[sel].path,items[sel].label);
        g_menu_delete.selection=action==Action::DeleteGame?0:1;
        g_menu_delete.confirming=true;
    }
    draw_menu(items,sel,status);
}
static std::string button_names(u64 down) {
    std::string s;
    auto add = [&](u64 b, const char* n) { if (down & b) { if (!s.empty()) s += "+"; s += n; } };
    add(HidNpadButton_A, "A"); add(HidNpadButton_B, "B"); add(HidNpadButton_X, "X"); add(HidNpadButton_Y, "Y");
    add(HidNpadButton_StickL, "L3"); add(HidNpadButton_StickR, "R3");
    add(HidNpadButton_Plus, "Plus"); add(HidNpadButton_Minus, "Minus");
    add(HidNpadButton_Up, "Up"); add(HidNpadButton_Down, "Down"); add(HidNpadButton_Left, "Left"); add(HidNpadButton_Right, "Right");
    add(HidNpadButton_StickLUp, "LSUp"); add(HidNpadButton_StickLDown, "LSDown");
    add(HidNpadButton_StickLLeft, "LSLeft"); add(HidNpadButton_StickLRight, "LSRight");
    add(HidNpadButton_StickRUp,"RSUp");add(HidNpadButton_StickRDown,"RSDown");
    add(HidNpadButton_StickRLeft,"RSLeft");add(HidNpadButton_StickRRight,"RSRight");
    add(HidNpadButton_L, "L"); add(HidNpadButton_R, "R");
    add(HidNpadButton_ZL, "ZL"); add(HidNpadButton_ZR, "ZR");
    if (s.empty()) s = "?" + std::to_string(down);
    return s;
}
// Set the original Java drawing size before the next fresh launch. A running
// Canvas and a restored instant state own their buffers and must not be resized.
static void edit_game_canvas(const std::string& path,std::string& status) {
    auto fail=[&](const char* note){status=note;g_menu_note_error=true;g_menu_note_neutral=false;};
    if(!host_display::valid_path(path)){fail("游戏路径无效");return;}
    if(!host_render_lifecycle::barrier()){fail("显示切换尚未完成，请稍后重试");return;}
    int w=0,h=0;
    const int previous=logical_screen::sidecar(path,w,h);
    const std::string initial=previous==1?std::to_string(w)+"x"+std::to_string(h):"";
    g_title_service.enable(false);
    SwkbdConfig keyboard{};Result rc=swkbdCreate(&keyboard,0);
    if(R_FAILED(rc)){g_title_service.enable(true);fail("系统键盘不可用，请重试");return;}
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetType(&keyboard,SwkbdType_All);
    swkbdConfigSetReturnButtonFlag(&keyboard,0);
    swkbdConfigSetHeaderText(&keyboard,previous<0?"修正游戏画布":"游戏画布");
    swkbdConfigSetGuideText(&keyboard,"旋转前的宽x高，例如 640x360。输入 0 恢复自动");
    swkbdConfigSetInitialText(&keyboard,initial.c_str());
    swkbdConfigSetStringLenMin(&keyboard,1);swkbdConfigSetStringLenMax(&keyboard,16);
    char answer[128]{};
    {menu_stall::Pause modal;rc=swkbdShow(&keyboard,answer,sizeof(answer));host_ui::surface_input.resume();}
    swkbdClose(&keyboard);g_title_service.enable(true);g_menu_repeat.reset();
    if(R_FAILED(rc)){status="未更改游戏画布";g_menu_note_error=false;g_menu_note_neutral=true;return;}

    const auto* end=std::find(std::begin(answer),std::end(answer),'\0');
    if(end==std::end(answer)){fail("尺寸无效，请输入宽x高或 0");return;}
    const auto value=logical_screen::narrow_dimension_text(std::string(answer,size_t(end-answer)));
    if(value=="0"){w=0;h=0;}
    else if(!logical_screen::parse(value,w,h)){fail("尺寸无效，请输入宽x高或 0");return;}
    const bool saved=host_display::save_screen(path,w,h);
    // save_screen updates the path-local preference cache. Keep the menu pack
    // consistent without creating an incomplete entry or touching view/rotation.
    if(auto* packed=menu_pack::find(g_menu_pack_ram,path)){
        if(packed->has_display){
            if(saved){
                packed->display.screen_state=w?1:0;
                packed->display.w=w?w:240;packed->display.h=h?h:320;
            }else packed->has_display=false;
            g_menu_pack_dirty=true;
        }
    }
    queue_menu_pack_refresh(monotonic_ms());
    if(!saved){fail("画布保存失败，请检查游戏目录是否可写");return;}
    status=w?"已设置画布 "+std::to_string(w)+"×"+std::to_string(h)+"，请重新启动游戏":"已恢复自动画布，请重新启动游戏";
    g_menu_note_error=false;g_menu_note_neutral=false;
}
static bool standard_game_keys() {
    return VMS_CL(g_jar_files).count("BioMain.class") && VMS_CL(g_jar_files).count("BioCanvas.class") && VMS_CL(g_jar_files).count("BioCtrl.class");
}
static uint32_t mapped_buttons(u64 held) {
    static const u64 bits[]={HidNpadButton_A,HidNpadButton_B,HidNpadButton_X,HidNpadButton_L,HidNpadButton_R,
        HidNpadButton_ZL,HidNpadButton_ZR,HidNpadButton_Plus,HidNpadButton_Minus,HidNpadButton_StickR,
        HidNpadButton_Up,HidNpadButton_Down,HidNpadButton_Left,HidNpadButton_Right,
        HidNpadButton_StickLUp,HidNpadButton_StickLDown,HidNpadButton_StickLLeft,HidNpadButton_StickLRight,
        HidNpadButton_Y,HidNpadButton_StickRUp,HidNpadButton_StickRDown,HidNpadButton_StickRLeft,HidNpadButton_StickRRight};
    static_assert(sizeof(bits)/sizeof(bits[0])==host_keymap::InputCount,"input IDs match physical bits");
    uint32_t result=0;for(int i=0;i<host_keymap::InputCount;++i)if(held&bits[i])result|=1u<<i;
    return result;
}
static std::set<int> mapped_codes(u64 held) {
    const u64 available=held & ~g_keymap_blocked;
    // Still return an empty set to the tracker: releases must not be skipped.
    if(!available)return {};
    const uint32_t buttons=mapped_buttons(available);
    if(!buttons)return {};
    return host_keymap::codes(g_keymap_active,g_keymap_active.automatic&&standard_game_keys(),buttons);
}
static void block_game_keys(u64 held) {
    g_keymap_tracker.clear();g_keymap_blocked|=held;
}
static bool freeze_game_keys(u64 held) {
    host_freeze236(true);
    if(!VMS_PLAT(g_host_paused))return false;
    // The VM already released its keys and cleared GameCanvas state.
    block_game_keys(held);
    return true;
}
static void select_game_keymap(const Entry& entry,const std::string& id) {
    g_keymap_editor=host_keymap::Editor{};
    g_data_editor=host_data::Editor{};g_data_session.reset();g_data_session.set_type('I');
    std::map<std::string,std::string> display_props;
    for(const char* key:{"MIDlet-Name","MIDlet-1"}){auto it=VMS_CL(g_props).find(key);if(it!=VMS_CL(g_props).end())display_props.emplace(it->first,it->second);}
    g_keymap_id=id;g_keymap_name=game_names::choose_name(display_props);
    if(g_keymap_name.empty())g_keymap_name=game_names::strip_jar(entry.path);
    g_keymap_name=g_game_aliases.label(entry.path,g_keymap_name);
    g_keymap_active=host_keymap::lookup(g_keymaps,id);g_keymap_tracker.clear();g_keymap_blocked=~u64(0);
    g_controller_legends.invalidate();
    const auto* text_profile=game_canvas_text::profile(id);
    log_line("TEXTINPUT capability schema=1 standard_midp=1 canvas_profile="+std::string(text_profile?text_profile->id:"none")+" trigger=physical_A");
    log_line("KEYMAP game="+g_keymap_name+" id="+id+" source="+(g_keymaps.games.count(id)?std::string("game"):std::string("global"))+" auto="+std::to_string(g_keymap_active.automatic));
}
#include "switch_text_input.inc"
// True retirement, not request publication. The core owns cleanup/barrier proof;
// the host still retires accepted immutable renderer frames before a surface swap.
static bool switch_game_retired(int64_t* barrier_us=nullptr) {
    if(VMS_EXEC(g_midlet_state)!=MidletState::Destroyed)return false;
    const auto& s=startup_runtime().state;
    if(s.policy==startup_compat::StartupPolicy::ExplicitCompat &&
       (s.phase!=startup_compat::Phase::Destroyed || s.cleanup_pending ||
        ((s.exit_requested||s.self_destroy_requested)&&!s.exit_completed)))return false;
    if(!barrier_us)return host_render_lifecycle::barrier();
    const int64_t started=paint_clock_us();
    const bool ok=host_render_lifecycle::barrier();
    *barrier_us=paint_clock_us()-started;
    return ok;
}
static const char* switch_startup_block_reason() {
    const auto& s=startup_runtime().state;
    return s.exit_requested||s.self_destroy_requested||s.cleanup_pending||s.phase==startup_compat::Phase::StopPending
        ?"退出请求尚未完成，不能保存、读档、编辑或启动新游戏"
        :"启动回调尚未完成，不能保存、读档、编辑或启动新游戏";
}
static void change_current_game_setting() {
    auto& editor=g_keymap_editor;
    const auto& path=VMS_PLAT(g_launched_path);
    using Field=host_keymap::GameSetting;
    editor.game_settings_error=true;
    editor.game_settings_note="保存失败，请检查 SD 卡";
    // The L3 menu also opens during explicit compatibility startup.
    if(!VMS_PLAT(g_host_paused)||startup_state_blocked()) {
        editor.game_settings_note="请在游戏启动完成后更改设置";
        return;
    }
    const auto async_commit=host_io_hook::submit_p1();
    auto& sess=host_io_hook::l3_session();
    if(async_commit&&(sess.path!=path||sess.keymap_id!=g_keymap_id)){sess.clear();sess.path=path;sess.keymap_id=g_keymap_id;}
    if(editor.game_setting==Field::Speed) {
        const std::string key="sha256:"+g_keymap_id;
        if(VMS_DIAG(g_p1_profile).active) {
            editor.game_settings_note="诊断模式使用原生速度";
            return;
        }
        if(!speed_keys::is_hash_key(key))return;
        auto& speeds=VMS_PLAT(g_game_speeds);
        if(async_commit){
            auto base=sess.speed_base;
            int current=sess.selected_speed;
            if(!base){
                std::map<std::string,int> loaded;
                const auto file=g_speed_keys.cfg();
                if(!host_speed::load(file,loaded)&&!host_menu::record_missing(file))return;
                auto existing=loaded.find(key);
                if(existing==loaded.end())existing=loaded.find(path);
                if(existing==loaded.end()&&!refresh_menu_defaults())return;
                current=existing!=loaded.end()?existing->second:g_menu_defaults.default_speed;
                base=std::make_shared<const std::map<std::string,int>>(std::move(loaded));
            }
            const int chosen=host_speed::next(current);
            const std::string speed_dir=g_speed_keys.dir;
            // No mutable session or VM pointers cross to the worker. Rapid
            // toggles replace the pending delta, not a full map on the UI.
            if(!async_commit(host_io_hook::SpeedConfig,[speed_dir,base,key,chosen](){
                speed_keys::State st;st.dir=speed_dir;
                auto snapshot=*base;
                snapshot[key]=chosen;
                return speed_keys::rewrite(st,snapshot);
            },"保存失败，请检查 SD 卡",250))return;
            if(!sess.speed_base){
                speeds=*base;
                sess.speed_base=std::move(base);
            }
            sess.selected_speed=chosen;
            speeds[key]=chosen;
            if(VMS_EXEC(g_speed_cap)!=chosen)VMS_EXEC(g_exec_ctx).frozen_frame_sleep={};
            VMS_EXEC(g_speed_cap)=chosen;
            editor.game_settings_error=false;
            editor.game_settings_note="本游戏设置已应用，待保存";
            return;
        } else {
            std::map<std::string,int> next;
            const auto file=g_speed_keys.cfg();
            if(!host_speed::load(file,next)&&!host_menu::record_missing(file))return;
            auto existing=next.find(key);
            if(existing==next.end())existing=next.find(path);
            if(existing==next.end()&&!refresh_menu_defaults())return;
            const int chosen=host_speed::next(existing!=next.end()?existing->second:g_menu_defaults.default_speed);
            next[key]=chosen;
            if(!speed_keys::rewrite(g_speed_keys,next))return;
            speeds.swap(next);
            // L3 owns the pause. Its normal unfreeze path synchronizes the clock
            // and resets frame learning before Java resumes.
            if(VMS_EXEC(g_speed_cap)!=chosen)VMS_EXEC(g_exec_ctx).frozen_frame_sleep={};
            VMS_EXEC(g_speed_cap)=chosen;
        }
    } else {
        const bool rotation=editor.game_setting==Field::Rotation;
        bool cacheable=false;
        host_display::Preferences prefs;
        if(async_commit&&sess.display_primed){
            cacheable=sess.display_cacheable;
            prefs.view_readable=sess.view_readable;prefs.rotation_readable=sess.rotation_readable;
            prefs.has_view=sess.has_view;prefs.has_rotation=sess.has_rotation;
            prefs.rotation=sess.rotation;prefs.screen_state=sess.screen_state;prefs.w=sess.w;prefs.h=sess.h;
            prefs.view.bezel=sess.view_bezel;prefs.view.filter=static_cast<display_filter::Filter>(sess.view_filter);
            prefs.view.show_fps=sess.view_show_fps;
        } else {
            prefs=host_display::load(path,&cacheable);
            if(async_commit){
                sess.display_primed=true;sess.display_cacheable=cacheable;
                sess.view_readable=prefs.view_readable;sess.rotation_readable=prefs.rotation_readable;
                sess.has_view=prefs.has_view;sess.has_rotation=prefs.has_rotation;
                sess.rotation=prefs.rotation;sess.screen_state=prefs.screen_state;sess.w=prefs.w;sess.h=prefs.h;
                sess.view_bezel=prefs.view.bezel;sess.view_filter=int(prefs.view.filter);sess.view_show_fps=prefs.view.show_fps;
            }
        }
        if(!(rotation?prefs.rotation_readable:prefs.view_readable)) {
            editor.game_settings_note="游戏显示配置无法读取";
            return;
        }
        if(!(rotation?prefs.has_rotation:prefs.has_view)&&!refresh_menu_defaults()) {
            editor.game_settings_note="全局默认设置无法读取";
            return;
        }
        if(!host_render_lifecycle::barrier()) {
            editor.game_settings_note="显示切换尚未完成，请稍后重试";
            return;
        }
        auto choice=VMS_PLAT(g_menu_settings);
        if(rotation) {
            choice.rotation=prefs.has_rotation?prefs.rotation:g_menu_defaults.rotation;
        } else {
            const auto& view=prefs.has_view?prefs.view:g_menu_defaults;
            choice.bezel=view.bezel;choice.filter=view.filter;choice.show_fps=view.show_fps;
        }
        switch(editor.game_setting) {
        case Field::Bezel: choice.bezel=host_menu::next_bezel(choice.bezel);break;
        case Field::Filter: host_menu::change_filter(choice,1);break;
        case Field::Fps: choice.show_fps=!choice.show_fps;break;
        case Field::Rotation: host_menu::change_rotation(choice,1);break;
        default: return;
        }
        if(async_commit){
            if(rotation){
                const std::string rot_file=path+".rotation";
                const std::string payload=std::to_string(choice.rotation)+"\n";
                if(!async_commit(host_io_hook::DisplayRotation,[rot_file,payload](){
                    return host_menu::save_record(rot_file,payload);
                },"旋转保存失败，暂时仅在本次运行生效",250))return;
                prefs.has_rotation=true;prefs.rotation=choice.rotation;
                sess.has_rotation=true;sess.rotation=choice.rotation;
            } else {
                const std::string view_file=host_display::view_path(path);
                auto view_snap=choice;view_snap.rotation=0;view_snap.canvas=0;
                if(!async_commit(host_io_hook::DisplayView,[view_file,view_snap](){
                    return host_menu::save_settings(view_file,view_snap);
                },"画面设置保存失败，暂时仅在本次运行生效",250))return;
                prefs.has_view=true;prefs.view=choice;
                sess.has_view=true;sess.view_bezel=choice.bezel;sess.view_filter=int(choice.filter);sess.view_show_fps=choice.show_fps;
            }
        } else {
            if(rotation) {
                if(!host_display::save_rotation(path,choice.rotation))return;
                prefs.has_rotation=true;prefs.rotation=choice.rotation;
            } else {
                if(!host_display::save_view(path,choice))return;
                prefs.has_view=true;prefs.view=choice;
            }
        }
        // This cache feeds the durable menu pack. An asynchronous preview is
        // not durable until the worker completes; let future disk reads refill it.
        cacheable=cacheable&&!async_commit;
        if(cacheable)host_display::install(path,prefs);
        else host_display::cache().erase(path);
        apply_display_preferences(choice);
        if(auto* packed=menu_pack::find(g_menu_pack_ram,path)) {
            packed->has_display=cacheable;
            if(cacheable)packed->display=menu_pack::from_prefs(prefs);
            g_menu_pack_dirty=true;
            queue_menu_pack_refresh(monotonic_ms());
        }
    }
    editor.game_settings_error=false;
    editor.game_settings_note=async_commit?"本游戏设置已应用，待保存":"本游戏设置已保存";
}
static void close_keymap(u64 held,bool focus_paused);
// Closing an overlay never claims a MIDlet's own pause. A restored host
// pause, however, needs an explicit release even without a live host event.
static bool l3_host_resume_available() {
    if(!g_keymap_editor.open||!g_keymap_editor.was_paused||
       g_keymap_editor.page!=host_keymap::Page::SaveExit||
       g_keymap_editor.pending!=host_keymap::Pending::None||
       !VMS_PLAT(g_host_paused)||VMS_PLAT(g_host_frozen236)||
       VMS_EXEC(g_midlet_state)!=MidletState::Paused||VMS_EXEC(g_notify_destroyed)||
       startup_runtime().state.policy!=startup_compat::StartupPolicy::PreserveDefault||
       startup_state_blocked()||g_switch_exit_requested||g_instant_reload.hold_surface()||
       g_pending_l3_save.request||g_legacy_save_wait)return false;
    std::lock_guard<std::mutex> lk(g_l3_reload_preflight.mu);
    return !g_l3_reload_preflight.active;
}
static bool resume_host_from_l3(u64 down,u64 held,bool focus_paused) {
    const auto& input=host_ui::surface_input;
    if(focus_paused||!input.game||input.last!=host_ui::ActiveModal::L3Menu||
       !input.isolated_press(HidNpadButton_X,down,held)||!l3_host_resume_available())return false;
    close_keymap(held|down,false); // Consume X until release, never a game key.
    lifecycle_resume();
    return true;
}
static const char* l3_page_name(host_keymap::Page page) {
    switch(page) {
    case host_keymap::Page::GameSettings: return "game_settings";
    case host_keymap::Page::Keymap: return "keymap";
    case host_keymap::Page::Data: return "data";
    default: return "save_exit";
    }
}
static void close_keymap(u64 held,bool focus_paused) {
    const bool was_paused=g_keymap_editor.was_paused;
    g_data_editor.open=false;if(g_data_session.busy())g_data_session.cancel();
    g_keymap_editor.open=false;block_game_keys(held);
    if(!was_paused && !focus_paused)host_freeze236(false);
    VMS_PLAT(g_cpu_cleared)=0;VMS_RS(g_fb_dirty)=true;VMS_PLAT(g_fps_reset)=true;
    log_line("KEYMAP close blocked_until_release=1");
}
static void open_keymap(u64 held) {
    g_legacy_save_wait=false;
    const bool paused=VMS_PLAT(g_host_paused);
    if(!freeze_game_keys(held))return;
    history_suspend();
    g_keymap_editor.begin(g_keymaps,g_keymap_id,g_keymap_name,standard_game_keys(),paused);
    if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_AnyLeft|HidNpadButton_AnyRight))g_keymap_editor.choice_repeat.block();
    g_data_editor.open=g_keymap_editor.page==host_keymap::Page::Data;
    if(g_data_editor.open){g_data_session.valid();g_data_editor.begin();g_data_editor.clamp(g_data_session.count());}
    if(g_keymap_editor.save_note.empty()&&!g_canvas_notice.empty()) {
        g_keymap_editor.save_note=g_canvas_notice;
        g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;
    }
    VMS_PLAT(g_cpu_cleared)=0;
    log_line("L3MENU open page="+std::string(l3_page_name(g_keymap_editor.page))+" L3_reserved=1 game="+g_keymap_name);
}
static host_data::InputResult request_game_data_value(const char* title,const std::string& guide,
                                                     const std::string& initial,int64_t& value) {
    SwkbdConfig keyboard{};Result rc=swkbdCreate(&keyboard,0);
    if(R_FAILED(rc))return host_data::InputResult::Unavailable;
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetType(&keyboard,SwkbdType_NumPad);
    swkbdConfigSetLeftOptionalSymbolKey(&keyboard,"-");
    swkbdConfigSetReturnButtonFlag(&keyboard,0);
    swkbdConfigSetHeaderText(&keyboard,title);
    swkbdConfigSetGuideText(&keyboard,guide.c_str());
    swkbdConfigSetInitialText(&keyboard,initial.c_str());
    swkbdConfigSetStringLenMin(&keyboard,1);swkbdConfigSetStringLenMax(&keyboard,20);
    char answer[128]{};
    if(!host_render_lifecycle::barrier()){swkbdClose(&keyboard);return host_data::InputResult::Unavailable;}
    {menu_stall::Pause modal;rc=swkbdShow(&keyboard,answer,sizeof answer);host_ui::surface_input.resume();}
    swkbdClose(&keyboard);
    g_keymap_blocked=~u64(0); // Applet dismissal buttons must be released before game input.
    if(R_FAILED(rc))return host_data::InputResult::Cancelled;
    return game_data::parse_decimal(answer,value)?host_data::InputResult::Accepted:host_data::InputResult::Invalid;
}
static host_data::Result update_game_data_editor(u64 down,u64 held) {
    g_data_session.valid();g_data_editor.clamp(g_data_session.count());
    g_keymap_blocked|=held;
    const u64 arrows=held|down;
    const bool up=arrows&HidNpadButton_AnyUp,downward=arrows&HidNpadButton_AnyDown;
    const int direction=up!=downward?(downward?1:-1):0;
    const bool command=down&(HidNpadButton_StickL|HidNpadButton_B|HidNpadButton_Minus|HidNpadButton_Y|HidNpadButton_Plus|HidNpadButton_X|HidNpadButton_A|HidNpadButton_AnyLeft|HidNpadButton_AnyRight);
    if(command&&direction)g_keymap_editor.choice_repeat.block();
    const int repeated=g_keymap_editor.choice_repeat.update(!g_data_session.busy(),direction,bool(down&(HidNpadButton_AnyUp|HidNpadButton_AnyDown)),monotonic_ms(),command,bool(arrows&(HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_AnyLeft|HidNpadButton_AnyRight)));
    down&=~(HidNpadButton_AnyUp|HidNpadButton_AnyDown);
    if(repeated)down|=repeated>0?HidNpadButton_AnyDown:HidNpadButton_AnyUp;
    if(down&(HidNpadButton_StickL|HidNpadButton_B)) {
        if(g_data_session.busy())g_data_session.cancel();g_data_editor.open=false;
        return host_data::Result::Resume;
    }
    if(g_data_session.busy()) {
        g_data_session.step(16384);g_data_editor.clamp(g_data_session.count());
        return host_data::Result::None;
    }
    if(down&HidNpadButton_Minus) {
        g_data_session.set_type(host_data::next_type(g_data_session.type()));
        g_data_editor.selection=0;g_data_editor.note.clear();g_data_editor.note_error=false;
    } else if(down&HidNpadButton_Y) {
        g_data_session.reset();g_data_editor.selection=0;g_data_editor.note.clear();g_data_editor.note_error=false;
    } else if(down&(HidNpadButton_Plus|HidNpadButton_X|HidNpadButton_A)) {
        const bool fresh=down&HidNpadButton_Plus,refine=!fresh&&(down&HidNpadButton_X),editing=!fresh&&!refine;
        int64_t old=0;
        if((refine||editing)&&(!g_data_session.ready()||!g_data_session.count())) {
            g_data_editor.note=g_data_session.ready()?"没有候选，请按 + 重新搜索":"请先按 + 完成首次搜索";g_data_editor.note_error=false;
            return host_data::Result::None;
        }
        if(editing&&!g_data_session.read(g_data_editor.selection,old)) {
            g_data_editor.note="选中位置已失效，请重新搜索";g_data_editor.note_error=true;return host_data::Result::None;
        }
        const std::string guide=editing?"旧值："+std::to_string(old)+"；位置："+g_data_session.label(g_data_editor.selection):
            refine?"输入游戏变化后的整数，筛选上一轮候选":"输入游戏中显示的整数（可用负号）";
        int64_t value=0;
        const auto input=request_game_data_value(editing?"修改选中数据":refine?"继续筛选":"首次搜索",guide,editing?std::to_string(old):"",value);
        if(input==host_data::InputResult::Cancelled)return host_data::Result::None;
        g_data_editor.note.clear();g_data_editor.note_error=false;
        if(input==host_data::InputResult::Unavailable) {g_data_editor.note="无法打开数字键盘，请重试";g_data_editor.note_error=true;}
        else if(input==host_data::InputResult::Invalid) {g_data_editor.note="请输入有效的十进制整数（64 位范围）";g_data_editor.note_error=true;}
        else if(editing) {
            const bool ok=g_data_session.write(g_data_editor.selection,value);
            g_data_editor.note=ok?"已修改："+std::to_string(old)+" → "+std::to_string(value)+"；位置："+g_data_session.label(g_data_editor.selection):"修改失败：位置失效或数值超出此类型范围";g_data_editor.note_error=!ok;
        } else {
            g_data_editor.selection=0;
            if(!g_data_session.begin(value,refine)) {g_data_editor.note=g_data_session.note;g_data_editor.note_error=true;}
        }
    } else if(down&HidNpadButton_AnyLeft)g_data_editor.move(-int(host_data::visible_rows),g_data_session.count());
    else if(down&HidNpadButton_AnyRight)g_data_editor.move(int(host_data::visible_rows),g_data_session.count());
    else if(down&HidNpadButton_AnyUp)g_data_editor.move(-1,g_data_session.count());
    else if(down&HidNpadButton_AnyDown)g_data_editor.move(1,g_data_session.count());
    return host_data::Result::None;
}
static bool update_keymap_editor(u64 down,u64 held,bool focus_paused) {
    // Back/close must win over a simultaneous tab or mapping shortcut.
    // Keep the complete held mask for the release barrier on return.
    const u64 cancel=down&(HidNpadButton_B|HidNpadButton_StickL);
    if(cancel)down=cancel;
    if((down&(HidNpadButton_L|HidNpadButton_R))&&g_keymap_editor.pending==host_keymap::Pending::None) {
        if(g_data_session.busy())g_data_session.cancel();
        host_keymap::act(g_keymap_editor,down&HidNpadButton_L?host_keymap::Action::PreviousPage:host_keymap::Action::NextPage);
        g_data_editor.open=g_keymap_editor.page==host_keymap::Page::Data;
        if(g_data_editor.open){g_data_session.valid();g_data_editor.begin();g_data_editor.clamp(g_data_session.count());}
        if(g_keymap_editor.page==host_keymap::Page::Keymap&&!g_keymap_pro_attempted) {
            g_keymap_pro_attempted=true;
            log_line("KEYMAP pro_loaded="+std::to_string(g_keymap_pro.load("romfs:/ui/pro-controller.rgba")));
        }
        log_line("L3MENU page="+std::string(l3_page_name(g_keymap_editor.page)));
        g_keymap_blocked|=held;
        g_keymap_editor.choice_repeat.reset();
        if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_AnyLeft|HidNpadButton_AnyRight))g_keymap_editor.choice_repeat.block();
        VMS_PLAT(g_cpu_cleared)=0;return false;
    }
    if(g_data_editor.open) {
        if(startup_state_blocked()){
            const std::string reason=switch_startup_block_reason();
            if(g_data_editor.note!=reason||g_data_editor.note_error){
                g_data_editor.note=reason;g_data_editor.note_error=false;VMS_PLAT(g_cpu_cleared)=0;
            }
            if(down&(HidNpadButton_B|HidNpadButton_StickL))close_keymap(held,focus_paused);
            return false;
        }
        const bool was_busy=g_data_session.busy();
        const bool was_ready=g_data_session.ready();
        const size_t was_count=g_data_session.count();
        const size_t was_sel=g_data_editor.selection;
        const char was_type=g_data_session.type();
        const std::string was_note=g_data_editor.note;
        const std::string was_snote=g_data_session.note;
        const auto result=update_game_data_editor(down,held);
        if(result==host_data::Result::Resume)close_keymap(held,focus_paused);
        else {
            static int64_t last_data_paint_ms=0;
            const bool now_busy=g_data_session.busy();
            const bool changed=(down!=0)||(was_busy!=now_busy)||(was_ready!=g_data_session.ready())||
                (was_sel!=g_data_editor.selection)||(was_type!=g_data_session.type())||
                (was_note!=g_data_editor.note)||(was_snote!=g_data_session.note)||
                (!now_busy&&was_count!=g_data_session.count());
            if(changed){
                VMS_PLAT(g_cpu_cleared)=0;
                last_data_paint_ms=monotonic_ms();
            }else if(now_busy){
                const int64_t now=monotonic_ms();
                if(now-last_data_paint_ms>=100){
                    VMS_PLAT(g_cpu_cleared)=0;
                    last_data_paint_ms=now;
                }
            }
        }
        return false;
    }
    const auto previous_page=g_keymap_editor.page;
    using host_keymap::Action;host_keymap::Result result=host_keymap::Result::None;
    const u64 directions=HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_AnyLeft|HidNpadButton_AnyRight;
    const u64 arrows=(held&directions)?held:down;
    const bool up=arrows&HidNpadButton_AnyUp,downward=arrows&HidNpadButton_AnyDown;
    const bool left=arrows&HidNpadButton_AnyLeft,right=arrows&HidNpadButton_AnyRight;
    const int direction=up||downward?(up!=downward?(downward?1:-1):0):left!=right?(right?2:-2):0;
    const bool navigating=g_keymap_editor.open&&g_keymap_editor.pending==host_keymap::Pending::None;
    const bool command=down&(HidNpadButton_StickL|HidNpadButton_L|HidNpadButton_R|HidNpadButton_Plus|HidNpadButton_Minus|HidNpadButton_B|HidNpadButton_X|HidNpadButton_Y|HidNpadButton_A);
    const int repeated=g_keymap_editor.choice_repeat.update(navigating,direction,bool(down&directions),monotonic_ms(),command,bool(arrows&directions));
    if(down&HidNpadButton_StickL)result=host_keymap::act(g_keymap_editor,Action::Close);
    else if(down&HidNpadButton_L)result=host_keymap::act(g_keymap_editor,Action::PreviousPage);
    else if(down&HidNpadButton_R)result=host_keymap::act(g_keymap_editor,Action::NextPage);
    else if(down&HidNpadButton_Plus)result=host_keymap::act(g_keymap_editor,Action::Save);
    else if(down&HidNpadButton_Minus)result=host_keymap::act(g_keymap_editor,Action::Clear);
    else if(down&HidNpadButton_B)result=host_keymap::act(g_keymap_editor,Action::Back);
    else if(down&HidNpadButton_X)result=host_keymap::act(g_keymap_editor,Action::Reset);
    else if(down&HidNpadButton_Y) {
        result=host_keymap::act(g_keymap_editor,Action::Global);
        if(g_keymap_editor.page==host_keymap::Page::Keymap)g_keymap_editor.draft=g_keymap_editor.merged(g_keymaps);
    }
    else if(down&HidNpadButton_A) {
        if(g_keymap_editor.page==host_keymap::Page::GameSettings)change_current_game_setting();
        else result=host_keymap::act(g_keymap_editor,Action::Confirm);
    }
    else if(repeated)host_keymap::act(g_keymap_editor,repeated==-2?Action::Left:repeated==2?Action::Right:repeated>0?Action::Down:Action::Up);
    if(command&&(arrows&directions))g_keymap_editor.choice_repeat.block();
    if(previous_page!=g_keymap_editor.page)log_line(std::string("L3MENU page=")+l3_page_name(g_keymap_editor.page));
    if(down||repeated||result!=host_keymap::Result::None||previous_page!=g_keymap_editor.page)VMS_PLAT(g_cpu_cleared)=0;
    if(g_keymap_editor.page==host_keymap::Page::Keymap && !g_keymap_pro_attempted) {
        g_keymap_pro_attempted=true;
        log_line("KEYMAP pro_loaded="+std::to_string(g_keymap_pro.load("romfs:/ui/pro-controller.rgba")));
    }
    // A failed P1 must be acknowledged before the old save can be acted on.
    if(g_pending_l3_save.request&&
       (result==host_keymap::Result::SaveInstant||result==host_keymap::Result::LoadInstant||
        result==host_keymap::Result::DeleteInstant||g_keymap_editor.pending==host_keymap::Pending::Load||
        g_keymap_editor.pending==host_keymap::Pending::Delete)){
        g_keymap_editor.pending=host_keymap::Pending::None;
        g_keymap_editor.save_note=k_l3_saving;
        g_keymap_editor.save_note_neutral=true;g_keymap_editor.save_note_error=false;
        return false;
    }
    if(result==host_keymap::Result::LoadInstant||result==host_keymap::Result::DeleteInstant)
        g_legacy_save_wait=false;
    if(result==host_keymap::Result::Save) {
        const bool ready=host_keymap::load(g_keymap_path,g_keymaps);
        const bool ok=ready&&host_keymap::commit(g_keymap_path,g_keymaps,g_keymap_id,g_keymap_editor.merged(g_keymaps),g_keymap_editor.global);
        log_line("KEYMAP save ok="+std::to_string(ok)+" global="+std::to_string(g_keymap_editor.global)+" id="+g_keymap_id);
        if(ok){g_keymap_editor.accept(g_keymaps);g_keymap_active=host_keymap::lookup(g_keymaps,g_keymap_id);g_controller_legends.invalidate();}
        g_keymap_editor.note=ok?"映射保存成功":ready?"保存失败，请重试":"按键配置无法读取，已保留原文件，请检查 SD 卡后重试";
        g_keymap_editor.note_error=!ok;
    } else if(result==host_keymap::Result::LoadInstant) {
        if(startup_state_blocked()){
            g_keymap_editor.save_note=switch_startup_block_reason();
            g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;return false;
        }
        if(VMS_DIAG(g_p1_profile).active){
            g_keymap_editor.save_note="P1 测试请正常启动游戏";
            g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;return false;
        }
        if(auto start_p0=host_io_hook::start_reload_p0()){
            if(start_p0(VMS_PLAT(g_launched_path),g_keymap_id)){
                g_keymap_editor.save_note="正在校验即时存档（按 B 取消）";
                g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;
                VMS_PLAT(g_cpu_cleared)=0;
                return false;
            }
        }
        const int64_t readiness_started=paint_clock_us();
        auto prepared=std::make_unique<PreparedInstantState>();
        const auto readiness=prepare_game_reload(VMS_PLAT(g_launched_path),g_keymap_id,*prepared);
        log_line("L3MENU load_instant readiness="+std::to_string(int(readiness))+" readiness_us="+std::to_string(paint_clock_us()-readiness_started));
        if(readiness!=InstantStateReadiness::Ready){
            g_keymap_editor.save_note=readiness==InstantStateReadiness::Missing?"没有即时存档":
                readiness==InstantStateReadiness::WrongMidlet?"即时存档属于本套件的其他应用":
                readiness==InstantStateReadiness::WrongGame?"即时存档不属于当前游戏":"即时存档无法读取（版本不兼容或文件损坏）";
            g_keymap_editor.save_note_error=readiness!=InstantStateReadiness::Missing;
            g_keymap_editor.save_note_neutral=readiness==InstantStateReadiness::Missing;
            return false;
        }
        // Retain only the checked native snapshot and its identity across exit.
        g_instant_reload_state=std::move(prepared);
        g_instant_reload.begin(VMS_PLAT(g_launched_path),g_keymap_name,g_keymap_id);
        close_keymap(held,focus_paused);g_data_session.reset();
        log_line("L3MENU load_instant confirmed=1 exit_before_restore=1");return true;
    } else if(result==host_keymap::Result::SaveInstant) {
        if(startup_state_blocked()){
            g_keymap_editor.save_note=switch_startup_block_reason();
            g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;
            log_line("SWITCH_STARTUP save_refused reason=initialization_or_exit_pending");return false;
        }
        uint64_t queued_request=0;
        bool audio_pending=false,other_midlet=false,slot_changed=false;
        g_legacy_save_wait=false;
        const auto& midlet=live_instant_midlet();
        const bool ok=!midlet.empty()&&sheet_save_instant_state(VMS_PLAT(g_launched_path),&audio_pending,midlet,&other_midlet,&queued_request,&slot_changed);
        if(g_legacy_save_wait){
            g_keymap_editor.save_note=g_save_index_failed?"旧存档检查失败，未写入":"正在检查旧存档，请稍后再按 A";
            g_keymap_editor.save_note_neutral=!g_save_index_failed;g_keymap_editor.save_note_error=g_save_index_failed;
            if(g_save_index_failed||!g_save_index_queued)refresh_saved_mark("");
            return false;
        }
        if(ok&&g_speed_keys.cache_dirty){
            if(const auto async_commit=host_io_hook::submit_p1()){
                const std::string cpath=g_speed_keys.cache_path();
                auto cdata=std::make_shared<std::string>(speed_keys::serialize_cache(g_speed_keys));
                g_speed_keys.cache_dirty=false;
                async_commit(host_io_hook::SpeedHashCache,
                    [cpath,cdata](){return speed_keys::save_cache_bytes(cpath,*cdata);},
                    "",250);
            }else{
                speed_keys::save_cache(g_speed_keys);
            }
        }
        if(ok&&queued_request){
            g_pending_l3_save={queued_request,VMS_PLAT(g_launched_path),VMS_PLAT(g_rms_suite),midlet};
        }else if(ok){
            mark_committed_l3_save(VMS_PLAT(g_launched_path),VMS_PLAT(g_rms_suite));
        }else refresh_saved_mark(VMS_PLAT(g_launched_path));
        g_keymap_editor.save_note=audio_pending?"音频事件待处理，请返回游戏后重试":
            other_midlet?"即时存档属于本套件的其他应用":slot_changed?k_l3_save_changed:
            queued_request?k_l3_saving:ok?"已保存即时存档":"即时存档失败";
        g_keymap_editor.save_note_error=!ok&&!audio_pending;
        g_keymap_editor.save_note_neutral=audio_pending||queued_request!=0;
        log_line("L3MENU save_instant ok="+std::to_string(ok)+" audio_pending="+std::to_string(audio_pending));
    } else if(result==host_keymap::Result::DeleteInstant) {
        const auto& midlet=live_instant_midlet();
        const auto removed=midlet.empty()?InstantStateReadiness::Unreadable:
            delete_owned_instant_state(VMS_PLAT(g_launched_path),g_keymap_id,midlet);
        const bool checking=removed==InstantStateReadiness::Checking;
        const bool existed=removed!=InstantStateReadiness::Missing;
        const bool ok=removed==InstantStateReadiness::Ready;
        g_keymap_editor.save_note=checking?"正在检查旧存档，稍后重新确认删除":
            removed==InstantStateReadiness::Partial?"仅删除了部分即时存档文件，请重试":
            removed==InstantStateReadiness::WrongGame?"即时存档不属于当前游戏，未删除":
            removed==InstantStateReadiness::WrongMidlet?"即时存档属于本套件的其他应用":
            !existed?"没有即时存档":ok?"已删除即时存档":"删除即时存档失败";
        g_keymap_editor.save_note_error=!checking&&existed&&!ok;g_keymap_editor.save_note_neutral=checking||!existed;
        log_line("L3MENU delete_instant existed="+std::to_string(existed&&!checking)+
            " ok="+std::to_string(ok)+" checking="+std::to_string(checking));
    } else if(result==host_keymap::Result::ExitGame) {
        close_keymap(held,focus_paused);
        g_data_session.reset();
        log_line("L3MENU exit confirmed=1");return true;
    } else if(result==host_keymap::Result::Close)close_keymap(held,focus_paused);
    return false;
}

static void switch_request_game_exit() {
    g_ordinary_retry.clear();
    history_finish();
    if(g_switch_exit_requested)return;
    g_switch_exit_requested=true;
    lifecycle_destroy();
    VMS_PLAT(g_cpu_cleared)=0;
    const bool retired=switch_game_retired();
    log_line(std::string("SWITCH_STARTUP exit_request completed=")+(retired?"1":"0")+" pending="+(retired?"0":"1")+
        " startup_callback_completed="+std::to_string(startup_runtime().state.callback_completed)+" startup_exit_completed="+std::to_string(startup_runtime().state.exit_completed));
}

#include "../jar_nested.inc"
struct PreparedCompatArchive {
    std::unordered_map<std::string,std::vector<uint8_t>> files;
    std::unordered_map<std::string,std::string> props;
    std::unordered_set<std::string> bad_entries;
    ZipRecoveryReport recovery;
    std::string jad_identity;

    // Use the ordinary JAR, nested JAR and JAD loaders. No VM callback
    // runs while the launcher temporarily owns the archive tables.
    void exchange_with_vm() {
        files.swap(VMS_CL(g_jar_files));
        props.swap(VMS_CL(g_props));
        bad_entries.swap(p125zip::g_bad);
        std::swap(recovery,g_zip_recovery);
    }
};
static std::unique_ptr<PreparedCompatArchive> g_prepared_compat;

// Use exactly the launcher's selection and naming rules. Do not reject a
// manifest-less MIDlet found by the legacy fallback, or a ROM class. No
// Java callbacks, display switch or RMS recovery run during this check.
static const char* launch_midlet_problem(std::string& main) {
    if(main.empty())main=manifest_midlet();
    if(main.empty())main=find_midlet_class();
    if(main.empty())return launch_archive::no_midlet;
    for(char& c:main)if(c=='.')c='/';
    const auto path=main+".class";
    if(VMS_CL(g_jar_files).count(path))return nullptr;
    if(!classpath_fs_unsafe(main)&&std::ifstream("romfs:/classes/"+path,std::ios::binary))return nullptr;
    return p125zip::g_bad.count(path)?launch_archive::damaged:launch_archive::missing_class;
}

static bool begin_compat_launch(const Entry& entry,std::string& status) {
    g_prepared_compat.reset();
    g_startup_confirmation.cancel();
    if(startup_state_blocked()){status=switch_startup_block_reason();return false;}
    g_ordinary_retry.clear();
    menu_stall::Pause modal;
    std::vector<uint8_t> bytes;
    std::string error;
    if(!read_jar(entry.path,bytes,error)){
        status=launch_archive::read_notice(entry.path,error);
        log_line("COMPAT read_failed "+error);
        return false;
    }
    auto prepared=std::make_unique<PreparedCompatArchive>();
    const std::string identity=rms_jar_identity(bytes.data(),bytes.size());
    ArchiveLoadBudget budget;
    prepared->exchange_with_vm();
    const bool expanded=unzip(bytes,VMS_CL(g_jar_files),error,kJarLoadLimits,budget)
                     && unpack_nested_jars(budget,error);
    std::vector<host_midlet::Choice> applications;
    std::string main;
    const char* problem=nullptr;
    if(expanded){
        load_props();
        load_sidecar_jad(entry.path,&prepared->jad_identity);
        applications=host_midlet::choices(VMS_CL(g_props),[](const std::string& name){
            return VMS_CL(g_jar_files).count(name+".class")!=0;
        });
        if(applications.size()<2)problem=launch_midlet_problem(main);
    }
    prepared->exchange_with_vm();
    if(!expanded){status=launch_archive::unpack_notice(error);log_line("COMPAT archive_failed "+error);return false;}
    if(problem){status=problem;log_line("COMPAT no_entry class="+main);return false;}
    g_startup_confirmation.begin(entry.path,entry.label);
    if(!VMS_DIAG(g_p1_profile).active)g_startup_confirmation.advice=startup_advice::packaged(identity);
    g_startup_confirmation.identity=identity;
    if(applications.size()>1)g_startup_confirmation.applications=std::move(applications);
    g_prepared_compat=std::move(prepared);
    log_line("SWITCH_STARTUP menu_request mode=explicit_compat path="+entry.path+
        " applications="+std::to_string(g_startup_confirmation.applications.size()));
    return true;
}

template<bool prepared_compat=false>
static bool launch_entry(const Entry& e, bool import_legacy = false, LaunchOptions options = {},
                         const std::string* confirmed_identity = nullptr,
                         const std::string* selected_midlet = nullptr) {
    g_instant_reload.cancel();
    g_instant_reload_reading=instant_reload::Value{};g_instant_reload_state.reset();
    g_canvas_notice.clear();
    if(startup_state_blocked()){
        g_canvas_notice=switch_startup_block_reason();
        log_line("SWITCH_STARTUP launch_refused reason=initialization_or_exit_pending");return false;
    }
    g_startup_confirmation.cancel();g_switch_exit_requested=false;
    g_ordinary_retry.clear();
    if(options.startup==startup_compat::StartupPolicy::PreserveDefault && !import_legacy && !VMS_DIAG(g_p1_profile).active)
        g_ordinary_retry.begin(e.path,e.label,monotonic_ms());
    const int64_t prepare_started=paint_clock_us();
    std::vector<uint8_t> bytes;
    std::string err;
    ArchiveLoadBudget budget;
    speed_keys::CacheEntry loaded_stamp;
    const bool have_stamp=speed_keys::file_stamp(e.path,loaded_stamp);
    if(!read_jar(e.path,bytes,err,have_stamp?loaded_stamp.size:0)){
        g_canvas_notice=launch_archive::read_notice(e.path,err);
        log_line("LAUNCH read_failed "+err);g_ordinary_retry.clear();
        return false;
    }
    const int64_t read_done=paint_clock_us();
    const std::string identity=rms_jar_identity(bytes.data(),bytes.size());
    const int64_t identity_done=paint_clock_us();
    if(confirmed_identity && identity!=*confirmed_identity){
        g_ordinary_retry.clear();
        g_canvas_notice="游戏文件已更换，请重新选择启动方式";
        return false;
    }
    if constexpr(prepared_compat) {
        // The confirmed application list and MIDlet properties came from the
        // same archive + JAD snapshot. Do not dispatch with stale properties.
        if(!g_prepared_compat || sidecar_jad_identity(e.path)!=g_prepared_compat->jad_identity){
            g_prepared_compat.reset();
            g_canvas_notice="游戏 JAD 已变化，请重新选择启动方式";
            log_line("COMPAT launch_refused reason=jad_changed");
            return false;
        }
    }
    if(!import_legacy && !VMS_DIAG(g_p1_profile).active){
        const auto advice=startup_advice::packaged(identity);
        if(options.startup==startup_compat::StartupPolicy::ExplicitCompat){
            options.fixed_date=advice==startup_advice::Mode::Fixed;
        } else {
            options.watch_input_wait=advice==startup_advice::Mode::InputWait;
            g_ordinary_retry.identity=identity;
            g_ordinary_retry.advice=advice;
        }
    }
    menu_stall::menu(false);
    j2melog::hold_disk(false);

    capture_menu_pack_ram(monotonic_ms());
    const int64_t capture_done=paint_clock_us();
    g_title_service.suspend_for_game();
    const int64_t suspend_done=paint_clock_us();
    if constexpr(prepared_compat){
        g_prepared_compat->exchange_with_vm();
        g_prepared_compat.reset();
    } else {
        VMS_CL(g_jar_files).clear();VMS_CL(g_props).clear();
        if(!unzip(bytes,VMS_CL(g_jar_files),err,kJarLoadLimits,budget) || !unpack_nested_jars(budget,err)){
            VMS_CL(g_jar_files).clear();
            g_ordinary_retry.clear();
            g_canvas_notice=launch_archive::unpack_notice(err);
            log_line("LAUNCH archive_failed "+err);
            g_title_service.enable(true);
            return false;
        }
    }
    const int64_t archive_done=paint_clock_us();
    // Avoid changing the active display or touching RMS for a package with
    // no runnable entry. Compatibility settings cannot create a missing class.
    if constexpr(!prepared_compat){
        load_props();
        load_sidecar_jad(e.path);
    }
    std::string main;
    if constexpr(prepared_compat){if(selected_midlet)main=*selected_midlet;}
    if(const auto* problem=launch_midlet_problem(main)){
        g_ordinary_retry.clear();
        g_canvas_notice=problem;
        log_line("LAUNCH no_entry class="+main+" classes="+std::to_string(jar_class_files()));
        VMS_CL(g_jar_files).clear();VMS_CL(g_props).clear();
        g_title_service.enable(true);
        return false;
    }
    if(!has_midlet_prop())log_line("MIDlet guessed "+main);
    reset_game_text_input();
    if(!select_display_preferences(e.path)){
        g_ordinary_retry.clear();
        VMS_CL(g_jar_files).clear();VMS_CL(g_props).clear();
        g_canvas_notice="显示切换尚未完成，请稍后重试";
        log_line("LAUNCH display_barrier_busy");
        g_title_service.enable(true);
        return false;
    }
    if(!chapter_save::recover(g_chapter_rms_root,identity,err)){
        g_ordinary_retry.clear();
        g_canvas_notice="存档恢复失败，请检查 SD 卡和备份目录";
        log_line("LAUNCH rms_recovery_failed "+err);
        VMS_CL(g_jar_files).clear();VMS_CL(g_props).clear();
        g_title_service.enable(true);
        return false;
    }
    VMS_PLAT(g_launched_path) = e.path;
    VMS_PLAT(g_host_surface) = HostSurface::Game;
    VMS_PLAT(g_cpu_cleared) = 0;
    VMS_PLAT(g_fps_reset) = true;
    VMS_EXEC(g_speed_last_paint_us) = 0;
    VMS_EXEC(g_speed_next_us) = 0;
    VMS_EXEC(g_speed_slept_us) = 0;
    VMS_EXEC(g_speed_frame_open) = false;
    const int64_t display_done=paint_clock_us();
    remember_launch_identity(e.path,bytes.size(),identity,have_stamp?&loaded_stamp:nullptr);
    // Identity and archive expansion are complete before Java startup.
    std::vector<uint8_t>().swap(bytes);
    VMS_EXEC(g_speed_cap)=VMS_DIAG(g_p1_profile).active?0:speed_keys::lookup_sha(VMS_PLAT(g_game_speeds),identity,g_menu_defaults.default_speed);
    const int64_t speed_done=paint_clock_us();
    log_line(std::string("SPEED cap=")+host_speed::log_name(VMS_EXEC(g_speed_cap))+" path="+e.path+" key=sha256:"+identity);
    log_line("LAUNCH_PREP_TIMING schema=1 total_us="+std::to_string(speed_done-prepare_started)+
        " capture_us="+std::to_string(capture_done-identity_done)+" suspend_us="+std::to_string(suspend_done-capture_done)+
        " display_us="+std::to_string(display_done-archive_done)+" archive_us="+std::to_string(archive_done-suspend_done)+
        " identity_us="+std::to_string(identity_done-read_done)+" read_us="+std::to_string(read_done-prepare_started)+" speed_us="+std::to_string(speed_done-display_done)+
        " scope=before_game_callback");
    select_screen_sidecar(e.path,identity);
    std::string files;
    for (auto& kv : VMS_CL(g_jar_files)) {
        if (kv.first.size() > 6 && kv.first.find(".class") != std::string::npos) {
            if (!files.empty()) files += ",";
            auto slash = kv.first.find_last_of('/');
            files += kv.first.substr(slash == std::string::npos ? 0 : slash + 1);
        }
    }
    log_line("JAR " + e.label + " midlet=" + main + " files=" + std::to_string(VMS_CL(g_jar_files).size()) + " class=" + files);
    log_line("LAUNCH class=" + main);
    VMS_CL(g_classpath).clear();
    VMS_CL(g_classpath).push_back("romfs:/classes");
    select_game_keymap(e,identity);
    launch_class(main, identity, import_legacy, options);
    history_prepare(e.path,identity);
    log_line("SWITCH_STARTUP launch_dispatched mode="+std::string(options.startup==startup_compat::StartupPolicy::ExplicitCompat?"explicit_compat":"default")+
        (options.startup==startup_compat::StartupPolicy::ExplicitCompat?" callback_completed="+std::to_string(startup_runtime().state.callback_completed):" callback_tracking=default_lifecycle")+" path="+e.path);
    return true;
}
// Read the selected archive once. Keep the launcher intact when a slot is
// absent, and use the very same bytes for both suite selection and unzip.
struct ContinueArchive {
    std::vector<uint8_t> bytes;
    speed_keys::CacheEntry stamp;
    bool have_stamp=false;
    std::string identity;
    int64_t read_us=0,identity_us=0;
    bool prepare(const std::string& path,const std::string& expected,std::string& status) {
        using R=InstantStateReadiness;
        std::string error;
        const int64_t begin=paint_clock_us();
        have_stamp=speed_keys::file_stamp(path,stamp);
        if(!read_jar(path,bytes,error)){status=launch_archive::read_notice(path,error);return false;}
        const int64_t read_done=paint_clock_us();
        identity=rms_jar_identity(bytes.data(),bytes.size());
        read_us=read_done-begin;identity_us=paint_clock_us()-read_done;
        if(!expected.empty() && identity!=expected){status="游戏文件已变化，未读取即时存档";return false;}
        const auto paths=instant_slot_paths(path,identity);
        const auto inspect=[&](const std::string& file){
            if(file!=paths.keyed && file!=paths.keyed+".previous")return inspect_instant_file(file,identity,nullptr,nullptr,instant_slots::other_basename(paths,file));
            auto state=instant_state_file::status(file);
            return state==instant_state_file::Status::missing ? R::Missing :
                   state==instant_state_file::Status::readable ? R::Ready : R::Unreadable;
        };
        const auto* index=current_legacy_index();
        const bool canonical_only=!expected.empty()&&g_save_probe_available&&!index;
        const auto present=canonical_only?instant_slots::inspect_pair(paths.keyed,false,inspect):
            instant_slots::locate(paths,inspect,index,identity);
        if(canonical_only&&present==R::Missing){status="正在检查旧存档，请重试";return false;}
        if(present==R::Ready)return true;
        status=present==R::Missing ? "没有即时存档" : present==R::WrongGame ? "即时存档不属于当前游戏" : "即时存档无法读取";
        return false;
    }
};
static void resume_restored_host(std::string& status) {
    VMS_PLAT(g_host_surface)=HostSurface::Game;
    VMS_EXEC(g_slices)=0;status=g_canvas_notice;
    VMS_EXEC(g_last_console_line).clear();VMS_EXEC(g_self_exit)=false;
    VMS_PLAT(g_chrome_bezel)=-2;VMS_PLAT(g_chrome_fps)=-2;
    VMS_PLAT(g_cpu_cleared)=0;VMS_PLAT(g_fps_reset)=true;VMS_RS(g_fb_dirty)=true;
}
static bool continue_entry(const Entry& entry,std::string& status,const std::string& expected_identity="") {
    g_ordinary_retry.clear();
    const int64_t continue_started=paint_clock_us();
    // Flush queued browse diagnostics before the first filesystem operation.
    // LOAD is a priority log category; the writer remains asynchronous.
    j2melog::hold_disk(false);
    log_line("LOAD phase=request path="+entry.path);
    g_instant_reload.cancel();
    g_instant_reload_state.reset();
    g_startup_confirmation.cancel();
    ContinueArchive source;
    if(startup_state_blocked())status=switch_startup_block_reason();
    else if(VMS_DIAG(g_p1_profile).active)status="P1 测试请正常启动游戏";
    else if(source.prepare(entry.path,expected_identity,status)) {
        menu_stall::menu(false);
        log_line("LOAD phase=cache_capture");
        // Preserve newly loaded icons before suspend_for_game trims them, but
        // do not write the entire library cache on the user's load path.
        // Existing idle/exit persistence will commit this dirty RAM snapshot.
        capture_menu_pack_ram(monotonic_ms());
        const int64_t capture_done=paint_clock_us();
        log_line("LOAD phase=display_preferences");
        if(!select_display_preferences(entry.path)){status="显示切换尚未完成，请稍后重试";log_line("LOAD phase=failed reason=display_barrier");return false;}
        VMS_PLAT(g_launched_path) = entry.path;
        VMS_PLAT(g_host_surface) = HostSurface::Game;
        VMS_PLAT(g_cpu_cleared) = 0;
        VMS_PLAT(g_fps_reset) = true;
        VMS_EXEC(g_speed_last_paint_us) = 0;
        VMS_EXEC(g_speed_next_us) = 0;
        VMS_EXEC(g_speed_slept_us) = 0;
        VMS_EXEC(g_speed_frame_open) = false;
        log_line(std::string("CONTINUE begin ") + entry.path + " bezel=" + std::to_string(VMS_PLAT(g_menu_settings).bezel) +
                 " fps=" + std::to_string(VMS_PLAT(g_menu_settings).show_fps));
        const int64_t display_done=paint_clock_us();
        g_title_service.suspend_for_game();
        const int64_t preferences_done=paint_clock_us();
        VMS_CL(g_jar_files).clear(); VMS_CL(g_props).clear();
        std::string err;
        ArchiveLoadBudget budget;
        log_line("LOAD phase=archive");
        if (!unzip(source.bytes, VMS_CL(g_jar_files), err, kJarLoadLimits, budget) ||
            !unpack_nested_jars(budget, err)){
            status=launch_archive::unpack_notice(err);
            log_line("LOAD archive_failed "+err);
            VMS_CL(g_jar_files).clear();VMS_CL(g_props).clear();
            g_title_service.enable(true);
        }else {
            const int64_t archive_done=paint_clock_us();
            log_line("LOAD phase=identity");
            const std::string& checked_identity=source.identity;
            const int64_t identity_done=paint_clock_us();
            remember_launch_identity(entry.path,source.bytes.size(),checked_identity,source.have_stamp?&source.stamp:nullptr);
            std::vector<uint8_t>().swap(source.bytes);
            VMS_EXEC(g_speed_cap)=VMS_DIAG(g_p1_profile).active?0:speed_keys::lookup_sha(VMS_PLAT(g_game_speeds),checked_identity,g_menu_defaults.default_speed);
            const int64_t speed_done=paint_clock_us();
            log_line("CONTINUE_PREP_TIMING schema=1 capture_us="+std::to_string(capture_done-continue_started)+
                " display_us="+std::to_string(display_done-capture_done)+" suspend_us="+std::to_string(preferences_done-display_done)+
                " archive_us="+std::to_string(source.read_us+archive_done-preferences_done)+" identity_us="+std::to_string(source.identity_us)+
                " speed_us="+std::to_string(speed_done-identity_done)+" scope=before_save_validation");
            log_line("LOAD phase=sidecars");
            load_props();
            load_sidecar_jad(entry.path);
            VMS_CL(g_classpath).clear();
            VMS_CL(g_classpath).push_back("romfs:/classes");
            const std::string& identity=checked_identity;
            select_screen_sidecar(entry.path,identity);
            select_game_keymap(entry,identity);
            load_compat_asset_pack(identity);
            const int64_t sidecars_done=paint_clock_us();
            log_line("LOAD phase=rms_recovery");
            if(!chapter_save::recover(g_chapter_rms_root,identity,err)) status="存档恢复失败："+err;
            else {
                const int64_t rms_done=paint_clock_us();
                log_line("LOAD phase=restore");
                InstantStateReadiness reason;
                if (restore_instant_state(entry.path,identity,&reason)) {
                    resume_restored_host(status);
                    log_line("CONTINUE host bezel=" + std::to_string(VMS_PLAT(g_menu_settings).bezel) +
                             " show_fps=" + std::to_string(VMS_PLAT(g_menu_settings).show_fps ? 1 : 0) +
                             " speed=" + host_speed::log_name(VMS_EXEC(g_speed_cap)));
                    const int64_t restored_at=paint_clock_us();
                    char timing[512];
                    std::snprintf(timing,sizeof(timing),"CONTINUE_TIMING schema=1 total_us=%lld preferences_us=%lld archive_us=%lld identity_us=%lld sidecars_us=%lld rms_recovery_us=%lld restore_us=%lld scope=host_ready_not_scanout",
                        (long long)(restored_at-continue_started),(long long)(preferences_done-continue_started),
                        (long long)(archive_done-preferences_done),(long long)(identity_done-archive_done),
                        (long long)(sidecars_done-identity_done),(long long)(rms_done-sidecars_done),(long long)(restored_at-rms_done));
                    log_line(timing);
                    log_line("LOAD phase=history");
                    history_prepare(entry.path,identity);
                    log_line("LOAD phase=ready");
                    return true;
                } else status = reason==InstantStateReadiness::Missing ? "没有即时存档" :
                    reason==InstantStateReadiness::WrongGame ? "即时存档不属于当前游戏" : "即时存档无法读取（版本不兼容或文件损坏）";
            }
        }
    }
    log_line("LOAD phase=failed status="+status);
    return false;
}
int main(int argc, char** argv) {
    MENU_DIAG_MAIN();
    (void)argc; (void)argv;
    VMS_PLAT(g_boot_ms) = now_ms();
    appletLockExit();
    appletSetFocusHandlingMode(AppletFocusHandlingMode_NoSuspend);
    romfsInit();
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    static PadState pad; padInitializeAny(&pad);
    hidInitializeTouchScreen();static bool launcher_touch_held=false;
    bool log_rotated = false;
    const std::string log_path = n1paths::prepare_log("sdmc:/switch/j2me", &log_rotated);
    mkdir("sdmc:/switch/j2me/games", 0777);
    log_open(log_path.c_str(), true);
    log_line(std::string("==== BOOT ") + kVer + " ====");
    log_line(n1paths::legacy_log_note("sdmc:/switch/j2me-vm.log") + (log_rotated ? " prev_rotated=1" : " prev_rotated=0"));
    // 0.2.107: Switch has no test mode; sdmc:/switch/j2me/test-profile.json is never opened.
    log_line("TESTMODE switch=absent test_profile_read=0");
    configure_runtime_diagnostics();
    const int64_t game_font_started=paint_clock_us();
    prepare_game_fonts();
    log_line("FONT game_bitmap_warmup=done wall_us="+std::to_string(paint_clock_us()-game_font_started)+" policy=before_menu first_paint_io=none fallback=unchanged");
    init_host_fonts();
    g_history_time_ready=R_SUCCEEDED(timeInitialize());
    mkdir("sdmc:/switch/j2me/playtime",0777);
    if(!history_store().load())log_line("PLAYTIME mapping_unavailable=1 existing_file_preserved=1");
    log_line("PROG keys=up2 down8 left4 right6 L1 R3 ZL7 ZR9 minus* plus# A5 RStick0 X=left-soft B=right-soft Ymenu");
    Result audio_rc=VMS_PLAT(g_audio_sink).init();
    log_line(R_SUCCEEDED(audio_rc) ? "AUDIO 48000Hz stereo PCM16 MIDI/WAV; approximate GM synth" : "AUDIO unavailable result="+std::to_string(audio_rc));
    log_line("PROG L3=game settings; Java exception traces enabled");
#ifdef J2ME_ENABLE_DEKO3D
    log_line("GPUFILTER available=Bilinear,Scale2x,LCD,CRT,ScanlinesDX path=offline_fragment_raw cache=epoch_frame_dimensions_filter backend_policy=filter");
    log_line("GPUSCHED policy=shared_cpu submit=new_frame_or_heartbeat acquire=before_java wake_budget=bounded swap_interval=1");
#else
    log_line("RENDER policy=filter effective=cpu reason=cpu_only_build");
#ifdef __SWITCH__
    // Clock policy belongs to the host/user. Both render builds are query-only.

#endif
    log_line("SCHED mode=budgeted-near-wake wait_cap_ms=6 history_frames=8 guard_ms=1 Java_sleep=unchanged");
    log_line("PACE audio=one-block-if-queued<2 sleep_align_ms=8..20 longer_sleep=wallclock host_slice_ms=14 extra_slice=clean-runnable present=skip-unchanged heartbeat_ms=50 quick=pc-site gfx=image-intrinsic speed=owned-deadline poll=verified-gate");
    log_line("GFXPROFILE sample_every=64 native_times=inclusive raster=subset_of_image_native");
#endif
    report_cpu_clock(true);
    u32 fw = 0, fh = 0; nwindowGetDimensions(nwindowGetDefault(), &fw, &fh);
    log_line("SCREEN " + std::to_string(fw) + "x" + std::to_string(fh));
    VMS_RS(g_screen_w) = 240; VMS_RS(g_screen_h) = 320;
    VMS_RS(g_fb).assign((size_t)VMS_RS(g_screen_w) * VMS_RS(g_screen_h) * 3, 0);
    g_title_worker_available=g_title_service.start("sdmc:/switch/j2me/game-titles.cache",true);
    bool title_cache_seen=!g_title_worker_available;
    g_save_probe_available=g_save_probe.start(k_save_dir,read_old_slot_identity,probe_save_jar,
                                              "sdmc:/switch/j2me/legacy-save-index.cache");
    if(g_io_broker.start()){
        host_io::active_broker()=&g_io_broker;
        host_io_hook::submit_p1()=[](int domain,std::function<bool()> commit,const char* err,unsigned debounce_ms)->bool{
            if(!g_io_broker.running())return false;
            return g_io_broker.submit_p1(static_cast<host_io::Domain>(domain),std::move(commit),
                err?std::string(err):std::string("保存失败，请检查 SD 卡"),debounce_ms)!=0;
        };
        host_io_hook::flush_p1_fn()=[](){g_io_broker.flush_p1();};
        host_io_hook::flush_domain_fn()=[](int domain){g_io_broker.flush_domain(static_cast<host_io::Domain>(domain));};
        host_io_hook::cancel_reload_p0()=[](){(void)cancel_l3_preflight();};
        host_io_hook::start_reload_p0()=start_l3_preflight;
    }
    log_line("IO_BROKER started="+std::to_string(g_io_broker.running()));
    // Resource failure keeps old exact behavior, rather than treating unseen data as absent.
    log_line("SAVE_INDEX worker="+std::to_string(g_save_probe_available));
    log_line("GAMETITLES worker="+std::to_string(g_title_worker_available)+" cache=game-titles.cache icons=library_resident cap="+std::to_string(game_titles::Service::icon_capacity()));
    g_menu_order=menu_sort::load(g_menu_order_path);
    log_line("MENU_IO metadata=worker visible_first=1 discovery=batched");
    mkdir("sdmc:/switch/j2me",0777);
    mkdir("sdmc:/switch/j2me/display",0777);
    host_display::set_view_directory("sdmc:/switch/j2me/display");
    const auto catalog_started=monotonic_ms();
    g_speed_keys.dir = "sdmc:/switch/j2me";
    // Progressive Boot Phase A: list games & render Menu Frame 1 immediately.
    // Phase B hydrates keymap.cfg, speed.cfg, and speed-keys cache on Core 2.
    const bool async_boot_started=g_progressive_boot.start_async(
        g_io_broker,g_keymap_path,g_speed_overrides_path,"sdmc:/switch/j2me");
    if(!async_boot_started)speed_keys::load_cache(g_speed_keys);
    static std::vector<Entry> items = scan_games();
    log_line("MENU_CATALOG startup_ms="+std::to_string(monotonic_ms()-catalog_started));
    prewarm_first_menu_page(items);
    VMS_PLAT_LOCAL3(sel, main_sel, in_game, main_in_game, last_ks, main_last_ks, static int sel = 0, in_game = 0, last_ks = -1;)
    VMS_PLAT_LOCAL(import_prompt, main_import_prompt, static bool import_prompt = false;)
    static bool focus_paused=false,renderer_focused=true;
    refresh_menu_defaults();
    VMS_PLAT(g_menu_settings)=g_menu_defaults;
    select_presenter();
    static std::string status;
#ifdef J2ME_ENABLE_DEKO3D
    if(j2me_present::gpu_filter::supported(VMS_PLAT(g_menu_settings).filter)&&!VMS_PLAT(g_gpu_active))
        status=VMS_DIAG(g_p1_profile).active?"P1 诊断配置固定 CPU；停用 p1-profile.cfg 后可测试 GPU":"GPU 初始化失败，已回退 CPU";
#else
    status="CPU 显示后端（此构建不含 GPU）";
#endif
    int sd_jars = 0; for (auto& it : items) if (it.path.find("sdmc:") == 0) sd_jars++;
    log_line("MENU items=" + std::to_string(items.size()) + " sd_jars=" + std::to_string(sd_jars));
    VMS_CL(g_classpath).push_back("romfs:/classes");
    const auto apply_boot_hydration=[&](host_ui::BootHydrationResult&& boot){
        g_keymaps=std::move(boot.keymaps);
        VMS_PLAT(g_game_speeds)=std::move(boot.game_speeds);
        for(const auto& kv:boot.speed_keys_state.cache)
            if(!g_speed_keys.cache.count(kv.first))g_speed_keys.cache.emplace(kv.first,kv.second);
        for(const auto& kv:boot.speed_keys_state.memo)
            if(!g_speed_keys.memo.count(kv.first))g_speed_keys.memo.emplace(kv.first,kv.second);
        g_speed_keys.hits+=boot.speed_keys_state.hits;
        g_speed_keys.hashed+=boot.speed_keys_state.hashed;
        log_line("KEYMAP config_loaded="+std::to_string(boot.keymaps_loaded)+" per_game="+std::to_string(g_keymaps.games.size())+" L3_reserved=1 Y_reserved=0 inputs=23");
        const auto& mr=boot.migrate_report;
        log_line("SPEEDKEY key=sha256 migrated=" + std::to_string(mr.migrated) + " kept_unresolved=" + std::to_string(mr.kept) +
                 " rewritten=" + std::to_string(mr.rewritten) + " bak_written=" + std::to_string(mr.bak_written) + " save_ok=" + std::to_string(mr.save_ok) +
                 " hashed=" + std::to_string(g_speed_keys.hashed) + " cache_hits=" + std::to_string(g_speed_keys.hits) + " cache_entries=" + std::to_string(g_speed_keys.cache.size()));
        log_line("MENU native=1280x720 display=global_defaults_and_per_game_view speed_default="
                 +std::to_string(g_menu_defaults.default_speed)+" speeds_loaded="+std::to_string(boot.speeds_loaded)
                 +" speeds="+std::to_string(VMS_PLAT(g_game_speeds).size())+" boot_hydrate_us="+std::to_string(boot.elapsed_us));
        g_menu_name_ui.catalog.invalidate_saved();
    };
    if(!async_boot_started){
        host_ui::BootHydrationResult sync_boot;
        sync_boot.keymaps_loaded=host_keymap::load(g_keymap_path,sync_boot.keymaps);
        sync_boot.speeds_loaded=host_speed::load(g_speed_overrides_path,sync_boot.game_speeds);
        sync_boot.speed_keys_state.dir="sdmc:/switch/j2me";
        sync_boot.migrate_report=speed_keys::migrate(g_speed_keys,sync_boot.game_speeds);
        speed_keys::save_cache(g_speed_keys);
        apply_boot_hydration(std::move(sync_boot));
    }
    menu_stall::menu(true);draw_menu(items, sel, status);present();
    if(g_save_probe_available&&!g_save_index_queued)refresh_saved_mark("");
    // Let the log writer flush independently. Waiting here used to show a
    // menu frame with no controller response for up to half a second. Input
    // below still holds browse writes and shutdown still drains the queue.
    j2melog::request_flush();
    menu_io::reset();
    static AppletHookCookie p8_exit_cookie; // P8.2: HOME->close / exit request writes the last P7COUNT summary
    appletHook(&p8_exit_cookie, [](AppletHookType t, void*) { if (t == AppletHookType_OnExitRequest) {g_io_broker.flush_p1();history_finish();p8_exit_summary();} }, nullptr);
    static bool pending_fatal_retirement=false;
    while (true) {
        // No VM recovery scope during polling or system shutdown.
        menu_stall::main(menu_stall::Stage::Applet);
        if(!appletMainLoop())break;
        menu_stall::main(menu_stall::Stage::Loop);
        diag_host(in_game!=0,VMS_PLAT(g_host_paused)||VMS_PLAT(g_exit_sheet)||g_keymap_editor.open);
        try {
        VmFatalScope owner_turn;
        if(pending_fatal_retirement){
            if(!host_render_lifecycle::barrier()){svcSleepThread(16000000);continue;}
            pending_fatal_retirement=false;
            const std::string retired_path=g_history_session_path;
            const bool restoring=g_instant_reload.hold_surface()||!g_instant_reload_reading.path.empty();
            const auto cause=game_failure_notice::fatal_cause(VMS_EXEC(g_error),restoring,in_game!=0);
            history_finish();
            g_instant_reload_reading=instant_reload::Value{};g_instant_reload_state.reset();
            // An uncaught Java failure can bypass ordinary lifecycle_destroy.
            // Retire the accepted immutable game frames before drawing its menu.
            reset_game_text_input();
            g_device_diag.owner.phase=runtime_diag::Phase::Error;g_device_diag.live.publish(g_device_diag.owner);
            g_ui_runtime.reset_for_retirement(host_ui::ResetReason::FatalRecovery,
                g_keymap_editor,g_data_editor,g_data_session,g_keymap_tracker,
                g_chapter_import,g_display_menu,g_menu_delete,g_startup_confirmation,
                g_menu_repeat,g_instant_reload,VMS_PLAT(g_exit_sheet),VMS_PLAT(g_sheet_paused_here),
                VMS_PLAT(g_sheet_swallow),g_switch_exit_requested,import_prompt);
            g_prepared_compat.reset();
            g_chapter_discovery.cancel();
            g_save_x_pending.clear();g_save_x_result={};
            host_ui::surface_input.resume();
            g_menu_repeat.block();focus_paused=false;launcher_touch_held=true;last_ks=-1;
            stop_thread(2,"fatal_retire",true);in_game=0;apply_menu_pack_ram();
            status=game_failure_notice::message(cause);
            g_menu_note_error=true;g_menu_note_neutral=false;
            return_items_to_menu(items,sel,retired_path);
            // A fatal error alone does not prove that compatibility mode helps.
            // Preserve its exact diagnostic in the log, not as a compatibility prompt.
            g_ordinary_retry.clear();
            draw_menu(items,sel,status);log_line("EX back-to-menu " + VMS_EXEC(g_error));present();continue;
        }
        menu_stall::main(menu_stall::Stage::Focus);
        const bool focused=appletGetFocusState()==AppletFocusState_InFocus;
        if(focused&&!renderer_focused){
            refresh_saved_mark("");
            if(!in_game){history_store().invalidate_record_stamps();g_history_page_paths.clear();g_menu_sort_index.mark_history_resync();}
            VMS_PLAT(g_cpu_cleared)=0;
        }
        menu_stall::menu(!in_game&&focused&&!g_instant_reload.hold_surface());
        if(!focused)history_suspend();
        if(renderer_focused&&!focused){
            // Do not resume an unconfirmed VM replacement across a HOME trip.
            if(cancel_l3_preflight()&&g_keymap_editor.open){
                g_keymap_editor.save_note="已取消读取即时存档";
                g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;
                VMS_PLAT(g_cpu_cleared)=0;
            }
            host_render_lifecycle::barrier();
        }
        renderer_focused=focused;
        // The launch button was the last launcher sample. Release the browse
        // gate in game too, including scans requested by L3 and after HOME.
        if(focused&&in_game&&g_save_probe_available&&g_save_index_queued&&!g_save_index_ready)
            g_save_probe.set_input_active(false);
        if(focused&&poll_save_index()){
            if(!in_game&&!g_instant_reload.hold_surface()&&!import_prompt)draw_menu(items,sel,status);
            else if(in_game&&g_keymap_editor.open&&g_legacy_save_wait){
                g_legacy_save_wait=false;
                g_keymap_editor.save_note="旧存档检查完成，请按 A 保存";
                VMS_PLAT(g_cpu_cleared)=0;
            }
        }
        menu_stall::main(menu_stall::Stage::TitleEnable);g_title_service.enable(!in_game&&focused&&!g_instant_reload.hold_surface());
        if(in_game && !focused && !focus_paused)focus_paused=freeze_game_keys(~u64(0));
        if(in_game && focused && focus_paused) {focus_paused=false;if(!g_keymap_editor.open && !VMS_PLAT(g_exit_sheet))host_freeze236(false);}
        host_lifecycle_poll242();
        history_update();
        int64_t return_barrier_us=0;
        if(!in_game && g_progressive_boot.poll_apply(apply_boot_hydration)) {
            draw_menu(items,sel,status);
        }
        if(in_game && switch_game_retired(&return_barrier_us)) {
            const bool start_failed=VMS_DIAG(g_p1).start_outcome==2;
            const bool exit_requested=g_switch_exit_requested||g_instant_reload.hold_surface();
            const bool dated_exit=!exit_requested&&VMS_EXEC(g_self_exit)&&g_ordinary_retry.early_dated_exit(monotonic_ms());
            using game_failure_notice::Cause;
            const auto failure=g_game_stall_kind==GameStallKind::Start?Cause::StartStalled:
                g_game_stall_kind==GameStallKind::Constructor?Cause::ConstructorStalled:
                g_game_stall_kind==GameStallKind::Callback?(exit_requested?Cause::ExitStalled:Cause::PlayStalled):
                g_game_stall_kind==GameStallKind::Destroy?Cause::ExitStalled:
                start_failed?Cause::Startup:dated_exit?Cause::LegacyClockExit:Cause::None;
            if(!exit_requested&&
                game_failure_notice::can_suggest_compat(failure,g_ordinary_retry.advice,g_ordinary_retry.interacted,
                    !g_ordinary_retry.path.empty()&&!g_ordinary_retry.identity.empty()))
                g_ordinary_retry.offer(g_startup_confirmation,game_failure_notice::message(failure));
            else g_ordinary_retry.clear();
            const std::string retired_path=g_history_session_path;
            const int64_t history_started=paint_clock_us();
            history_finish();
            const int64_t history_finish_us=paint_clock_us()-history_started;
            log_line(std::string("SWITCH_STARTUP ")+(g_instant_reload.pending()?"reload_retired":"return_menu")+" destroyed=1 startup_exit_completed="+std::to_string(startup_runtime().state.exit_completed));
            const bool reload_pending=g_instant_reload.pending();
            if(auto cancel_p0=host_io_hook::cancel_reload_p0())cancel_p0();
            host_io_hook::l3_session().clear();g_io_broker.flush_p1();
            g_switch_exit_requested=false;
            reset_game_text_input();
            in_game=0;apply_menu_pack_ram();focus_paused=false;g_keymap_editor.open=false;g_data_editor.open=false;g_data_session.reset();g_keymap_tracker.clear();VMS_PLAT(g_exit_sheet)=false;VMS_PLAT(g_sheet_paused_here)=false;VMS_PLAT(g_sheet_swallow)=0;
            if(reload_pending)++g_ui_runtime.counters.reload_resets; else ++g_ui_runtime.counters.normal_exits;
            // The render fence proves ownership, not successful VM shutdown.
            // Do not promote a checked read to Ready after an exit callback fault.
            if(failure!=Cause::None){
                if(reload_pending)log_line("L3MENU load_instant canceled_before_restore=1 reason=retirement_fault");
                g_instant_reload.cancel();g_instant_reload_reading=instant_reload::Value{};g_instant_reload_state.reset();
                g_save_x_pending.clear();g_save_x_result={}; // No stale digest-triggered X on return.
            }else g_instant_reload.retired(true,true);
            if(!g_instant_reload.hold_surface()) {
                return_items_to_menu(items,sel,retired_path);
                if(failure!=Cause::None){
                    host_ui::surface_input.resume();g_menu_repeat.block();launcher_touch_held=true;
                    VMS_EXEC(g_self_exit)=false;
                    status=reload_pending&&failure==Cause::ExitStalled?"游戏退出未响应，已取消读档":game_failure_notice::message(failure);
                    g_menu_note_error=failure!=Cause::LegacyClockExit;g_menu_note_neutral=!g_menu_note_error;
                }else if(VMS_EXEC(g_self_exit)) {   // 0.2.112 F2: neutral one-line hint, measured with the menu font at the status-bar size
                    VMS_EXEC(g_self_exit)=false;
                    status=self_exit_hint::status(VMS_EXEC(g_last_console_line),[](const std::string& s){
                        const auto measured=VMS_PLAT(g_host_font).measure(s,host_menu::status_px);
                        return measured.ok?measured.x+measured.w:host_menu::text_advance(s,host_menu::status_px);},host_menu::status_width);
                    g_menu_note_error=false;g_menu_note_neutral=true;log_line("SELFEXIT menu_hint="+status);
                }
                if(failure==Cause::None&&!g_canvas_notice.empty()){status=g_canvas_notice;g_menu_note_error=false;g_menu_note_neutral=true;}
                sel=std::max(0,std::min(sel,std::max(0,int(items.size())-1)));
                const int64_t draw_started=paint_clock_us();
                draw_menu(items,sel,status);
                log_line("MENU_RETURN_READY barrier_us="+std::to_string(return_barrier_us)+
                    " history_finish_us="+std::to_string(history_finish_us)+
                    " draw_prepare_us="+std::to_string(paint_clock_us()-draw_started)+
                    " scope=retirement_turn_before_present");
            }
        }
        if(!focused) {host_ui::surface_input.resume();menu_stall::menu(false);g_menu_repeat.block();if(g_chapter_import.open){g_chapter_blocked=~u64(0);}g_keymap_editor.choice_repeat.block();{ P7_SCOPE(Idle); svcSleepThread(10000000); }continue;}
        history_update();
        if(in_game)apply_pending_game_text();
        menu_stall::main(menu_stall::Stage::Input);padUpdate(&pad);
        const int64_t pad_sample_us=paint_clock_us();
        u64 down = padGetButtonsDown(&pad);
        u64 up = padGetButtonsUp(&pad);
        u64 held = padGetButtons(&pad);
        HidTouchScreenState launcher_touch{};hidGetTouchScreenStates(&launcher_touch,1);
        // Preserve the one safe cancellation edge even on focus return.
        const bool cancel_reload=g_instant_reload.pending()&&(down&HidNpadButton_B)&&!(g_instant_reload_swallow&HidNpadButton_B);
        const auto modal=host_ui::active_modal(in_game!=0,g_startup_confirmation.open,g_display_menu.open,
            g_menu_delete.open,g_chapter_import.open,import_prompt,g_keymap_editor.open,VMS_PLAT(g_exit_sheet));
        if(host_ui::surface_input.sample(in_game!=0,modal,down,held,launcher_touch.count>0)||launcher_touch.count>1)
            launcher_touch_held=launcher_touch.count>0;
        if(cancel_reload)down|=HidNpadButton_B;
        const bool launcher_touch_down=launcher_touch.count>0&&!launcher_touch_held;
        if(!in_game&&(down||launcher_touch_down))g_menu_interacted=true;
        if(!in_game&&!g_instant_reload.hold_surface()){
            const bool input=down!=0||up!=0||held!=0||launcher_touch.count>0||launcher_touch_held;
            if(input)g_menu_last_input_ms=monotonic_ms();
            if(down!=0||launcher_touch_down)g_menu_input_edge=true;
            g_title_service.note_menu_input(input);
            g_title_service.note_menu_scroll(g_menu_repeat.browsing);
            g_io_broker.set_input_active(input);
            // A held X can be waiting for exactly the scan that browsing
            // normally defers. Only release this worker, not background I/O.
            const bool waiting_for_index=!g_save_x_pending.empty()&&!g_save_index_ready&&
                !((down|held)&~HidNpadButton_X)&&!launcher_touch.count;
            g_save_probe.set_input_active(input&&!waiting_for_index);
        }
#if J2ME_MENU_DIAGNOSTICS
        if(!in_game&&!g_instant_reload.hold_surface())MENU_DIAG_INPUT(down!=0||launcher_touch_down);
#endif
        launcher_touch_held=launcher_touch.count>0;
        g_keymap_blocked &= held;
        // Retirement and its barrier have completed before this input boundary.
        // B still wins over a ready read, including in the retirement turn.
        g_instant_reload_swallow &= held;
        down &= ~g_instant_reload_swallow;
        held &= ~g_instant_reload_swallow;
        if(g_instant_reload.pending() && (down&HidNpadButton_B)){
            g_instant_reload.cancel_read();g_instant_reload_swallow=held|down;
            g_instant_reload_state.reset();
            g_keymap_blocked|=held;g_menu_repeat.reset();
            log_line("L3MENU load_instant canceled_before_restore=1");
            if(!in_game){return_items_to_menu(items,sel,"");sel=std::max(0,std::min(sel,std::max(0,int(items.size())-1)));draw_menu(items,sel,status);}
            present();continue; // Cancel wins over every simultaneous button.
        }
        if(!in_game && g_instant_reload.ready() && focused && host_render_lifecycle::barrier()){
            g_instant_reload_reading=g_instant_reload.take(true,true); // Consume before a possible VM failure.
            const auto& request=g_instant_reload_reading;
            if(g_instant_reload_state && request.path==VMS_PLAT(g_launched_path) &&
               restore_prepared_instant_state(request.path,request.identity,*g_instant_reload_state)){
                resume_restored_host(status);
                history_prepare(request.path,request.identity);
                in_game=1;last_ks=-1;g_keymap_tracker.clear();g_keymap_blocked=~u64(0);
            } else {
                status="即时存档无法读取（版本不兼容或文件损坏）";
            }
            g_instant_reload_reading=instant_reload::Value{};g_instant_reload_state.reset();
            if(!in_game){return_items_to_menu(items,sel,"");sel=std::max(0,std::min(sel,std::max(0,int(items.size())-1)));g_menu_note_error=true;g_menu_note_neutral=false;draw_menu(items,sel,status);}
            present();continue;
        }
        if(g_instant_reload.hold_surface()) {
            if(!in_game)continue;
            // Keep the exit scheduler alive, but do not dispatch game or menu
            // controls while cleanup owns the VM. B was handled above.
            down=held=0;g_keymap_blocked=~u64(0);
        }
        if(!in_game||g_keymap_editor.open||VMS_PLAT(g_exit_sheet))VMS_PLAT(g_key_states)=0;
        if (!in_game) last_ks = -1;
        if (down) {
            bool stick = down & (HidNpadButton_StickL | HidNpadButton_StickR | HidNpadButton_StickLLeft | HidNpadButton_StickLRight |
                                 HidNpadButton_StickLUp | HidNpadButton_StickLDown);
            bool dpad = down & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right);
            log_line(std::string("KEY ") + (in_game ? "game" : "menu") + " down=" + button_names(down) +
                     (stick && !dpad ? " stick-only" : "") + " sel=" + std::to_string(sel));
        }
        if(!in_game && g_startup_confirmation.open) {
            // Bound path/label cannot drift with the live library selection.
            const bool mode_page=g_startup_confirmation.choosing_mode;
            const bool directions=held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown);
            if(down&HidNpadButton_B){
                g_menu_repeat.reset();
                if(directions)g_menu_repeat.block();
                if(!mode_page && !g_startup_confirmation.reason.empty())
                    g_startup_confirmation.choosing_mode=true;
                else {
                    if (g_prepared_compat) g_display_menu.reopen(host_display_menu::Action::StartupCompat);
                    g_startup_confirmation.cancel();
                    g_prepared_compat.reset();
                    log_line("SWITCH_STARTUP selection_cancelled");
                }
                draw_menu(items,sel,status);
            } else if(mode_page && (down&HidNpadButton_A)){
                g_startup_confirmation.choosing_mode=false;
                draw_menu(items,sel,status);
            } else if(!mode_page && (down&HidNpadButton_A)){
                g_menu_repeat.reset();
                if(directions)g_menu_repeat.block();
                static std::string confirmed_identity;
                confirmed_identity=g_startup_confirmation.identity;
                static std::string selected_midlet;
                const auto* application=g_startup_confirmation.selected_application();
                selected_midlet=application?application->class_name:std::string{};
                static Entry selected; // Keep the selection through the whole launch transition.
                if(g_startup_confirmation.consume(selected.path,selected.label)){
                    log_line("SWITCH_STARTUP selection_consumed mode=explicit_compat path="+selected.path);
                    if(startup_state_blocked()){status=switch_startup_block_reason();draw_menu(items,sel,status);}
                    else {
                        const LaunchOptions compat{startup_compat::StartupPolicy::ExplicitCompat};
                        in_game=g_prepared_compat
                            ?launch_entry<true>(selected,false,compat,&confirmed_identity,selected_midlet.empty()?nullptr:&selected_midlet)
                            :launch_entry(selected,false,compat,confirmed_identity.empty()?nullptr:&confirmed_identity);
                        status=g_canvas_notice;
                        if(in_game)VMS_EXEC(g_slices)=0;
                        else {g_menu_note_error=true;g_menu_note_neutral=false;draw_menu(items,sel,status);}
                    }
                }
                g_prepared_compat.reset();
            } else if(!mode_page && g_startup_confirmation.selected_application()){
                const bool up=(held|down)&HidNpadButton_AnyUp,downward=(held|down)&HidNpadButton_AnyDown;
                const int moved=g_menu_repeat.update(up!=downward?(downward?1:-1):0,monotonic_ms(),up||downward);
                if(moved){
                    g_startup_confirmation.move_application(moved);
                    VMS_PLAT(g_cpu_cleared) = 0;
                }
            }
            present();
            if(g_startup_confirmation.open&&!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}
            continue;
        }
        if(!in_game && g_display_menu.open) {
            update_display_menu(down,held,items,sel,status);
            present();if(g_display_menu.open&&!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}continue;
        }
        if(!in_game && g_menu_delete.open) {
            update_menu_delete(down,items,sel,status,held);
            present();if(g_menu_delete.open&&!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}continue;
        }
        if (!in_game && g_chapter_import.open) {
            update_chapter_import(down,held,items,sel,status);
            refresh_chapter_icons();
            present();if(g_chapter_import.open&&!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}continue;
        }
        if (!in_game && import_prompt) {
            g_menu_repeat.reset();
            if (down & (HidNpadButton_B | HidNpadButton_Y)) {
                import_prompt = false; draw_menu(items, sel, status);
            } else if ((down & HidNpadButton_X) && !items.empty()) {
                import_prompt = false;
                log_line("LAUNCH explicit legacy import " + items[sel].label);
                in_game=launch_entry(items[sel],true);status=g_canvas_notice;
                if(in_game)VMS_EXEC(g_slices)=0;else draw_menu(items,sel,status);
            }
            present();
            if(import_prompt&&!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}
            continue;
        }
        if(in_game && g_keymap_editor.open) {
            poll_async_instant_save_report();
            // Keep unread failures in the broker while input owns this turn;
            // otherwise a simultaneous key action can erase the new notice
            // before any L3 frame displays it.
            if(!down&&!held&&!launcher_touch.count)for(const auto& err:g_io_broker.poll_p1_errors()){
                if(err.domain==host_io::Domain::DisplayView||err.domain==host_io::Domain::DisplayRotation||
                   err.domain==host_io::Domain::SpeedConfig||err.domain==host_io::Domain::GlobalDefaults){
                    host_io_hook::l3_session().clear();
                    g_keymap_editor.game_settings_error=true;
                    g_keymap_editor.game_settings_note=err.message;
                    VMS_PLAT(g_cpu_cleared)=0;
                }
                // InstantSave errors come from the matching completion report.
                log_line("IO_BROKER p1_error domain="+std::to_string(int(err.domain))+" msg="+err.message);
            }
            if(g_keymap_editor.page==host_keymap::Page::SaveExit&&
               g_keymap_editor.pending==host_keymap::Pending::None&&
               !(down&(HidNpadButton_B|HidNpadButton_StickL))&&g_l3_write_error){
                g_keymap_editor.save_note=take_l3_write_error();
                g_keymap_editor.save_note_error=true;
                g_keymap_editor.save_note_neutral=false;
                VMS_PLAT(g_cpu_cleared)=0;
                present();continue;
            }
            // Check cancellable P0 reload preflight completion or B/L3 cancellation.
            if(down&(HidNpadButton_B|HidNpadButton_StickL)){
                const bool cancelled_preflight=cancel_l3_preflight();
                if(cancelled_preflight){
                    g_keymap_editor.save_note="已取消读取即时存档";
                    g_keymap_editor.save_note_error=false;g_keymap_editor.save_note_neutral=true;
                    VMS_PLAT(g_cpu_cleared)=0;
                    if(down&HidNpadButton_B){present();continue;}
                }
            }
            {
                InstantStateReadiness rd=InstantStateReadiness::Missing;
                std::unique_ptr<PreparedInstantState> ready_state;
                const auto preflight=poll_l3_preflight(rd,ready_state);
                if(preflight==L3Poll::Waiting){
                    // While reading, allow only the cancellation paths above.
                    present();
                    if(!down){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}
                    continue;
                }
                if(preflight==L3Poll::Done){
                    if(rd==InstantStateReadiness::Ready&&ready_state){
                        g_instant_reload_state=std::move(ready_state);
                        g_instant_reload.begin(VMS_PLAT(g_launched_path),g_keymap_name,g_keymap_id);
                        close_keymap(held,focus_paused);g_data_session.reset();
                        host_io_hook::l3_session().clear();g_io_broker.flush_p1();
                        log_line("L3MENU load_instant_p0 confirmed=1 exit_before_restore=1");
                        switch_request_game_exit();
                        continue;
                    }
                    g_keymap_editor.save_note=rd==InstantStateReadiness::Missing?"没有即时存档":
                        rd==InstantStateReadiness::WrongMidlet?"即时存档属于本套件的其他应用":
                        rd==InstantStateReadiness::WrongGame?"即时存档不属于当前游戏":"即时存档无法读取（版本不兼容或文件损坏）";
                    g_keymap_editor.save_note_error=rd!=InstantStateReadiness::Missing;
                    g_keymap_editor.save_note_neutral=rd==InstantStateReadiness::Missing;
                    VMS_PLAT(g_cpu_cleared)=0;
                }
            }
            if(!resume_host_from_l3(down,held,focus_paused||!focused)&&
               update_keymap_editor(down,held,focus_paused)) {
                host_io_hook::l3_session().clear();
                g_io_broker.flush_p1();
                switch_request_game_exit(); // pending keeps in_game, input, and scheduler alive.
            } else if(g_keymap_editor.open) {
                if(g_data_editor.open&&g_data_session.busy()){
                    g_data_session.step_budget_us(7000);
                    g_data_editor.clamp(g_data_session.count());
                    if(!g_data_session.busy())VMS_PLAT(g_cpu_cleared)=0;
                }
                present();
                if(!down&&!g_data_session.busy()){P7_SCOPE(Idle);svcSleepThread(menu_ui_pace::idle_poll_ns);}
                continue;
            } else {
                // Just closed L3 back to gameplay: flush tiny settings commits immediately,
                // while letting heavy InstantSave / SpeedHashCache writes finish on Core 2.
                host_io_hook::l3_session().clear();
                g_io_broker.flush_domain(host_io::Domain::DisplayView);
                g_io_broker.flush_domain(host_io::Domain::DisplayRotation);
                g_io_broker.flush_domain(host_io::Domain::SpeedConfig);
                present();continue;
            }
        }
        if(in_game && !g_switch_exit_requested && !VMS_PLAT(g_exit_sheet) && (down&HidNpadButton_StickL)) {
            open_keymap(held);if(g_keymap_editor.open){present();continue;}
        }
        if (!in_game) {
            poll_async_instant_save_report();
            if(!down&&!held&&!launcher_touch.count)for(const auto& err:g_io_broker.poll_p1_errors()){
                if(err.domain==host_io::Domain::MenuOrder||err.domain==host_io::Domain::GlobalDefaults||
                   err.domain==host_io::Domain::DisplayView||err.domain==host_io::Domain::DisplayRotation||
                   err.domain==host_io::Domain::SpeedConfig){
                    status=err.message;g_menu_note_error=true;g_menu_note_neutral=false;
                    draw_menu(items,sel,status);
                }
                log_line("IO_BROKER menu_p1_error domain="+std::to_string(int(err.domain))+" msg="+err.message);
            }
            if(const auto* write_error=take_l3_write_error()){
                status=write_error;g_menu_note_error=true;g_menu_note_neutral=false;
                draw_menu(items,sel,status);present();continue;
            }
            if(!g_save_x_pending.empty()){
                const bool same=sel>=0&&size_t(sel)<items.size()&&items[sel].path==g_save_x_pending;
                if(!same||((down|held)&~HidNpadButton_X)||launcher_touch.count){
                    g_save_x_pending.clear();g_save_x_result={};
                } else if(!down&&(g_save_index_failed||
                         ((g_save_index_ready||g_save_x_result.canonical)&&g_save_x_result.path==g_save_x_pending)))
                    down|=HidNpadButton_X;
            }
            // HOME refresh, a changed selection or an off-tab touch can
            // cancel a request without sending another navigation edge.
            if(g_save_x_pending.empty()&&status=="正在检查即时存档"){
                status.clear();draw_menu(items,sel,status);
            }
            // Touch and controller tabs share the exact rectangles drawn by host_menu.
            const int tx=launcher_touch.count?int(launcher_touch.touches[0].x):-1;
            const int ty=launcher_touch.count?int(launcher_touch.touches[0].y):-1;
            if(update_launcher_navigation(down,launcher_touch_down,tx,ty,items,sel,status,
                [](const std::string& s,int px){const auto m=VMS_PLAT(g_host_font).measure(s,px);
                    return m.ok&&m.advance>0?m.advance:host_menu::text_advance(s,px);})){
                g_menu_repeat.cancel_double_tap();
                if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_L|HidNpadButton_R|HidNpadButton_ZL|HidNpadButton_ZR))g_menu_repeat.block();
                present();continue;
            }
            // Main-menu library navigation never changes the full game catalog.
            const bool navigation_command=down&(HidNpadButton_A|HidNpadButton_B|HidNpadButton_Plus|HidNpadButton_X|HidNpadButton_AnyLeft|HidNpadButton_AnyRight);
            if(navigation_command){g_menu_repeat.reset();if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_L|HidNpadButton_R|HidNpadButton_ZL|HidNpadButton_ZR))g_menu_repeat.block();}
            const bool up_held=held&HidNpadButton_AnyUp,down_held=held&HidNpadButton_AnyDown;
            const bool page_back_held=held&(HidNpadButton_L|HidNpadButton_ZL),page_next_held=held&(HidNpadButton_R|HidNpadButton_ZR);
            const int64_t nav_now=monotonic_ms();
            const u64 lr_only_mask=HidNpadButton_L|HidNpadButton_R;
            const int lr_jump=VMS_PLAT(g_menu_focus)==host_menu::Focus::Games
                ?g_menu_repeat.detect_lr_double_tap((down&HidNpadButton_L)!=0,(down&HidNpadButton_R)!=0,(down&~lr_only_mask)!=0,
                    (held&HidNpadButton_L)!=0,(held&HidNpadButton_R)!=0,(held&~lr_only_mask)!=0,nav_now)
                :(g_menu_repeat.cancel_double_tap(),0);
            const int direction=up_held!=down_held?(down_held?1:-1):
                VMS_PLAT(g_menu_focus)==host_menu::Focus::Games&&!up_held&&!down_held&&page_back_held!=page_next_held?(page_next_held?host_menu::visible_rows:-host_menu::visible_rows):0;
            const int repeated=g_menu_repeat.update(direction,nav_now,up_held||down_held||page_back_held||page_next_held);
            down&=~(HidNpadButton_AnyUp|HidNpadButton_AnyDown);
            if(VMS_PLAT(g_menu_focus)==host_menu::Focus::Games) {
                down&=~(HidNpadButton_L|HidNpadButton_R|HidNpadButton_ZL|HidNpadButton_ZR);
                if(repeated==host_menu::visible_rows)down|=HidNpadButton_R;
                else if(repeated==-host_menu::visible_rows)down|=HidNpadButton_L;
                else if(repeated)down|=repeated>0?HidNpadButton_Down:HidNpadButton_Up;
            } else if(repeated)down|=repeated>0?HidNpadButton_Down:HidNpadButton_Up;
            bool changed = (down || lr_jump) && !status.empty();
            if (down || lr_jump) {status.clear();g_menu_note_error=false;g_menu_note_neutral=true;}
            if (lr_jump < 0 && !items.empty()) {
                changed = changed || sel != 0;
                sel = 0;
            }
            // Horizontal navigation only switches panes; only A changes a setting.
            // Consume horizontal presses before A, including simultaneous presses.
            if (down & HidNpadButton_B) {
                changed = changed || VMS_PLAT(g_menu_focus) != host_menu::Focus::Games;
                VMS_PLAT(g_menu_focus) = host_menu::Focus::Games;
            }
            else if (down & HidNpadButton_AnyLeft) {
                changed = changed || VMS_PLAT(g_menu_focus) != host_menu::Focus::Games;
                VMS_PLAT(g_menu_focus) = host_menu::Focus::Games;
            }
            else if ((down & HidNpadButton_Plus)) {
                g_progressive_boot.ensure_ready(apply_boot_hydration);
                g_menu_repeat.reset();
                g_display_menu.begin();
                if(held&(HidNpadButton_AnyUp|HidNpadButton_AnyDown))g_menu_repeat.block();
                draw_menu(items,sel,status);present();continue;
            }
            else if (down & HidNpadButton_X) {
                g_progressive_boot.ensure_ready(apply_boot_hydration);
                g_instant_reload.cancel();
                g_instant_reload_state.reset();
                g_startup_confirmation.cancel();
                if(startup_state_blocked())status=switch_startup_block_reason();
                else if(VMS_DIAG(g_p1_profile).active)status="P1 测试请正常启动游戏";
                else if(items.empty())status="先选择一款游戏";
                else if(g_save_probe_available){
                    const auto& path=items[sel].path;
                    if(!g_save_index_queued)refresh_saved_mark("");
                    (void)current_legacy_index();
                    // A warmed negative stays usable for this foreground session;
                    // directory refresh/focus return clears it, and changed JAR metadata
                    // forces a fresh background digest. Never use a badge bit as proof.
                    speed_keys::CacheEntry stamp;
                    if(!g_save_index_ready&&g_save_x_result.path==path&&g_save_x_result.canonical){
                        const auto sha=g_save_x_result.sha;
                        g_save_x_pending.clear();g_save_x_result={};
                        if(continue_entry(items[sel],status,sha)){in_game=1;changed=false;}
                    }else if(g_save_index_ready&&g_saved_marks.no_slots()){
                        g_save_x_pending.clear();g_save_x_result={};
                        status="没有即时存档";
                        log_line("LOAD phase=indexed_missing source=empty_state_catalog path="+path);
                    }else if(g_save_index_ready&&g_save_x_cached.path==path&&
                       g_saved_marks.can_rule_out(path,g_save_x_cached.sha)&&
                       speed_keys::file_stamp(path,stamp)&&stamp.size==g_save_x_cached.stamp.size&&
                       stamp.mtime==g_save_x_cached.stamp.mtime){
                        status="没有即时存档";
                        log_line("LOAD phase=indexed_missing source=verified_session path="+path);
                    }else if(g_save_index_failed){
                        status="旧存档检查失败，请重试";
                        refresh_saved_mark("");
                    }else if(g_save_index_ready&&g_saved_marks.verified(path)){
                        g_save_x_pending.clear();g_save_x_result={};
                        if(continue_entry(items[sel],status)){in_game=1;changed=false;}
                    }else if(g_save_index_ready&&g_save_x_result.path==path){
                        const auto sha=g_save_x_result.sha;
                        auto checked=std::move(g_save_x_result);
                        g_save_x_pending.clear();g_save_x_result={};
                        if(sha.empty())status="即时存档无法读取：无法校验游戏文件";
                        else if(g_saved_marks.can_rule_out(path,sha)){
                            status="没有即时存档";
                            g_saved_marks.bind(path,sha);g_save_x_cached=std::move(checked);
                            log_line("LOAD phase=indexed_missing source=background_digest path="+path);
                        }
                        else if(continue_entry(items[sel],status,sha)){in_game=1;changed=false;}
                    }else{
                        if(g_save_x_pending!=path){
                            g_save_x_pending=path;g_save_x_result={};
                            g_save_probe.check(path);
                        }
                        status="正在检查即时存档";
                    }
                }
                else if(continue_entry(items[sel],status)){in_game=1;changed=false;}
                if (!in_game) {changed = true;g_menu_note_error=status!="没有即时存档" && status!="正在检查即时存档" && status!="先选择一款游戏" && !VMS_DIAG(g_p1_profile).active;g_menu_note_neutral=!g_menu_note_error;}
                log_line("CONTINUE status=" + status + " in_game=" + std::to_string(in_game));
            } else if (down & HidNpadButton_AnyRight) {
                changed = changed || VMS_PLAT(g_menu_focus) == host_menu::Focus::Games;
                VMS_PLAT(g_menu_focus) = VMS_PLAT(g_menu_option_focus);
            } else if (VMS_PLAT(g_menu_focus) == host_menu::Focus::Games) {
                if ((down & HidNpadButton_AnyDown) && !items.empty()) { sel=menu_actions::move(sel,1,int(items.size())); changed = true; }
                else if ((down & HidNpadButton_AnyUp) && !items.empty()) { sel=menu_actions::move(sel,-1,int(items.size())); changed = true; }
                else if ((down & (HidNpadButton_R | HidNpadButton_ZR)) && !items.empty()) {
                    sel=menu_actions::page(sel,1,int(items.size()),host_menu::visible_rows); changed = true;
                } else if ((down & (HidNpadButton_L | HidNpadButton_ZL)) && !items.empty()) {
                    sel=menu_actions::page(sel,-1,int(items.size()),host_menu::visible_rows); changed = true;
                } else if (down & HidNpadButton_A) {
                    if(sel<0||size_t(sel)>=items.size()){
                        status="先选择一款游戏";g_menu_note_error=false;g_menu_note_neutral=true;changed=true;
                    }else{
                        g_progressive_boot.ensure_ready(apply_boot_hydration);
                        log_line("LAUNCH begin " + items[sel].label + " path=" + items[sel].path);
                        in_game=launch_entry(items[sel]);status=g_canvas_notice;
                        if(in_game){VMS_EXEC(g_slices)=0;log_line("LAUNCH dispatched " + items[sel].label);}
                        else {g_menu_note_error=true;g_menu_note_neutral=false;changed=true;}
                    }
                }
            } else if (down & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) {
                VMS_PLAT(g_menu_focus) = host_menu::option_step(VMS_PLAT(g_menu_focus),(down & HidNpadButton_AnyDown)?1:-1);
                VMS_PLAT(g_menu_option_focus) = VMS_PLAT(g_menu_focus);
                changed = true;
            } else if (down & HidNpadButton_A) {
                if(VMS_PLAT(g_menu_focus)==host_menu::Focus::Order){
                    const auto chosen=menu_sort::next(g_menu_order);
                    bool saved=false;
                    const bool deferred=g_io_broker.running();
                    if(deferred){
                        const std::string path=g_menu_order_path;
                        saved=g_io_broker.submit_p1(host_io::Domain::MenuOrder,
                            [path,chosen](){return menu_sort::save(path,chosen);},
                            "排序保存失败，请检查 SD 卡",250)!=0;
                    }else{
                        saved=menu_sort::save(g_menu_order_path,chosen);
                    }
                    if(saved){g_menu_order=chosen;if(chosen==menu_sort::Order::Name)collect_cached_menu_names();rebuild_launcher(items,sel);status=std::string("顺序 ")+menu_sort::name(chosen)+(deferred?"（待保存）":"");}
                    else status="排序保存失败，保留原顺序";
                    g_menu_note_error=!saved;g_menu_note_neutral=saved;
                } else {
                    const bool saved=change_global_default(VMS_PLAT(g_menu_focus));
                    status=saved?(host_io_hook::submit_p1()?"全局默认设置已更改，待保存":"全局默认设置已保存"):
                        "保存失败，保留原设置，请检查 SD 卡";
                    g_menu_note_error=!saved;g_menu_note_neutral=saved;
                }
                changed = true;
            }
            if (!in_game && changed) draw_menu(items, sel, status);
            // Scrolling dirty tick lives next to sched_present_turn (60 Hz).
        } else {
            g_menu_repeat.reset();
            // Don't let a press sampled during pause enter the tracker (or a
            // text applet), then leak a lone release into the resumed game.
            if(VMS_EXEC(g_midlet_state)==MidletState::Paused&&!startup_live())
                block_game_keys(held|down);
            if(try_game_text_input(down,held,focus_paused)){
                if(g_keymap_blocked==~u64(0))host_ui::surface_input.resume();
                present();continue;
            }
            // Resolve the sample after overlay and applet handling: a release
            // callback while opening the applet can change the live display.
            static std::set<int> codes;
            codes=mapped_codes(held);
            int ks=0;
            if(!g_keymap_editor.open&&!VMS_PLAT(g_exit_sheet))
                for(int code:codes){int action=game_key_action(code);if(action)ks|=1<<action;}
            VMS_PLAT(g_key_states)=(VMS_PLAT(g_host_paused)||g_keymap_editor.open||VMS_PLAT(g_exit_sheet)||(VMS_EXEC(g_midlet_state)==MidletState::Paused&&!startup_live()))?0:ks;
            if(ks!=last_ks) {
                log_line("KEY state mask=" + std::to_string(ks) + " held=" + (held ? button_names(held) : std::string("none")));
                last_ks=ks;
            }
            g_keymap_tracker.update(codes,[pad_sample_us](int code,bool release){if(!release)g_ordinary_retry.interacted=true;dispatch_key(code,release,pad_sample_us);});
            // Different phone codes can share a GameCanvas action (e.g. Up and 2).
            if(Value* key_held=game_canvas_state(VMS_RS(g_current),"keyHeld"))key_held->i=VMS_PLAT(g_key_states);

        }
        if (!in_game) {
            g_menu_fps.begin_frame();
            if (!import_prompt && !g_menu_delete.open && !g_display_menu.open) {
                if(!title_cache_seen&&g_title_service.startup_cache_ready()){
                    title_cache_seen=true;
                    // A warm snapshot may have been absent when the user
                    // started searching, and warm stat hits need not notify.
                    if(!g_launcher_view.query.empty()||g_menu_order==menu_sort::Order::Name){
                        collect_cached_menu_names();
                        rebuild_launcher(items,sel);
                        if(status=="没有匹配的游戏"&&!items.empty())status.clear();
                        draw_menu(items,sel,status);
                    }
                }
                if(g_catalog_scan_pending||!g_game_aliases_loaded||!g_game_favorites_loaded||!history_store().mapping_available()) {
                    static int64_t retry_at=monotonic_ms()+1000;
                    const auto now=monotonic_ms();
                    if(now>=retry_at&&!g_menu_repeat.browsing) {
                        retry_at=now+1000;
                        const bool rescan=g_catalog_scan_pending;
                        if(rescan)return_items_to_menu(items,sel,"",false);
                        const bool restored=retry_launcher_config();
                        const bool history_restored=!history_store().mapping_available()&&history_store().recover_mapping();
                        if(history_restored){g_history_page_paths.clear();g_menu_sort_index.reset(g_launcher_catalog);}
                        if(restored||history_restored)rebuild_launcher(items,sel);
                        if(restored||history_restored||(rescan&&!g_catalog_scan_pending))draw_menu(items,sel,status);
                    }
                }
                const auto poll_started=paint_clock_us();
                poll_menu_name(items,sel);
                g_menu_fps.add_poll(paint_clock_us()-poll_started);
            }
        }
        if (in_game && VMS_PLAT(g_exit_sheet)) {
            { P7_SCOPE(Idle); svcSleepThread(menu_ui_pace::idle_poll_ns); }
        } else if (in_game) {
            if(!sched_legacy()) {
                // P2.6: shared scheduler core; this layer only supplies frame acquisition and host sleeps.
                sched_game_work(VMS_PLAT(g_gpu_active),acquire_game_frame,[](int64_t ms){
                    // idle nap (scheduled-frame wake waits are wait_game_wake inside the core, as before).
                    { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }});
            } else {
                speed_wait_paced_sleep();
                // While the last presented frame is still current and Java is mid-update,
                // run bytecode before taking a framebuffer. A finished paint sets
                // VMS_RS(g_fb_dirty) and is shown below; 8..20ms sleeps still use the vsync path.
                const int64_t pace_now = paint_clock_us();
                const bool present_due = VMS_PLAT(g_last_present_us) != 0 && pace_now - VMS_PLAT(g_last_present_us) >= 50000;
                p1_host_work_turn(VMS_PLAT(g_gpu_active),present_due,[](bool){
                    scheduled_frame(acquire_game_frame,game_wake_delay,wait_game_wake,advance_game_frame,
                        VMS_EXEC(g_frame_wait_budget),paint_clock_us,&VMS_EXEC(g_wake_stats));
                },[](int64_t ms){{ P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }});
            }
            maybe_emit_runtime_stats();
        }
        // Long-name & detail marquee: dirty ONLY when the integer scroll pixel
        // offset actually advances (0 redraws during 1.2s stationary end-pauses).
        if (!in_game && !items.empty()) {
            const size_t i=size_t(std::max(0,std::min(sel,int(items.size())-1)));
            const bool mark=i<VMS_PLAT(g_menu_saved).size()&&VMS_PLAT(g_menu_saved)[i];
            const bool fav=!g_launcher_view.favorites_only&&i<g_menu_favorite_marks.size()&&g_menu_favorite_marks[i];
            const int name_box=std::max(1,menu_compose_inputs::list_name_box()-(mark?36:0)-(fav?32:0));
            const std::string& detail=i<g_menu_name_ui.catalog.details.size()?g_menu_name_ui.catalog.details[i]:std::string{};
            g_menu_name_ui.scroll_state.sync_metrics(int(i), items[i].label, detail, !status.empty(), mark, fav, name_box,
                [](const std::string& s, int px){
                    const auto m=VMS_PLAT(g_host_font).measure(s,px);
                    return m.ok&&m.advance>0?m.advance:host_menu::text_advance(s,px);
                });
            g_menu_name_ui.scrolling=g_menu_name_ui.scroll_state.any_overflow();
            const int64_t now_ms=monotonic_ms();
            if(g_menu_name_ui.scroll_state.poll_changed(now_ms-g_menu_name_ui.scroll_t0)){
                g_menu_name_ui.last_tick=now_ms;
                if(VMS_PLAT(g_cpu_cleared)!=0)g_menu_name_ui.scroll_patch_only=true;
                VMS_PLAT(g_cpu_cleared)=0;
            }
        } else if (!in_game) {
            g_menu_name_ui.scrolling=false;
            g_menu_name_ui.scroll_state.invalidate_cache();
        }
        step_selection_effect();
        if(!sched_legacy()) {
            sched_present_turn(in_game,VMS_PLAT(g_exit_sheet),VMS_PLAT(g_gpu_active),VMS_PLAT(g_cpu_cleared),[]{CityHostSpan city_host("present");present();});
        } else {
            const bool heartbeat=VMS_PLAT(g_last_present_us)!=0&&paint_clock_us()-VMS_PLAT(g_last_present_us)>=50000;
            if(p1::should_show(in_game,VMS_PLAT(g_exit_sheet),VMS_PLAT(g_gpu_active),VMS_RS(g_fb_dirty),VMS_PLAT(g_cpu_cleared),heartbeat,speed_group_incomplete())){
                {CityHostSpan city_host("present");present();}VMS_PLAT(g_last_present_us)=paint_clock_us();if(in_game&&VMS_RS(g_fb_dirty))++VMS_RS(g_present_frames);  // 0.2.114 F4: only presents carrying a new frame (heartbeat re-presents not counted); 0.2.113: in-game only
                p1_host_post_present(in_game,VMS_PLAT(g_exit_sheet));
            } else if (VMS_EXEC(g_frame_work_finished_us)) {
                VMS_EXEC(g_frame_wait_budget).observe(VMS_EXEC(g_frame_work_us), 0);
                VMS_EXEC(g_frame_work_finished_us) = 0;
            }
        }
        if (!in_game) {
            const int64_t fps_now=monotonic_ms();
            g_menu_fps.ensure_start(fps_now);
            if (!g_menu_fps.pending_slow.empty()) {
                log_line(g_menu_fps.pending_slow);
                g_menu_fps.pending_slow.clear();
            }
#ifdef J2ME_ENABLE_DEKO3D
            if (g_render_owner) {
                render_owner::Completion slow;
                if (g_render_owner->queue.poll_slow_acquire(slow))
                    log_line(menu_acquire_log::slow_line(slow.acquire_wait_us,slow.gpu_wait_us,slow.upload_us,slow.total_us)+
                        menu_io::acquire_suffix(fps_now));
            }
#endif
            if (g_menu_fps.due(fps_now)) {
#ifdef J2ME_ENABLE_DEKO3D
                if (g_render_owner) {
                    const auto st=g_render_owner->queue.stats();
                    static uint64_t prev_completed=0,prev_cancelled=0;
                    int64_t owner_us=0;render_owner::Completion latest;
                    if(g_render_owner->queue.peek_completion(latest))owner_us=int64_t(latest.total_us);
                    const int dcomp=int(st.submitted-prev_completed),dcan=int(st.cancelled-prev_cancelled);
                    prev_completed=st.submitted;prev_cancelled=st.cancelled;
                    g_menu_fps.set_owner_window(dcomp,dcan,owner_us);
                    const auto acq=g_render_owner->queue.take_acquire_window();
                    g_menu_fps.set_acquire_window(acq.max_acquire_us,acq.max_fence_us,acq.max_upload_us,
                        acq.slow_count,acq.max_reason);
                }
#endif
                g_menu_fps.set_caches(g_title_service.icon_count(),VMS_PLAT(g_host_font).layout_cache_size());
                log_line(g_menu_fps.take(fps_now));
                log_line(menu_io::line(menu_io::sink().take()));
            }
            // Logs stay in memory while the user is browsing. Pack save and
            // leftover sidecar/SHA fill still wait for the present-pace idle
            // (>=2 s). Visible-page icon JAR reads are allowed during input;
            // background fill resumes after 400 ms (title service).
            // Passive marquee no longer starves idle I/O; only active browsing/input gates it.
            const bool idle=menu_present_pace::allow_idle_io(g_menu_repeat.browsing,fps_now,g_menu_last_input_ms);
            j2melog::hold_disk(!idle);
            if(g_save_probe_available&&!g_save_index_queued)refresh_saved_mark("");
            if (idle) {
                if(!g_save_probe_available&&!g_save_index_queued){
                    refresh_saved_mark("");
                    draw_menu(items,sel,status);
                }
                pump_idle_fill(fps_now);
            }
        }
        }catch(const VmFatal&){
            // Destructors have run. No guest callback before the next barrier;
            // applet shutdown also knows the VM cannot be entered again.
            pending_fatal_retirement=true;
        }
    }
    g_io_broker.flush_p1();
    if(auto cancel_fn=host_io_hook::cancel_reload_p0())cancel_fn();
    host_io_hook::submit_p1()=nullptr;host_io_hook::flush_p1_fn()=nullptr;host_io_hook::flush_domain_fn()=nullptr;
    host_io_hook::start_reload_p0()=nullptr;host_io_hook::cancel_reload_p0()=nullptr;
    host_io::active_broker()=nullptr;
    g_io_broker.stop();
    history_finish();
    j2melog::hold_disk(false);
    gather_and_save_menu_pack(monotonic_ms(),"exit_menu");
    speed_keys::save_cache(g_speed_keys);
    menu_stall::menu(false);
    g_instant_reload.cancel();g_instant_reload_reading=instant_reload::Value{};g_instant_reload_state.reset();
    g_prepared_compat.reset();
    g_data_editor.open=false;g_data_session.reset();
    g_chapter_discovery.stop();
    g_save_probe.stop();
    g_title_service.stop();
#if J2ME_MENU_DIAGNOSTICS
    menu_diag::recorder.report([](const char* line){log_line(line);});
#endif
    if(pending_fatal_retirement){
        // The applet can close while fatal retirement waits for the renderer.
        // Do not re-enter Java callbacks on that abandoned VM.
        const bool retired=host_render_lifecycle::barrier();
        if(retired)stop_thread(2,"fatal_applet_exit",true);
        log_line(std::string("GUARD applet_exit during_fatal=1 java_destroy_skipped=1 render_quiescent=")+(retired?"1":"0"));
    }else lifecycle_destroy();
    if(startup_state_blocked())log_line("SWITCH_STARTUP system_termination callback_completed="+std::to_string(startup_runtime().state.callback_completed)+
        " exit_completed="+std::to_string(startup_runtime().state.exit_completed)+" graceful_shutdown=unconfirmed new_save_attempted=0 reason=applet_exit");
    native_prep_runtime::shutdown();p7::pool().shutdown(); // P7.2
    VMS_PLAT(g_audio_sink).shutdown();
    close_presenter();
    close_host_fonts();
    if(g_history_time_ready){timeExit();g_history_time_ready=false;}
    romfsExit();
    appletUnlockExit();
    p1_report();p1_flush("exit");
    log_line("exit: return 0");
    log_shutdown();
    if (VMS_PLAT(g_log).is_open()) VMS_PLAT(g_log).close();
    return 0;
}
