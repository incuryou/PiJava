#pragma once
#include "logical_screen.h"
#include <unordered_map>
// Resolve the selected JAR once before Java objects are created. Explicit
// display declarations win; otherwise a bounded WxH filename token is a hint.
// Unknown games retain the default; there are no game-name or SHA profiles.
namespace canvas_resolution {
struct Choice { int w=240,h=320;const char* source="default"; };
inline bool vendor_size(std::string text,int& w,int& h) {
    if(text.size()>32)return false;
    const size_t comma=text.find(',');
    if(comma==std::string::npos)return logical_screen::parse(text,w,h);
    if(text.find(',',comma+1)!=std::string::npos)return false;
    auto trim=[](std::string s){
        const auto first=s.find_first_not_of(" \t\r\n");
        if(first==std::string::npos)return std::string{};
        return s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
    };
    return logical_screen::parse(trim(text.substr(0,comma))+"x"+trim(text.substr(comma+1)),w,h);
}
inline Choice automatic(const std::string& sha,const std::unordered_map<std::string,std::string>& props) {
    (void)sha;
    Choice result;bool found=false;
    for(const auto& item:props) {
        std::string key=item.first;for(char& c:key)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        const bool original=(key=="nokia-midlet-original-display-size"||key=="lge-midlet-display-original-size");
        if(!original&&key!="semc-screen-size")continue;
        int w=0,h=0;if(!vendor_size(item.second,w,h))return {};
        if(found&&(result.w!=w||result.h!=h))return {};
        result={w,h,original?"vendor_original":"vendor_semc"};found=true;
    }
    return result;
}
inline Choice filename_size(const std::string& jar) {
    const size_t slash=jar.find_last_of("/\\");
    const auto name=logical_screen::narrow_dimension_text(jar.substr(slash==std::string::npos?0:slash+1));
    const auto digit=logical_screen::dimension_digit;
    const auto word=[&](char c){return digit(c)||(c>='A'&&c<='Z')||(c>='a'&&c<='z');};
    Choice result;bool found=false;
    for(size_t i=0;i<name.size();++i){
        if(!digit(name[i])||(i&&word(name[i-1])))continue;
        size_t end=0;int w=0,h=0;
        if(!logical_screen::read_pair(name,i,end,w,h)||(end<name.size()&&word(name[end])))continue;
        // A three-axis token (including Unicode × with spaces) is ambiguous.
        size_t left=i;
        while(left&&(name[left-1]==' '||name[left-1]=='\t'))--left;
        bool chained=false;
        for(size_t n=1;n<=3&&n<=left;++n)if(logical_screen::separator_bytes(name,left-n)==n){
            size_t j=left-n;while(j&&(name[j-1]==' '||name[j-1]=='\t'))--j;
            if(j&&digit(name[j-1]))chained=true;
        }
        size_t next=logical_screen::skip_space(name,end);
        const auto len=logical_screen::separator_bytes(name,next);
        if(len) {
            next=logical_screen::skip_space(name,next+len);
            if(next<name.size()&&digit(name[next]))chained=true;
        }
        if(chained)continue;
        if(found&&(w!=result.w||h!=result.h))return {};
        result={w,h,"filename_explicit"};found=true;i=end-1;
    }
    return result;
}
inline Choice cold_launch(const std::string& jar,const std::unordered_map<std::string,std::string>& props) {
    for(const auto& item:props){
        std::string key=item.first;for(char& c:key)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        // A malformed or conflicting declaration blocks filename fallback.
        if((key=="nokia-midlet-original-display-size"||key=="lge-midlet-display-original-size")||key=="semc-screen-size")return automatic("",props);
    }
    return filename_size(jar);
}
}
