#define main emulator_main
#include "../src/j2mevm.cpp"
#undef main
#include "../src/chapter_save.h"
#include "../src/instant_reload_request.h"
#include "../src/menu_stall.h"
#include "../src/ordinary_retry.h"
#include "../src/launch_archive_status.h"
#include "../src/host_display_menu.h"
#include "../src/menu_ui_pace.h"
#include "../src/speed_keys.h"
#include <array>
#include <cassert>
#include <filesystem>

static host_menu::Settings g_menu_settings, g_menu_defaults;
static std::string instant_state_path(const std::string& jar) {
    return "slots/"+std::filesystem::path(jar).filename().string()+".sav";
}
#include "../src/instant_state.inc"
#include "../src/jar_nested.inc"

// Hardware/cache boundary spies. Archive, metadata, startup, RMS and
// snapshot routines below run in the real native VM.
struct Entry { std::string label,path; };
enum class HostSurface { Game, Menu };
namespace j2me_vmstate::acc {
static HostSurface& platform_g_host_surface(){static HostSurface value;return value;}
static std::string& platform_g_launched_path(){return g_launched_path;}
static bool& platform_g_fps_reset(){static bool value;return value;}
static int& platform_g_cpu_cleared(){static int value;return value;}
static auto& platform_g_game_speeds(){static std::map<std::string,int> value;return value;}
}
static instant_reload::Request g_instant_reload;
static instant_reload::Value g_instant_reload_reading;
static std::unique_ptr<PreparedInstantState> g_instant_reload_state;
static host_startup_ui::Confirmation g_startup_confirmation;
static host_display_menu::Model g_display_menu;
static OrdinaryRetry g_ordinary_retry;
static bool g_switch_exit_requested=false;
static bool g_menu_note_error=false,g_menu_note_neutral=true;
static const char* g_chapter_rms_root="rms/suites";
static struct {
    void suspend_for_game(){}
    void enable(bool){}
} g_title_service;
static void reset_game_text_input(){}
static void capture_menu_pack_ram(int64_t){}
static bool select_display_preferences(const std::string&){return true;}
static void remember_launch_identity(const std::string&,size_t,const std::string&,const speed_keys::CacheEntry*){}
static void select_game_keymap(const Entry&,const std::string&){}
static void history_prepare(const std::string&,const std::string&){}
static std::string switch_startup_block_reason(){return "startup pending";}

// Count whole JAR reads, archive expansions, and the two metadata loader calls.
static std::array<int,4> calls{};
static bool counted_read(const std::string& path,std::vector<uint8_t>& bytes,std::string& err,uint64_t size_hint=0) {
    ++calls[0];return read_jar(path,bytes,err,size_hint);
}
static bool counted_unzip(const std::vector<uint8_t>& bytes,
                         std::unordered_map<std::string,std::vector<uint8_t>>& files,
                         std::string& err,const ArchiveLoadLimits& limits,ArchiveLoadBudget& budget) {
    ++calls[1];return unzip(bytes,files,err,limits,budget);
}
static void counted_manifest(){++calls[2];load_props();}
static void counted_jad(const std::string& path,std::string* identity=nullptr){++calls[3];load_sidecar_jad(path,identity);}
#define read_jar counted_read
#define unzip counted_unzip
#define load_props counted_manifest
#define load_sidecar_jad counted_jad
#include "multi_midlet_launch.inc"
#undef read_jar
#undef unzip
#undef load_props
#undef load_sidecar_jad

using u64=uint64_t;
constexpr u64 HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_AnyUp=4,HidNpadButton_AnyDown=8;
static menu_actions::Repeat g_menu_repeat;
static void draw_menu(const std::vector<Entry>&,int,const std::string&){}
static void present(){}
static void svcSleepThread(int64_t){}
#include "multi_midlet_confirm.inc"

static void expect_io(std::array<int,4> expected) {
    assert(calls==expected);
    calls={};
}
static void active(const std::string& name) {
    for(int i=0;i<300 && startup_state_blocked();++i) {
        host_lifecycle_poll242();
        advance_game_frame();
    }
    assert(VMS_EXEC(g_midlet_state)==MidletState::Active && !startup_state_blocked());
    assert(live_instant_midlet()==name && VMS_RS(g_current)>0);
}
static int preference() {
    const int cls=VMS_HEAP(g_heap)[VMS_EXEC(g_midlet)].cls;
    const auto* field=find_field(cls,"value","I");
    assert(field);
    return VMS_CL(g_classes)[field->owner].statics[field->slot].i;
}
static std::string contents(const std::string& path) {
    std::string result;
    assert(instant_state_file::load(path,result));
    return result;
}
static void write(const std::string& path,const std::string& data) {
    std::ofstream output(path,std::ios::binary);
    output.write(data.data(),data.size());
    assert(output);
}
static void refuse_sibling(const Entry& entry,const std::string& suite) {
    using R=InstantStateReadiness;
    const int midlet=VMS_EXEC(g_midlet), current=VMS_RS(g_current);
    PreparedInstantState prepared;
    bool blocked=false;
    assert(prepare_instant_reload(entry.path,suite,prepared,live_instant_midlet())==R::WrongMidlet);
    assert(!sheet_save_instant_state(entry.path,nullptr,live_instant_midlet(),&blocked) && blocked);
    assert(delete_owned_instant_state(entry.path,suite,live_instant_midlet())==R::WrongMidlet);
    assert(VMS_EXEC(g_midlet)==midlet && VMS_RS(g_current)==current);
}

int main(){
    VMS_PLAT(g_boot_ms)=now_ms();
    configure_runtime_diagnostics();
    log_open("runtime.log",true);
    const Entry suite_entry{"Preferences suite","multi.jar"};
    const std::vector<Entry> menu{suite_entry};
    std::string status;
    int in_game=0;
    const auto press=[&](u64 down){update_confirmation(down,0,menu,status,in_game);};
    assert(launch_entry(suite_entry));
    active("fixture/Viewer");
    const std::string suite=VMS_PLAT(g_rms_suite);
    assert(preference()==-1 && std::llabs(game_current_ms()-now_ms())<60000);
    expect_io({1,1,1,1});
    lifecycle_destroy();
    const auto previous_props=VMS_CL(g_props);
    assert(begin_compat_launch(suite_entry,status) && g_startup_confirmation.applications.size()==2);
    assert(g_startup_confirmation.selected_application()->class_name=="fixture/Viewer");
    assert(g_startup_confirmation.advice==startup_advice::Mode::Fixed);
    {
        std::vector<uint32_t> frame(host_menu::width*host_menu::height);
        std::string copy;
        host_startup_ui::render_confirmation(frame.data(),host_menu::width,g_startup_confirmation,
            [&](int,int,const std::string& text,uint32_t,int,int){copy+=text;});
        assert(copy.find(compat_start_date::label)!=std::string::npos);
        assert(!VMS_EXEC(g_midlet)&&!in_game);
    }
    assert(!VMS_EXEC(g_midlet) && VMS_CL(g_props)==previous_props);
    press(HidNpadButton_AnyDown);
    assert(g_startup_confirmation.selected_application()->class_name=="fixture/Preferences");
    press(HidNpadButton_A|HidNpadButton_B);
    assert(!in_game && !g_prepared_compat && !g_startup_confirmation.open);
    assert(g_display_menu.selected() == host_display_menu::Action::StartupCompat);
    g_display_menu.open = false;
    expect_io({1,1,1,1});
    assert(launch_entry(suite_entry));
    active("fixture/Viewer");
    assert(preference()==-1);
    lifecycle_destroy();
    expect_io({1,1,1,1});
    std::cout<<"PASS reading choices and cancelling did not start an application or write RMS\n";

    assert(begin_compat_launch(suite_entry,status));
    press(HidNpadButton_AnyDown);
    press(HidNpadButton_A);
    assert(in_game && !g_prepared_compat && !g_startup_confirmation.open);
    active("fixture/Preferences");
    assert(preference()==73 && VMS_PLAT(g_rms_suite)==suite);
    assert(std::llabs(game_current_ms()-compat_start_date::epoch_ms)<60000);
    expect_io({2,1,1,1});
    std::cout<<"PASS confirmed second MIDlet, two JAR reads including identity verification, one expansion\n";

    auto paths=instant_slot_paths(suite_entry.path,suite);
    assert(sheet_save_instant_state(suite_entry.path,nullptr,live_instant_midlet()));
    assert(verified_slot_matches(paths.keyed,suite,live_instant_midlet()));
    assert(sheet_save_instant_state(suite_entry.path,nullptr,live_instant_midlet()));
    const std::string prefs_j2s6=contents(paths.keyed);
    SavState prefs_state;
    std::string prefs_j2s5;
    assert(decode_state(prefs_j2s6,prefs_state) && encode_state(prefs_state,prefs_j2s5));
    assert(prefs_j2s6.substr(0,4)=="J2S6" && prefs_j2s5.substr(0,4)=="J2S5");
    lifecycle_destroy();
    assert(restore_instant_state(suite_entry.path,suite));
    active("fixture/Preferences");
    lifecycle_destroy();
    assert(launch_entry(suite_entry));
    active("fixture/Viewer");
    assert(preference()==73 && VMS_PLAT(g_rms_suite)==suite);
    expect_io({1,1,1,1});
    std::cout<<"PASS launcher snapshot restores the second MIDlet; ordinary first MIDlet sees shared persistent preferences\n";

    refuse_sibling(suite_entry,suite);
    assert(contents(paths.keyed)==prefs_j2s6);
    write(paths.keyed,prefs_j2s5);
    refuse_sibling(suite_entry,suite);
    assert(contents(paths.keyed)==prefs_j2s5);
    assert(std::remove(paths.keyed.c_str())==0);
    write(paths.legacy,prefs_j2s6);
    refuse_sibling(suite_entry,suite);
    assert(contents(paths.legacy)==prefs_j2s6 && !std::filesystem::exists(paths.keyed));
    const std::string alias=instant_state_path("old-name.jar");
    std::filesystem::rename(paths.legacy,alias+".previous");
    refuse_sibling(suite_entry,suite);
    assert(contents(alias+".previous")==prefs_j2s6 && !std::filesystem::exists(paths.keyed));
    assert(std::remove((alias+".previous").c_str())==0);

    assert(sheet_save_instant_state(suite_entry.path,nullptr,live_instant_midlet()));
    const auto viewer_snapshot=contents(paths.keyed);
    for(const std::string suffix:{".previous",".tmp"}){
        write(paths.keyed+suffix,prefs_j2s6);
        bool blocked=false;
        assert(!sheet_save_instant_state(suite_entry.path,nullptr,live_instant_midlet(),&blocked) && blocked);
        assert(delete_owned_instant_state(suite_entry.path,suite,live_instant_midlet())==InstantStateReadiness::WrongMidlet);
        assert(contents(paths.keyed)==viewer_snapshot && contents(paths.keyed+suffix)==prefs_j2s6);
        assert(std::remove((paths.keyed+suffix).c_str())==0);
    }
    PreparedInstantState accepted;
    assert(prepare_instant_reload(suite_entry.path,suite,accepted,live_instant_midlet())==InstantStateReadiness::Ready);
    lifecycle_destroy();
    assert(restore_prepared_instant_state(suite_entry.path,suite,accepted));
    active("fixture/Viewer");
    assert(delete_owned_instant_state(suite_entry.path,suite,live_instant_midlet())==InstantStateReadiness::Ready);
    lifecycle_destroy();
    in_game=0;
    std::cout<<"PASS same-owner cached save, staged L3 restore, and protection for J2S5/J2S6, basename, renamed and mixed journals\n";

    const auto expect_choices=[&](const std::string& path,size_t count){
        assert(begin_compat_launch({path,path},status));
        assert(g_startup_confirmation.applications.size()==count);
        press(HidNpadButton_B);
        assert(!g_prepared_compat && !in_game);
    };
    expect_choices("single.jar",0);
    expect_choices("nested.jar",2);
    expect_io({2,2,2,2});

    const Entry sidecar{"Sidecar","sidecar.jar"};
    const std::string jad="MIDlet-2: Preferences, , fixture.Preferences\n";
    const auto reject_changed_jad=[&](const Entry& entry,auto mutate){
        const auto original_props=VMS_CL(g_props);
        assert(begin_compat_launch(entry,status));
        assert(g_startup_confirmation.applications.size()==2);
        press(HidNpadButton_AnyDown);
        mutate();
        press(HidNpadButton_A);
        assert(!in_game&&!g_prepared_compat&&!VMS_EXEC(g_midlet));
        assert(status=="游戏 JAD 已变化，请重新选择启动方式");
        assert(VMS_CL(g_props)==original_props);
        expect_io({2,1,1,1});
    };
    reject_changed_jad(sidecar,[&]{write("sidecar.jad","MIDlet-Name: replacement\n");});
    write("sidecar.jad",jad);
    reject_changed_jad(sidecar,[&]{assert(std::remove("sidecar.jad")==0);});
    write("sidecar.jad",jad);
    reject_changed_jad(suite_entry,[&]{write("multi.JAD",jad);});
    assert(std::remove("multi.JAD")==0);
    assert(begin_compat_launch(sidecar,status));
    press(HidNpadButton_AnyDown);
    press(HidNpadButton_A);
    assert(in_game);
    active("fixture/Preferences");
    lifecycle_destroy();in_game=0;
    expect_io({2,1,1,1});
    std::cout<<"PASS changed and removed JAD cannot dispatch a stale MIDlet choice; current JAD launches normally\n";
    expect_choices("sidecar.jar",2);
    expect_choices("gap.jar",0);
    assert(begin_compat_launch({"Single","single.jar"},status));
    press(HidNpadButton_A);
    assert(in_game && !g_prepared_compat);
    active("fixture/Viewer");
    assert(std::llabs(game_current_ms()-compat_start_date::epoch_ms)<60000);
    lifecycle_destroy();
    in_game=0;
    const Entry changed{"Changed","changed.jar"};
    assert(begin_compat_launch(changed,status));
    const auto mtime=std::filesystem::last_write_time(changed.path);
    const auto size=std::filesystem::file_size(changed.path);
    std::filesystem::copy_file("replacement.jar",changed.path,std::filesystem::copy_options::overwrite_existing);
    std::filesystem::last_write_time(changed.path,mtime);
    assert(size==std::filesystem::file_size(changed.path) && mtime==std::filesystem::last_write_time(changed.path));
    press(HidNpadButton_A);
    assert(!in_game && !g_prepared_compat && !VMS_EXEC(g_midlet));
    assert(status.find("游戏文件已更换")!=std::string::npos);
    const Entry missing{"Missing","missing.jar"};
    assert(!begin_compat_launch(missing,status) && !g_startup_confirmation.open && !g_prepared_compat);
    assert(status=="找不到游戏文件，请检查游戏目录");
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{
          {"missing.jar","找不到游戏文件，请检查游戏目录"},
          {"not-a-jar.jar","无法识别游戏包，请检查 JAR 文件"},
          {"unsupported.jar","不支持此游戏包格式，请使用 Java ME JAR"},
          {"no-entry.jar",launch_archive::no_midlet},
          {"missing-class.jar",launch_archive::missing_class}}){
        const Entry broken{"Test",item.first};
        const bool exists=std::filesystem::exists(item.first);
        const auto original=exists?contents(item.first):std::string{};
        assert(!launch_entry(broken)&&g_canvas_notice==item.second);
        assert(!g_startup_confirmation.open&&g_ordinary_retry.path.empty()&&!VMS_EXEC(g_midlet));
        assert(!begin_compat_launch(broken,status)&&status==item.second);
        assert(!g_prepared_compat&&!g_startup_confirmation.open&&g_ordinary_retry.path.empty());
        assert(std::filesystem::exists(item.first)==exists&&(!exists||contents(item.first)==original));
    }
    {
        const auto root=g_chapter_rms_root;
        g_chapter_rms_root="blocked-rms";
        write(g_chapter_rms_root,"preserve me");
        const auto previous=VMS_PLAT(g_launched_path);
        assert(!launch_entry(suite_entry)&&!g_startup_confirmation.open&&g_ordinary_retry.path.empty());
        assert(g_canvas_notice.find("存档恢复失败")==0&&VMS_PLAT(g_launched_path)==previous);
        assert(contents(g_chapter_rms_root)=="preserve me"&&!VMS_EXEC(g_midlet));
        g_chapter_rms_root=root;
    }
    assert(launch_entry({"Guess","guessed.jar"}));
    active("fixture/Viewer");lifecycle_destroy();
    std::cout<<"PASS CRLF date disclosure, normal current clock, missing/read/unsupported/no MIDlet/missing class file errors, fallback launch after failure\n";
    std::cout<<"PASS single and nested archives, sidecar declarations, declaration gap, fixed-date policy and same-size same-mtime replacement protection\n";
    native_prep_runtime::shutdown();
    p7::pool().shutdown();
    log_shutdown();
}
