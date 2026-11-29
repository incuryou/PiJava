#pragma once
#include "target_pixels.h"
// M3G scenes remain Java objects; only framebuffer transfer and DEFLATE run here.
static int m3g_target(int graphics) {
    if (auto* gf = gfx_fast_of(graphics)) return gf->target;
    auto i=VMS_RS(g_gfx_target).find(graphics); return i==VMS_RS(g_gfx_target).end()?0:i->second;
}
// Inspect the target without borrowing a writable image or changing its version.
static size_t m3g_target_area(int target,int& w,int& h) {
    if(!pixel_dimensions(target,w,h)||w<=0||h<=0)return 0;
    const uint64_t count=uint64_t(w)*uint64_t(h);
    const size_t bytes=target?VMS_HEAP(g_heap)[target].pixels.size():VMS_RS(g_fb).size();
    return count<=INT32_MAX&&count*3==bytes?size_t(count):0;
}
static int m3g_read_target(int graphics) {
    int w=0,h=0;
    const int target=m3g_target(graphics);
    const size_t count=m3g_target_area(target,w,h);
    if(!count)return 0;
    const int result=alloc_array("[I",count);
    const auto& rgb=target?VMS_HEAP(g_heap)[target].pixels:VMS_RS(g_fb);
    const auto* alpha=target&&VMS_HEAP(g_heap)[target].alpha.size()==count?VMS_HEAP(g_heap)[target].alpha.data():nullptr;
    auto* output=VMS_HEAP(g_heap)[result].elems.int_bytes_for_write();
    target_pixels::pack_argb(rgb.data(),alpha,output,count);
    return result;
}
static bool m3g_write_target(int graphics,int array,int x,int y,int cw,int ch) {
    int w=0,h=0;
    const int target=m3g_target(graphics);
    const size_t count=m3g_target_area(target,w,h);
    if(!count||array<=0||size_t(array)>=VMS_HEAP(g_heap).size())return false;
    const auto& input=VMS_HEAP(g_heap)[array];
    if(input.array_desc!="[I"||input.elems.size()!=count)return false;
    const auto b=raster_primitives::intersect({0,0,w,h},{x,y,int64_t(x)+std::max(0,cw),int64_t(y)+std::max(0,ch)});
    if(b.left<b.right&&b.top<b.bottom) {
        auto* px=pixels_of(target,w,h);
        const uint8_t* words=input.elems.raw_payload();
        for(int64_t yy=b.top;yy<b.bottom;++yy) {
            const size_t start=size_t(yy)*w+size_t(b.left);
            target_pixels::unpack_argb(words+start*4,px->data()+start*3,nullptr,size_t(b.right-b.left));
        }
    }
    if(!target)VMS_RS(g_fb_dirty)=true;
    return true;
}
static int m3g_inflate(int input,int output) {
    if(input<=0||output<=0||input>=int(VMS_HEAP(g_heap).size())||output>=int(VMS_HEAP(g_heap).size())||
       VMS_HEAP(g_heap)[input].array_desc!="[B"||VMS_HEAP(g_heap)[output].array_desc!="[B")return -1;
    const auto& src=VMS_HEAP(g_heap)[input].elems;auto& dst=VMS_HEAP(g_heap)[output].elems;size_t n=src.size();
    if(n<6 || dst.size()>64*1024*1024)return -1;
    const uint8_t* p=src.read_bytes();
    if((p[0]&15)!=8 || (p[0]>>4)>7 || ((unsigned(p[0])<<8)+p[1])%31 || (p[1]&32))return -1;
    unsigned long used=n-6, produced=dst.size();
    if(j2me_image::inflate_raw(dst.byte_data(),&produced,p+2,&used)||used!=n-6||produced!=dst.size())return -1;
    uint32_t a=1,b=0;for(size_t i=0;i<produced;++i){a=(a+dst.read_bytes()[i])%65521;b=(b+a)%65521;}
    uint32_t expected=(uint32_t(p[n-4])<<24)|(uint32_t(p[n-3])<<16)|(uint32_t(p[n-2])<<8)|p[n-1];
    return ((b<<16)|a)==expected?int(produced):-1;
}
