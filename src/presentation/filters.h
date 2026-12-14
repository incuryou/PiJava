#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "../logical_screen.h"

// Host-only, fixed viewport effects. No allocation, source writes or VM state.
namespace display_filter {
enum class Filter : int { Original=0, Bilinear, Scale2x, Lcd, Crt, ScanlinesDX };
constexpr int count=6, width=480, height=640;
inline bool valid(Filter filter){return int(filter)>=0&&int(filter)<count;}
inline Filter normalized(Filter filter){return valid(filter)?filter:Filter::Original;}
inline const char* name(Filter filter){
    switch(normalized(filter)){
    case Filter::Bilinear:return "双线性";
    case Filter::Scale2x:return "Scale2x";
    case Filter::Lcd:return "LCD 网格";
    case Filter::Crt:return "CRT 扫描线";
    case Filter::ScanlinesDX:return "ScanlinesDX";
    default:return "原画";
    }
}
namespace detail {
inline uint32_t rgb(const uint8_t* source,int w,int x,int y){
    const auto* p=source+(size_t(y)*w+x)*3;
    return 0xff000000u|uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16);
}
inline uint32_t gain(uint32_t c,unsigned numerator,unsigned denominator){
    uint32_t out=0xff000000u;
    for(int shift=0;shift<24;shift+=8)
        out|=std::min(255u,(((c>>shift)&255u)*numerator+denominator/2)/denominator)<<shift;
    return out;
}
inline uint32_t bilinear(const uint8_t* source,int w,int h,int x,int y,int width=display_filter::width,int height=display_filter::height){
    // Center-aligned coordinates: ((output+.5)*source/output_size)-.5.
    int nx=(2*x+1)*w-width,ny=(2*y+1)*h-height;
    int sx=0,sy=0,fx=0,fy=0;
    if(nx>0){sx=nx/(2*width);fx=nx%(2*width);}
    if(ny>0){sy=ny/(2*height);fy=ny%(2*height);}
    if(sx>=w-1){sx=w-1;fx=0;}
    if(sy>=h-1){sy=h-1;fy=0;}
    const int right=std::min(sx+1,w-1),bottom=std::min(sy+1,h-1);
    const uint32_t c[]={rgb(source,w,sx,sy),rgb(source,w,right,sy),rgb(source,w,sx,bottom),rgb(source,w,right,bottom)};
    const unsigned weights[]={unsigned((2*width-fx)*(2*height-fy)),unsigned(fx*(2*height-fy)),unsigned((2*width-fx)*fy),unsigned(fx*fy)};
    const unsigned denominator=4u*width*height;
    uint32_t out=0xff000000u;
    for(int shift=0;shift<24;shift+=8){
        unsigned sum=0;for(int i=0;i<4;++i)sum+=((c[i]>>shift)&255u)*weights[i];
        out|=((sum+denominator/2)/denominator)<<shift;
    }
    return out;
}
// Keep legacy and magnification phases unchanged. At adaptive reductions,
// align on pixel centres instead of dropping the source's last row/column.
// size may already be the 2x virtual grid for the Scale2x filter.
inline int nearest_axis(int pixel,int64_t size,int extent,bool centered){
    return int((2*pixel+int(centered))*size/(2*extent));
}
inline uint32_t scale2x(const uint8_t* source,int w,int h,int x,int y,int width=display_filter::width,int height=display_filter::height){
    const bool adaptive=width!=display_filter::width||height!=display_filter::height;
    const int vx=nearest_axis(x,2LL*w,width,adaptive&&w>width);
    const int vy=nearest_axis(y,2LL*h,height,adaptive&&h>height);
    const int sx=vx/2,sy=vy/2;
    const uint32_t b=rgb(source,w,sx,std::max(0,sy-1)),d=rgb(source,w,std::max(0,sx-1),sy),
        e=rgb(source,w,sx,sy),f=rgb(source,w,std::min(w-1,sx+1),sy),hue=rgb(source,w,sx,std::min(h-1,sy+1));
    if(b==hue||d==f)return e;
    if(!(vy&1))return !(vx&1)?(d==b?d:e):(b==f?f:e);
    return !(vx&1)?(d==hue?d:e):(hue==f?f:e);
}
inline const std::array<uint16_t,48*64>& scanlinesdx_gains(){
    // Formula reference: R-YaTian/DraStic_rev_i18n at
    // 090c4ec0e914f415bf13d38ce642d7ef5918178b,
    // universal/assets/shaders/ScanlinesdX.dsd and .dfx (nearest sampling).
    // amount=170, intensity=.5; .6*1.1*.8*(cos(sum)+cos(diff)).
    // Center UVs reduce to exact integer phases modulo 384. The 48x64
    // period needs only 6 KiB; lazy Q12 storage has no heap/OOM path and
    // removes every trigonometric call from subsequent frame rendering.
    static const std::array<uint16_t,48*64> table=[] {
        std::array<uint16_t,48*64> values{};
        for(int y=0;y<64;++y)for(int x=0;x<48;++x){
            const int sum=(136*x+102*y+119)%384;
            const int delta=136*x-102*y+17;
            const int difference=(delta%384+384)%384; // GLSL fract for negatives.
            const double a=(double(sum)/384.0-.5)*3.1415926*.5;
            const double b=(double(difference)/384.0-.5)*3.1415926*.5;
            values[size_t(y)*48+x]=uint16_t(.6*1.1*.8*(std::cos(a)+std::cos(b))*4096.0+.5);
        }
        return values;
    }();
    return table;
}
}
namespace detail {
struct BilinearColumn { int left, right; unsigned lo, hi; };
inline BilinearColumn interpolate_axis(int p,int src,int dst){
    const unsigned extent=unsigned(2*dst);
    const int n=(2*p+1)*src-dst;
    if(n<=0)return {0, std::min(1,src-1),extent,0};
    const int left=n/int(extent);
    if(left>=src-1)return {src-1,src-1,extent,0};
    const unsigned hi=unsigned(n)%extent;
    return {left,left+1,extent-hi,hi};
}
// One division per frame. For a 32-bit numerator the rounded-up reciprocal
// can overestimate by at most one; test the product and correct exactly.
struct FixedDivisor {
    const uint64_t reciprocal;
    const unsigned divisor;
    explicit FixedDivisor(unsigned d):reciprocal(((uint64_t(1)<<32)+d-1)/d),divisor(d){}
    unsigned divide(unsigned n)const{
        const unsigned q=unsigned((reciprocal*n)>>32);
        return q-(uint64_t(q)*divisor>n);
    }
};
inline void render_bilinear(uint32_t* output,size_t pitch,const uint8_t* source,int w,int h,int width,int height){
    std::array<BilinearColumn,1280> columns;
    for(int x=0;x<width;++x)columns[x]=interpolate_axis(x,w,width);
    const unsigned denominator=4u*width*height;
    const FixedDivisor div(denominator);
    for(int y=0;y<height;++y){
        const auto ay=interpolate_axis(y,h,height);
        const auto* upper=source+size_t(ay.left)*w*3;
        const auto* lower=source+size_t(ay.right)*w*3;
        auto* dest=output+size_t(y)*pitch;
        for(int x=0;x<width;++x){
            const auto ax=columns[x];
            const auto* a=upper+ax.left*3;const auto* b=upper+ax.right*3;
            const auto* c=lower+ax.left*3;const auto* d=lower+ax.right*3;
            uint32_t rgba=0xff000000u;
            for(unsigned channel=0;channel<3;++channel){
                const unsigned high=a[channel]*ax.lo+b[channel]*ax.hi;
                const unsigned low=c[channel]*ax.lo+d[channel]*ax.hi;
                rgba|=div.divide(high*ay.lo+low*ay.hi+denominator/2)<<(channel*8);
            }
            dest[x]=rgba;
        }
    }
}
template<Filter filter>
inline void render_nearest(uint32_t* output,size_t pitch,const uint8_t* source,int w,int h,int width,int height){
    constexpr bool scale=filter==Filter::Scale2x,dx=filter==Filter::ScanlinesDX;
    const bool adaptive=width!=display_filter::width||height!=display_filter::height;
    const bool center_x=dx||(adaptive&&w>width),center_y=dx||(adaptive&&h>height);
    std::array<int,1280> columns;
    for(int x=0;x<width;++x)columns[x]=nearest_axis(x,(scale?2:1)*w,width,center_x);
    const uint16_t* gains=nullptr;
    if constexpr(dx)gains=scanlinesdx_gains().data();
    int previous=-1;
    for(int y=0;y<height;++y){
        const int vy=nearest_axis(y,(scale?2:1)*h,height,center_y);
        auto* dest=output+size_t(y)*pitch;
        if constexpr(filter==Filter::Original){
            if(vy==previous){
                std::copy_n(dest-pitch,width,dest);
                continue;
            }
            previous=vy;
        }
        const int sy=scale?vy/2:vy;
        const auto* line=source+size_t(sy)*w*3;
        for(int x=0;x<width;++x){
            const int vx=columns[x],sx=scale?vx/2:vx;
            uint32_t c=rgb(line,w,sx,0);
            if constexpr(scale){
                const int top=sy>0?sy-1:0,bottom=std::min(h-1,sy+1);
                const uint32_t b=rgb(source,w,sx,top),d=rgb(line,w,std::max(0,sx-1),0),
                    f=rgb(line,w,std::min(w-1,sx+1),0),hue=rgb(source,w,sx,bottom);
                if(b!=hue&&d!=f){
                    if(!(vy&1))c=!(vx&1)?(d==b?d:c):(b==f?f:c);
                    else c=!(vx&1)?(d==hue?d:c):(hue==f?f:c);
                }
            } else if constexpr(filter==Filter::Lcd){
                uint32_t masked=0xff000000u;
                for(unsigned channel=0;channel<3;++channel){
                    unsigned value=(c>>(channel*8))&255u;
                    if(channel!=unsigned(x%3))value=value*3/4;
                    if(y&1)value=value*7/8;
                    masked|=value<<(channel*8);
                }
                c=masked;
            } else if constexpr(filter==Filter::Crt){
                if(y&1)c=0xff000000u|((c&255u)*3/4)|((((c>>8)&255u)*3/4)<<8)|((((c>>16)&255u)*3/4)<<16);
            } else if constexpr(dx)c=gain(c,gains[size_t(y&63)*48+x%48],4096);
            dest[x]=c;
        }
    }
}
}
// RGB888 is tightly packed; width, height and pitch are in uint32_t pixels
// for the destination. The logical extent bounds the integer filter maths.
inline void render(uint32_t* output,size_t pitch,const uint8_t* source,int w,int h,Filter filter,int output_width=width,int output_height=height){
    if(!output||!source||!logical_screen::valid_extent(w,h)||output_width<1||output_width>1280||
       output_height<1||output_height>720||pitch<size_t(output_width)||
       (output_height>1&&pitch>(size_t(PTRDIFF_MAX)/sizeof(uint32_t)-size_t(output_width))/size_t(output_height-1)))return;
    switch(normalized(filter)){
    case Filter::Bilinear:detail::render_bilinear(output,pitch,source,w,h,output_width,output_height);break;
    case Filter::Scale2x:detail::render_nearest<Filter::Scale2x>(output,pitch,source,w,h,output_width,output_height);break;
    case Filter::Lcd:detail::render_nearest<Filter::Lcd>(output,pitch,source,w,h,output_width,output_height);break;
    case Filter::Crt:detail::render_nearest<Filter::Crt>(output,pitch,source,w,h,output_width,output_height);break;
    case Filter::ScanlinesDX:detail::render_nearest<Filter::ScanlinesDX>(output,pitch,source,w,h,output_width,output_height);break;
    default:detail::render_nearest<Filter::Original>(output,pitch,source,w,h,output_width,output_height);break;
    }
}
}
