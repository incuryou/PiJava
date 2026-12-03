#include "raster_primitives.h"

namespace raster_primitives {
void line(Surface& s,int64_t x0,int64_t y0,int64_t x1,int64_t y1,uint32_t color,bool dotted) {
    int64_t dx=std::abs(x1-x0),dy=std::abs(y1-y0);
    bool swap=dy>dx;
    if(swap){std::swap(x0,y0);std::swap(x1,y1);std::swap(dx,dy);}
    int64_t sx=x0<x1?1:-1,sy=y0<y1?1:-1;
    auto b=s.bounds();
    int64_t low=swap?b.top:b.left,high=swap?b.bottom:b.right;
    int64_t begin=std::max(int64_t(0),sx>0?low-x0:x0-high+1);
    int64_t end=std::min(dx,sx>0?high-1-x0:x0-low);
    if(begin>end) return;
    if(dx==0) {
        s.put_in_bounds(x0,y0,color,b);
        return;
    }
    // A common translation preserves the maximum distance between two Java
    // int endpoints. Wider native-only spans retain the old modulo-2^64 math.
    if(uint64_t(dx)>UINT32_MAX) {
        for(int64_t i=begin;i<=end;++i) {
            uint64_t minor=(uint64_t(i)*uint64_t(dy)+uint64_t(dx/2))/uint64_t(dx);
            int64_t xx=x0+sx*i,yy=y0+sy*int64_t(minor);
            if(!dotted||!(i&1)) {if(swap)s.put_in_bounds(yy,xx,color,b);else s.put_in_bounds(xx,yy,color,b);}
        }
        return;
    }
    // Start at the same clipped pixel and error phase as the closed form.
    // The quotient and remainder here share a single division.
    const uint64_t start=uint64_t(begin)*uint64_t(dy)+uint64_t(dx/2);
    int64_t xx=x0+sx*begin, yy=y0+sy*int64_t(start/uint64_t(dx));
    uint64_t error=start%uint64_t(dx);
    for(int64_t i=begin;;++i) {
        if(!dotted||!(i&1)) {if(swap)s.put_in_bounds(yy,xx,color,b);else s.put_in_bounds(xx,yy,color,b);}
        if(i==end) break;
        xx+=sx;
        error+=uint64_t(dy);
        if(error>=uint64_t(dx)) {
            yy+=sy;
            error-=uint64_t(dx);
        }
    }
}
} // namespace raster_primitives
