#pragma once
#include "host_keymap.h"
#include "host_menu_motion.h"
#include "host_pro_controller.h"
#include "host_speed.h"
#include "ui/io_commit_hook.h"
#include <cmath>

namespace host_keymap {
using host_menu::rounded;
inline void prompt(uint32_t* f,size_t pitch,int cx,int cy,const std::string& key,int size,const host_menu::CenteredText& center) {
    rounded(f,pitch,cx-size/2,cy-size/2,size,size,size/2,host_menu::color(0x2a2a2a));
    if(key=="+") {
        int r=std::max(3,size/5),stroke=std::max(1,size/12);
        host_menu::rect(f,pitch,cx-r,cy-stroke/2,2*r+1,stroke,host_menu::color(0xffffff));
        host_menu::rect(f,pitch,cx-stroke/2,cy-r,stroke,2*r+1,host_menu::color(0xffffff));
    } else if(key=="−") {
        int r=std::max(3,size/5),stroke=std::max(1,size/12);
        host_menu::rect(f,pitch,cx-r,cy-stroke/2,2*r+1,stroke,host_menu::color(0xffffff));
    } else if(center) {
        const bool single=key.size()==1 || key=="↑" || key=="↓" || key=="←" || key=="→";
        center(cx,cy,key,host_menu::color(0xffffff),std::max(8,size*(single?3:2)/5),size-4);
    }
}
inline const char* input_symbol(int input) {
    constexpr const char* directions[]={"↑","↓","←","→","L↑","L↓","L←","L→"};
    constexpr const char* right[]={"R↑","R↓","R←","R→"};
    if(input>=DUp && input<=SRight)return directions[input-DUp];
    if(input>=RUp && input<=RRight)return right[input-RUp];
    return input_names[input];
}
inline void input_prompt(uint32_t* f,size_t pitch,int cx,int cy,int input,int size,const host_menu::CenteredText& center) {
    prompt(f,pitch,cx,cy,input_symbol(input),size,center);
}
constexpr int phone_key_height=56,phone_row_step=63;

using TextRight = std::function<int(const std::string&,int)>;
inline void footer(uint32_t* f,size_t pitch,
                   std::initializer_list<std::pair<const char*,std::string>> actions,
                   const host_menu::Text& text,const host_menu::CenteredText& center,const TextRight& right) {
    using host_menu::color;
    host_menu::rect(f,pitch,0,627,1280,93,color(0xffffff));
    int left=34;
    for(const auto& action:actions) {
        prompt(f,pitch,left+15,667,action.first,30,center);
        const int x=left+39;
        const int width=right?right(action.second,18):host_menu::text_advance(action.second,18);
        if(text)text(x,656,action.second,color(0x26313e),18,std::max(1,width));
        left=x+width+32; // Equal blank space from text ink to the next icon.
    }
}
inline void render_tabs(uint32_t* f,size_t pitch,Page page,
                        const host_menu::CenteredText& center) {
    using host_menu::color;using host_menu::rect;
    const int starts[]={49,267,485,743};
    const char* names[]={"存档与退出","本游戏设置","修改按键映射","内存修改"};
    rect(f,pitch,0,0,1280,82,color(0xffffff));
    rect(f,pitch,starts[int(page)]-17,27,5,30,color(0xc81e41));
    if(center)for(int i=0;i<int(Page::Count);++i){int w=host_menu::text_advance(names[i],29);
        center(starts[i]+w/2,42,names[i],int(page)==i?color(0x26313e):color(0x718094),29,w);}
    prompt(f,pitch,1080,42,"L",30,center);prompt(f,pitch,1122,42,"R",30,center);
    if(center)center(1191,42,"切换页面",color(0x718094),18,92);
}
inline void render_page_background(uint32_t* f,size_t pitch,Page page,const host_menu::CenteredText& center) {
    host_menu::rect(f,pitch,0,0,1280,720,host_menu::color(0xf2f4f7));
    render_tabs(f,pitch,page,center);
    host_menu::rect(f,pitch,32,625,1216,1,host_menu::color(0xdfe4eb));
}
inline void action_surface(uint32_t* f,size_t pitch,int y,int height,bool selected) {
    using host_menu::color;
    const auto red=color(0xc81e41);
    rounded(f,pitch,260,y+4,760,height,12,color(0xe4e9ee));
    rounded(f,pitch,260,y,760,height,12,selected?red:color(0xcbd4df));
    rounded(f,pitch,262,y+2,756,height-4,10,selected?color(0xfff6f8):color(0xffffff));
    if(selected)rounded(f,pitch,275,y+(height-42)/2,4,40,2,red);
}
// Move just the selection surface. Paint all labels afterward so neither a
// moving card nor its shadow can cover another row's text. The red label and
// the action always follow the logical row, including during quick reversal.
inline void action_list(uint32_t* f,size_t pitch,int count,int step,int height,int selected,int delta,
                        const char* const* titles,const char* const* values,const host_menu::Text& text) {
    using host_menu::color;
    for(int i=0;i<count;++i)if(i!=selected||delta)action_surface(f,pitch,191+i*step,height,false);
    if(selected>=0&&selected<count) {
        const int y=191+selected*step+std::clamp(delta,-selected*step,(count-1-selected)*step);
        action_surface(f,pitch,y,height,true);
    }
    if(text)for(int i=0;i<count;++i){
        const int y=191+i*step;
        text(297,y+13,titles[i],i==selected?color(0xc81e41):color(0x26313e),26,686);
        text(297,y+49,values[i],color(0x718094),17,686);
    }
}
inline void render_game_settings(uint32_t* f,size_t pitch,const Editor& editor,
                                 const host_menu::Settings& effective,int speed,
                                 const host_menu::Text& text,const host_menu::CenteredText& center,
                                 const TextRight& right={},bool display_readable=true) {
    if(!f||pitch<1280)return;
    using host_menu::color;
    render_page_background(f,pitch,Page::GameSettings,center);
    if(text) {
        const bool has_note=!editor.game_settings_note.empty();
        const auto note=has_note?editor.game_settings_note:
            (display_readable?"更改后对当前游戏生效":"游戏显示配置无法读取");
        const bool error=has_note?editor.game_settings_error:!display_readable;
        text(260,108,note,color(error?0xc81e41:has_note?0x208351:0x718094),17,845);
        text(260,151,"当前游戏设置",color(0x718094),18,845);
    }
    const char* names[]={"遮罩","滤镜","画面旋转","运行速度","显示帧率"};
    const char* values[]={host_menu::bezel_name(effective.bezel),display_filter::name(effective.filter),
        host_menu::rotation_name(effective.rotation),host_speed::label(speed),effective.show_fps?"开启":"关闭"};
    action_list(f,pitch,int(GameSetting::Count),85,76,int(editor.game_setting),
                host_menu_motion::offset(host_menu_motion::Lane::GameSettings),names,values,text);
    footer(f,pitch,{{"A","更改并保存"},{"B","返回游戏"}},text,center,right);
}
inline void render(uint32_t* f,size_t pitch,const Editor& e,
                   const host_menu::Text& text,const host_menu::CenteredText& center,const TextRight& right={},host_pro::Preview* preview=nullptr,host_controller::InkMeasure ink_measure=nullptr,
                   bool can_resume_host=false) {
    const bool saves=e.page==Page::SaveExit;
    if(!f||pitch<1280)return;
    using host_menu::rect;using host_menu::color;
    const auto ink=color(0x26313e),muted=color(0x718094),red=color(0xc81e41),line=color(0xcbd4df),white=color(0xffffff);
    render_page_background(f,pitch,e.page,center);
    if(saves) {
        if(text) {
            const bool neutral=e.save_note.empty() || e.save_note_neutral;
            text(260,108,e.save_note.empty()?"读取、删除存档、退出游戏前会再次确认":e.save_note,
                 neutral?muted:e.save_note_error?red:color(0x208351),17,845);
            text(260,151,"当前游戏操作",muted,18,845);
        }
        const char* titles[]={"保存即时存档","读取即时存档","删除即时存档","退出游戏"};
        const char* subtitles[]={"保存当前游戏进度","退出当前游戏后恢复已保存进度","删除当前游戏的即时存档","退出到游戏列表"};
        action_list(f,pitch,4,106,84,e.save_selection,e.pending==Pending::None?
                    host_menu_motion::offset(host_menu_motion::Lane::SaveExit):0,titles,subtitles,text);
        if(e.pending!=Pending::None) {
            const uint32_t dim=color(0x15202b);
            const unsigned sr=(dim&255u)*104u+128u,sg=((dim>>8)&255u)*104u+128u,sb=((dim>>16)&255u)*104u+128u;
            for(int y=82;y<625;++y){
                uint32_t* row=f+size_t(y)*pitch;
                for(int x=0;x<1280;++x){
                    const uint32_t d=row[x];
                    const unsigned r=((sr+(d&255u)*151u)*257u)>>16;
                    const unsigned g=((sg+((d>>8)&255u)*151u)*257u)>>16;
                    const unsigned b=((sb+((d>>16)&255u)*151u)*257u)>>16;
                    row[x]=0xff000000u|r|(g<<8)|(b<<16);
                }
            }
            const bool loading=e.pending==Pending::Load;
            rounded(f,pitch,loading?300:380,loading?244:274,loading?680:520,loading?216:156,16,white);
            if(text){
                if(loading){
                    text(336,273,"读取当前游戏的即时存档？",ink,26,608);
                    text(336,320,"将先退出当前游戏，再读取即时存档。",muted,17,608);
                    text(336,353,"未保存进度将丢失；读取失败会停留在游戏列表。",muted,17,608);
                    text(336,394,"正常退出可能更新磁盘存档，即时存档不会回退。",muted,17,608);
                }else{
                    text(416,303,e.pending==Pending::Delete?"删除当前游戏的即时存档？":"退出当前游戏？",ink,26,448);
                    text(416,359,e.pending==Pending::Delete?"删除后将无法继续此即时存档。":"尚未保存的游戏进度将丢失。",muted,17,448);
                }
            }
        }
        if(can_resume_host&&e.pending==Pending::None)
            footer(f,pitch,{{"A","确认"},{"B","返回"},{"X","解除宿主暂停"}},text,center,right);
        else footer(f,pitch,{{"A","确认"},{"B",e.pending==Pending::None?"返回":"取消"}},text,center,right);
        return;
    }
    if(text && !e.note.empty())text(188,88,e.note,e.note_error?red:color(0x208351),15,900);
    if(text){text(188,117,"选择手机按键",ink,22,330);text(572,117,"选择 Switch 按键",ink,22,330);
        text(956,121,std::string("手机 ")+phone_names[e.phone],red,18,145);}
    rect(f,pitch,544,111,1,494,color(0xdfe4eb));
    auto b=effective(e.draft,e.standard);
    const int phone_dy=e.phase==Phase::Phone?host_menu_motion::offset(host_menu_motion::Lane::KeymapList):0;
    const auto phone_surface=[&](int p,bool selected,int dy){
        const auto pos=position(p);
        const int x=188+pos.first*111,h=55;
        const int y=155+pos.second*62+std::clamp(dy,-pos.second*62,(6-pos.second)*62);
        rounded(f,pitch,x,y+3,102,h,10,color(0xe4e9ee));
        rounded(f,pitch,x,y,102,h,10,selected?red:line);
        rounded(f,pitch,x+(selected?2:1),y+(selected?2:1),102-(selected?4:2),h-(selected?4:2),9,selected?color(0xfff6f8):color(0xfcfdff));
    };
    for(int p=0;p<PhoneCount;++p)if(p!=e.phone||phone_dy)phone_surface(p,false,0);
    phone_surface(e.phone,true,phone_dy);
    for(int p=0;p<PhoneCount;++p) {
        const auto pos=position(p);
        const int x=188+pos.first*111,y=155+pos.second*62;
        if(center)center(x+51,y+17,phone_names[p],p==e.phone?red:ink,21,96);
        int count=0;for(int i:b[p])if(i>=0)++count;
        if(!count) {if(center)center(x+51,y+40,"—",muted,12,96);}
        else {
            int index=0;
            for(int i:b[p])if(i>=0)input_prompt(f,pitch,x+51+(2*index++-(count-1))*15,y+40,i,22,center);
        }
    }
    const int selected=e.phase==Phase::Choice?choice_inputs[e.choice]:b[e.phone][std::max(0,std::min(SlotCount-1,e.slot))];
    if(preview)preview->render(f,pitch,e.draft,e.standard,selected,text,center,ink_measure,-144);
    for(int slot=0;slot<SlotCount;++slot) {
        const int x=572+slot*178,y=490;bool focused=e.phase!=Phase::Phone && slot==e.slot;
        if(text)text(x+12,y-24,"映射 "+std::to_string(slot+1),focused?red:muted,16,140);
        rounded(f,pitch,x,y+4,164,66,10,color(0xe4e9ee));
        rounded(f,pitch,x,y,164,66,10,focused?red:color(0xbcc9d6));
        rounded(f,pitch,x+2,y+2,160,62,8,focused?color(0xfff6f8):white);
        int i=b[e.phone][slot];
        if(i==none){if(center)center(x+82,y+32,"未设置",muted,18,150);}
        else {
            input_prompt(f,pitch,x+82,y+32,i,34,center);
        }
    }
    if(text&&e.phase!=Phase::Choice){text(572,573,selected==none?"未设置":std::string("Switch ")+input_names[selected]+" → 手机 "+phone_names[e.phone],ink,18,520);
        text(572,600,"方向键选择 · A 确认 · B 返回 · L3 固定菜单",muted,15,520);}
    if(e.phase==Phase::Choice) {
        // A compact scrolling selector, not a wall of all controller keys.
        const int box=572+std::max(0,std::min(SlotCount-1,e.slot))*178;
        rounded(f,pitch,box,302,164,306,12,color(0xbcc9d6));
        rounded(f,pitch,box+2,304,160,302,10,white);
        int first=std::max(0,std::min(e.choice-2,InputCount-5));
        const int row_y=(e.choice-first)*48;
        const int choice_dy=std::clamp(host_menu_motion::offset(host_menu_motion::Lane::KeymapChoice),-row_y,240-row_y);
        rounded(f,pitch,box+6,310+row_y+choice_dy,152,44,7,color(0xffe7ed));
        for(int row=0;row<6;++row) {
            int option=first+row,y=310+row*48;
            if(option==0){if(text)text(box+16,y+14,"未设置",muted,17,135);}
            else {
                int input=choice_inputs[option];input_prompt(f,pitch,box+30,y+22,input,28,center);
                if(text)text(box+53,y+14,input_names[input],ink,16,105);
            }
        }
    }
    footer(f,pitch,{{"A","确认"},{"B","返回"},{"X","恢复默认"},
                    {"Y",e.global?"改为游戏映射":"改为全局映射"},{"−","清除映射"},{"+","保存当前映射"}},text,center,right);
}
} // namespace host_keymap
