#pragma once
#include "chapter_save_discovery.h"
#include "host_menu.h"
#include "host_menu_motion.h"

namespace chapter_ui {
enum class Action { Up, Down, PreviousPage, NextPage, First, Last, Confirm, Back, SearchUnmatched };
enum class Event { None, Retry, Prepare, Import };

struct State {
    bool open = false, checking = false, scan_failed = false, confirming = false, busy = false;
    bool scan_requested = false, search_unmatched = false, search_available = false;
    int selected = 0;
    std::string target_path, target_label, source_id, target_id, discovered_target_id, note;
    std::vector<Entry> sources;
    std::vector<std::string> icon_page;
    TargetStores target_stores = TargetStores::Unknown;
    size_t stores = 0, rejected = 0;
    static constexpr int rows = 6;

    void begin(const std::string& path, const std::string& label) {
        *this = State{};
        target_path = path;
        target_label = label;
        open = checking = !path.empty();
    }
    template<class Entries>
    bool begin(const Entries& items, int target) {
        if (target < 0 || size_t(target) >= items.size()) return false;
        begin(items[target].path, items[target].label);
        return open;
    }
    void publish(Discovery result) {
        if (!open || !checking || confirming) return;
        checking = !result.complete;
        scan_failed = !result.error.empty();
        search_available = result.search_available;
        if (!sources.empty()) {
            const auto& focus = sources[selected].identity;
            const auto row = std::find_if(result.sources.begin(), result.sources.end(),
                                           [&](const Entry& entry) { return entry.identity == focus; });
            if (row != result.sources.end()) selected = int(row - result.sources.begin());
            else selected = std::max(0, std::min(selected, int(result.sources.size()) - 1));
        }
        sources = std::move(result.sources);
        discovered_target_id = std::move(result.target_id);
        target_stores = result.target_stores;
        rejected = result.rejected;
        note = std::move(result.error);
    }
    Event act(Action action) {
        if (!open || busy) return Event::None;
        if (action == Action::Back) {
            if (confirming) {
                confirming = false;
                source_id.clear();
                target_id.clear();
            } else open = false;
            return Event::None;
        }
        if (action == Action::SearchUnmatched) {
            if (!confirming && !checking && search_available) {
                search_unmatched = checking = true;
                search_available = scan_requested = false;
                note.clear();
            }
            return Event::None;
        }
        if (action == Action::Confirm) {
            if (scan_failed) return Event::Retry;
            if (sources.empty()) return Event::None;
            return confirming ? Event::Import : Event::Prepare;
        }
        if (!confirming && !sources.empty()) {
            if (action == Action::Up || action == Action::Down)
                selected = menu_actions::move(selected, action == Action::Down ? 1 : -1, int(sources.size()));
            else if (action == Action::First) selected = 0;
            else if (action == Action::Last) selected = int(sources.size()) - 1;
            else selected = menu_actions::page(selected, action == Action::NextPage ? 1 : -1,
                                               int(sources.size()), rows);
            note.clear();
        }
        return Event::None;
    }
    bool update_icon_page() {
        if (!open) return false;
        const size_t first = confirming ? size_t(selected) : size_t(selected / rows * rows);
        const size_t count = first < sources.size() ? std::min(sources.size() - first, size_t(confirming ? 1 : rows)) : 0;
        bool same = icon_page.size() == count + 1 && icon_page.front() == target_path;
        for (size_t i = 0; i < count && same; ++i)
            same = icon_page[i + 1] == sources[first + i].path;
        if (same) return false;
        icon_page.clear();
        icon_page.push_back(target_path);
        for (size_t i = 0; i < count; ++i) icon_page.push_back(sources[first + i].path);
        return true;
    }
    bool prepare(const std::string& root, std::string& error) {
        if (!open || selected < 0 || selected >= int(sources.size())) return false;
        const auto& source = sources[selected];
        source_id = chapter_save::jar_identity(source.path);
        target_id = chapter_save::jar_identity(target_path);
        if (source_id.empty() || target_id.empty()) {
            error = "无法读取来源或目标 JAR";
            return false;
        }
        if (source_id != source.identity || target_id != discovered_target_id || source_id == target_id) {
            error = "游戏文件已变化，请返回后重新查找";
            return false;
        }
        std::vector<chapter_save::Store> found;
        if (!chapter_save::inspect(root, source_id, found, error)) return false;
        stores = found.size();
        confirming = true;
        return true;
    }
    chapter_save::Result execute(const std::string& root) {
        chapter_save::Result result;
        if (!open || !confirming) {
            result.error = "请先选择来源并确认";
            return result;
        }
        // Re-read both identities. A replacement after confirmation cannot
        // redirect the transaction to another game.
        if (chapter_save::jar_identity(sources[selected].path) != source_id ||
            chapter_save::jar_identity(target_path) != target_id)
            result.error = "游戏文件已变化，请返回后重新查找";
        else result = chapter_save::import_stores(root, source_id, target_id);
        confirming = busy = false;
        open = !result.ok;
        note = result.error;
        return result;
    }
};

using Icon = std::function<game_icons::Ptr(const std::string&)>;

inline void render(uint32_t* frame, size_t pitch, const State& state, const host_menu::Text& text,
                   const host_menu::CenteredText& centered = {}, const host_menu::dialog::Game& game = {},
                   const Icon& get_icon = {}) {
    if (!frame || pitch < size_t(host_menu::width) || !state.open) return;
    using namespace host_menu::dialog;
    using host_menu::color;
    const Panel panel{frame, pitch, text, centered};
    const auto& target = game.label.empty() ? Game{state.target_label, {}, {}} : game;
    const char* target_summary = state.target_stores == TargetStores::Present ? "已有游戏内存档" :
                                 state.target_stores == TargetStores::Empty ? "首次接收存档" : "目标存档状态待确认";
    if (state.confirming) {
        panel.begin(state.busy ? "正在继承存档" : "确认继承");
        const auto& source = state.sources[state.selected];
        const auto block = [&](int x, const char* heading, const std::string& label,
                               const std::string& detail, const game_icons::Ptr& icon, bool destination) {
            host_menu::rounded(frame, pitch, x, 181, 477, 197, 11, color(destination ? 0xf7f1ed : 0xf4f6f5));
            panel.glyph(x + 23, 201, destination ? Glyph::Save : Glyph::Game, color(destination ? 0x79594e : 0x4d695f));
            panel.caption(x + 59, 201, heading, 19, 393, muted);
            host_menu::game_icon(frame, pitch, x + 26, 259, icon);
            const size_t split = title_break(label, 24, 353);
            panel.caption(x + 93, split < label.size() ? 248 : 266, label.substr(0, split), 24, 353);
            if (split < label.size())
                panel.caption(x + 93, 277, fit_title(label.substr(split), 21, 353), 21, 353);
            panel.caption(x + 26, 338, detail, 18, 424, muted);
        };
        block(120, "来源游戏", source.label, "将导入 " + std::to_string(state.stores) + " 个存档库",
              get_icon ? get_icon(source.path) : game_icons::Ptr{}, false);
        block(686, "目标游戏", target.label, target_summary, target.icon, true);
        host_menu::rounded(frame, pitch, 615, 252, 52, 52, 26, color(0xf2f3f1));
        panel.stroke(628, 263, {{3,13},{22,13},{16,7}}, host_menu::action_red);
        panel.stroke(628, 263, {{22,13},{16,19}}, host_menu::action_red);
        if (state.busy) {
            panel.caption(129, 427, "正在复制并校验存档，请稍候…", 25, 1020);
            panel.caption(129, 476, "完成后会返回游戏列表。", 19, 1020, muted);
        } else {
            panel.caption(129, 416, state.target_stores == TargetStores::Empty ?
                          "将来源存档写入目标游戏" : "备份目标原有进度后再整体替换", 25, 1020);
            panel.caption(129, 468, "只有存档格式兼容的章节才能读取进度。", 20, 1020, muted);
            panel.caption(129, 506, "完成后按 A 开始目标游戏。继续旧即时存档会恢复旧进度。", 18, 1020, muted);
            panel.footer("确认继承", "返回选择");
        }
        return;
    }

    panel.begin("继承存档");
    panel.caption(120, 175, "有存档的来源游戏", 23, 475);
    panel.right_card("目标游戏", Glyph::Save, target, target_summary,
                     {"确认继承后会先备份原有进度。"});
    if (state.sources.empty()) {
        const bool failed = state.scan_failed;
        host_menu::rounded(frame, pitch, 406, 269, 66, 66, 16, failed ? focus : color(0xf1f3f2));
        panel.glyph(427, 290, failed ? Glyph::Warning : state.checking ? Glyph::Search : Glyph::Library,
                    failed ? selected_ink : muted);
        const std::string message = state.checking ? "正在查找游戏内存档" :
                                    failed ? state.note :
                                    state.search_available ? "暂未匹配到来源游戏" : "没有可选的来源游戏";
        const char* detail = state.checking ? (state.search_unmatched ? "正在补查未匹配的旧存档。" : "正在核对已有记录。") :
                             failed ? "请检查 SD 卡后重试。" :
                             state.search_available ? "还有旧存档待关联到已安装的游戏。" :
                             "在其他游戏里保存一次进度，再打开此页。";
        const auto center = [&](int y, const std::string& label, uint32_t tint, int px) {
            if (centered) centered(439, y, label, tint, px, 620);
            else panel.caption(439 - host_menu::text_advance(label, px) / 2, y - px / 2, label, px, 620, tint);
        };
        center(376, message, ink, 25);
        center(426, detail, muted, 18);
        if (!state.checking && !failed) center(461, "即时存档（.sav）不参与继承。", muted, 17);
    } else {
        const int count = int(state.sources.size());
        const int first = state.selected / State::rows * State::rows;
        std::string count_text = std::to_string(count) + " 款";
        if (count > State::rows)
            count_text += "  ·  " + std::to_string(first / State::rows + 1) + " / " +
                          std::to_string((count - 1) / State::rows + 1) + " 页";
        panel.caption(568, 181, count_text, 17, 187, muted);
        const int end = std::min(first + State::rows, count);
        const auto row_y = [first](int i) { return 215 + (i - first) * 52; };
        for (int i = first + 1; i < end; ++i)
            if (i != state.selected && i - 1 != state.selected)
                host_menu::rect(frame, pitch, 134, row_y(i) - 2, 621, 1, line);
        if (state.selected >= first && state.selected < end)
            panel.highlight(row_y(state.selected) + host_menu_motion::offset(host_menu_motion::Lane::Chapter), 48);
        for (int i = first; i < end; ++i) {
            const auto& source = state.sources[i];
            const int y = row_y(i);
            const bool selected = i == state.selected;
            host_menu::game_icon(frame, pitch, 140, y + 4,
                                 get_icon ? get_icon(source.path) : game_icons::Ptr{});
            panel.caption(193, y + 11, fit_title(source.label, 21, 360), 21, 360, selected ? selected_ink : ink);
            panel.caption(578, y + 13, std::to_string(source.stores) + " 个存档库",
                          17, 146, selected ? selected_ink : muted);
            if (selected) panel.stroke(732, y + 15, {{3,3},{10,9},{3,15}}, host_menu::action_red);
        }
    }
    if (!state.note.empty() && !state.scan_failed)
        panel.caption(120, 550, fit_title(state.note, 17, 642), 17, 642, selected_ink);
    else if (state.checking && !state.sources.empty())
        panel.caption(120, 550, "正在核对其余存档，可先选择已显示的来源。", 17, 642, muted);
    else if (state.rejected)
        panel.caption(120, 550, std::to_string(state.rejected) + " 组存档未通过校验", 17, 642, muted);
    else if (!state.sources.empty())
        panel.caption(120, 550, "请选择存档格式兼容的章节。", 17, 642, muted);
    const bool paging = state.sources.size() > State::rows;
    panel.footer(state.scan_failed ? "重试" : state.sources.empty() ? "" : "下一步", "返回", paging);
    if (state.search_available) {
        const std::string label = "查找旧存档";
        host_menu::action_button(frame, pitch, paging ? 246 : 110, 606, host_menu::action_width(label),
                                 'X', label, false, text, centered);
    }
}
}  // namespace chapter_ui
