#pragma once
#include <string>

namespace manifest_attributes {
// Work in bytes until a logical attribute is complete. A UTF-8 character may
// straddle a continuation. The first space marks a continuation; later ones
// belong to the value. JAD input may have blank lines between attributes.
template<class Emit>
inline void read(const std::string& input,bool main_section_only,Emit emit) {
    size_t pos=input.compare(0,3,"\xef\xbb\xbf")==0?3:0;
    std::string record;
    bool seen=false;
    auto flush=[&]{
        const size_t colon=record.find(':');
        if(colon!=std::string::npos && colon!=0){
            size_t value=colon+1;
            if(value<record.size() && (record[value]==' '||record[value]=='\t'))++value;
            emit(record.substr(0,colon),record.substr(value));seen=true;
        }
        record.clear();
    };
    while(pos<input.size()){
        size_t end=input.find_first_of("\r\n",pos);
        if(end==std::string::npos)end=input.size();
        if(end==pos){
            flush();
            if(main_section_only && seen)return;
        } else if((input[pos]==' '||input[pos]=='\t') && !record.empty()) {
            record.append(input,pos+1,end-pos-1);
        } else {
            flush();record.assign(input,pos,end-pos);
        }
        pos=end;
        if(pos<input.size() && input[pos]=='\r')++pos;
        if(pos<input.size() && input[pos]=='\n')++pos;
    }
    flush();
}
}
