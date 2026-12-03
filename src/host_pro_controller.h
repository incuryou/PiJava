#pragma once
#include "pro_controller_layout.h"
#include <cstdio>
#include <vector>
namespace host_pro {
class Preview {
    bool attempted_=false;
    std::vector<uint32_t> pixels_,precomp_;
    std::vector<std::pair<int,int>> row_spans_;
    static constexpr uint32_t kPrecompBg=0xfff7f4f2u; // host_menu::color(0xf2f4f7)
    host_controller::Legends labels_;
    std::array<host_controller::FittedInk,16> fitted_;
    host_controller::InkMeasure measure_=nullptr;
    bool fitted_ready_=false;
public:
    bool load(const char* path){
        if(attempted_)return !pixels_.empty();attempted_=true;
        std::FILE* file=path?std::fopen(path,"rb"):nullptr;if(!file)return false;
        pixels_.resize(size_t(image_w)*image_h);
        bool ok=std::fread(pixels_.data(),4,pixels_.size(),file)==pixels_.size()&&std::fgetc(file)==EOF&&!std::ferror(file);
        if(std::fclose(file)!=0)ok=false;
        if(!ok){std::vector<uint32_t>{}.swap(pixels_);return false;}
        precomp_.resize(pixels_.size());
        row_spans_.assign(size_t(image_h),{image_w,0});
        const uint32_t bg=host_menu::color(0xf2f4f7);
        for(int y=0;y<image_h;++y){
            int first=image_w,last=0;
            for(int x=0;x<image_w;++x){
                const size_t idx=size_t(y)*image_w+size_t(x);
                const uint32_t src=pixels_[idx];const unsigned a=src>>24;
                if(!a){precomp_[idx]=bg;continue;}
                if(first==image_w)first=x;
                last=x+1;
                if(a==255u){precomp_[idx]=src|0xff000000u;continue;}
                const unsigned inv=255u-a;
                const unsigned r=(((src&255u)*a+(bg&255u)*inv+128u)*257u)>>16;
                const unsigned g=((((src>>8)&255u)*a+((bg>>8)&255u)*inv+128u)*257u)>>16;
                const unsigned b=((((src>>16)&255u)*a+((bg>>16)&255u)*inv+128u)*257u)>>16;
                precomp_[idx]=0xff000000u|r|(g<<8)|(b<<16);
            }
            row_spans_[size_t(y)]={first,last};
        }
        return ok;
    }
    const host_controller::Legends& labels()const{return labels_;}
    void render(uint32_t* frame,size_t pitch,const host_keymap::Config& config,bool standard,int selected,
                const host_menu::Text& text,const host_menu::CenteredText& center,host_controller::InkMeasure measure=nullptr,int offset_x=0){
        if(!frame||pitch<1280||image_x+offset_x<0||image_x+offset_x+image_w>1280)return;
        if(pixels_.empty())host_menu::rect(frame,pitch,image_x+offset_x+35,image_y+70,image_w-70,image_h-95,host_menu::color(0x343a42));
        else {
            const uint32_t bg=host_menu::color(0xf2f4f7);
            for(int y=0;y<image_h;++y){
                const auto span=row_spans_[size_t(y)];
                if(span.first>=span.second)continue;
                const uint32_t* src_row=pixels_.data()+size_t(y)*image_w;
                const uint32_t* pre_row=precomp_.data()+size_t(y)*image_w;
                uint32_t* dst_row=frame+size_t(image_y+y)*pitch+size_t(image_x+offset_x);
                for(int x=span.first;x<span.second;++x){
                    const uint32_t src=src_row[x];const unsigned alpha=src>>24;if(!alpha)continue;
                    if(alpha==255u){dst_row[x]=src|0xff000000u;continue;}
                    if(dst_row[x]==bg){dst_row[x]=pre_row[x];continue;}
                    const uint32_t dst=dst_row[x];const unsigned inv=255u-alpha;
                    const unsigned r=(((src&255u)*alpha+(dst&255u)*inv+128u)*257u)>>16;
                    const unsigned g=((((src>>8)&255u)*alpha+((dst>>8)&255u)*inv+128u)*257u)>>16;
                    const unsigned b=((((src>>16)&255u)*alpha+((dst>>16)&255u)*inv+128u)*257u)>>16;
                    dst_row[x]=0xff000000u|r|(g<<8)|(b<<16);
                }
            }
        }
        const bool changed=labels_.update(config,standard,0);
        if(changed||!fitted_ready_||measure_!=measure){
            measure_=measure;fitted_ready_=true;
            for(size_t n=0;n<button_faces.size();++n){fitted_[n]=host_controller::FittedInk{};host_controller::fit_button(labels_.label(button_faces[n].input),button_faces[n],measure,fitted_[n]);}
        }
        for(size_t n=0;n<button_faces.size();++n){const auto& face=button_faces[n];const auto& fitted=fitted_[n];
            for(int row=0;row<fitted.count;++row){const auto& run=fitted.runs[size_t(row)];const int width=run.tag?face.tag.w:face.phone.w;
                if(center)center(run.cx+offset_x,run.cy,run.text,host_menu::color(0xffffff),run.font,width);
                else if(text)text(run.cx+offset_x-run.w/2,run.cy-run.h/2,run.text,host_menu::color(0xffffff),run.font,width);
            }
            if(fitted.lock){const int x=fitted.lock_x+offset_x,y=fitted.lock_y;
                host_menu::rect(frame,pitch,x-2,y,5,3,host_menu::color(0xffffff));
                host_menu::rect(frame,pitch,x-1,y-2,3,1,host_menu::color(0xffffff));
                host_menu::rect(frame,pitch,x-1,y-2,1,2,host_menu::color(0xffffff));host_menu::rect(frame,pitch,x+1,y-2,1,2,host_menu::color(0xffffff));
            }
            // Metrics that cannot fit are reported visibly, never by erasing
            // a different valid legend. These marks need no font glyph.
            const auto warning=[&](const host_controller::Inset& area){const int x=area.x+area.w/2+offset_x,y=area.y+area.h/2;host_menu::rect(frame,pitch,x-1,y-3,2,4,host_menu::color(0xffcf50));host_menu::rect(frame,pitch,x-1,y+2,2,2,host_menu::color(0xffcf50));};
            if(fitted.main_fallback)warning(face.phone);
            if(fitted.tag_fallback)warning(face.tag);
        }
        if(selected>=host_keymap::SUp&&selected<=host_keymap::SRight)selected=host_controller::Menu;
        if(selected>=host_keymap::RUp&&selected<=host_keymap::RRight)selected=host_keymap::R3;
        for(const auto& a:button_faces)if(a.input==selected){
            const int cx=a.cx+offset_x,cy=a.cy,rx=int(a.rx)+3,ry=int(a.ry)+3;
            for(int y=cy-ry-2;y<=cy+ry+2;++y)for(int x=cx-rx-2;x<=cx+rx+2;++x){
                const double d=double(x-cx)*(x-cx)/(rx*rx)+double(y-cy)*(y-cy)/(ry*ry);
                if(d>=.86&&d<=1.13)frame[size_t(y)*pitch+x]=host_menu::color(0xd91538);
            }
        }
    }
};
}
