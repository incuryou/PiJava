#pragma once
// Single unified host UI lifecycle reset & retirement coordinator.
// Eliminates duplicated, divergence-prone state resets across:
//   - Normal game exit
//   - Fatal setjmp/longjmp exception recovery
//   - Failed instant-reload recovery
//   - Clean application shutdown
#include "io_commit_hook.h"
#include "input_router.h"
#include <cstdint>

namespace host_ui {

enum class ResetReason : uint8_t {
    NormalExit = 0,
    FatalRecovery = 1,
    ReloadCancelledOrFailed = 2,
    AppShutdown = 3
};

struct RetirementCounters {
    uint64_t normal_exits = 0;
    uint64_t fatal_recoveries = 0;
    uint64_t reload_resets = 0;
    uint64_t shutdowns = 0;
};

struct RuntimeCoordinator {
    RetirementCounters counters{};

    // Executes ordered teardown of all transient host UI / L3 / modal / async I/O
    // states via caller-supplied state references so this module stays decoupled
    // from Switch SDK globals and remains 100% unit-testable on desktop hosts.
    template <class KeymapEd, class DataEd, class DataSess, class KeymapTrack,
              class ChapterUi, class DisplayMenu, class MenuDelete,
              class StartupConfirm, class RepeatState, class ReloadReq>
    void reset_for_retirement(ResetReason reason,
                              KeymapEd& keymap_editor,
                              DataEd& data_editor,
                              DataSess& data_session,
                              KeymapTrack& keymap_tracker,
                              ChapterUi& chapter_import,
                              DisplayMenu& display_menu,
                              MenuDelete& menu_delete,
                              StartupConfirm& startup_confirm,
                              RepeatState& menu_repeat,
                              ReloadReq& instant_reload,
                              bool& exit_sheet,
                              bool& sheet_paused_here,
                              uint64_t& sheet_swallow,
                              bool& switch_exit_requested,
                              bool& import_prompt) {
        // 1. Cancel any pending P0 reload preflight & flush all debounced P1 config writes
        //    BEFORE retiring so user edits in L3 are never silently lost on crash/exit.
        if (auto cancel_p0 = host_io_hook::cancel_reload_p0()) cancel_p0();
        host_io_hook::l3_session().clear();
        host_io_hook::flush_p1();

        // 2. Close every L3 & main-menu modal cleanly.
        keymap_editor.open = false;
        data_editor.open = false;
        data_session.reset();
        keymap_tracker.clear();
        chapter_import = ChapterUi{};
        display_menu.open = false;
        menu_delete.open = false;
        startup_confirm.cancel();
        instant_reload.cancel();
        menu_repeat.reset();

        // 3. Clear exit-sheet & retirement latches.
        exit_sheet = false;
        sheet_paused_here = false;
        sheet_swallow = 0;
        switch_exit_requested = false;
        import_prompt = false;

        switch (reason) {
        case ResetReason::NormalExit: ++counters.normal_exits; break;
        case ResetReason::FatalRecovery: ++counters.fatal_recoveries; break;
        case ResetReason::ReloadCancelledOrFailed: ++counters.reload_resets; break;
        case ResetReason::AppShutdown: ++counters.shutdowns; break;
        }
    }
};

} // namespace host_ui
