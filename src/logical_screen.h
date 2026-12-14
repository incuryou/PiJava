#pragma once
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <string>
// Java canvas dimensions are independent of the fixed 480x640 host viewport.
namespace logical_screen {
constexpr int min_axis=16,max_axis=800,max_pixels=640*640;
// Share the same bounded pixel budget with presentation. The low-level
// presenter also accepts thin contract fixtures; Java canvases retain min16.
inline bool valid_extent(int w,int h) {
    return w>=1&&h>=1&&w<=max_axis&&h<=max_axis&&int64_t(w)*h<=max_pixels;
}
inline bool valid(int w,int h) { return w>=min_axis&&h>=min_axis&&valid_extent(w,h); }
// Short bounded dimensions shared by .screen, vendor attributes and filename hints.
// The menu always saves ASCII WxH. Never infer from two
// independent numbers (years, version strings, JAR sizes, directory names).
// The Switch keyboard and Chinese filenames can supply full-width digits
// even with an ASCII 'x'. Narrow just U+FF10..FF19 and U+3000; leave other
// UTF-8, unknown punctuation and the game's actual filename untouched.
inline std::string narrow_dimension_text(std::string text) {
    size_t out=0;
    for(size_t i=0;i<text.size();) {
        if(text.size()-i>=3) {
            const auto last=static_cast<unsigned char>(text[i+2]);
            if(text[i]=='\xef'&&text[i+1]=='\xbc'&&last>=0x90&&last<=0x99) {
                text[out++]=char('0'+last-0x90);i+=3;continue;
            }
            if(text[i]=='\xe3'&&text[i+1]=='\x80'&&last==0x80) {
                text[out++]=' ';i+=3;continue;
            }
        }
        text[out++]=text[i++];
    }
    text.resize(out);
    return text;
}
inline bool dimension_digit(char c) {return c>='0'&&c<='9';}
inline size_t skip_space(const std::string& s,size_t p) {
    while(p<s.size()&&(s[p]==' '||s[p]=='\t'))++p;
    return p;
}
inline size_t separator_bytes(const std::string& s,size_t p) {
    if(p>=s.size())return 0;
    if(s[p]=='x'||s[p]=='X'||s[p]=='*')return 1;
    if(s.compare(p,2,u8"×")==0)return 2;
    if(s.compare(p,3,u8"ｘ")==0||s.compare(p,3,u8"Ｘ")==0||s.compare(p,3,u8"＊")==0)return 3;
    return 0;
}
inline bool read_pair(const std::string& s,size_t start,size_t& end,int& w,int& h) {
    size_t p=start;
    auto number=[&](int& out){
        if(p>=s.size()||!dimension_digit(s[p]))return false;
        while(p<s.size()&&dimension_digit(s[p])){
            out=out*10+(s[p++]-'0');
            if(out>max_axis||p-start>32)return false;
        }
        return true;
    };
    int a=0,b=0;
    if(!number(a))return false;
    p=skip_space(s,p);
    const size_t len=separator_bytes(s,p);
    if(!len)return false;
    p=skip_space(s,p+len);
    if(!number(b)||!valid(a,b))return false;
    w=a;h=b;end=p;return true;
}
inline bool parse(const std::string& raw,int& w,int& h) {
    if(raw.size()>32)return false;
    const auto text=narrow_dimension_text(raw);
    size_t p=text.compare(0,3,"\xef\xbb\xbf")==0?3:0;
    int a=0,b=0;
    if(!read_pair(text,skip_space(text,p),p,a,b))return false;
    p=skip_space(text,p);
    if(p<text.size()&&text[p]=='\r')++p;
    if(p<text.size()&&text[p]=='\n')++p;
    if(p!=text.size())return false;
    w=a;h=b;return true;
}
// Missing sidecar is the default. Bad/unreadable files never select a size.
inline int sidecar(const std::string& jar,int& w,int& h) {
    w=240;h=320;if(jar.empty())return 0;
    const std::string path=jar+".screen";FILE* f=std::fopen(path.c_str(),"rb");
    if(!f){
        if(errno!=ENOENT)return -1;
        f=std::fopen((path+".previous").c_str(),"rb");
        if(!f)return errno==ENOENT?0:-1;
    }
    char bytes[33];size_t n=std::fread(bytes,1,sizeof(bytes),f);bool ok=!std::ferror(f);ok=std::fclose(f)==0&&ok;
    return ok&&n<=32&&parse(std::string(bytes,n),w,h)?1:-1;
}
struct View {
    // Legacy output policy: fixed 480x640 game viewport. The Java canvas
    // resolution is only the source sampling grid; it never changes the
    // host output rectangle or adds aspect-ratio-dependent letterboxing.
    int x=0,y=0,w=480,h=640,sw=240,sh=320;
    explicit View(int width,int height):sw(width),sh(height) {
        if(!valid(width,height)){w=h=0;return;}
    }
    bool point(int px,int py,int& sx,int& sy) const {
        if(px<0||py<0||px>=w||py>=h)return false;
        sx=int(int64_t(px)*sw/w);sy=int(int64_t(py)*sh/h);return true;
    }
    // No rotation or resolution-dependent fit: all logical canvas sizes are
    // stretched into the same fixed 480x640 host viewport.
    bool host_point(int px,int py,int& sx,int& sy) const {
        if(px<400||py<40||px>=880||py>=680)return false;
        return point(px-400,py-40,sx,sy);
    }
    uint32_t sample(const uint8_t* rgb,int px,int py) const {
        int sx=0,sy=0;if(!point(px,py,sx,sy))return 0xff000000u;
        const auto* p=rgb+(size_t(sy)*sw+sx)*3;
        return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|0xff000000u;
    }
};
}
