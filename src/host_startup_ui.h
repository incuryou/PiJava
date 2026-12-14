#pragma once
#include "host_menu.h"
#include "host_menu_motion.h"
#include "host_midlet_choices.h"
#include "compat_start_date.h"
#include "startup_advice.h"

// Host UI intent only. No persisted policy and no game/VM state is modified.
namespace host_startup_ui {
struct Confirmation {
    bool open=false;
    bool choosing_mode=false;
    std::string path,label,identity,reason;
    std::vector<host_midlet::Choice> applications;
    int application=0;
    startup_advice::Mode advice=startup_advice::Mode::None;
    bool begin(const std::string& selected_path,const std::string& selected_label) {
        cancel();if(selected_path.empty())return false;
        path=selected_path;label=selected_label;open=true;return true;
    }
    void recommend(const std::string& selected_path,const std::string& selected_label,
                   const std::string& sha,startup_advice::Mode mode) {
        if(begin(selected_path,selected_label)){identity=sha;advice=mode;choosing_mode=true;}
    }
    void cancel(){open=false;choosing_mode=false;path.clear();label.clear();identity.clear();reason.clear();advice=startup_advice::Mode::None;applications.clear();application=0;}
    void move_application(int direction) {
        if(applications.size()>1)application=menu_actions::move(application,direction,int(applications.size()));
    }
    const host_midlet::Choice* selected_application() const {
        return applications.size()>1&&application>=0&&size_t(application)<applications.size()
            ?&applications[size_t(application)]:nullptr;
    }
    bool consume(std::string& selected_path,std::string& selected_label) {
        if(!open)return false;
        selected_path=path;selected_label=label;cancel();return true;
    }
};
inline void render_retry_confirmation(uint32_t* frame,size_t pitch,const Confirmation& intent,const host_menu::Text& text) {
    if(!frame||pitch<size_t(host_menu::width)||!intent.open)return;
    using host_menu::rect;using host_menu::color;
    rect(frame,pitch,196,162,888,438,color(0xe4e9ee));
    rect(frame,pitch,200,166,880,430,color(0xffffff));
    if(!text)return;
    const auto ink=color(0x26313e),warning=color(0xc81e41),muted=color(0x718094);
    if(intent.choosing_mode){
        text(236,194,"普通运行未完成",warning,28,808);
        text(236,248,intent.label,ink,24,808);
        text(236,306,intent.reason,ink,23,808);
        text(236,362,"可选择兼容模式重新启动。",ink,23,808);
        if(intent.advice==startup_advice::Mode::Caution)
            text(236,412,"此版本在兼容模式下能否正常游玩，尚未验证。",muted,21,808);
        text(236,536,"A 选择兼容模式    B 返回列表",ink,23,808);
        return;
    }
    text(236,194,"兼容启动（本次）",warning,28,808);
    text(236,248,intent.label,ink,24,808);
    text(236,306,intent.advice==startup_advice::Mode::Fixed?
        std::string("本次自动使用  ")+compat_start_date::label+"（北京时间）":
        "模拟器会自动应用本次启动所需的兼容设置。",ink,23,808);
    text(236,354,"启动回调未返回时，可能无法安全退出。",warning,23,808);
    text(236,402,"不能强制取消或保证保存；不适用于读档。",ink,23,808);
    text(236,450,"不修改游戏文件。游戏自身仍可能写入存档，无法保证回滚。",muted,21,808);
    text(236,536,"A 确认启动    B 返回上一步",ink,23,808);
}
inline void render_confirmation(uint32_t* frame, size_t pitch, const Confirmation& intent,
                                const host_menu::Text& text, const host_menu::CenteredText& centered = {},
                                const host_menu::dialog::Game& game = {}) {
    if (!frame || pitch < size_t(host_menu::width) || !intent.open) return;
    if (intent.choosing_mode || !intent.reason.empty()) {
        render_retry_confirmation(frame, pitch, intent, text);
        return;
    }
    using namespace host_menu::dialog;
    const Panel panel{frame, pitch, text, centered};
    const auto& target = game.label.empty() ? Game{intent.label, {}, {}} : game;
    const auto warning = host_menu::color(0x894038);

    panel.begin("兼容启动（本次）");
    const bool multiple = intent.selected_application()!=nullptr;
    if (multiple) {
        constexpr int rows = 4;
        const int count = int(intent.applications.size());
        const int first = intent.application / rows * rows;
        panel.caption(122, 179, "选择应用", 23, 360);
        panel.caption(602, 183, std::to_string(first / rows + 1) + " / " +
                      std::to_string((count - 1) / rows + 1) + " 页", 17, 150, muted);
        const auto row_y = [](int row) { return 215 + row * 53; };
        if (intent.application >= first && intent.application < count)
            panel.highlight(row_y(intent.application - first) + host_menu_motion::offset(host_menu_motion::Lane::Startup), 48);
        for (int row = 0; row < rows && first + row < count; ++row) {
            const int index = first + row, y = row_y(row);
            const auto& app = intent.applications[index];
            const bool selected = index == intent.application;
            host_menu::rounded(frame, pitch, 141, y + 8, 42, 32, 6,
                               host_menu::color(selected ? 0xefe1df : 0xedf0ef));
            panel.caption(150, y + 13, std::to_string(app.number), 17, 32, selected ? selected_ink : muted);
            panel.caption(198, y + 11, fit_title(app.label, 22, 534), 22, 534, selected ? selected_ink : ink);
        }
        panel.caption(124, 451, intent.advice==startup_advice::Mode::Fixed?
                      std::string("本次自动使用 ")+compat_start_date::label+"（北京时间）":
                      "选中的应用将使用本次兼容设置。", 19, 625, muted);
        panel.caption(124, 481, "应用仍可能写入这个套件的游戏内存档。", 19, 625, muted);
        panel.caption(124, 531, "启动回调未返回时，可能无法安全退出。", 18, 625, warning);
        panel.right_card("应用套件", Glyph::Library, target, std::to_string(count) + " 个可用应用",
                         {"上下选择要运行的入口。"});
    } else {
        host_menu::rounded(frame, pitch, 124, 184, 62, 62, 13, host_menu::color(0xf1f3ef));
        panel.glyph(143, 203, Glyph::Run, host_menu::color(0x566b62));
        panel.caption(124, 270, "为这次启动应用兼容设置", 30, 625);
        panel.caption(124, 336, intent.advice == startup_advice::Mode::Fixed ?
                      std::string("本次自动使用 ") + compat_start_date::label + "（北京时间）" :
                      "模拟器会自动应用本次启动所需的兼容设置。", 20, 625, muted);
        panel.caption(124, 375, "本次设置不适用于读取即时存档。", 20, 625, muted);
        host_menu::rect(frame, pitch, 124, 448, 619, 1, line);
        panel.glyph(124, 477, Glyph::Warning, warning);
        panel.caption(161, 479, "启动回调未返回时，可能无法安全退出。", 18, 581, warning);
        panel.caption(161, 511, "游戏仍可能写入存档，无法保证回滚。", 18, 581, warning);
        panel.right_card("当前游戏", Glyph::Game, target, "启动当前游戏", {"将启动游戏的主程序。"});
    }
    panel.footer("确认启动", "取消");
}
inline void render_pending(uint32_t* frame,size_t pitch,bool starting,bool exit_pending,const host_menu::Text& text) {
    if(!frame||pitch<size_t(host_menu::width)||(!starting&&!exit_pending))return;
    host_menu::rect(frame,pitch,0,0,1280,70,host_menu::color(0x26313e));
    if(!text)return;
    text(24,8,exit_pending?"退出请求待完成：尚未安全退出":"兼容启动中：回调尚未完成（画面不代表启动完成）",host_menu::color(0xffffff),22,1232);
    text(24,39,exit_pending?"可继续必要输入；回调不返回时可能无法退出，不能强制取消或即时存档":"可尝试游戏按键；L3 打开设置，启动期间不能保存或编辑数据",host_menu::color(0xe4e9ee),19,1232);
}
} // namespace host_startup_ui
