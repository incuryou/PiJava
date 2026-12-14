// Exercise the real continuation and L3 retirement paths, not just decode_state().
static void service() {
    host_lifecycle_poll242();
    host_events();
    repaint_current();
    host_events();
}
static void expect_input(bool accepted) {
    const int before = field("presses"), released = field("releases");
    dispatch_key(50, false);
    dispatch_key(50, true);
    service();
    check(field("presses") == before + int(accepted) &&
          field("releases") == released + int(accepted) && !field("held"),
          "input delivery follows MIDlet state");
}
static void reload(const Entry& game, const std::string& suite, bool l3) {
    if (l3) {
        auto state = std::make_unique<PreparedInstantState>();
        check(prepare_instant_reload(game.path, suite, *state, live_instant_midlet())
                  == InstantStateReadiness::Ready, "L3 preflight");
        g_instant_reload_state = std::move(state);
        g_instant_reload.begin(game.path, game.label, suite);
    }
    if (VMS_PLAT(g_host_frozen236)) host_freeze236(false);
    host_lifecycle_poll242();
    if (l3) {
        switch_request_game_exit();
        host_lifecycle_poll242();
        check(switch_game_retired(), "L3 clean retirement");
        turn();
        check(in_game, "L3 re-entry");
    } else {
        lifecycle_destroy();
        check(switch_game_retired(), "retirement before list X");
        check(continue_entry(game, status, suite), "continue via list X");
    }
    service();
}

#ifdef PAUSE_PROBE_L3
static void exercise_sheet(bool host) {
    using namespace host_keymap;
    constexpr u64 x = HidNpadButton_X;
    const int starts = field("starts");
    const int presses = field("presses");
    g_keymap_blocked = 0;
    g_keymap_id = VMS_PLAT(g_rms_suite);
    open_keymap(0);
    check(g_keymap_editor.open && g_keymap_editor.was_paused == host,
          "production menu records whether the host was already paused");
    check(l3_host_resume_available() == host, "only a host pause offers explicit release");
    // Model the physical sample as well as the routed edge. An A held when
    // entering L3 is hidden by the transition barrier, but still vetoes X.
    auto sample = [](u64 down, u64 held, host_ui::ActiveModal modal, bool touch=false) {
        host_ui::surface_input.sample(true, modal, down, held, touch);
        return std::make_pair(down, held);
    };
    const auto page = host_ui::ActiveModal::L3Menu;
    sample(0,0,host_ui::ActiveModal::None);
    sample(HidNpadButton_A,HidNpadButton_A,host_ui::ActiveModal::None);
    auto chord = sample(x,HidNpadButton_A|x,page);
    check(chord.first==x && chord.second==x &&
          !resume_host_from_l3(chord.first,chord.second,false),"masked A still blocks physical A+X");
    auto held_x = sample(0,x,page);
    check(!resume_host_from_l3(held_x.first,held_x.second,false),"co-key release is not a new X");
    sample(0,0,page);
    auto touch_x = sample(x,x,page,true);
    check(!resume_host_from_l3(touch_x.first,touch_x.second,false),"touch plus X cannot resume");
    sample(0,0,page);
    auto fresh = sample(x,x,page);
    check(fresh.first==x && fresh.second==x, "fresh X reaches the menu");
    if (!host) {
        check(!resume_host_from_l3(x, x, false), "X cannot override autonomous pause");
        close_keymap(0, false);
        return;
    }
    check(!resume_host_from_l3(x, x, true) &&
          !resume_host_from_l3(x | HidNpadButton_B, x, false) &&
          !resume_host_from_l3(x, x | HidNpadButton_A, false) &&
          !resume_host_from_l3(0, x, false), "no unfocused, chord or held X resume");
    for (auto p : {Page::Data, Page::GameSettings, Page::Keymap}) {
        g_keymap_editor.page = p;
        check(!resume_host_from_l3(x, x, false), "other L3 pages own their own X action");
    }
    g_keymap_editor.page = Page::SaveExit;
    for (auto p : {Pending::Delete, Pending::Exit, Pending::Load}) {
        g_keymap_editor.pending = p;
        check(!resume_host_from_l3(x, x, false), "cannot bypass an open confirmation");
    }
    g_keymap_editor.pending = Pending::None;
    g_switch_exit_requested = true;
    check(!resume_host_from_l3(x, x, false), "host exit owns transition");
    g_switch_exit_requested = false;
    g_legacy_save_wait = true;
    check(!resume_host_from_l3(x, x, false), "legacy scan owns transition");
    g_legacy_save_wait = false;
    g_pending_l3_save.request = 1;
    check(!resume_host_from_l3(x, x, false), "pending save owns transition");
    g_pending_l3_save.request = 0;
    g_l3_reload_preflight.active = true;
    check(!resume_host_from_l3(x, x, false), "pending preflight owns transition");
    g_l3_reload_preflight.active = false;
    g_instant_reload.begin("PauseOwner.jar", "Pause test", g_keymap_id);
    check(!resume_host_from_l3(x, x, false), "pending reload owns transition");
    g_instant_reload.cancel();
    check(field("starts") == starts && g_keymap_editor.open &&
          VMS_PLAT(g_host_paused) && VMS_PLAT(g_audio).paused(), "all denials are inert");
    check(resume_host_from_l3(x, x, false) && !g_keymap_editor.open &&
          (g_keymap_blocked & x) && !VMS_PLAT(g_host_paused) &&
          !resume_host_from_l3(x, x, false) && field("presses") == presses &&
          field("starts") == starts + 1, "one explicit host resume and X blocked until release");
}
#else
// fit10 reference only: no host-release shortcut. The failed restore assertion
// must still execute before this fallback can be reached.
static void exercise_sheet(bool host) { if (host) lifecycle_resume(); }
#endif

int main(int argc, char** argv) {
    assert(argc == 4);
    VMS_PLAT(g_boot_ms) = now_ms();
    configure_runtime_diagnostics();
    log_open("runtime.log", true);
    const std::string mode(argv[1]);
    const bool l3 = std::string(argv[2]) == "l3";
    const bool journal = std::string(argv[3]) == "journal";
    const bool release = mode == "release";
    const bool guest = release || mode == "guest" || mode == "retry" || mode == "guest-request";
    const bool host = mode == "host" || mode == "host-request" || mode == "host-retry";
    const bool pending = mode == "guest-request" || mode == "host-request" || mode == "host-retry";
    const bool paused = guest || host;
    const Entry game{"Pause test", "PauseOwner.jar"};
    items = {game};
    check(launch_entry(game), "fresh launch");
    active("PauseOwner");
    service();
    check(invoke("startMusic") == 1 && VMS_PLAT(g_audio).activePlayers() == 1,
          "Java PCM player is active");
    service();
    const auto suite = VMS_PLAT(g_rms_suite);
    const auto file = instant_slot_paths(game.path, suite).keyed;
    const auto save = [&] {
        host_freeze236(true);
        check(VMS_PLAT(g_host_paused), "quiescent sheet");
        check(sheet_save_instant_state(game.path, nullptr, live_instant_midlet()), "sheet save");
        check(VMS_PLAT(g_audio).paused(), "capture never unwinds sheet audio");
    };

    // Generate a normal previous-release interoperability input on every run.
    save();
    const std::string first = contents(file);
    write("live-seed.j2s", first);
    host_freeze236(false);
    service();
    if (mode.rfind("alert-", 0) == 0) {
        const bool fromHost = mode == "alert-host";
        const bool fromGuest = mode == "alert-guest";
        check(invoke("showAlert") == 1, "create timed Java alert");
        service();
        check(VMS_RS(g_alert_return) && VMS_RS(g_alert_deadline) > monotonic_ms(),
              "active alert has a deadline");
        if (fromHost) lifecycle_pause(true);
        if (fromGuest) invoke("requestPause");
        service();
        save();
        const auto left = VMS_RS(g_alert_remaining);
        check(left > 0 && !VMS_RS(g_alert_deadline), "freeze stops alert time");
        const auto body = contents(file);
        if (journal) std::filesystem::rename(file, file + ".previous");
        reload(game, suite, l3);
        if (fromHost || fromGuest) {
            check(!VMS_RS(g_alert_deadline) && VMS_RS(g_alert_remaining) == left &&
                  VMS_EXEC(g_midlet_state) == MidletState::Paused &&
                  VMS_PLAT(g_host_paused) == fromHost && VMS_PLAT(g_audio).paused(),
                  "paused alert remains stopped without losing time");
            exercise_sheet(fromHost);
            if (fromGuest) invoke("requestResume");
            service();
        }
        check(VMS_RS(g_alert_deadline) > monotonic_ms() && VMS_RS(g_alert_remaining) == -1 &&
              VMS_EXEC(g_midlet_state) == MidletState::Active, "active alert timer restarted once");
        const int target = VMS_RS(g_alert_return);
        VMS_RS(g_alert_deadline) = monotonic_ms() - 1;
        service();
        check(target && target == VMS_RS(g_current) && !VMS_RS(g_alert_return) &&
              !VMS_RS(g_alert_deadline) && contents(file) == body, "expired alert returns to canvas");
        expect_input(true);
        std::cout << "PASS checks=" << checks << " alert_dismissed=1" << std::endl;
        stop_thread(2, "probe_done", true);
        native_prep_runtime::shutdown();
        p7::pool().shutdown();
        log_shutdown();
        return 0;
    }
    if (release) {
        dispatch_key(52, false);
        check(field("held") == 52, "held key before overlay");
        host_freeze236(true);
        check(VMS_EXEC(g_notify_paused) && field("paused") == 1 &&
              field("releases") == 1, "pause requested by keyReleased entering overlay");
        check(invoke("enqueue") == 0, "queued work during deferred pause");
    } else if (paused) {
        dispatch_key(51, false);
        check(field("held") == 51, "physical key is held");
        if (guest) invoke("requestPause"); else lifecycle_pause(true);
        service();
        if (mode == "retry") { invoke("requestRetry"); service(); }
        check(VMS_EXEC(g_midlet_state) == MidletState::Paused &&
              VMS_PLAT(g_host_paused) == host && field("paused") == 1 &&
              !field("held") && field("releases") == 1 &&
              field("starts") == 1 + int(mode == "retry"), "baseline pause ownership");
        check(invoke("enqueue") == 0, "pending serial callback");
    }
    const int starts = field("starts");
    host_freeze236(true);
    if (pending) invoke("requestResume");
    save();
    if (mode == "legacy") {
        SavState state;
        std::string body;
        check(capture_state(state, game.path) && encode_state(state, body) &&
              body.substr(0, 4) == "J2S5", "old raw live snapshot");
        write(file, body);
    }
    if (mode == "previous") write(file, contents("previous-release.j2s"));
    const auto savedAudio = VMS_PLAT(g_audio).capture();
    check(savedAudio.size() == 1, "one saved audio player");
    const auto saved = contents(file);
    if (paused) check(saved != first, "paused checkpoint replaced live checkpoint");
    if (journal) std::filesystem::rename(file, file + ".previous");
    reload(game, suite, l3);
    check(contents(file) == saved && std::filesystem::exists(file) != journal,
          "read-only restore preserves main or journal bytes");
    check(!VMS_PLAT(g_host_frozen236) && !VMS_PLAT(g_key_states) &&
          VMS_PLAT(g_pressed_keys).empty() && !field("held"), "no stale sheet or input after load");
    check(VMS_PLAT(g_audio).activePlayers() == 1, "player restored");
    if (paused && mode != "guest-request") {
        check(VMS_EXEC(g_midlet_state) == MidletState::Paused &&
              VMS_PLAT(g_host_paused) == host && VMS_PLAT(g_audio).paused() &&
              VMS_EXEC(g_game_clock).paused && !VMS_RS(g_shown) &&
              field("starts") == starts && field("shows") == 1 &&
              field("hides") == 1 && field("pauseCalls") == int(host) &&
              !field("delivered") && field("paused") == 1, "restore preserves logical pause");
        VMS_PLAT(g_audio).render(nullptr, 480);
        check(VMS_PLAT(g_audio).capture().front().frame == savedAudio.front().frame,
              "PCM frame cursor cannot advance during pause");
        expect_input(false);
        for (int i = 0; i < 3; ++i) {
            host_freeze236(true); host_freeze236(true);
            service();
            host_freeze236(false); host_freeze236(false);
            service();
        }
        check(VMS_EXEC(g_midlet_state) == MidletState::Paused &&
              VMS_PLAT(g_host_paused) == host && !VMS_PLAT(g_host_frozen236) &&
              !field("delivered") && field("starts") == starts &&
              VMS_PLAT(g_audio).paused(), "L3/HOME overlays do not own a prior pause");
        if (guest) exercise_sheet(false);
        if (pending) check(VMS_EXEC(g_midlet_resume), "retained guest resume request");
        if (mode == "host-retry") set_field("failNext", 1);
        invoke("requestResume");
        service();
        if (host) {
            check(VMS_EXEC(g_midlet_state) == MidletState::Paused &&
                  field("starts") == starts && VMS_PLAT(g_audio).paused(),
                  "Java resume request cannot override host");
            exercise_sheet(true);
            service();
            if (mode == "host-retry") {
                check(VMS_EXEC(g_midlet_state) == MidletState::Paused &&
                      !VMS_EXEC(g_midlet_resume) && !VMS_PLAT(g_host_paused) &&
                      field("starts") == starts + 1 && !field("delivered"),
                      "failed start consumes only the old request and never retries itself");
                invoke("requestResume");
                service();
            }
        }
    }
    service();
    check(VMS_EXEC(g_midlet_state) == MidletState::Active &&
          !VMS_PLAT(g_audio).paused() && !VMS_PLAT(g_host_paused) &&
          !VMS_EXEC(g_game_clock).paused && !VMS_EXEC(g_midlet_resume) &&
          field("starts") == starts + int(paused) + int(mode == "host-retry") && field("shows") == 1 + int(paused) &&
          field("delivered") == int(paused) && !field("paused") &&
          !field("callbacksWhilePaused"), "exactly one legal resume and queued callback");
    const auto frame = VMS_PLAT(g_audio).capture().front().frame;
    VMS_PLAT(g_audio).render(nullptr, 480);
    check(VMS_PLAT(g_audio).capture().front().frame != frame, "resumed PCM player actually advances");
    expect_input(true);
    check(contents(file) == saved, "resuming is not a write");

    // A later ordinary save must not inherit the pause marker or lose key handling.
    save();
    const auto next = contents(file);
    check(std::filesystem::exists(file) && !std::filesystem::exists(file + ".previous") &&
          !std::filesystem::exists(file + ".tmp"), "commit after journal recovery");
    reload(game, suite, !l3);
    expect_input(true);
    check(VMS_EXEC(g_midlet_state) == MidletState::Active &&
          !VMS_PLAT(g_audio).paused() && field("starts") == starts + int(paused) + int(mode == "host-retry") &&
          !field("callbacksWhilePaused") && field("delivered") == int(paused) &&
          contents(file) == next, "live resave remains live on opposite route");
    std::cout << "PASS checks=" << checks << " starts=" << field("starts")
              << " callbacks_while_paused=" << field("callbacksWhilePaused")
              << " serial=" << field("delivered") << std::endl;
    stop_thread(2, "probe_done", true);
    native_prep_runtime::shutdown();
    p7::pool().shutdown();
    log_shutdown();
    return 0;
}
