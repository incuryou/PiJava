#ifndef J2MEVM_RASTER_PRIMITIVES_H
#define J2MEVM_RASTER_PRIMITIVES_H
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// CPU-only rasterization. Work is limited to visible destination pixels even
// when a MIDlet passes enormous/offscreen coordinates. Geometry uses widened
// coordinates; clipping never changes a shape's rasterization or dotted phase.
namespace raster_primitives {
struct Bounds { int64_t left, top, right, bottom; };
inline Bounds intersect(Bounds a, Bounds b) {
    return {std::max(a.left,b.left),std::max(a.top,b.top),std::min(a.right,b.right),std::min(a.bottom,b.bottom)};
}
// Exact unsigned floor(v / 255) for all 0 <= v <= 65534 (covers 255*255 + 127 = 65152).
inline uint32_t div255_floor(uint32_t v) { return (v + 1u + (v >> 8)) >> 8; }
struct Surface {
    std::vector<uint8_t>& pixels; int w, h; Bounds clip;
    // Optional straight-alpha target, used by mutable Nokia images. Existing
    // opaque surfaces do not allocate an alpha plane.
    std::vector<uint8_t>* alpha=nullptr;
    unsigned opacity=255;

    Bounds bounds() const { return intersect({0,0,w,h},clip); }
    void put_in_bounds(int64_t x,int64_t y,uint32_t rgb,const Bounds& b) {
        if(x<b.left||x>=b.right||y<b.top||y>=b.bottom) return;
        size_t pi=size_t(y)*size_t(w)+size_t(x);
        size_t i=pi*3;
        if(i+2>=pixels.size()) return;
        unsigned sa=opacity;
        if(!sa)return;
        uint8_t* p=pixels.data()+i;
        uint8_t* ap=(alpha&&pi<alpha->size())?alpha->data()+pi:nullptr;
        const unsigned r=(rgb>>16)&255, g=(rgb>>8)&255, bl=rgb&255;
        if(sa==255) {
            p[0]=uint8_t(r);p[1]=uint8_t(g);p[2]=uint8_t(bl);
            if(ap)*ap=255;
            return;
        }
        unsigned da=ap?*ap:255;
        if(da==255) {
            const unsigned inv=255-sa;
            p[0]=uint8_t(div255_floor(r*sa+unsigned(p[0])*inv+127u));
            p[1]=uint8_t(div255_floor(g*sa+unsigned(p[1])*inv+127u));
            p[2]=uint8_t(div255_floor(bl*sa+unsigned(p[2])*inv+127u));
            return;
        }
        if(da==0) {
            p[0]=uint8_t(r);p[1]=uint8_t(g);p[2]=uint8_t(bl);
            if(ap)*ap=uint8_t(sa);
            return;
        }
        const unsigned denom=sa*255+da*(255-sa);
        const unsigned sw=sa*255, dw=da*(255-sa), half=denom/2;
        p[0]=uint8_t((r*sw+unsigned(p[0])*dw+half)/denom);
        p[1]=uint8_t((g*sw+unsigned(p[1])*dw+half)/denom);
        p[2]=uint8_t((bl*sw+unsigned(p[2])*dw+half)/denom);
        *ap=uint8_t(div255_floor(denom+127u));
    }
    void put(int64_t x,int64_t y,uint32_t rgb) {
        put_in_bounds(x,y,rgb,bounds());
    }
    void fill_span(int64_t y,int64_t x0,int64_t x1,uint32_t rgb,const Bounds& b) {
        if(y<b.top||y>=b.bottom) return;
        if(x0<b.left) x0=b.left;
        if(x1>b.right) x1=b.right;
        if(x0>=x1) return;
        const unsigned sa=opacity;
        if(!sa) return;
        const size_t count=size_t(x1-x0);
        const size_t pi0=size_t(y)*size_t(w)+size_t(x0);
        if((pi0+count)*3>pixels.size()) return;
        uint8_t* p=pixels.data()+pi0*3;
        const uint8_t r=uint8_t((rgb>>16)&255), g=uint8_t((rgb>>8)&255), bl=uint8_t(rgb&255);
        uint8_t* ap=(alpha&&pi0+count<=alpha->size())?alpha->data()+pi0:nullptr;
        if(sa==255) {
            if(r==g&&g==bl) {
                std::memset(p,r,count*3);
            } else {
                for(size_t n=count;n--;p+=3){p[0]=r;p[1]=g;p[2]=bl;}
            }
            if(ap) std::memset(ap,255,count);
            return;
        }
        const unsigned inv=255u-sa;
        const unsigned sr=unsigned(r)*sa+127u, sg=unsigned(g)*sa+127u, sb=unsigned(bl)*sa+127u;
        if(!ap) {
            for(size_t n=count;n--;p+=3) {
                p[0]=uint8_t(div255_floor(sr+unsigned(p[0])*inv));
                p[1]=uint8_t(div255_floor(sg+unsigned(p[1])*inv));
                p[2]=uint8_t(div255_floor(sb+unsigned(p[2])*inv));
            }
            return;
        }
        const unsigned sw=sa*255u;
        for(size_t i=0;i<count;++i,p+=3) {
            const unsigned da=ap[i];
            if(da==255) {
                p[0]=uint8_t(div255_floor(sr+unsigned(p[0])*inv));
                p[1]=uint8_t(div255_floor(sg+unsigned(p[1])*inv));
                p[2]=uint8_t(div255_floor(sb+unsigned(p[2])*inv));
            } else if(da==0) {
                p[0]=r;p[1]=g;p[2]=bl;ap[i]=uint8_t(sa);
            } else {
                const unsigned dw=da*inv, denom=sw+dw, half=denom/2;
                p[0]=uint8_t((unsigned(r)*sw+unsigned(p[0])*dw+half)/denom);
                p[1]=uint8_t((unsigned(g)*sw+unsigned(p[1])*dw+half)/denom);
                p[2]=uint8_t((unsigned(bl)*sw+unsigned(p[2])*dw+half)/denom);
                ap[i]=uint8_t(div255_floor(denom+127u));
            }
        }
    }
};
inline bool array_range(size_t size,int offset,int scan,int w,int h) {
    if(w<=0||h<=0) return true;
    int64_t last=int64_t(h-1)*scan;
    int64_t lo=int64_t(offset)+std::min(int64_t(0),last);
    int64_t hi=int64_t(offset)+std::max(int64_t(0),last)+w-1;
    return lo>=0 && uint64_t(hi)<size;
}
inline uint32_t source_over(uint32_t source,uint32_t destination,bool alpha) {
    unsigned a=alpha ? source>>24 : 255;
    if(a==255) return source&0xffffff;
    if(!a) return destination&0xffffff;
    const unsigned inv=255u-a;
    const unsigned r=div255_floor(((source>>16)&255u)*a+((destination>>16)&255u)*inv);
    const unsigned g=div255_floor(((source>>8)&255u)*a+((destination>>8)&255u)*inv);
    const unsigned b=div255_floor((source&255u)*a+(destination&255u)*inv);
    return (r<<16)|(g<<8)|b;
}
template<class Predicate> inline void shape(Surface& s,int64_t x,int64_t y,int64_t w,int64_t h,
                                            uint32_t color,Predicate contains,bool outline,bool dotted=false) {
    if(w<=0||h<=0) return;
    auto b=intersect(s.bounds(),{x,y,x+w,y+h});
    for(int64_t yy=b.top;yy<b.bottom;++yy) for(int64_t xx=b.left;xx<b.right;++xx) {
        double u=double(xx-x)+0.5,v=double(yy-y)+0.5;
        if(!contains(u,v)) continue;
        if(outline && contains(u-1,v)&&contains(u+1,v)&&contains(u,v-1)&&contains(u,v+1)) continue;
        if(outline && dotted && ((xx-x+yy-y)&1)) continue;
        s.put(xx,yy,color);
    }
}
inline void rect(Surface& s,int64_t x,int64_t y,int w,int h,uint32_t color,bool outline,bool dotted=false) {
    if(w<0||h<0||(!outline && (!w||!h))) return;
    int64_t ww=int64_t(w)+(outline?1:0),hh=int64_t(h)+(outline?1:0);
    const auto sb=s.bounds();
    auto b=intersect(sb,{x,y,x+ww,y+hh});
    if(b.left>=b.right||b.top>=b.bottom) return;
    if(!outline) {
        for(int64_t yy=b.top;yy<b.bottom;++yy) s.fill_span(yy,b.left,b.right,color,sb);
        return;
    }
    auto put=[&](int64_t xx,int64_t yy){if(!dotted||!((xx-x+yy-y)&1))s.put_in_bounds(xx,yy,color,sb);};
    for(int64_t yy=b.top;yy<b.bottom;++yy) {
        if(yy==y||yy==y+hh-1) {
            if(!dotted) s.fill_span(yy,b.left,b.right,color,sb);
            else for(int64_t xx=b.left;xx<b.right;++xx)put(xx,yy);
        } else {
            if(x>=b.left&&x<b.right)put(x,yy);
            if(ww>1&&x+ww-1>=b.left&&x+ww-1<b.right)put(x+ww-1,yy);
        }
    }
}
inline double normalized_angle(double angle) {
    angle=std::fmod(angle,360.0);return angle<0?angle+360.0:angle;
}
inline bool in_sweep(double angle,int start,int sweep) {
    if(sweep>=360||sweep<=-360) return true;
    if(!sweep) return false;
    double extent=sweep<0 ? -double(sweep):double(sweep);
    double delta=normalized_angle(sweep<0 ? double(start)-angle : angle-double(start));
    return delta<=extent+1e-9;
}
inline void arc(Surface& s,int64_t x,int64_t y,int w,int h,int start,int sweep,
                uint32_t color,bool outline,bool dotted=false) {
    if(w<0||h<0||!sweep||(!outline&&(!w||!h))) return;
    double ww=double(w)+(outline?1:0),hh=double(h)+(outline?1:0);
    auto inside=[=](double u,double v) {
        double nx=(u-ww/2)/(ww/2),ny=(v-hh/2)/(hh/2);
        return nx*nx+ny*ny<=1.0+1e-12;
    };
    const auto sb=s.bounds();
    auto b=intersect(sb,{x,y,x+int64_t(ww),y+int64_t(hh)});
    if(b.left>=b.right||b.top>=b.bottom) return;
    if(!outline && (sweep>=360 || sweep<=-360)) {
        const double rx=ww*0.5, ry=hh*0.5;
        for(int64_t yy=b.top;yy<b.bottom;++yy) {
            const double v=double(yy-y)+0.5, ny=(v-ry)/ry, rem=1.0+1e-12-ny*ny;
            if(rem<0.0) continue;
            const double span=rx*std::sqrt(rem);
            int64_t x0=std::max(b.left, x+int64_t(std::floor(rx-span-0.5)));
            int64_t x1=std::min(b.right, x+int64_t(std::ceil(rx+span+0.5)));
            while(x0<x1 && !inside(double(x0-x)+0.5,v)) ++x0;
            while(x1>x0 && !inside(double(x1-1-x)+0.5,v)) --x1;
            if(x0<x1) s.fill_span(yy,x0,x1,color,sb);
        }
        return;
    }
    for(int64_t yy=b.top;yy<b.bottom;++yy) for(int64_t xx=b.left;xx<b.right;++xx) {
        double u=double(xx-x)+0.5,v=double(yy-y)+0.5;
        if(!inside(u,v)) continue;
        if(outline && inside(u-1,v)&&inside(u+1,v)&&inside(u,v-1)&&inside(u,v+1)) continue;
        // Full ellipses have no angular boundary. Avoid one transcendental
        // calculation per covered pixel; compare directly to handle INT_MIN.
        if(sweep<360 && sweep>-360) {
            double nx=(u-ww/2)/(ww/2),ny=(v-hh/2)/(hh/2);
            double angle=std::atan2(-ny,nx)*180.0/3.14159265358979323846;
            if((nx!=0||ny!=0)&&!in_sweep(angle,start,sweep)) continue;
        }
        if(outline&&dotted&&((xx-x+yy-y)&1)) continue;
        s.put_in_bounds(xx,yy,color,sb);
    }
}
inline void round_rect(Surface& s,int64_t x,int64_t y,int w,int h,int aw,int ah,
                       uint32_t color,bool outline,bool dotted=false) {
    if(w<0||h<0||(!outline&&(!w||!h))) return;
    int64_t ww=int64_t(w)+(outline?1:0),hh=int64_t(h)+(outline?1:0);
    double rx=std::min(int64_t(w),std::abs(int64_t(aw)))/2.0;
    double ry=std::min(int64_t(h),std::abs(int64_t(ah)))/2.0;
    if(rx==0||ry==0) { rect(s,x,y,w,h,color,outline,dotted);return; }
    auto inside=[=](double u,double v) {
        if(u<0||v<0||u>=ww||v>=hh) return false;
        double dx=u<rx ? (u-rx)/rx : u>ww-rx ? (u-(ww-rx))/rx : 0;
        double dy=v<ry ? (v-ry)/ry : v>hh-ry ? (v-(hh-ry))/ry : 0;
        return dx*dx+dy*dy<=1.0+1e-12;
    };
    shape(s,x,y,ww,hh,color,inside,outline,dotted);
}
void line(Surface& s,int64_t x0,int64_t y0,int64_t x1,int64_t y1,uint32_t color,bool dotted=false);
inline void triangle(Surface& s,int64_t x0,int64_t y0,int64_t x1,int64_t y1,int64_t x2,int64_t y2,uint32_t color) {
    const auto sb=s.bounds();
    auto b=intersect(sb,{std::min({x0,x1,x2}),std::min({y0,y1,y2}),std::max({x0,x1,x2})+1,std::max({y0,y1,y2})+1});
    if(b.left<b.right && b.top<b.bottom) {
#if defined(__SIZEOF_INT128__)
        using I128 = __int128;
        auto edge=[](int64_t ax,int64_t ay,int64_t bx,int64_t by,int64_t xx,int64_t yy) -> I128 {
            return I128(bx-ax)*I128(yy-ay)-I128(by-ay)*I128(xx-ax);
        };
        const I128 area=edge(x0,y0,x1,y1,x2,y2);
        if(area!=0) {
            const int sign = area>0 ? 1 : -1;
            const I128 dx0=I128(x1-x0)*sign, dy0=I128(y1-y0)*sign;
            const I128 dx1=I128(x2-x1)*sign, dy1=I128(y2-y1)*sign;
            const I128 dx2=I128(x0-x2)*sign, dy2=I128(y0-y2)*sign;
            I128 row0=edge(x0,y0,x1,y1,b.left,b.top)*sign;
            I128 row1=edge(x1,y1,x2,y2,b.left,b.top)*sign;
            I128 row2=edge(x2,y2,x0,y0,b.left,b.top)*sign;
            const int64_t max_t=b.right-b.left-1;
            auto clamp_edge=[](I128 val,I128 step,int64_t& lo,int64_t& hi)->bool {
                // Require val + step * t >= 0 for t in [lo, hi], where step = -dy.
                if(step==0) return val>=0;
                if(step>0) {
                    if(val<0) {
                        const I128 need=(-val+step-1)/step;
                        if(need>I128(hi)) return false;
                        if(int64_t(need)>lo) lo=int64_t(need);
                    }
                } else {
                    if(val<0) return false;
                    const I128 neg=-step;
                    const I128 lim=val/neg;
                    if(lim<I128(lo)) return false;
                    if(lim<I128(hi)) hi=int64_t(lim);
                }
                return lo<=hi;
            };
            for(int64_t yy=b.top;yy<b.bottom;++yy) {
                int64_t lo=0, hi=max_t;
                if(clamp_edge(row0,-dy0,lo,hi)&&clamp_edge(row1,-dy1,lo,hi)&&clamp_edge(row2,-dy2,lo,hi)) {
                    s.fill_span(yy,b.left+lo,b.left+hi+1,color,sb);
                }
                row0+=dx0; row1+=dx1; row2+=dx2;
            }
        }
#else
        auto edge=[](int64_t ax,int64_t ay,int64_t bx,int64_t by,int64_t xx,int64_t yy) {
            return (double)(bx-ax)*(yy-ay)-(double)(by-ay)*(xx-ax);
        };
        double area=edge(x0,y0,x1,y1,x2,y2);
        if(area!=0)for(int64_t yy=b.top;yy<b.bottom;++yy)for(int64_t xx=b.left;xx<b.right;++xx) {
            double a=edge(x0,y0,x1,y1,xx,yy),c=edge(x1,y1,x2,y2,xx,yy),d=edge(x2,y2,x0,y0,xx,yy);
            if((a>=0&&c>=0&&d>=0)||(a<=0&&c<=0&&d<=0))s.put_in_bounds(xx,yy,color,sb);
        }
#endif
    }
    line(s,x0,y0,x1,y1,color);line(s,x1,y1,x2,y2,color);line(s,x2,y2,x0,y0,color);
}
} // namespace raster_primitives
#endif
