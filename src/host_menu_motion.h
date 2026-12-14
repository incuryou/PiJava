#pragma once
#include <cstdint>

namespace host_menu_motion {
// One active list at a time. Logical selection and confirm never read this
// paint-only state. A surface/lane or page change has no shared row geometry.
enum class Lane : uint8_t { None,Library,Options,More,Delete,Chapter,Startup,
                            GameSettings,SaveExit,KeymapList,KeymapChoice,Data };
struct Target {
    Lane lane=Lane::None;
    int group=0,index=0,y=0;
};
struct Frame {
    Lane lane=Lane::None;
    int delta=0;
    bool operator!=(const Frame& other) const {return lane!=other.lane || delta!=other.delta;}
};
inline constexpr int duration_ms=120;
class Cursor {
    Target target_{};
    int from_=0;
    int64_t since_=0;
    bool moving_=false;
    int position(int64_t now)const {
        if(!moving_||now<since_)return target_.y;
        // Unsigned difference is safe even if a synthetic clock spans both
        // ends of the signed 64-bit range.
        const auto elapsed=uint64_t(now)-uint64_t(since_);
        if(elapsed>=duration_ms)return target_.y;
        const int left=duration_ms-int(elapsed);
        const int distance=from_-target_.y;
        const int magnitude=distance<0?-distance:distance;
        const int remainder=(magnitude*left*left+duration_ms*duration_ms/2)/(duration_ms*duration_ms);
        return target_.y+(distance<0?-remainder:remainder);
    }
public:
    Frame sample(Target target,int64_t now) {
        // 720p source rectangles only: reject out-of-contract offsets rather
        // than dragging a highlight across another panel.
        if(target.y<0||target.y>=720)target={};
        if(target.lane!=target_.lane||target.group!=target_.group||
           target.index!=target_.index||target.y!=target_.y) {
            const int previous=position(now);
            const auto step=int64_t(target.index)-target_.index;
            moving_=target.lane!=Lane::None&&target.lane==target_.lane&&target.group==target_.group&&
                (step==1||step==-1)&&target.y!=target_.y&&previous!=target.y;
            from_=previous;since_=now;target_=target;
        }
        const int delta=position(now)-target_.y;
        if(!delta)moving_=false;
        return {target_.lane,delta};
    }
};
// Explicitly bound to one synchronous CPU composition. GPU owner only sees
// immutable pixels and cannot mutate or retain this scope.
inline thread_local Frame painter{};
class Scope {
    Frame saved_;
public:
    Scope(Lane lane,int delta):saved_(painter){painter={lane,delta};}
    ~Scope(){painter=saved_;}
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
inline int offset(Lane lane){return painter.lane==lane?painter.delta:0;}
}
