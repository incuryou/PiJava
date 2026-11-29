#pragma once
#include "menu_diagnostics.h"
#include <algorithm>
#include <string>
#include <vector>
#include <utility>
// Native launcher view only. Filtering never mutates the full scan. Optional
// owner-side ordering is shared by all/favorite/search views.
// UTF-8 Chinese is matched verbatim; ASCII letters ignore case without corrupting UTF-8 bytes.
namespace launcher_library {
inline unsigned char fold(unsigned char c){return c>='A'&&c<='Z'?c+('a'-'A'):c;}
inline bool contains(const std::string& name,const std::string& query){
    return std::search(name.begin(),name.end(),query.begin(),query.end(),[](unsigned char a,unsigned char b){return fold(a)==fold(b);})!=name.end()||query.empty();
}
struct View {
    bool favorites_only=false;
    std::string query;
private:
    struct Position { bool favorites;std::string query;int row; };
    // Session-only memory: keep both unfiltered tabs and at most eight searches.
    static constexpr size_t search_positions_limit=8;
    int tab_positions[2]={0,0};
    std::vector<Position> search_positions;
    bool built=false,built_favorites=false;
    std::string built_query;
    static std::string query_key(std::string text){for(char& c:text)c=char(fold(static_cast<unsigned char>(c)));return text;}
    void remember(int row){
        if(built_query.empty()){tab_positions[built_favorites]=row;return;}
        auto found=std::find_if(search_positions.begin(),search_positions.end(),[&](const Position& p){return p.favorites==built_favorites&&p.query==built_query;});
        if(found!=search_positions.end())search_positions.erase(found);
        else if(search_positions.size()==search_positions_limit)search_positions.erase(search_positions.begin());
        search_positions.push_back({built_favorites,built_query,row});
    }
    int recall(const std::string& key)const{
        if(key.empty())return tab_positions[favorites_only];
        for(const auto& p:search_positions)if(p.favorites==favorites_only&&p.query==key)return p.row;
        return 0;
    }
public:
    template<class Entries,class Favorite>
    void rebuild(const Entries& full,const Favorite& favorite,Entries& visible,int& selected,const std::vector<size_t>* order=nullptr,bool preserve_selection=true){
        MENU_DIAG_SCOPE(filter_view,Filter);
        const std::string key=query_key(query);
        const bool changed=built&&(built_favorites!=favorites_only||built_query!=key);
        const std::string path=preserve_selection&&!changed&&selected>=0&&size_t(selected)<visible.size()?visible[size_t(selected)].path:std::string();
        if(changed){
            remember(std::max(0,std::min(selected,std::max(0,int(visible.size())-1))));
            selected=recall(key);
        }
        if(!preserve_selection)selected=0;
        Entries next;next.reserve(full.size());
        const auto add=[&](size_t index){if(index>=full.size())return;const auto& item=full[index];if((!favorites_only||favorite(item.path))&&contains(item.label,query))next.push_back(item);};
        if(order){for(size_t index:*order)add(index);}else for(size_t index=0;index<full.size();++index)add(index);
        visible=std::move(next);selected=std::max(0,std::min(selected,std::max(0,int(visible.size())-1)));
        if(!path.empty())for(size_t i=0;i<visible.size();++i)if(visible[i].path==path){selected=int(i);break;}
        built=true;built_favorites=favorites_only;built_query=key;
    }
};
}
