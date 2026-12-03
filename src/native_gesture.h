#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace native_gesture {
// Deadlines are physical monotonic microseconds and independent of the game cap.
struct Windows {
    static constexpr int64_t DoubleUs=250000,LongUs=350000;
    int64_t armed_at=-1,pressed_at=-1,released_at=-1;
    bool fired=false,window_known=false;
    void arm(int64_t now){armed_at=now;window_known=true;}
    void clear_window(){armed_at=-1;window_known=true;}
    bool window_live(int64_t now) const{return armed_at>=0 && now>=armed_at && now-armed_at<=DoubleUs;}
    void begin_hold(int64_t now){pressed_at=now;released_at=-1;fired=false;}
    void end_hold(int64_t now){if(pressed_at>=0 && released_at<0)released_at=now;}
    bool long_hold(int64_t now) const {
        const int64_t end=released_at>=0?released_at:now;
        return pressed_at>=0 && end>=pressed_at && end-pressed_at>=LongUs;
    }
    bool take_long(int64_t now){
        if(fired || !long_hold(now))return false;
        fired=true;return true;
    }
};
struct Op {
    int pc=0,op=0,cp=-1,field=-1,target=-1,constant=-1000;
    int action=-1;bool clock=false;
};
using Code=std::vector<Op>;
struct Binding {int window=-1,age=-1,released=-1,key=-1,count=0,mapper=-1,press_gate=-1,arm=-1,marker=-1,reset_age=-1;};
inline bool pattern(const Code& code,size_t i,std::initializer_list<int> ops){
    if(i+ops.size()>code.size())return false;
    for(int op:ops){if(op>=0 && code[i].op!=op)return false;++i;}
    return true;
}
// The release callback must compare the same mapped key and then set its
// release flag before testing the independently maintained hold count.
inline bool callbacks(const Code& press,const Code& release,Binding& b){
    if(!pattern(press,0,{42,180,61,42,42,27,183,181}) ||
       !pattern(release,0,{42,180,42,27,183,159,177,42,4,181,42,180,158}) ||
       press[1].field<0 || press[1].field!=press[7].field || release[1].field!=press[1].field ||
       press[6].cp!=release[4].cp || release[5].target!=release[7].pc)return false;
    b.key=press[1].field;b.mapper=press[6].cp;b.released=release[9].field;b.age=release[11].field;
    if(b.released<0 || b.age<0 || b.age==b.released || b.age==b.key || b.key==b.released)return false;
    for(size_t i=8;i+10<press.size();++i){
        if(!pattern(press,i,{42,180,154,42,-1,181,167,42,-1,181,42}))continue;
        const int field=press[i+1].field,n=press[i+4].constant;
        if(field<0 || n<2 || n>8 || press[i+8].constant!=n+1 ||
           press[i+2].target!=press[i+7].pc || press[i+6].target!=press[i+10].pc ||
           press[i+5].field!=field || press[i+9].field!=field || field==b.key || field==b.age ||
           field==b.released || b.window>=0)return false;
        b.window=field;b.count=n;b.press_gate=press[i+1].pc;b.arm=press[i+5].pc;b.marker=press[i+9].pc;
    }
    for(size_t i=8;i<press.size();++i){
        if(pattern(press,i,{42,180,2,159,42,3,181,42,3,181}) && press[i+1].field==b.key &&
           press[i+6].field==b.released && press[i+9].field==b.age && press[i+3].target>press[i+9].pc){
            if(b.reset_age>=0)return false;
            b.reset_age=press[i+9].pc;
        }
    }
    return b.window>=0 && b.reset_age>=0;
}
enum class Role : uint8_t { None,WindowGate,WindowTick,Arm,Marker,Decay,Cancel,AgeReset,AgeTick,ShortOrLong,LongOnce,
                            Stamp,ReleaseStamp,TimeDouble,TimeHold };
struct Site {int pc;Role role;int compare=-1;};
inline bool decay(const Code& c,size_t i,const Binding& b){
    // receiver paths have the same local and the same bound Canvas field.
    if(!pattern(c,i,{-1,180,180,158,-1,180,180,-1,162,-1,180,89,180,4,100,145,181}))return false;
    const int load=c[i+4].op;
    const bool same_local=c[i].op==load || (i>0 && c[i-1].op==89 && c[i].op==load+33);
    return load>=42 && load<=45 && same_local && c[i+9].op==load &&
           c[i+1].cp==c[i+5].cp && c[i+1].cp==c[i+10].cp && c[i+2].field==b.window &&
           c[i+6].field==b.window && c[i+12].field==b.window && c[i+16].field==b.window &&
           c[i+7].constant==b.count+1 && c[i+3].target==c[i+16].pc+3 && c[i+8].target==c[i+3].target;
}
inline bool increment(const Code& c,size_t i,const Binding& b){
    if(!pattern(c,i,{-1,180,89,180,4,96,181,-1,180,180,153,-1,180,2,181}))return false;
    return c[i].op>=42 && c[i].op<=45 && c[i].op==c[i+7].op && c[i].op==c[i+11].op &&
           c[i+1].cp==c[i+8].cp && c[i+1].cp==c[i+12].cp &&
           c[i+3].field==b.age && c[i+6].field==b.age && c[i+9].field==b.released &&
           c[i+14].field==b.key && c[i+10].target==c[i+14].pc+3;
}
inline bool long_once(const Code& c,size_t i,const Binding& b){
    if(!pattern(c,i,{180,-1,160}) || c[i].field!=b.age || c[i+1].constant!=b.count+1)return false;
    // A successful equality arm consumes this key. Do not transform other
    // equality checks on the same field (movement, animation or debouncing).
    for(size_t j=i+3;j+1<c.size() && c[j].pc<c[i+2].target;++j)
        if(c[j].op==2 && c[j+1].op==181 && c[j+1].field==b.key && c[j+1].pc+3==c[i+2].target)return true;
    return false;
}
inline bool short_or_long(const Code& c,size_t i,const Binding& b){
    if(!pattern(c,i,{180,-1,161}) || c[i].field!=b.age || c[i+1].constant!=b.count+1)return false;
    // Both outcomes call the same action with two arguments. The short arm is
    // also guarded by the Java release flag; Java retains all other predicates.
    size_t k=i+3;
    for(;k<c.size() && c[k].pc<c[i+2].target;++k){}
    if(k<i+5 || !pattern(c,k,{-1,180,180,153}) || c[k].pc!=c[i+2].target ||
       c[k+2].field!=b.released || c[k-1].op!=167)return false;
    size_t action=k-2;
    if(action>=i+7 && c[action].op==181 && c[action].field==b.key && c[action-1].op==2 &&
       c[action-2].op==180 && c[action-3].op==42) action-=4;
    if(c[action].op!=183)return false;
    for(size_t j=k+4;j+1<c.size() && c[j].pc<c[k+3].target;++j)
        if(c[j].op==183 && c[j].cp==c[action].cp)return true;
    return false;
}
struct TimestampBinding {
    int stamp=-1,key=-1,held=-1,stamp_pc=-1,release_pc=-1,double_read=-1,double_cmp=-1,hold_read=-1,hold_cmp=-1;
};
// Both handlers guard the same actual key and held state. A close second press
// optionally performs an extra action and still records the new press. A timed
// release dispatches an action on *both* sides; an ignore/debounce gate fails.
inline bool timestamp_callbacks(const Code& p,const Code& r,TimestampBinding& b){
    if(!pattern(p,0,{42,180,153,177}) || p.size()<14 || p[2].target!=p[4].pc ||
       !pattern(r,0,{42,180,153,42,180,27,159,177}) || r.size()<12 ||
       r[2].target!=r[7].pc || r[6].target!=r[8].pc)return false;
    const auto tail=p.size()-10;
    if(!pattern(p,tail,{42,27,181,42,184,181,42,4,181,177}) || !p[tail+4].clock)return false;
    b.key=p[tail+2].field;b.stamp=p[tail+5].field;b.held=p[tail+8].field;b.stamp_pc=p[tail+5].pc;
    if(b.key<0 || b.stamp<0 || b.held<0 || b.key==b.stamp || b.key==b.held || b.stamp==b.held ||
       p[1].field!=b.held || r[1].field!=b.held || r[4].field!=b.key)return false;
    if(tail!=4){
        if(tail!=23 || !pattern(p,4,{42,180,27,160,42,180,9,148,153,184,42,180,101,20,148,-1,42,27,-1}) ||
           p[5].field!=b.key || p[9].field!=b.stamp || p[15].field!=b.stamp || !p[13].clock ||
           p[17].constant<=0 || (p[19].op!=157 && p[19].op!=156) || p[22].action<0 ||
           p[7].target!=p[tail].pc || p[12].target!=p[tail].pc || p[19].target!=p[tail].pc)return false;
        b.double_read=p[15].pc;b.double_cmp=p[18].pc;
    }
    const auto end=r.size()-4;
    if(!pattern(r,end,{42,3,181,177}) || r[end+2].field!=b.held)return false;
    b.release_pc=r[end+2].pc;
    if(end!=8){
        if(end!=22 || !pattern(r,8,{184,42,180,101,20,148,-1,42,27,-1,167,42,27,-1}) ||
           !r[8].clock || r[10].field!=b.stamp || r[12].constant<=0 || r[14].op<155 || r[14].op>158 ||
           r[14].target!=r[19].pc || r[18].target!=r[end].pc || r[17].action<0 || r[21].action<0 ||
           r[17].action==r[21].action)return false;
        b.hold_read=r[10].pc;b.hold_cmp=r[13].pc;
    }
    return b.double_read>=0 || b.hold_read>=0;
}
}
