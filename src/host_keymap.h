#pragma once
// Host configuration only: never part of VM serialization or JAR identity.
#include "host_menu_settings.h"
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <vector>

namespace host_keymap {
enum Phone { SoftL, Up, SoftR, Left, Fire, Right, Down, N1, N2, N3, N4, N5, N6, N7, N8, N9, Star, N0, Hash, PhoneCount };
// L3 is the only reserved application input. IDs are append-only for config compatibility.
enum Input { A, B, X, L, R, ZL, ZR, Plus, Minus, R3, DUp, DDown, DLeft, DRight, SUp, SDown, SLeft, SRight, Y, RUp, RDown, RLeft, RRight, InputCount };
constexpr int none = -1;
inline bool is_direction(int i){return (i>=DUp&&i<=SRight)||(i>=RUp&&i<=RRight);}
constexpr int phone_codes[] = {-6,-1,-7,-3,-5,-4,-2,49,50,51,52,53,54,55,56,57,42,48,35};
constexpr const char* phone_names[] = {"左软键","↑","右软键","←","确认","→","↓","1","2","3","4","5","6","7","8","9","*","0","#"};
constexpr const char* input_names[] = {"A","B","X","L","R","ZL","ZR","+","−","R3","十字↑","十字↓","十字←","十字→","左摇↑","左摇↓","左摇←","左摇→","Y","右摇↑","右摇↓","右摇←","右摇→"};
// Display order is independent of the stable IDs stored in keymap.cfg.
constexpr std::array<int,InputCount+1> choice_inputs = {{none,A,B,X,Y,L,R,ZL,ZR,Plus,Minus,
    DUp,DDown,DLeft,DRight,SUp,SDown,SLeft,SRight,RUp,RDown,RLeft,RRight,R3}};
inline int choice_for_input(int input) {
    for(int choice=0;choice<=InputCount;++choice)if(choice_inputs[choice]==input)return choice;
    return 0;
}
constexpr int SlotCount=3;
using Bindings = std::array<std::array<int,SlotCount>, PhoneCount>;
inline Bindings empty_bindings() { Bindings b{}; for(auto& slots:b)slots.fill(none);return b; }
inline Bindings defaults(bool standard) {
    Bindings b=empty_bindings();
    b[SoftL][0]=X;b[SoftR][0]=B;b[standard?Fire:N5][0]=A;
    b[Fire][standard?1:0]=Y;
    b[N1][0]=L;b[N3][0]=R;b[N7][0]=ZL;b[N9][0]=ZR;
    b[Star][0]=Minus;b[Hash][0]=Plus;b[N0][0]=R3;
    b[standard?Up:N2][0]=DUp;b[standard?Down:N8][0]=DDown;
    b[standard?Left:N4][0]=DLeft;b[standard?Right:N6][0]=DRight;
    b[Up][standard?1:0]=SUp;b[Down][standard?1:0]=SDown;
    b[Left][standard?1:0]=SLeft;b[Right][standard?1:0]=SRight;
    b[N2][2]=RUp;b[N8][2]=RDown;b[N4][2]=RLeft;b[N6][2]=RRight;
    return b;
}
struct Config { bool automatic=true; Bindings bindings=empty_bindings(); };
inline Bindings effective(const Config& c,bool standard) { return c.automatic?defaults(standard):c.bindings; }
inline bool valid(const Config& c) {
    for(const auto& slots:c.bindings) {
        for(int i:slots)if(i<none || i>=InputCount)return false;
        for(int a=0;a<SlotCount;++a)for(int b=a+1;b<SlotCount;++b)
            if(slots[a]!=none && slots[a]==slots[b])return false;
    }
    return true;
}
inline bool assign(Config& c,bool standard,int phone,int slot,int input) {
    if(phone<0 || phone>=PhoneCount || slot<0 || slot>=SlotCount || input<none || input>=InputCount)return false;
    c.bindings=effective(c,standard);c.automatic=false;
    // Other phone keys may intentionally share this physical input.
    if(input!=none)for(int other=0;other<SlotCount;++other)if(other!=slot && c.bindings[phone][other]==input)c.bindings[phone][other]=none;
    c.bindings[phone][slot]=input;return true;
}
inline std::set<int> codes(const Config& c,bool standard,uint32_t held) {
    std::set<int> out;const auto b=effective(c,standard);
    for(int p=0;p<PhoneCount;++p)for(int i:b[p])if(i>=0 && i<InputCount && (held&(1u<<i)))out.insert(phone_codes[p]);
    return out;
}
struct Tracker {
    std::set<int> pressed;
    template<class Emit> void update(const std::set<int>& next,Emit emit) {
        if(pressed==next)return; // no edges, including a second physical binding for the same code
        for(int key:pressed)if(!next.count(key))emit(key,true);
        for(int key:next)if(!pressed.count(key))emit(key,false);
        pressed=next;
    }
    void clear(){pressed.clear();}
};
struct Store { Config global;std::map<std::string,Config> games;bool writable=false; };
inline bool valid_id(const std::string& id) {
    if(id.size()!=64)return false;
    return id.find_first_not_of("0123456789abcdef")==std::string::npos;
}
inline Config lookup(const Store& s,const std::string& id) {
    auto it=s.games.find(id);return it==s.games.end()?s.global:it->second;
}
// A compact host file is read once, not one file per JAR or per button press.
inline bool parse(const std::string& record,Store& out) {
    if(record.size()>4*1024*1024)return false;
    std::istringstream stream(record);std::string line;
    if(!std::getline(stream,line))return false;
    const int stored_slots=line=="J2ME_KEYMAP 1"?2:line=="J2ME_KEYMAP 2"?SlotCount:0;
    if(!stored_slots)return false;
    Store loaded;bool saw_global=false;
    while(std::getline(stream,line)) {
        std::istringstream row(line);std::string id,mode,token;Config c;
        if(!(row>>id>>mode) || (id!="global"&&!valid_id(id)))return false;
        if(mode=="custom") {
            c.automatic=false;
            for(auto& slots:c.bindings)for(int slot=0;slot<stored_slots;++slot) {
                auto& value=slots[slot];
                if(!(row>>token))return false;
                if(token=="-1")value=none;
                else {
                    if(token.empty() || token.size()>2 || token.find_first_not_of("0123456789")!=std::string::npos)return false;
                    value=0;for(char digit:token)value=value*10+digit-'0';
                }
            }
        } else if(mode!="auto")return false;
        if(row>>token || !valid(c))return false;
        if(id=="global") {if(saw_global)return false;saw_global=true;loaded.global=c;}
        else if(!loaded.games.emplace(id,c).second || loaded.games.size()>8192)return false;
    }
    if(!saw_global)return false;
    loaded.writable=true;out=std::move(loaded);return true;
}
inline std::string serialize(const Store& s) {
    std::ostringstream out;out<<"J2ME_KEYMAP 2\n";
    const auto row=[&](const std::string& id,const Config& c) {
        out<<id<<(c.automatic?" auto":" custom");
        if(!c.automatic)for(auto slots:c.bindings)for(int i:slots)out<<' '<<i;
        out<<'\n';
    };
    row("global",s.global);for(const auto& entry:s.games)row(entry.first,entry.second);return out.str();
}
inline bool load(const std::string& path,Store& out) {
    using namespace host_menu::settings_detail;
    // Failed reloads keep the current in-memory mappings, but revoke writes.
    out.writable=false;
    if(path.empty() || path.find('\0')!=std::string::npos)return false;
    const auto status=file_status(path);
    if(status==FileStatus::error)return false;
    const std::string source=status==FileStatus::missing?path+".previous":path;
    if(status==FileStatus::missing) {
        const auto previous_status=file_status(source);
        if(previous_status==FileStatus::error)return false;
        if(previous_status==FileStatus::missing){out=Store{};out.writable=true;return true;}
    }
    std::ifstream file(source,std::ios::binary);if(!file)return false;
    std::string record;char buffer[4096];
    while(file) {file.read(buffer,sizeof buffer);record.append(buffer,size_t(file.gcount()));if(record.size()>4*1024*1024)return false;}
    return !file.bad() && parse(record,out);
}
inline bool save(const std::string& path,const Store& s) {
    if(!s.writable || s.games.size()>8192 || !valid(s.global))return false;
    for(const auto& e:s.games)if(!valid_id(e.first)||!valid(e.second))return false;
    return host_menu::save_record(path,serialize(s));
}
inline bool commit(const std::string& path,Store& s,const std::string& id,const Config& c,bool global) {
    if(!s.writable||!valid_id(id)||!valid(c))return false;
    Store next=s;
    if(global) {next.global=c;next.games.erase(id);}else next.games[id]=c;
    if(!save(path,next))return false;
    s=std::move(next);return true;
}
enum class Phase { Phone, Slot, Choice };
enum class Page { SaveExit, GameSettings, Keymap, Data, Count };
enum class GameSetting { Bezel, Filter, Rotation, Speed, Fps, Count };
enum class Pending { None, Delete, Exit, Load };
struct ChoiceRepeat {
    int direction=0;int64_t next=0;bool blocked=false;
    void reset(){*this=ChoiceRepeat{};}
    void block(){reset();blocked=true;}
    int update(bool eligible,int held,bool pressed,int64_t now,bool suppress=false,bool any_held=false){
        if(blocked){if(!held&&!any_held)reset();return 0;}
        if(!held){reset();return 0;}
        if(!eligible||suppress){reset();return 0;}
        if(pressed||held!=direction){direction=held;next=now+300;return held;}
        if(now<next)return 0;
        next=now+80;return held;
    }
};
struct Editor {
    bool open=false,global=false,standard=false,was_paused=false,note_error=false;
    int phone=N5,slot=0,choice=0;
    Phase phase=Phase::Phone;
    Page page=Page::SaveExit;
    Pending pending=Pending::None;
    int save_selection=0;
    GameSetting game_setting=GameSetting::Bezel;
    std::string game_settings_note;
    bool game_settings_error=false;
    bool save_note_error=false,save_note_neutral=false;
    std::string save_note;
    Config draft;
    struct SlotEdit {int phone,slot,input;};
    std::vector<SlotEdit> slot_edits;
    bool replace_mapping=false;
    ChoiceRepeat choice_repeat;
    std::string name,id,note;
    Config merged(const Store& store) const {
        if(replace_mapping)return draft;
        auto config=global?store.global:lookup(store,id);
        for(const auto& edit:slot_edits)assign(config,standard,edit.phone,edit.slot,edit.input);
        return config;
    }
    void accept(const Store& store) {
        draft=global?store.global:lookup(store,id);
        slot_edits.clear();replace_mapping=false;
    }
    void begin(const Store& s,const std::string& game_id,const std::string& game_name,bool stdkeys,bool paused) {
        Editor reopened;
        if(id==game_id) {
            reopened.page=page;
            reopened.save_selection=save_selection;
            reopened.game_setting=game_setting;
            reopened.phone=phone;
            reopened.slot=slot;
            reopened.choice=choice;
            reopened.phase=phase;
        }
        reopened.open=true;
        reopened.id=game_id;
        reopened.name=game_name;
        reopened.standard=stdkeys;
        reopened.was_paused=paused;
        reopened.draft=lookup(s,game_id);
        *this=std::move(reopened);
    }
};
inline std::pair<int,int> position(int p) {
    if(p<6)return {p%3,p/3};
    if(p==Down)return {1,2};
    return {(p-N1)%3,3+(p-N1)/3};
}
inline void move_phone(Editor& e,int dx,int dy) {
    const auto pos=position(e.phone);
    for(int step=1;step<7;++step) {
        int x=pos.first+dx*step,y=pos.second+dy*step;
        if(dy)y=(y%7+7)%7;
        if(x<0||x>2||y<0||y>6)return;
        for(int p=0;p<PhoneCount;++p)if(position(p)==std::make_pair(x,y)){e.phone=p;return;}
    }
}
enum class Action { Up, Down, Left, Right, Confirm, Back, Reset, Global, Save, Close, PreviousPage, NextPage, Clear };
enum class Result { None, Close, Save, SaveInstant, DeleteInstant, ExitGame, LoadInstant };
inline Result act(Editor& e,Action a) {
    constexpr const char* pending_choice="请先按 A 确认或按 B 取消选择，再按 + 保存";
    if(a!=Action::Up&&a!=Action::Down&&a!=Action::Left&&a!=Action::Right)e.choice_repeat.reset();
    if(a==Action::Close)return Result::Close;
    if(a==Action::PreviousPage || a==Action::NextPage) {
        if(e.pending==Pending::None)
            e.page=static_cast<Page>(menu_actions::move(int(e.page),a==Action::NextPage?1:-1,int(Page::Count)));
        return Result::None;
    }
    if(e.page==Page::Data)return a==Action::Back?Result::Close:Result::None;
    if(e.page==Page::GameSettings) {
        if(a==Action::Back)return Result::Close;
        if(a==Action::Up||a==Action::Down)
            e.game_setting=static_cast<GameSetting>(menu_actions::move(int(e.game_setting),a==Action::Down?1:-1,int(GameSetting::Count)));
        return Result::None;
    }
    if(e.page==Page::SaveExit) {
        if(e.pending!=Pending::None) {
            if(a==Action::Back)e.pending=Pending::None;
            else if(a==Action::Confirm){const auto result=e.pending==Pending::Load?Result::LoadInstant:e.pending==Pending::Delete?Result::DeleteInstant:Result::ExitGame;e.pending=Pending::None;return result;}
        } else if(a==Action::Back)return Result::Close;
        else if(a==Action::Up)e.save_selection=menu_actions::move(e.save_selection,-1,4);
        else if(a==Action::Down)e.save_selection=menu_actions::move(e.save_selection,1,4);
        else if(a==Action::Confirm) {
            if(e.save_selection==0)return Result::SaveInstant;
            e.pending=e.save_selection==1?Pending::Load:e.save_selection==2?Pending::Delete:Pending::Exit;
        }
        return Result::None;
    }
    if(a==Action::Save){
        // A highlighted choice is not part of the draft until A confirms it.
        if(e.phase==Phase::Choice){
            e.note=pending_choice;
            e.note_error=true;return Result::None;
        }
        return Result::Save;
    }
    if(a==Action::Clear){e.draft={false,empty_bindings()};e.slot_edits.clear();e.replace_mapping=true;e.phase=Phase::Phone;e.note="已清除全部映射，请按 + 保存";e.note_error=false;return Result::None;}
    if(a==Action::Reset){e.draft=Config{};e.slot_edits.clear();e.replace_mapping=true;e.phase=Phase::Phone;e.note="已恢复默认，请按 + 保存";e.note_error=false;return Result::None;}
    if(a==Action::Global){e.global=!e.global;e.note=e.global?"已切换为全局映射，请按 + 保存":"已切换为当前游戏映射，请按 + 保存";e.note_error=false;return Result::None;}
    if(a==Action::Back) {
        if(e.phase==Phase::Choice){
            e.phase=Phase::Slot;
            if(e.note_error&&e.note==pending_choice){e.note.clear();e.note_error=false;}
        }
        else if(e.phase==Phase::Slot)e.phase=Phase::Phone;
        else return Result::Close;
    } else if(a==Action::Confirm) {
        if(e.phase==Phase::Phone){e.phase=Phase::Slot;e.slot=0;}
        else if(e.phase==Phase::Slot){e.phase=Phase::Choice;e.choice=choice_for_input(effective(e.draft,e.standard)[e.phone][e.slot]);}
        else {
            const int input=choice_inputs[e.choice];
            if(assign(e.draft,e.standard,e.phone,e.slot,input)&&!e.replace_mapping)
                e.slot_edits.push_back({e.phone,e.slot,input});
            e.phase=Phase::Slot;e.note="已修改，按 + 保存";e.note_error=false;
        }
    } else {
        int delta=a==Action::Down||a==Action::Right?1:-1;
        if(e.phase==Phase::Phone)move_phone(e,a==Action::Left?-1:a==Action::Right?1:0,a==Action::Up?-1:a==Action::Down?1:0);
        else if(e.phase==Phase::Slot)e.slot=(e.slot+delta+SlotCount)%SlotCount;
        else e.choice=(e.choice+delta+InputCount+1)%(InputCount+1);
    }
    return Result::None;
}
} // namespace host_keymap
