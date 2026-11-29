#pragma once
#include "vm_rs_fallback.h"
// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded gather/cull and emission islands from Triangle.fromVertAndTris.
// Near-plane clipping, strip-history tracking, AA edges and sort remain Java.
namespace m3g_assembly242 {
using namespace m3g_mesh242;
 VMS_RS_NSREF(vms_ref_gathered, gathered, uint64_t) VMS_RS_NSREF(vms_ref_culled, culled, uint64_t) VMS_RS_NSREF(vms_ref_emitted, emitted, uint64_t) VMS_RS_NSREF(vms_ref_declines, declines, uint64_t)
static ArrayStorage* scratch(int cid,int key,const char* name,const char* desc,int minimum){auto* v=m3g_texture238::stat(cid,key,name,desc);return v?m3g_array(v->ref,desc,minimum):nullptr;}
static int gather(int cid,int vr,int tr,int colors,int vb,int ia,int ib,int ic,int cull,bool clockwise,int units){
    if(!VMS_RS(g_m3g_mesh242_enabled))return -1;auto fail=[](){++declines;return -1;};
    if(units<0||units>4||ia<0||ib<0||ic<0||!exact_tag(vb,m3g_texture238::TagVertexBuffer))return fail();
    int largest=std::max(ia,std::max(ib,ic));auto* vert=m3g_array(vr,"[F",size_t(largest)*4+4);auto* tex=m3g_array(tr,"[[F",std::max(1,units));
    if(!vert||!tex)return fail();
    const uint8_t* vb_in=vert->float_bytes_for_read();
    int indices[]={ia,ib,ic};float v[12];
    for(int n=0;n<3;++n)std::memcpy(&v[n*4],vb_in+size_t(indices[n])*16,16);
    float a=sub(mul(v[0],v[5]),mul(v[1],v[4])),b=sub(mul(v[4],v[9]),mul(v[5],v[8])),c=sub(mul(v[8],v[1]),mul(v[9],v[0]));
    bool ccw=add(add(mul(a,v[11]),mul(b,v[3])),mul(c,v[7]))>0.0f,front=clockwise^ccw;
    if((cull==160&&!front)||(cull==161&&front)){++culled;return 0;}
    for(int axis=0;axis<3;++axis)if((v[axis]<-v[3]&&v[4+axis]<-v[7]&&v[8+axis]<-v[11])||
        (v[axis]>v[3]&&v[4+axis]>v[7]&&v[8+axis]>v[11])){++culled;return 0;}
    auto* inV=scratch(cid,17,"inV","[F",12);auto* inT=scratch(cid,18,"inT","[[F",units);auto* inC=scratch(cid,19,"inC","[I",3);
    if(!inV||!inT||!inC||inV==vert)return fail();
    ArrayStorage* targets[4]={};float t[4][12];bool hasTex=tex->get_ref_fast(0)!=0;
    if(hasTex)for(int u=0;u<units;++u){int r=tex->get_ref_fast(size_t(u));if(!r)continue;
        auto* src=m3g_array(r,"[F",size_t(largest)*4+4);auto* dst=m3g_array(inT->get_ref_fast(size_t(u)),"[F",12);
        if(!src||!dst||dst==vert||dst==inV||dst==src)return fail();
        for(int k=0;k<u;++k)if(targets[k]==dst)return fail();targets[u]=dst;
        const uint8_t* tb_in=src->float_bytes_for_read();
        for(int n=0;n<3;++n)std::memcpy(&t[u][n*4],tb_in+size_t(indices[n])*16,16);
    }
    int packed[3];if(colors){ArrayStorage* raw=nullptr;int n,c,type;
        if(!vertex(colors,raw,n,c,type)||type!=1||c<3||largest>=n)return fail();
        const uint8_t* rb=raw->read_bytes();
        for(int j=0;j<3;++j){size_t off=size_t(indices[j])*c;uint32_t p=c==3?0xff000000u:uint32_t(rb[off+3])<<24;
            p|=uint32_t(rb[off])<<16;p|=uint32_t(rb[off+1])<<8;p|=uint32_t(rb[off+2]);packed[j]=int_bits(p);}}
    else{int color;if(!m3g_int(vb,"defaultColor","I",color))return fail();packed[0]=packed[1]=packed[2]=color;}
    std::memcpy(inV->float_bytes_for_write(),v,sizeof(v));
    uint8_t* inC_b=inC->int_bytes_for_write();
    for(int j=0;j<3;++j)ArrayStorage::store_i32(inC_b,size_t(j),packed[j]);
    for(int u=0;u<units;++u)if(targets[u])std::memcpy(targets[u]->float_bytes_for_write(),t[u],sizeof(t[u]));
    ++gathered;return front?1:2;
}
static bool emit(int triangle,int vr,int tr,int cr,int fan,bool hasTex,bool hasColors,bool perspective,int units){
    if(!VMS_RS(g_m3g_mesh242_enabled))return false;auto fail=[](){++declines;return false;};
    if(fan<0||fan>1||units<0||units>4||!exact_tag(triangle,m3g_texture238::TagTriangle))return fail();
    Obj& tobj=VMS_HEAP(g_heap)[triangle];
    auto& ts_slots=VMS_CL(g_classes)[tobj.cls].m3g_tri_slots;
    if(ts_slots.last==-2){
        auto slot=[&](const char* nm,const char* ds){auto* f=find_field(tobj.cls,nm,ds);return f&&!f->is_static?f->slot:-1;};
        ts_slots.v=slot("v","[F");ts_slots.invW=slot("invW","[F");ts_slots.t=slot("t","[[F");
        ts_slots.colors=slot("colors","[I");ts_slots.sortZ=slot("sortZ","F");ts_slots.hasVertexColors=slot("hasVertexColors","Z");
        const auto bounds=std::minmax({ts_slots.v,ts_slots.invW,ts_slots.t,ts_slots.colors,ts_slots.sortZ,ts_slots.hasVertexColors});
        ts_slots.last=bounds.first<0?-1:bounds.second;
    }
    if(ts_slots.last<0||size_t(ts_slots.last)>=tobj.fields.size())return fail();
    int offsets[]={0,(fan+1)*4,(fan+2)*4};auto* src=m3g_array(vr,"[F",offsets[2]+4);auto* coords=m3g_array(tr,"[[F",units);auto* colors=m3g_array(cr,"[I",fan+3);
    auto* v=m3g_array(tobj.fields[ts_slots.v].ref,"[F",12);auto* iw=m3g_array(tobj.fields[ts_slots.invW].ref,"[F",3);
    auto* ts=m3g_array(tobj.fields[ts_slots.t].ref,"[[F",hasTex?units:0);auto* cs=m3g_array(tobj.fields[ts_slots.colors].ref,"[I",3);
    Value* sort=&tobj.fields[ts_slots.sortZ];Value* hc=&tobj.fields[ts_slots.hasVertexColors];
    if(!src||!coords||!colors||!v||!iw||!ts||!cs||v==iw||v==src||iw==src||cs==colors)return fail();
    const uint8_t* src_in=src->float_bytes_for_read();
    float data[12],inv[3],uv[4][6];ArrayStorage* targets[4]={};
    for(int n=0;n<3;++n){size_t off=size_t(offsets[n]);inv[n]=divf(1.0f,ArrayStorage::load_f32(src_in,off+3));for(int j=0;j<3;++j)data[n*4+j]=mul(ArrayStorage::load_f32(src_in,off+j),inv[n]);data[n*4+3]=1.0f;}
    if(hasTex)for(int u=0;u<units;++u){int r=coords->get_ref_fast(size_t(u));if(!r)continue;auto* a=m3g_array(r,"[F",offsets[2]+2);auto* b=m3g_array(ts->get_ref_fast(size_t(u)),"[F",6);
        if(!a||!b||a==b||b==v||b==iw||a==v||a==iw||b==src)return fail();for(int k=0;k<u;++k)if(targets[k]==b)return fail();targets[u]=b;
        const uint8_t* ab=a->float_bytes_for_read();
        for(int n=0;n<3;++n)for(int j=0;j<2;++j)uv[u][2*n+j]=perspective?mul(ArrayStorage::load_f32(ab,size_t(offsets[n]+j)),inv[n]):ArrayStorage::load_f32(ab,size_t(offsets[n]+j));}
    float z=mul(add(add(data[2],data[6]),data[10]),0.33333334f);
    std::memcpy(v->float_bytes_for_write(),data,sizeof(data));
    std::memcpy(iw->float_bytes_for_write(),inv,sizeof(inv));
    for(int u=0;u<units;++u)if(targets[u])std::memcpy(targets[u]->float_bytes_for_write(),uv[u],sizeof(uv[u]));
    *sort=Value::of_i(f_bits(z));*hc=Value::of_i(hasColors);
    if(hasColors){
        const uint8_t* cin=colors->int_bytes_for_read();uint8_t* cout_b=cs->int_bytes_for_write();
        ArrayStorage::store_i32(cout_b,0,ArrayStorage::load_i32(cin,0));
        ArrayStorage::store_i32(cout_b,1,ArrayStorage::load_i32(cin,size_t(fan+1)));
        ArrayStorage::store_i32(cout_b,2,ArrayStorage::load_i32(cin,size_t(fan+2)));
    }
    ++emitted;return true;
}
static void report(){log_line("M3GASSEMBLY schema=1 enabled="+std::to_string(VMS_RS(g_m3g_mesh242_enabled))+" gathered="+std::to_string(gathered)+" culled="+std::to_string(culled)+" emitted="+std::to_string(emitted)+" declines="+std::to_string(declines)+" max_vertices=3 max_texture_units=4 scope=process_cumulative");}
}
