#pragma once
#include <algorithm>
#include <charconv>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace host_midlet {
struct Choice {
    int number;
    std::string label;
    std::string class_name;
};

inline std::string trimmed(std::string_view value) {
    const auto first=value.find_first_not_of(" \t\r");
    if(first==value.npos)return {};
    return std::string(value.substr(first,value.find_last_not_of(" \t\r")-first+1));
}

template<class Props, class HasClass>
std::vector<Choice> choices(const Props& props, HasClass has_class) {
    std::map<int,std::string_view> entries;
    for(const auto& [key,value]:props) {
        if(key.size()<8)continue;
        constexpr std::string_view prefix="midlet-";
        if(!std::equal(prefix.begin(),prefix.end(),key.begin(),[](char lower,char input){
            return lower==(input>='A'&&input<='Z'?input-'A'+'a':input);
        }))continue;
        if(key[7]<'1'||key[7]>'9')continue;
        int number=0;
        const auto parsed=std::from_chars(key.data()+7,key.data()+key.size(),number);
        if(parsed.ec==std::errc{} && parsed.ptr==key.data()+key.size())
            entries.emplace(number,value);
    }
    std::vector<Choice> result;
    int next=1;
    for(const auto& [number,value]:entries) {
        if(number!=next++)break;
        const auto first=value.find(',');
        const auto last=value.rfind(',');
        // Also accept the class-only form already recognized for MIDlet-1.
        std::string name=trimmed(last==value.npos?value:value.substr(last+1));
        std::replace(name.begin(),name.end(),'.','/');
        if(name.empty() || !has_class(name))continue;
        std::string label=first!=value.npos && first!=last?trimmed(value.substr(0,first)):std::string{};
        result.push_back({number,label.empty()?name:std::move(label),std::move(name)});
    }
    return result;
}
} // namespace host_midlet
