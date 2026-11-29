#pragma once
#include "host_startup_ui.h"

// One ordinary session owns the retry target until retirement or explicit exit.
struct OrdinaryRetry {
    std::string path,label,identity;
    startup_advice::Mode advice=startup_advice::Mode::None;
    int64_t started_ms=0;
    bool interacted=false;
    void clear(){*this=OrdinaryRetry{};}
    void begin(const std::string& p,const std::string& l,int64_t now){
        clear();path=p;label=l;started_ms=now;
    }
    bool early_dated_exit(int64_t now) const {
        return !interacted && advice==startup_advice::Mode::Fixed &&
               now>=started_ms && now-started_ms<=30000;
    }
    void offer(host_startup_ui::Confirmation& dialog,const std::string& message){
        if(!path.empty() && !identity.empty()){
            dialog.recommend(path,label,identity,advice);
            dialog.reason=message;
        }
        clear();
    }
};
