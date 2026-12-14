#pragma once
#include "host_menu.h"
#include "host_menu_motion.h"

namespace host_display_menu {

enum class Action { None, Search, Inherit, Canvas, Rotation, Back, Manage, DeleteGame, DeleteInstant, Rename, StartupCompat };

struct Item {
    Action action;
    const char* label;
    host_menu::dialog::Glyph icon;
    const char* heading;
    const char* description;
    const char* detail;
    const char* confirm;
};

using host_menu::dialog::Glyph;
inline constexpr Item options[] = {
    {Action::Search, "搜索游戏", Glyph::Search, "按名称搜索",
     "可输入中文或英文名称。", "留空可清除当前搜索。", "输入名称"},
    {Action::Rename, "重命名", Glyph::Rename, "更改列表显示名",
     "输入新的游戏名称。", "留空可恢复自动名称。", "输入名称"},
    {Action::Inherit, "继承存档", Glyph::Transfer, "接收游戏内存档",
     "选择有存档的来源游戏，", "再确认要导入的存档。", "选择来源"},
    {Action::DeleteGame, "删除游戏", Glyph::Trash, "移除游戏文件",
     "下一步显示要删除的 JAR，", "确认后才会删除。", "查看确认"},
    {Action::DeleteInstant, "删除即时存档", Glyph::Save, "移除即时存档",
     "下一步确认是否删除", "这款游戏的即时存档。", "查看确认"},
    {Action::Canvas, "游戏画布", Glyph::Game, "游戏原始宽高",
     "按原始宽高输入，如 640x360。", "输入 0 恢复自动，下次启动生效。", "设置尺寸"},
    {Action::StartupCompat, "兼容启动（本次）", Glyph::Run, "仅对本次生效",
     "多应用 JAR 可在启动前", "选择要运行的应用。", "查看选项"},
};
inline constexpr int option_count = sizeof(options) / sizeof(options[0]);

struct Model {
    bool open = false;
    int selection = 0;
    void begin() { open = true; selection = 0; }
    void move(int direction) {
        if (open) selection = menu_actions::move(selection, direction > 0 ? 1 : direction < 0 ? -1 : 0, option_count);
    }
    void reopen(Action action) {
        for (int i = 0; i < option_count; ++i) {
            if (options[i].action == action) {
                open = true;
                selection = i;
                return;
            }
        }
    }
    const Item* current() const {
        return open && selection >= 0 && selection < option_count ? &options[selection] : nullptr;
    }
    Action selected() const {
        const auto* item = current();
        return item ? item->action : Action::None;
    }
};

inline void render(uint32_t* frame, size_t pitch, const Model& model,
                   const host_menu::Settings&, const host_menu::Text& text,
                   const host_menu::CenteredText& centered = {},
                   const host_menu::dialog::Game& game = {}, int game_count = 0) {
    const Item* item = model.current();
    if (!frame || pitch < size_t(host_menu::width) || !item) return;
    using namespace host_menu::dialog;
    const Panel panel{frame, pitch, text, centered};
    panel.begin("更多设置", false);
    panel.caption(120, 173, "选择操作", 22, 630);
    // Keep dividers below the moving fill, and every label and icon above it.
    const auto row_y = [](int row) { return 207 + row * 49; };
    for (int row = 1; row < option_count; ++row)
        if (row != model.selection && row - 1 != model.selection)
            host_menu::rect(frame, pitch, 134, row_y(row) - 3, 621, 1, line);
    panel.highlight(row_y(model.selection) + host_menu_motion::offset(host_menu_motion::Lane::More), 45, false);
    for (int row = 0; row < option_count; ++row) {
        const int y = row_y(row);
        const auto& option = options[row];
        const bool selected = row == model.selection;
        if (selected) panel.stroke(731, y + 13, {{3,3},{10,9},{3,15}}, host_menu::action_red);
        panel.glyph(140, y + 11, option.icon, selected ? selected_ink : host_menu::color(0x52615f));
        panel.caption(186, y + 11, option.label, 22, 529, selected ? selected_ink : ink);
    }
    const bool search = item->action == Action::Search;
    const Game library{"全部游戏", std::to_string(game_count) + " 款游戏", {}};
    if (search)
        panel.right_card("搜索范围", Glyph::Library, library, item->heading, {item->description, item->detail});
    else if (!game.label.empty())
        panel.right_card("当前游戏", Glyph::Game, game, item->heading, {item->description, item->detail});
    else
        panel.right_card("当前游戏", Glyph::Game, game, "先选择一款游戏", {});
    panel.footer(search || !game.label.empty() ? item->confirm : "", "返回");
}

} // namespace host_display_menu
