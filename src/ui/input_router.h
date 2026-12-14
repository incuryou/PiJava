#pragma once
// Unified host UI input barrier & modal priority router.
// Enforces AGENTS.md §7 zero-directional-leak across all surface transitions:
// Main Menu <-> Modals <-> Game <-> L3 <-> ExitSheet <-> Applet Focus.
#include <cstdint>

namespace host_ui {

enum class ActiveModal : uint8_t {
    None = 0,
    StartupConfirmation = 1,
    DisplayMenu = 2,
    MenuDelete = 3,
    ChapterImport = 4,
    ImportPrompt = 5,
    L3Menu = 6,
    ExitSheet = 7
};

// Priority arbitration matching Switch host modal order.
inline ActiveModal active_modal(bool in_game, bool startup_confirm, bool display_menu,
                                bool menu_delete, bool chapter_import, bool import_prompt,
                                bool l3_open, bool exit_sheet) {
    if (!in_game) {
        if (startup_confirm) return ActiveModal::StartupConfirmation;
        if (display_menu) return ActiveModal::DisplayMenu;
        if (menu_delete) return ActiveModal::MenuDelete;
        if (chapter_import) return ActiveModal::ChapterImport;
        if (import_prompt) return ActiveModal::ImportPrompt;
        return ActiveModal::None;
    }
    if (l3_open) return ActiveModal::L3Menu;
    if (exit_sheet) return ActiveModal::ExitSheet;
    return ActiveModal::None;
}

// Bitmask latch that suppresses held buttons across surface/focus transitions
// until physically released, preventing button leak into newly opened/resumed views.
struct InputBarrier {
    uint64_t blocked_mask = 0;

    void block_all() { blocked_mask = ~uint64_t(0); }
    void block_held(uint64_t held) { blocked_mask |= held; }
    void clear() { blocked_mask = 0; }

    void filter(uint64_t& down, uint64_t& held) {
        blocked_mask &= held;
        down &= ~blocked_mask;
        held &= ~blocked_mask;
    }

    bool blocking() const { return blocked_mask != 0; }
};

// Host thread only. libnx compares the latest HID sample with the LAST
// padUpdate, which may precede a whole system keyboard or HOME session.
// Ignore the first returned contact and keep only its buttons masked until
// individually released. Between sampled views block only the previous hold:
// a genuinely new press in the new view must still be accepted.
struct SurfaceInput {
    InputBarrier keys;
    ActiveModal last=ActiveModal::None;
    uint64_t previous=0;
    bool game=false,first=false;
    uint64_t raw_press=0;

    void resume(){keys.block_all();first=true;raw_press=0;}
    bool sample(bool playing,ActiveModal modal,uint64_t& down,uint64_t& held,bool touching=false) {
        // Capture the entire aggregate edge before any barrier can hide a
        // chord. Focus return, touch and a repeated hold are not fresh presses.
        raw_press=(first||touching||(down&previous))?0:down;
        if(playing!=game||modal!=last)keys.block_held(previous);
        previous=held;game=playing;last=modal;
        keys.filter(down,held);
        const bool returned=first;first=false;
        return returned;
    }

    // After sample(), previous is this tick's unfiltered pad hold. Require
    // both raw and routed input to agree; never re-enable a swallowed edge.
    bool isolated_press(uint64_t button,uint64_t down,uint64_t held) const {
        return button && raw_press==button && previous==button && down==button && held==button;
    }
};
inline SurfaceInput surface_input;

} // namespace host_ui
