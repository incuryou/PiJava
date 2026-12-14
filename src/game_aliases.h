#pragma once
#include "game_names.h"
#include <string_view>
#include "host_menu_settings.h"

// Host display aliases only. Neither JAR paths nor Java/save identities change.
// One ASCII config path, UTF-8 values, hex-encoded original path keys.
namespace game_aliases {
constexpr size_t max_chars=64,max_file=8*1024*1024;
inline bool normalize(const std::string& input,std::string& out){
    // Every accepted UTF-16 code unit occupies at most three UTF-8 bytes.
    if(input.size()>max_chars*3)return false;
    std::vector<uint32_t> cps;cps.reserve(input.size());
    if(!game_names::utf8_codepoints(input,&cps))return false;
    size_t units=0;for(auto c:cps)units+=c>0xffff?2:1;
    if(units>max_chars)return false; // Match the system keyboard's UTF-16 limit.
    for(auto c:cps)if(c<32||(c>=127&&c<=159)||c==0x2028||c==0x2029)return false;
    out=input;
    while(!out.empty()&&(out[0]==' '||out.compare(0,3,"\xe3\x80\x80")==0))out.erase(0,out[0]==' '?1:3);
    while(!out.empty()&&(out.back()==' '||(out.size()>=3&&out.compare(out.size()-3,3,"\xe3\x80\x80")==0)))out.resize(out.size()-(out.back()==' '?1:3));
    return true;
}
inline void append_hex(std::string& out,const std::string& path){
    size_t at=out.size();out.resize(at+2*path.size());
    for(unsigned char c:path){out[at++]="0123456789abcdef"[c>>4];out[at++]="0123456789abcdef"[c&15];}
}
inline std::string hex(const std::string& path){
    std::string out;append_hex(out,path);return out;
}
inline bool unhex(std::string_view text,std::string& path){
    if(text.empty()||text.size()>8192||text.size()%2)return false;
    path.clear();path.reserve(text.size()/2);int high=-1;
    for(char c:text){int n=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;if(n<0)return false;
        if(high<0)high=n;else{char b=char(high*16+n);if(!b)return false;path+=b;high=-1;}}
    return true;
}
struct Store {
    std::map<std::string,std::string> values;
    bool writable=false;
    bool load(const std::string& file){
        writable=false;errno=0;FILE* f=std::fopen(file.c_str(),"rb");
        if(!f&&errno==ENOENT){errno=0;f=std::fopen((file+".previous").c_str(),"rb");if(!f&&errno==ENOENT){values.clear();writable=true;return true;}}
        if(!f)return false;
        std::string record;char buf[4096];size_t n;
        while((n=std::fread(buf,1,sizeof(buf),f))!=0){record.append(buf,n);if(record.size()>max_file)break;}
        bool ok=!std::ferror(f)&&record.size()<=max_file;ok=std::fclose(f)==0&&ok;
        const std::string header="J2ME_NAMES 1\n";if(!ok||record.compare(0,header.size(),header)!=0)return false;
        std::map<std::string,std::string> parsed;
        for(size_t pos=header.size();pos<record.size();){
            size_t end=record.find('\n',pos),tab=record.find('\t',pos);std::string path,name;
            if(end==std::string::npos||tab==std::string::npos||tab>=end||end-tab-1>max_chars*3||
                !unhex(std::string_view(record).substr(pos,tab-pos),path)||
                !normalize(record.substr(tab+1,end-tab-1),name)||name.empty())return false;
            // Files written here are sorted. Still accept unsorted older rows
            // and reject duplicate paths, without two tree lookups per alias.
            if(parsed.empty()||parsed.rbegin()->first<path)
                parsed.emplace_hint(parsed.end(),std::move(path),std::move(name));
            else if(!parsed.emplace(std::move(path),std::move(name)).second)return false;
            pos=end+1;
        }
        values.swap(parsed);writable=true;return true;
    }
    std::string label(const std::string& path,const std::string& fallback)const{
        auto i=values.find(path);return i==values.end()?fallback:i->second;
    }
    bool set(const std::string& file,const std::string& path,const std::string& input){
        std::string name;if(!writable||path.empty()||path.size()>4096||path.find('\0')!=std::string::npos||!normalize(input,name))return false;
        // Stream one substitution into the same sorted format. Do not clone
        // the entire tree for an edit; commit memory only after file success.
        auto pos=values.lower_bound(path);
        const bool exists=pos!=values.end()&&pos->first==path;
        std::string record="J2ME_NAMES 1\n";
        size_t bytes=record.size()+(name.empty()?0:2*path.size()+name.size()+2);
        for(auto it=values.begin();it!=values.end();++it)if(!exists||it!=pos){
            if(it->first.size()>4096||it->second.size()>max_chars*3)return false;
            bytes+=it->first.size()*2+it->second.size()+2;
            if(bytes>max_file)return false;
        }
        record.reserve(bytes);
        auto append=[&](const std::string& key,const std::string& value){
            append_hex(record,key);record+='\t';record+=value;record+='\n';
        };
        auto it=values.begin();
        for(;it!=pos;++it)append(it->first,it->second);
        if(!name.empty())append(path,name);
        if(exists)++it;
        for(;it!=values.end();++it)append(it->first,it->second);
        if(!host_menu::save_record(file,record))return false;
        if(name.empty()){if(exists)values.erase(pos);}
        else if(exists)pos->second=std::move(name);
        else values.emplace_hint(pos,path,std::move(name));
        return true;
    }
};
}
