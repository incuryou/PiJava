#pragma once
#include "menu_diagnostics.h"
#include "host_menu_settings.h"
#include "logical_screen.h"
#include "suite_identity.h"
#include <unordered_map>
#include "menu_io.h"
#include "ui/io_commit_hook.h"

// Explicit, path-local presentation preferences. Reading never writes/migrates
// files, and no game identity, filename profile or JAR contents affect choices.
namespace host_display {
struct Preferences {
    int rotation=0,screen_state=0,w=240,h=320;
    bool has_view=false, has_rotation=false;
    bool view_readable=false, rotation_readable=false;
    host_menu::Settings view;
};
inline bool valid_path(const std::string& jar) {
    return !jar.empty() && jar.find('\0')==std::string::npos;
}
inline std::string& view_directory(){static std::string directory;return directory;}
inline std::string view_path(const std::string& jar) {
    if(view_directory().empty())return jar+".view";
    rms_suite_identity_detail::Sha256 hash;
    hash.update(reinterpret_cast<const uint8_t*>(jar.data()),jar.size());
    return view_directory()+"/"+hash.finish()+".view";
}
inline Preferences load(const std::string& jar,bool* cacheable=nullptr) {
    MENU_DIAG_SCOPE(preferences_read,Preferences);
    Preferences out;
    if(cacheable)*cacheable=false;
    if(!valid_path(jar))return out;
    bool missing=false;
    const auto view_file=view_path(jar);
    out.has_view=host_menu::settings_detail::read_settings_file(view_file,out.view,missing);
    if(!out.has_view&&missing)
        out.has_view=host_menu::settings_detail::read_settings_file(view_file+".previous",out.view,missing);
    out.view_readable=out.has_view||missing;
    out.screen_state=logical_screen::sidecar(jar,out.w,out.h);
    const bool screen_ok=out.screen_state>=0&&out.view_readable;
    const std::string path=jar+".rotation";
    errno=0;std::FILE* f=std::fopen(path.c_str(),"rb");
    menu_io::note(menu_io::Source::Sidecar,'o');
    // The atomic writer's complete journal is a read-only fallback.
    if(!f && errno==ENOENT){f=std::fopen((path+".previous").c_str(),"rb");menu_io::note(menu_io::Source::Sidecar,'o');}
    if(!f){
        out.rotation_readable=errno==ENOENT;
        if(cacheable)*cacheable=screen_ok&&out.rotation_readable;
        return out;
    }
    char buffer[4];const size_t n=std::fread(buffer,1,sizeof(buffer),f);
    menu_io::note(menu_io::Source::Sidecar,'r',n);
    const bool read_ok=!std::ferror(f);const bool close_ok=std::fclose(f)==0;
    if(!read_ok||!close_ok||n>3)return out;
    std::string record(buffer,n);
    if(!record.empty()&&record.back()=='\n')record.pop_back();
    if(!record.empty()&&record.back()=='\r')record.pop_back();
    if(record.size()==1&&record[0]>='0'&&record[0]<='3'){
        out.rotation=record[0]-'0';out.has_rotation=true;out.rotation_readable=true;
        if(cacheable)*cacheable=screen_ok;
    }
    return out;
}
// Menu-thread cache only. Explicit load() remains a fresh sidecar read.
inline std::unordered_map<std::string,Preferences>& cache() {
    static std::unordered_map<std::string,Preferences> values;return values;
}
inline void clear_cache(){cache().clear();}
inline void install(const std::string& jar,const Preferences& prefs){if(valid_path(jar))cache()[jar]=prefs;}
inline bool cached(const std::string& jar){return cache().count(jar)!=0;}
// Configure once on the menu thread. An empty directory retains sidecar mode
// for desktop tools; Switch uses writable SD storage even for bundled JARs.
inline bool set_view_directory(const std::string& directory){
    if(directory.find('\0')!=std::string::npos)return false;
    if(view_directory()!=directory){view_directory()=directory;clear_cache();}
    return true;
}
inline void load_into(const std::string& jar,host_menu::Settings& settings,bool force=false,
                      const host_menu::Settings& defaults=host_menu::Settings{}) {
    auto& values=cache();auto found=values.find(jar);
    Preferences choice;
    if(!force&&found!=values.end())choice=found->second;
    else {
        bool cacheable=false;choice=load(jar,&cacheable);
        if(cacheable)values[jar]=choice;else values.erase(jar);
    }
    const auto& view=choice.has_view?choice.view:defaults;
    settings.bezel=view.bezel;
    settings.filter=view.filter;
    settings.show_fps=view.show_fps;
    settings.rotation=choice.has_rotation?choice.rotation:defaults.rotation;
    settings.canvas=choice.screen_state==1?-1:0;
    if(choice.screen_state==1)for(int i=1;i<host_menu::canvas_count;++i)
        if(host_menu::canvas_size(i)==std::make_pair(choice.w,choice.h)){settings.canvas=i;break;}
}
inline bool save_view(const std::string& jar,const host_menu::Settings& settings) {
    // Rotation and canvas retain their existing sidecars; .view owns only
    // bezel, filter and FPS visibility. Reuse the bounded atomic record format.
    auto view=settings;view.rotation=0;view.canvas=0;
    const bool saved=valid_path(jar)&&host_menu::save_settings(view_path(jar),view);
    if(!saved)cache().erase(jar);
    else {auto found=cache().find(jar);if(found!=cache().end()){
        found->second.has_view=true;found->second.view=view;
    }}
    return saved;
}
inline bool save_rotation(const std::string& jar,int rotation) {
    const bool saved=valid_path(jar)&&rotation>=0&&rotation<4&&
        host_menu::save_record(jar+".rotation",std::to_string(rotation)+"\n");
    if(!saved)cache().erase(jar);
    else {auto found=cache().find(jar);if(found!=cache().end()){found->second.rotation=rotation;found->second.has_rotation=true;}}
    return saved;
}
inline bool write_screen(const std::string& jar,int w,int h) {
    if(!valid_path(jar))return false;
    const std::string path=jar+".screen";
    if(w==0&&h==0) {
        // Auto is an explicit user action. Clear a complete old journal first
        // so an interrupted previous write cannot later resurrect a fixed size.
        for(const auto& file:{path+".previous",path}) {
            const auto state=host_menu::settings_detail::file_status(file);
            if(state==host_menu::settings_detail::FileStatus::error)return false;
            if(state==host_menu::settings_detail::FileStatus::readable&&std::remove(file.c_str())!=0)return false;
        }
        return true;
    }
    return logical_screen::valid(w,h)&&host_menu::save_record(path,std::to_string(w)+"x"+std::to_string(h)+"\n");
}
inline bool save_screen(const std::string& jar,int w,int h) {
    const bool saved=write_screen(jar,w,h);
    if(!saved)cache().erase(jar);
    else {auto found=cache().find(jar);if(found!=cache().end()){
        found->second.screen_state=w==0&&h==0?0:1;
        found->second.w=w==0?240:w;found->second.h=h==0?320:h;
    }}
    return saved;
}
}
