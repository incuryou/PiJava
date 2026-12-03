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

} // namespace host_ui
