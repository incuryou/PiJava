#pragma once
// Launcher-only input and deletion state; never part of a Java save.
#include "ui/input_router.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace menu_actions {
inline int move(int selected,int direction,int count) {
    if(count<=0)return 0;
    const auto base=std::clamp(selected,0,count-1);
    const int64_t shifted=(int64_t(base)+direction)%count;
    return int(shifted<0?shifted+count:shifted);
}
// Keep the selected row when changing pages; a short final page clamps it.
inline int page(int selected,int direction,int count,int rows) {
    if(count<=0||rows<=0)return 0;
    selected=std::max(0,std::min(selected,count-1));
    const int pages=(count-1)/rows+1;
    const int next=move(selected/rows,direction,pages);
    return int(std::min(int64_t(next)*rows+selected%rows,int64_t(count-1)));
}
struct Repeat {
    static constexpr int64_t double_tap_window_ms=320;
    int direction=0;int64_t next=0;bool browsing=false,blocked=false;
    // Double-tap L/R detector for game lists: survives clean button release,
    // cleared on reset()/block()/hold-repeat/other-button/timeout.
    int tap_dir=0;int64_t tap_ms=-1;bool tap_released=false,tap_held_repeat=false;
    void reset(){*this=Repeat{};}
    void block(){reset();blocked=true;}
    void cancel_double_tap(){tap_dir=0;tap_ms=-1;tap_released=false;tap_held_repeat=false;}
    int update(int held,int64_t now,bool any_held=false) {
        if(blocked){if(!held&&!any_held){direction=0;next=0;browsing=false;blocked=false;}return 0;}
        if(!held){
            if(tap_dir!=0&&!any_held){
                if(tap_held_repeat)cancel_double_tap();
                else tap_released=true;
            }
            direction=0;next=0;browsing=false;blocked=false;
            return 0;
        }
        if(held!=direction){direction=held;next=now+300;browsing=false;return held;}
        if(now<next)return 0;
        next=now+80;browsing=true;
        if(tap_dir!=0)tap_held_repeat=true;
        return held;
    }
    int detect_lr_double_tap(bool l_down,bool r_down,bool other_down,bool l_held,bool r_held,bool other_held,int64_t now) {
        if(blocked){cancel_double_tap();return 0;}
        // Only double-tap L (jump to head) is active; R remains normal page-down.
        if(r_down||r_held||other_down||other_held){cancel_double_tap();return 0;}
        if(!l_held&&tap_dir!=0){
            if(tap_held_repeat)cancel_double_tap();
            else tap_released=true;
        }
        if(!l_down){
            if(tap_dir!=0&&tap_ms>=0&&now-tap_ms>double_tap_window_ms)cancel_double_tap();
            return 0;
        }
        if(tap_dir==-1&&tap_released&&!tap_held_repeat&&tap_ms>=0&&now>=tap_ms&&now-tap_ms<=double_tap_window_ms){
            block(); // consume 2nd press and prevent hold-repeat wrapping off head
            return -1;
        }
        tap_dir=-1;tap_ms=now;tap_released=false;tap_held_repeat=false;
        return 0;
    }
};
enum class Action { Up,Down,Confirm,Back };
enum class Result { None,DeleteGame,DeleteInstant,InheritSave };
struct Deletion {
    bool open=false,confirming=false;int selection=0;
    std::string path,label;
    bool begin(const std::string& p,const std::string& name) {
        *this=Deletion{};if(p.empty())return false;
        path=p;label=name;open=true;return true;
    }
    Result act(Action action) {
        if(!open)return Result::None;
        if(action==Action::Back){if(confirming)confirming=false;else open=false;}
        else if(action==Action::Confirm){
            if(selection==2){open=false;return Result::InheritSave;}
            else if(!confirming)confirming=true;
            else{open=false;return selection==0?Result::DeleteGame:Result::DeleteInstant;}
        }else if(!confirming)selection=move(selection,action==Action::Up?-1:1,3);
        return Result::None;
    }
};
inline bool remove_game(const std::string& path,const std::string& root) {
    if(root.empty()||root.find('\0')!=std::string::npos||path.find('\0')!=std::string::npos)return false;
    const std::string prefix=root+"/";
    if(path.compare(0,prefix.size(),prefix)!=0)return false;
    std::string name=path.substr(prefix.size());
    if(name.compare(0,6,"games/")==0)name.erase(0,6);
    if(name.find('/')!=std::string::npos || name.find('\\')!=std::string::npos || name.size()<=4)return false;
    std::string ext=name.substr(name.size()-4);
    for(char& c:ext)if(c>='A'&&c<='Z')c=char(c+32);
    if(ext!=".jar")return false;
    struct stat st{};
    return lstat(path.c_str(),&st)==0 && S_ISREG(st.st_mode) && std::remove(path.c_str())==0;
}
}
