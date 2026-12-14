#include "game_failure_notice.h"
#include "ui/host_ui_runtime.h"
#include "ui/menu_io_broker.h"
#include "self_exit_hint.h"
static bool g_exit_sheet=false,g_sheet_paused_here=false;
static u64 g_sheet_swallow=0,g_keymap_blocked=0,g_instant_reload_swallow=0;
static struct{struct M{bool ok=true;int x=0,w=1;};M measure(const std::string&,int){return {};}}g_host_font;
static std::string g_history_session_path,status,g_save_x_pending;
static struct{int valid=0;}g_save_x_result;
static int sel=0,in_game=1,scans=0,last_ks=-1;
static bool focus_paused=false,launcher_touch_held=false;
static std::vector<Entry> items;
#include "host_keymap.h"
static host_keymap::Editor g_keymap_editor;
static host_keymap::Store g_keymaps;
static std::string g_keymap_id, g_keymap_name = "Pause test";
static bool g_legacy_save_wait = false;
static struct { uint64_t request = 0; } g_pending_l3_save;
static struct { bool active = false; std::mutex mu; } g_l3_reload_preflight;
static struct { bool open = false; void begin(){} void clamp(size_t){} } g_data_editor;
static struct {
    void reset(){} bool busy(){return false;} void cancel(){}
    bool valid(){return true;} size_t count(){return 0;}
} g_data_session;
static void history_suspend(){}
static bool standard_game_keys(){return false;}
// Distinct host shim bits, not hardware constants. Physical HID mapping is covered separately.
static constexpr u64 HidNpadButton_X=16,HidNpadButton_AnyLeft=32,HidNpadButton_AnyRight=64;

static struct{void clear(){}}g_keymap_tracker;
static host_ui::RuntimeCoordinator g_ui_runtime;
static host_io::Broker g_io_broker;
static struct{bool poll_apply(void(*)()){return false;}}g_progressive_boot;
static void apply_boot_hydration(){}
static void history_finish(){g_history_session_path.clear();}
static void apply_menu_pack_ram(){}
static void return_items_to_menu(std::vector<Entry>&,int&,const std::string&){++scans;}
static int g_chrome_bezel=0,g_chrome_fps=0;
static bool g_save_probe_available=true;
static const instant_slots::LegacyCandidates* current_legacy_index(){return nullptr;}
