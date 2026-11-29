#pragma once
#include "host_menu.h"

namespace host_display_menu {

enum class Action { None, Search, Inherit, Canvas, Rotation, Back, Manage, DeleteGame, DeleteInstant, Rename, StartupCompat };

struct Model {
    bool open = false;
    int selection = 0;
    void begin() { open = true; selection = 0; }
    void move(int direction) {
        if (open) selection = menu_actions::move(selection,direction>0?1:direction<0?-1:0,6);
    }
    Action selected() const {
        constexpr Action actions[] = {Action::Search, Action::Rename, Action::Inherit, Action::DeleteGame, Action::DeleteInstant, Action::StartupCompat};
        return open && selection >= 0 && selection < 6 ? actions[selection] : Action::None;
    }
};

inline void render(uint32_t* frame, size_t pitch, const Model& model,
                   const host_menu::Settings& settings, const host_menu::Text& text,
                   const host_menu::CenteredText& centered = {}) {
    if (!frame || pitch < size_t(host_menu::width) || !model.open) return;
    (void)centered;
    (void)settings;
    using host_menu::color;
    using host_menu::rect;
    rect(frame, pitch, 316, 190, 648, 450, color(0xe4e9ee));
    rect(frame, pitch, 320, 194, 640, 442, color(0xffffff));
    const auto ink = color(0x26313e), muted = color(0x718094), accent = color(0xc81e41);
    if (text) text(354, 216, "更多设置", ink, 26, 572);
    const char* names[] = {"搜索游戏", "重命名", "继承存档", "删除游戏", "删除即时存档", "兼容启动（本次）"};
    for (int row = 0; row < 6; ++row) {
        const int y = 264 + row * 48;
        const bool selected = row == model.selection;
        rect(frame,pitch,350,y,580,42,color(selected?0xffe7ed:0xf2f4f7));
        if (!text) continue;
        text(368, y + 9, names[row], selected?accent:ink, 23, 260);
    }
    if (text) text(354, 594, "A 确认    B 返回", muted, 18, 572);
}

} // namespace host_display_menu
