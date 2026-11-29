#include "vm_rs_fallback.h"
#ifndef J2ME_M3G_GEOMETRY_H
#define J2ME_M3G_GEOMETRY_H
#include "m3g_native.h"
#include "m3g_float.h"
 VMS_RS_ACCESSOR(g_m3g_native_vectors, uint64_t) VMS_RS_ACCESSOR(g_m3g_native_vertices, uint64_t) VMS_RS_ACCESSOR(g_m3g_native_matrices, uint64_t)
static bool m3g_read_matrix(int self,float m[16]) {
    if(self<=0||size_t(self)>=VMS_HEAP(g_heap).size())return false;
    const Obj& o=VMS_HEAP(g_heap)[self];
    if(o.cls<0||size_t(o.cls)>=VMS_CL(g_classes).size())return false;
    Class& c=VMS_CL(g_classes)[o.cls];
    if(c.m3g_matrix_slot==-2){auto* f=find_field(o.cls,"matrix","[F");c.m3g_matrix_slot=f&&!f->is_static?f->slot:-1;}
    const int mref=(c.m3g_matrix_slot>=0&&size_t(c.m3g_matrix_slot)<o.fields.size())?o.fields[c.m3g_matrix_slot].ref:0;
    ArrayStorage* a=m3g_array(mref,"[F",16);if(!a)return false;
    std::memcpy(m,a->float_bytes_for_read(),64);
    return true;
}
static inline void m3g_apply_vector_ptr(const float m[16],uint8_t* out,size_t i,float x,float y,float z,float w) {
    // Match Java's row-major float evaluation order; copy matrix before mutations.
    for(int r=0;r<4;++r)ArrayStorage::store_f32(out,i+r,m3g_float::dot4(m[4*r],x,m[4*r+1],y,m[4*r+2],z,m[4*r+3],w));
}
static bool m3g_transform_vectors(int self,int array) {
    float m[16];ArrayStorage* a=m3g_array(array,"[F",0);
    if(!a||(a->size()&3)||!m3g_read_matrix(self,m))return false;
    if(a->size()){
        uint8_t* ab=a->float_bytes_for_write();
        for(size_t i=0;i<a->size();i+=4){
            float x=ArrayStorage::load_f32(ab,i),y=ArrayStorage::load_f32(ab,i+1),z=ArrayStorage::load_f32(ab,i+2),w=ArrayStorage::load_f32(ab,i+3);
            m3g_apply_vector_ptr(m,ab,i,x,y,z,w);
        }
    }
    VMS_RS(g_m3g_native_vectors)+=a->size()/4;return true;
}
static bool m3g_transform_vertices(int self,int vertices,int output,bool W) {
    int n=0,d=0,type=0;float m[16];
    if(!m3g_int(vertices,"numVertices","I",n)||!m3g_int(vertices,"numComponents","I",d)||!m3g_int(vertices,"componentType","I",type)||n<0||(d!=2&&d!=3)||(type!=1&&type!=2)||!m3g_read_matrix(self,m))return false;
    ArrayStorage* out=m3g_array(output,"[F",size_t(n)*4);
    ArrayStorage* in=m3g_array(m3g_ref(vertices,type==1?"vertArrayByteSize":"vertArrayShortSize",type==1?"[B":"[S"),type==1?"[B":"[S",size_t(n)*d);
    if(!in||!out)return false;
    if(n>0){
        const uint8_t* inb=in->fast_data();uint8_t* outb=out->float_bytes_for_write();
        const float wv=W?1.0f:0.0f;
        if(type==1){
            for(int i=0;i<n;++i){size_t s=size_t(i)*d;m3g_apply_vector_ptr(m,outb,size_t(i)*4,float(ArrayStorage::load_i8(inb,s)),float(ArrayStorage::load_i8(inb,s+1)),d==3?float(ArrayStorage::load_i8(inb,s+2)):0.0f,wv);}
        }else{
            for(int i=0;i<n;++i){size_t s=size_t(i)*d;m3g_apply_vector_ptr(m,outb,size_t(i)*4,float(ArrayStorage::load_i16(inb,s)),float(ArrayStorage::load_i16(inb,s+1)),d==3?float(ArrayStorage::load_i16(inb,s+2)):0.0f,wv);}
        }
    }
    VMS_RS(g_m3g_native_vertices)+=n;return true;
}
static bool m3g_transform_texcoords(int self,int array) {
    float m[16];ArrayStorage* a=m3g_array(array,"[F",0);
    if(!a||(a->size()&1)||!m3g_read_matrix(self,m))return false;
    if(a->size()){
        uint8_t* ab=a->float_bytes_for_write();
        for(size_t i=0;i<a->size();i+=2){
            float s=ArrayStorage::load_f32(ab,i),t=ArrayStorage::load_f32(ab,i+1);
            ArrayStorage::store_f32(ab,i,m3g_float::add(m3g_float::add(m3g_float::mul(m[0],s),m3g_float::mul(m[1],t)),m[3]));
            ArrayStorage::store_f32(ab,i+1,m3g_float::add(m3g_float::add(m3g_float::mul(m[4],s),m3g_float::mul(m[5],t)),m[7]));
        }
    }
    return true;
}
static bool m3g_multiply(int left,int right,int target) {
    ArrayStorage* a=m3g_array(left,"[F",16),*b=m3g_array(right,"[F",16),*out=m3g_array(target,"[F",16);
    if(!a||!b||!out)return false;
    float l[16],r[16];std::memcpy(l,a->float_bytes_for_read(),64);std::memcpy(r,b->float_bytes_for_read(),64);
    uint8_t* outb=out->float_bytes_for_write();
    for(int row=0;row<16;row+=4)for(int col=0;col<4;++col)ArrayStorage::store_f32(outb,size_t(row+col),m3g_float::dot4(l[row],r[col],l[row+1],r[col+4],l[row+2],r[col+8],l[row+3],r[col+12]));
    ++VMS_RS(g_m3g_native_matrices);return true;
}
#include "m3g_background.h"
#endif
