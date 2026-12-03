#pragma once
#include "host_menu.h"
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
        return applications.size()>1?&applications[application]:nullptr;
    }
    bool consume(std::string& selected_path,std::string& selected_label) {
        if(!open)return false;
        selected_path=path;selected_label=label;cancel();return true;
    }
};
inline void render_confirmation(uint32_t* frame,size_t pitch,const Confirmation& intent,const host_menu::Text& text) {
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
    if(intent.applications.size()>1){
        constexpr int rows=4;
        const int first=intent.application/rows*rows;
        for(int row=0;row<rows && first+row<int(intent.applications.size());++row){
            const int index=first+row,y=290+row*43;
            const auto& app=intent.applications[index];
            const bool selected=index==intent.application;
            rect(frame,pitch,232,y,816,38,color(selected?0xffe7ed:0xf2f4f7));
            text(246,y+8,std::to_string(app.number)+"  "+app.label,selected?warning:ink,21,786);
        }
        text(236,475,"本次应用兼容设置。启动回调未返回时，可能无法安全退出。",warning,20,808);
        text(236,508,"不修改游戏文件。应用仍可能写入本套件的正常存档。",muted,20,808);
        text(236,550,"上下 选择应用    A 确认启动    B 取消",ink,23,808);
        return;
    }
    text(236,306,intent.advice==startup_advice::Mode::Fixed?
        std::string("本次自动使用  ")+compat_start_date::label+"（北京时间）":
        "模拟器会自动应用本次启动所需的兼容设置。",ink,23,808);
    text(236,354,"启动回调未返回时，可能无法安全退出。",warning,23,808);
    text(236,402,"不能强制取消或保证保存；不适用于读档。",ink,23,808);
    text(236,450,"不修改游戏文件。游戏自身仍可能写入存档，无法保证回滚。",muted,21,808);
    text(236,536,intent.reason.empty()?
         "A 确认启动    B 取消":"A 确认启动    B 返回上一步",ink,23,808);
}
inline void render_pending(uint32_t* frame,size_t pitch,bool starting,bool exit_pending,const host_menu::Text& text) {
    if(!frame||pitch<size_t(host_menu::width)||(!starting&&!exit_pending))return;
    host_menu::rect(frame,pitch,0,0,1280,70,host_menu::color(0x26313e));
    if(!text)return;
    text(24,8,exit_pending?"退出请求待完成：尚未安全退出":"兼容启动中：回调尚未完成（画面不代表启动完成）",host_menu::color(0xffffff),22,1232);
    text(24,39,exit_pending?"可继续必要输入；回调不返回时可能无法退出，不能强制取消或即时存档":"可尝试游戏按键；L3 打开设置，启动期间不能保存或编辑数据",host_menu::color(0xe4e9ee),19,1232);
}
} // namespace host_startup_ui
