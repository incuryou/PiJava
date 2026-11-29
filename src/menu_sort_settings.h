#pragma once
#include "menu_sort.h"
#include "host_menu_settings.h"
#include <cstdio>
namespace menu_sort {
inline bool read(const std::string& path,Order& out){
    FILE* f=std::fopen(path.c_str(),"rb");if(!f)return false;char data[32];const size_t n=std::fread(data,1,sizeof(data),f);
    const bool read_ok=!std::ferror(f);const bool close_ok=std::fclose(f)==0;if(!read_ok||!close_ok||n>=sizeof(data))return false;
    const std::string text(data,n);for(int i=0;i<4;++i)if(text=="PJ_SORT 1\n"+std::to_string(i)+"\n"){out=Order(i);return true;}return false;
}
inline Order load(const std::string& path){Order out=Order::Default;if(!read(path,out))read(path+".previous",out);return out;}
inline bool save(const std::string& path,Order order){return host_menu::save_record(path,"PJ_SORT 1\n"+std::to_string(int(order))+"\n");}
}
