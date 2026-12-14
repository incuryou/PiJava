// Desktop diagnostic frontend; includes no Horizon headers.
#include "../startup_advice.h"
#include "../present_fps.h"
#include "desktop_fps.inc"
#include "desktop_refresh.h"
#include <filesystem>
#include "desktop_replay.inc"
int main(int argc, char** argv) {
    VMS_PLAT(g_boot_ms) = now_ms();
    std::string classpath, main_class = "Hello", out = "title.png", log_path = "j2me-vm.log", jar, rms_identity;
    std::string test_profile; if(const char* p=std::getenv("J2ME_TEST_PROFILE"))test_profile=p;
    bool import_legacy = false, explicit_size=false, show_fps=false;LaunchOptions launch_options;
    int speed_cap = 0, run_seconds = 0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            std::cout << "Usage: j2mevm --jar FILE [--cp DIR] [--size WIDTHxHEIGHT] [--speed native|30|60]\n"
                         "              [--seconds N] [--show-fps] [--log FILE] [-o PNG]\n";
            return 0;
        } else if (a == "--trace") { std::cerr << "--trace is not supported; use --log for runtime diagnostics\n"; return 2; }
        else if (a == "--test-profile" && i+1<argc)test_profile=argv[++i];
        else if (a == "--test-profile") {std::cerr<<"Missing --test-profile path\n";return 2;}
        else if (a == "--startup-compat") launch_options.startup=startup_compat::StartupPolicy::ExplicitCompat;
        else if (a == "--startup-compat-date") launch_options={startup_compat::StartupPolicy::ExplicitCompat,true};
        else if (a == "--import-legacy-rms") import_legacy = true;
        else if (a == "--cp" && i + 1 < argc) classpath = argv[++i];
        else if (a == "--log" && i + 1 < argc) log_path = argv[++i];
        else if (a == "-o" && i + 1 < argc) out = argv[++i];
        else if (a == "--jar" && i + 1 < argc) jar = argv[++i];
        else if (a == "--show-fps") show_fps = true;
        else if (a == "--speed") {
            const std::string value = i + 1 < argc ? argv[++i] : "";
            if (value == "native") speed_cap = 0;
            else if (value == "30") speed_cap = 30;
            else if (value == "60") speed_cap = 60;
            else { std::cerr << "Invalid --speed; use native, 30 or 60\n"; return 2; }
        } else if (a == "--seconds") {
            const char* value = i + 1 < argc ? argv[++i] : "";
            char* end = nullptr;
            const long parsed = std::strtol(value, &end, 10);
            if (end == value || *end || parsed < 1 || parsed > 600) {
                std::cerr << "Invalid --seconds; use 1 through 600\n";
                return 2;
            }
            run_seconds = int(parsed);
        }
        else if (a == "--size") {
            int w=0,h=0;
            if(i+1>=argc||!logical_screen::parse(argv[++i],w,h)) {std::cerr<<"Invalid --size; use WIDTHxHEIGHT, each 16..800, at most 409600 pixels\n";return 2;}
            VMS_RS(g_screen_w)=w;VMS_RS(g_screen_h)=h;explicit_size=true;
        } else main_class = a;
    }
    if(launch_options.startup==startup_compat::StartupPolicy::ExplicitCompat&&sched_legacy()){
        std::cerr<<"Configuration conflict: --startup-compat is unsupported with J2ME_SCHED_LEGACY=1; disable the legacy scheduler\n";return 2;
    }
    if(launch_options.fixed_date && !test_profile.empty()){
        std::cerr<<"Select either --startup-compat-date or a deterministic test profile\n";return 2;
    }
    std::unique_ptr<DesktopReplay> replay;
    if (const char* marks = std::getenv("J2ME_REPLAY_MARKS_MS")) {
        replay = std::make_unique<DesktopReplay>();
        if (!test_profile.empty() || sched_legacy() || !replay->configure(marks, run_seconds)) {
            std::cerr << "Invalid realtime replay marks (start at zero, ascend, end before --seconds)\n";
            return 2;
        }
    }
    if(!r4_configure(test_profile))return 2;
    if ((show_fps || run_seconds || speed_cap) && (r4::state.active || sched_legacy())) {
        std::cerr << "Timed FPS runs require the realtime shared scheduler\n";
        return 2;
    }
    if(r4::state.active&&import_legacy){std::cerr<<"R4 forbids RMS import\n";r4::finish("REJECTED","RMS_IMPORT");return 2;}
    if (classpath.empty() && jar.empty()) die("usage");
    if (!jar.empty()) {
        std::vector<uint8_t> bytes; std::string err;
        ArchiveLoadBudget budget;
        if (!read_jar(jar, bytes, err)) die(err);
        rms_identity = rms_jar_identity(bytes.data(), bytes.size());
        if (!unzip(bytes, VMS_CL(g_jar_files), err, kJarLoadLimits, budget)) die(err);
        load_props();
        load_sidecar_jad(jar);
        main_class = manifest_midlet(); if (main_class.empty()) die("no MIDlet-1");
        for (char& c : main_class) if (c == '.') c = '/';
    }
    if(!jar.empty() && !r4::state.active) {
        std::filesystem::path metadata="romfs/ui/startup-advice.txt";
        if(!classpath.empty()){
            const auto sibling=std::filesystem::path(classpath).parent_path()/"ui/startup-advice.txt";
            std::error_code error;
            if(std::filesystem::is_regular_file(sibling,error))metadata=sibling;
        }
        const startup_advice::Catalog catalog(metadata.string().c_str());
        const auto advice=catalog.lookup(rms_identity);
        launch_options.watch_input_wait=advice==startup_advice::Mode::InputWait;
        if(launch_options.startup==startup_compat::StartupPolicy::ExplicitCompat && advice==startup_advice::Mode::Fixed)
            launch_options.fixed_date=true;
    }
    log_open(log_path.c_str(), true);
    configure_runtime_diagnostics();
    if (narrow_small_monospace_enabled()) log_line("FONT small_monospace=narrow cell_px=6 source=J2ME_NARROW_SMALL_MONOSPACE=1");
    if(VMS_DIAG(g_p1_profile).active) speed_cap = 0; // Match Switch and the P1 BOOT contract.
    VMS_EXEC(g_speed_cap) = speed_cap;
    if(!explicit_size)select_screen_sidecar(jar,rms_identity);
    if (!classpath.empty()) VMS_CL(g_classpath).push_back(classpath);
    VMS_RS(g_fb).assign((size_t)VMS_RS(g_screen_w) * VMS_RS(g_screen_h) * 3, 0);
    log_line(std::string("BOOT ") + kVer + " " + main_class);
    launch_class(main_class, rms_identity, import_legacy,launch_options);
    if(r4::state.active){r4_run_loop();native_prep_runtime::shutdown();p7::pool().shutdown();return 0;}
    const int64_t diagnostic_started_us=paint_clock_us();
    if (const char* ks = std::getenv("J2ME_KEYS")) {
        int code = 0; bool num = false;
        for (const char* p = ks;; ++p) {
            if (*p >= '0' && *p <= '9') { code = code * 10 + (*p - '0'); num = true; }
            else {
                if (num) { if (code >= 0 && code < 31) VMS_PLAT(g_key_states) |= 1 << code; dispatch_key(code, false); }
                code = 0; num = false;
                if (*p == 0) break;
            }
        }
    }
    // 0.2.125 test-only: timed key script for desktop measurement runs, e.g.
    // J2ME_KEY_SCRIPT="1000:-5,1100:-5r" (ms since the frame loop starts; r = release).
    // Delivered through the same dispatch_key entry as J2ME_KEYS. Desktop host only:
    // this file is not compiled into the Switch build. Unset = no effect.
    struct ScriptKey { int64_t at_ms; int code; bool release; };
    std::vector<ScriptKey> key_script; size_t key_script_next = 0;
    if (const char* ks = std::getenv("J2ME_KEY_SCRIPT")) {
        std::string spec(ks), item;
        for (size_t p = 0; p <= spec.size(); ++p) {
            if (p < spec.size() && spec[p] != ',') { item.push_back(spec[p]); continue; }
            const size_t colon = item.find(':');
            if (colon != std::string::npos && colon > 0 && colon + 1 < item.size()) {
                std::string code = item.substr(colon + 1); bool release = false;
                if (!code.empty() && (code.back() == 'r' || code.back() == 'R')) { release = true; code.pop_back(); }
                char* e1 = nullptr; char* e2 = nullptr;
                const long long at = std::strtoll(item.c_str(), &e1, 10); const long c = std::strtol(code.c_str(), &e2, 10);
                if (e1 == item.c_str() + colon && e2 && *e2 == 0 && !code.empty() && at >= 0 && c != 0) key_script.push_back({at, int(c), release});
                else log_line("KEYSCRIPT ignored item=" + item);
            } else if (!item.empty()) log_line("KEYSCRIPT ignored item=" + item);
            item.clear();
        }
        std::stable_sort(key_script.begin(), key_script.end(), [](const ScriptKey& a, const ScriptKey& b) { return a.at_ms < b.at_ms; });
        log_line("KEYSCRIPT test_only=1 events=" + std::to_string(key_script.size()));
    }
    const int64_t key_script_start = monotonic_ms();
    if (replay) { replay->origin_us = paint_clock_us(); replay->window_us = diagnostic_started_us; }
    auto key_script_pump = [&] {
        const int64_t sampled_us=paint_clock_us();
        const int64_t now = monotonic_ms() - key_script_start;
        while (key_script_next < key_script.size() && key_script[key_script_next].at_ms <= now) {
            const auto& k = key_script[key_script_next++];
            if (k.code >= 0 && k.code < 31) { if (k.release) VMS_PLAT(g_key_states) &= ~(1 << k.code); else VMS_PLAT(g_key_states) |= 1 << k.code; }
            log_line("KEYSCRIPT at_ms=" + std::to_string(k.at_ms) + " code=" + std::to_string(k.code) + " release=" + std::to_string(int(k.release)));
            if (replay) replay->key(key_script_next - 1, k.release);
            dispatch_key(k.code, k.release,sampled_us);
        }
    };
    DesktopPresentFps fps;
    const char* requested_frames = std::getenv("J2ME_FRAMES");
    const int frame_limit = requested_frames ? std::atoi(requested_frames) : 0;
    const int64_t refresh_epoch_us = paint_clock_us();
    const int64_t run_deadline = run_seconds ? paint_clock_us() + int64_t(run_seconds)*1000000 : 0;
    if (show_fps && !run_seconds && frame_limit <= 0) {
        std::cerr << "--show-fps requires --seconds N or J2ME_FRAMES\n";
        return 2;
    }
    if (requested_frames || run_seconds) {
        for (int64_t i = 0; run_deadline ? paint_clock_us() < run_deadline : i < frame_limit; ++i) {
            int64_t begin = monotonic_ms();
            if (replay) replay->poll();
            if (!key_script.empty()) key_script_pump();
            if (!sched_legacy()) {
                // P2.6: same scheduler core as Switch; this frontend supplies only sleeps and a 16 ms "vsync".
                host_lifecycle_poll242();
                sched_game_work(false, [] {}, [](int64_t ms) { { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(ms)); } });
                sched_present_turn(true, false, false, 3, [&] {
                    if (show_fps) fps.sample(speed_cap);
                    if (speed_period_us() == 16667) {
                        const int64_t elapsed_us = paint_clock_us() - refresh_epoch_us;
                        P7_SCOPE(Idle);
                        std::this_thread::sleep_for(std::chrono::microseconds(desktop_refresh_wait_us(elapsed_us)));
                        return;
                    }
                    int64_t left = 16 - (monotonic_ms() - begin);
                    if (left > 0) { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(left)); }
                });
                continue;
            }
            host_events();
            if (VMS_EXEC(g_thread_live)) thread_resume();
            host_events();
            if (VMS_RS(g_repaint)) { VMS_RS(g_repaint) = false; repaint_current(); }
            int64_t left = 16 - (monotonic_ms() - begin);
            if (left > 0) { P7_SCOPE(Idle); std::this_thread::sleep_for(std::chrono::milliseconds(left)); }
        }
    }
    if (replay) replay->close_press("observation_ended");
    std::cout<<"REPAINT_INPUT_PROBE checked="<<repaint_input_probe_checked
             <<" hits="<<repaint_input_probe_hits<<std::endl;
    log_line("MEM array_bytes=" + std::to_string(VMS_HEAP(g_array_payload_live)) + " array_peak=" + std::to_string(VMS_HEAP(g_array_payload_peak)) +
             " gc_cycles=" + std::to_string(VMS_HEAP(g_gc_cycles)) + " gc_array_refs_scanned=" + std::to_string(VMS_HEAP(g_gc_array_refs_scanned)));
    report_optimization_window(paint_clock_us()-(replay ? replay->window_us : diagnostic_started_us),VMS_EXEC(g_runtime_profile).take());
    if (show_fps && fps.has_sample) {
        auto screenshot = VMS_RS(g_fb);
        desktop_draw_fps(screenshot, VMS_RS(g_screen_w), VMS_RS(g_screen_h), fps.shown);
        write_png(out, screenshot, VMS_RS(g_screen_w), VMS_RS(g_screen_h));
    } else write_png(out, VMS_RS(g_fb), VMS_RS(g_screen_w), VMS_RS(g_screen_h));

    lifecycle_destroy();
    if(startup_state_blocked())log_line("STARTUP observation_ended exit_pending=1 safe_force_cancel_supported=0");
    while(startup_state_blocked()){advance_game_frame();std::this_thread::sleep_for(std::chrono::milliseconds(2));}
    native_prep_runtime::shutdown();p7::pool().shutdown(); return 0;
}
