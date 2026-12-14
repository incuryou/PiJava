#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vm_type {
// Part of Class, never a serialized field, Java root or pointer. Only seal a
// graph after all parents are immutable. Incomplete graphs are never memoized.
struct Relation {
    uint32_t answers[4]={};
    bool sealed=false;
};
template<class Classes> inline void seal(Classes& classes,int id) {
    auto& c=classes[size_t(id)];
    c.relation={};
    const auto ready=[&](int p) {
        return p>=0&&size_t(p)<classes.size()&&classes[size_t(p)].relation.sealed;
    };
    if(c.super_id!=-1&&!ready(c.super_id))return;
    for(int iface:c.interfaces)if(!ready(iface))return;
    c.relation.sealed=true;
}

// Queries never load a class or run Java. Avoid recursive walks through
// repeated superinterfaces; enqueue each valid class at most once.
template<class Classes> inline bool walk(const Classes& classes,int id,int wanted) {
    // Ordinary class chains need no scratch allocation.
    for(size_t n=0;n<classes.size();++n) {
        const auto& c=classes[size_t(id)];
        if(!c.interfaces.empty())break;
        if(c.super_id==wanted)return true;
        if(c.super_id<0||size_t(c.super_id)>=classes.size())return false;
        id=c.super_id;
    }
    std::vector<unsigned char> seen(classes.size());
    std::vector<int> pending;
    const auto enqueue=[&](int k) {
        if(k>=0&&size_t(k)<classes.size()&&!seen[size_t(k)]) {
            seen[size_t(k)]=1;
            pending.push_back(k);
        }
    };
    enqueue(id);
    while(!pending.empty()) {
        const auto& c=classes[size_t(pending.back())];
        pending.pop_back();
        if(c.super_id==wanted)return true;
        enqueue(c.super_id);
        for(int iface:c.interfaces) {
            if(iface==wanted)return true;
            enqueue(iface);
        }
    }
    return false;
}
template<class Classes> inline bool assignable(Classes& classes,int actual,int wanted) {
    if(actual<0||wanted<0||size_t(actual)>=classes.size()||size_t(wanted)>=classes.size())return false;
    auto& c=classes[size_t(actual)];
    if(actual==wanted||c.super_id==wanted)return true;
    if(c.super_id<0&&c.interfaces.empty())return false;
    // Store exact target ID and boolean together. Zero means cold; no truncated tags.
    const uint32_t tag=(uint32_t(wanted)+1u)<<1;
    auto& cell=c.relation.answers[unsigned(wanted)&3u];
    if(c.relation.sealed&&tag&&(cell&~1u)==tag)return (cell&1u)!=0;
    const bool result=walk(classes,actual,wanted);
    if(c.relation.sealed&&tag)cell=tag|uint32_t(result);
    return result;
}
}
