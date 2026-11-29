#pragma once
#include <cstdint>
#include <cstddef>
#include <string_view>
#include <vector>

// Inspect references without loading or initializing any application class.
// A subclass could address its parent's field through an inherited Fieldref,
// so reject such classes instead of guessing how a symbolic owner resolves.
inline bool frame_anchor_unreferenced(const std::vector<uint8_t>& bytes,std::string_view path_class,
                                      std::string_view owner,std::string_view field) {
    if(bytes.size()<10||bytes[0]!=0xca||bytes[1]!=0xfe||bytes[2]!=0xba||bytes[3]!=0xbe)return false;
    auto u2=[&](std::size_t pos){return (unsigned(bytes[pos])<<8)|bytes[pos+1];};
    struct Entry {uint8_t tag=0;unsigned a=0,b=0;std::string_view text;};
    const unsigned count=u2(8);
    if(!count||count>bytes.size())return false;
    std::vector<Entry> pool(count);
    std::size_t pos=10;
    for(unsigned i=1;i<count;++i) {
        if(pos==bytes.size())return false;
        auto& e=pool[i];e.tag=bytes[pos++];
        std::size_t len=0;
        switch(e.tag) {
            case 1:
                if(bytes.size()-pos<2)return false;
                len=u2(pos);pos+=2;
                if(len>bytes.size()-pos)return false;
                e.text={reinterpret_cast<const char*>(bytes.data()+pos),len};
                break;
            case 7:case 8:case 16:case 19:case 20:len=2;break;
            case 3:case 4:case 9:case 10:case 11:case 12:case 17:case 18:len=4;break;
            case 5:case 6:if(++i>=count)return false;len=8;break;
            case 15:len=3;break;
            default:return false;
        }
        if(len>bytes.size()-pos)return false;
        if(e.tag==7||e.tag==9||e.tag==12)e.a=u2(pos);
        if(e.tag==9||e.tag==12)e.b=u2(pos+2);
        pos+=len;
    }
    auto utf=[&](unsigned i)->std::string_view{
        return i&&i<count&&pool[i].tag==1?pool[i].text:std::string_view{};
    };
    auto class_name=[&](unsigned i){
        return i&&i<count&&pool[i].tag==7?utf(pool[i].a):std::string_view{};
    };
    if(bytes.size()-pos<6||class_name(u2(pos+2))!=path_class)return false;
    if(path_class==owner)return true; // The declaring method is checked separately.
    const auto parent=class_name(u2(pos+4));
    if((parent.empty()&&path_class!="java/lang/Object")||parent==owner)return false;
    for(const auto& e:pool)if(e.tag==9) {
        const auto declared=class_name(e.a);
        if(declared.empty()||!e.b||e.b>=count||pool[e.b].tag!=12)return false;
        const auto name=utf(pool[e.b].a),type=utf(pool[e.b].b);
        if(name.empty()||type.empty()||(declared==owner&&name==field&&type=="J"))return false;
    }
    return true;
}
