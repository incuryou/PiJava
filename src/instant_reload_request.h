#pragma once
#include <string>
#include <utility>

// Host intent only. Never holds a Java reference, stack, list index or save state.
namespace instant_reload {
struct Value { std::string path,label,identity; };
class Request {
    enum class Phase { Idle, Waiting, Ready, CanceledWaiting };
    Phase phase_=Phase::Idle;
    Value value_;
public:
    void cancel(){phase_=Phase::Idle;value_=Value{};}
    // Cancel the read, while ordinary retirement still owns the old surface.
    void cancel_read(){if(phase_==Phase::Waiting){phase_=Phase::CanceledWaiting;value_=Value{};}else cancel();}
    void begin(const std::string& path,const std::string& label,const std::string& identity){
        value_={path,label,identity};phase_=Phase::Waiting;
    }
    bool pending()const{return phase_==Phase::Waiting||phase_==Phase::Ready;}
    bool hold_surface()const{return phase_!=Phase::Idle;}
    bool ready()const{return phase_==Phase::Ready;}
    void retired(bool completed,bool barrier){
        if(!completed||!barrier)return;
        if(phase_==Phase::Waiting)phase_=Phase::Ready;
        else if(phase_==Phase::CanceledWaiting)cancel();
    }
    Value take(bool focused,bool barrier){
        if(!ready()||!focused||!barrier)return {};
        Value result=std::move(value_);cancel();return result;
    }
};
}
