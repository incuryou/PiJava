#pragma once
#include "pinyin_data.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <string>
#include <unordered_map>
#include <vector>

namespace menu_sort {
enum class Order {Default=0,Recent=1,Playtime=2,Name=3};
inline Order next(Order value){return Order((int(value)+1)%4);}
inline bool needs_history(Order value){return value==Order::Recent||value==Order::Playtime;}
inline const char* name(Order value){
    switch(value){case Order::Recent:return "最近游玩";case Order::Playtime:return "游玩时间";case Order::Name:return "游戏名称";default:return "默认";}
}
struct Key {bool available=false,played=false;int64_t last_utc=0;uint64_t elapsed_ms=0;bool retry=false;};
inline bool equal(const Key&a,const Key&b){return a.available==b.available&&a.played==b.played&&a.last_utc==b.last_utc&&a.elapsed_ms==b.elapsed_ms;}
inline unsigned char fold(unsigned char c){return c>='A'&&c<='Z'?c+('a'-'A'):c;}
inline bool digit(unsigned char c){return c>='0'&&c<='9';}

// Decode one Unicode code point from UTF-8. Invalid sequences contribute a
// single byte so comparison stays total and locale-independent.
inline uint32_t next_cp(const std::string& s,size_t& i){
    if(i>=s.size())return 0;
    const unsigned char c=static_cast<unsigned char>(s[i]);
    if(c<0x80){++i;return c;}
    const int need=c<0xE0?1:c<0xF0?2:3;
    if(c<0xC2||c>0xF4||s.size()-i<=size_t(need)){++i;return c;}
    uint32_t cp=c&(need==1?0x1Fu:need==2?0x0Fu:0x07u);
    for(int k=1;k<=need;++k){
        const unsigned char d=static_cast<unsigned char>(s[i+size_t(k)]);
        if((d&0xC0)!=0x80){++i;return c;}
        cp=(cp<<6)|(d&0x3Fu);
    }
    const uint32_t min=need==1?0x80u:need==2?0x800u:0x10000u;
    if(cp<min||cp>0x10ffffu||(cp>=0xd800u&&cp<=0xdfffu)){++i;return c;}
    i+=1+size_t(need);
    return cp;
}

// One comparable token of a displayed name. Kind is an implementation detail
// of the three-pass key (first letter / full pinyin / code point); numeric
// runs stay a single token so "游戏2" still precedes "游戏10".
struct NameUnit {
    enum Kind:uint8_t {Digit,Letter,Other};
    Kind kind=Other;
    unsigned char primary=0;   // first letter, first digit, or ASCII punct
    const char* pinyin="";     // full syllable; empty for digits and unmapped
    uint32_t cp=0;             // folded ASCII letter, raw code point otherwise
    const char* digits=nullptr;
    size_t digit_len=0;        // significant digits (leading zeros skipped)
};

inline const char* ascii_syllable(unsigned char folded){
    static const char k[26][2]={
        {'a',0},{'b',0},{'c',0},{'d',0},{'e',0},{'f',0},{'g',0},{'h',0},{'i',0},
        {'j',0},{'k',0},{'l',0},{'m',0},{'n',0},{'o',0},{'p',0},{'q',0},{'r',0},
        {'s',0},{'t',0},{'u',0},{'v',0},{'w',0},{'x',0},{'y',0},{'z',0}
    };
    return (folded>='a'&&folded<='z')?k[folded-'a']:"";
}

inline NameUnit next_unit(const std::string& s,size_t& i){
    const unsigned char lead=fold(static_cast<unsigned char>(s[i]));
    if(digit(lead)){
        const size_t begin=i;
        while(i<s.size()&&digit(static_cast<unsigned char>(s[i])))++i;
        size_t sig=begin;while(sig<i&&s[sig]=='0')++sig;
        NameUnit u;u.kind=NameUnit::Digit;u.primary=lead;
        u.digits=s.data()+sig;u.digit_len=i-sig;u.cp=lead;
        return u;
    }
    const uint32_t cp=next_cp(s,i);
    NameUnit u;u.cp=cp;
    if(cp<128u){
        const unsigned char f=fold(static_cast<unsigned char>(cp));
        if(f>='a'&&f<='z'){u.kind=NameUnit::Letter;u.primary=f;u.pinyin=ascii_syllable(f);u.cp=f;}
        else{u.kind=NameUnit::Other;u.primary=f;u.cp=f;}
    }else if(const char* syl=pinyin_data::syllable(cp)){
        u.kind=NameUnit::Letter;u.primary=static_cast<unsigned char>(syl[0]);u.pinyin=syl;u.cp=cp;
    }else{
        // Unmapped Han and other non-ASCII: after a–z, later by code point.
        u.kind=NameUnit::Other;u.primary=0;u.cp=cp;
    }
    return u;
}

inline int rank_primary(const NameUnit& u){
    if(u.kind==NameUnit::Digit)return int(u.primary);          // '0'–'9'
    if(u.kind==NameUnit::Letter)return int(u.primary);          // 'a'–'z'
    if(u.cp<128u)return int(u.primary);                        // space, punctuation
    return 0x100;                                              // after known letters
}

inline int compare_units_primary(const NameUnit& a,const NameUnit& b){
    if(a.kind==NameUnit::Digit&&b.kind==NameUnit::Digit){
        if(a.digit_len!=b.digit_len)return a.digit_len<b.digit_len?-1:1;
        const int c=a.digit_len?std::memcmp(a.digits,b.digits,a.digit_len):0;
        return c<0?-1:c>0?1:0;
    }
    const int ra=rank_primary(a),rb=rank_primary(b);
    return ra<rb?-1:ra>rb?1:0;
}

// Actual displayed UTF-8 text; ASCII case-insensitive, numeric runs by value.
// CJK (U+4E00–U+9FFF) uses built-in kMandarin pinyin. Three-pass strict weak
// order: first-letter sequence, then full syllables, then code points.
// Independent of the host's locale.
inline int compare_name(const std::string& a,const std::string& b){
    size_t i=0,j=0;
    int syllables=0,codepoints=0;
    while(i<a.size()&&j<b.size()){
        const auto x=next_unit(a,i),y=next_unit(b,j);
        const int primary=compare_units_primary(x,y);
        if(primary)return primary;
        if(!syllables)syllables=std::strcmp(x.pinyin,y.pinyin);
        if(!codepoints&&x.kind!=NameUnit::Digit&&x.cp!=y.cp)
            codepoints=x.cp<y.cp?-1:1;
    }
    if(i<a.size()||j<b.size())return i<a.size()?1:-1;
    return syllables? (syllables<0?-1:1) : codepoints;
}
class Index {
    // Binary primary collation key. One byte per letter/unmapped code point
    // instead of retaining a pointer-rich structure per decoded unit. Only
    // primary ties need a syllable/code-point key.
    struct NameKey {
        std::string primary,tie;
        bool secondary=false, raw=false;
    };
    static NameKey build_name_key(const std::string& s) {
        NameKey out;
        out.primary.reserve(s.size());
        for(size_t i=0;i<s.size();){
            const auto u=next_unit(s,i);
            if(u.kind==NameUnit::Digit){
                // A digit sorts between '/' and ':'. Among two digit runs
                // compare significant length first, then significant bytes;
                // an ff continuation keeps arbitrarily long lengths ordered.
                out.primary.push_back('0');
                size_t n=u.digit_len;
                while(n>=255){out.primary.push_back(char(255));n-=255;}
                out.primary.push_back(char(n));
                if(u.digit_len)out.primary.append(u.digits,u.digit_len);
            }else{
                const int rank=rank_primary(u);
                if(rank>='0'&&rank<='9'){out.raw=true;break;}
                out.primary.push_back(char(rank==0x100?255:rank));
                out.secondary=out.secondary||u.cp>=128u;
            }
        }
        return out;
    }
    static void build_tie(NameKey& key,const std::string& s) {
        // Primary ties have matching unit counts and digit positions.
        // Syllables terminate with zero, then code points use big-endian
        // bytes. Numeric runs have no secondary or tertiary weight.
        std::string cps;cps.reserve(s.size());
        key.tie.reserve(s.size()*3);
        for(size_t i=0;i<s.size();){
            const auto u=next_unit(s,i);
            key.tie.append(u.pinyin);key.tie.push_back(0);
            if(u.kind!=NameUnit::Digit){
                cps.push_back(char(u.cp>>16));cps.push_back(char(u.cp>>8));cps.push_back(char(u.cp));
            }
        }
        key.tie.append(cps);
    }
    static int compare_cached_key(NameKey& a,const std::string& sa,
                                  NameKey& b,const std::string& sb) {
        if(a.raw||b.raw)return compare_name(sa,sb);
        const int primary=a.primary.compare(b.primary);
        if(primary||(!a.secondary&&!b.secondary)||sa==sb)return primary;
        if(a.tie.empty())build_tie(a,sa);
        if(b.tie.empty())build_tie(b,sb);
        return a.tie.compare(b.tie);
    }
    std::vector<std::string> labels_,paths_;
    mutable std::vector<NameKey> name_keys_;
    mutable std::vector<uint8_t> name_key_ready_;
    std::vector<Key> keys_;
    std::vector<uint64_t> versions_;
    std::vector<uint8_t> seen_;
    std::vector<size_t> order_,positions_;
    std::vector<size_t> cached_order_[4];
    bool cached_valid_[4]={false,false,false,false};
    size_t received_=0;
    Order applied_=Order::Default;
    bool changed_=false;
    bool retained_=false;
    bool pending_names_=false;
    bool history_resync_needed_=false;
    void invalidate_cached_orders(){for(bool& v:cached_valid_)v=false;}
    void ensure_name_keys()const{
        if(name_keys_.size()!=labels_.size()){name_keys_.resize(labels_.size());name_key_ready_.assign(labels_.size(),0);}
        for(size_t i=0;i<labels_.size();++i)if(!name_key_ready_[i]){name_keys_[i]=build_name_key(labels_[i]);name_key_ready_[i]=1;}
    }
    void ensure_name_key(size_t i)const{
        if(i<labels_.size()){
            if(name_keys_.size()!=labels_.size()){name_keys_.resize(labels_.size());name_key_ready_.assign(labels_.size(),0);}
            if(!name_key_ready_[i]){name_keys_[i]=build_name_key(labels_[i]);name_key_ready_[i]=1;}
        }
    }
    bool less(size_t a,size_t b)const{
        if(applied_==Order::Name){
            ensure_name_key(a);ensure_name_key(b);
            const int cmp=compare_cached_key(name_keys_[a],labels_[a],name_keys_[b],labels_[b]);
            if(cmp)return cmp<0;
        }
        else if(needs_history(applied_)){
            const auto& x=keys_[a];const auto& y=keys_[b];
            const int gx=!x.available?2:!x.played?1:0,gy=!y.available?2:!y.played?1:0;
            if(gx!=gy)return gx<gy;
            if(!gx){
                if(applied_==Order::Recent&&x.last_utc!=y.last_utc)return x.last_utc>y.last_utc;
                if(applied_==Order::Playtime&&x.elapsed_ms!=y.elapsed_ms)return x.elapsed_ms>y.elapsed_ms;
            }
        }
        return a<b; // Original full-catalog position is the stable tie-breaker.
    }
    void reposition(size_t index){
        const size_t before=positions_[index];order_.erase(order_.begin()+before);
        const auto at=std::lower_bound(order_.begin(),order_.end(),index,[&](size_t a,size_t b){return less(a,b);});
        const size_t after=size_t(at-order_.begin());order_.insert(at,index);
        if(before!=after){for(size_t n=std::min(before,after);n<=std::max(before,after);++n)positions_[order_[n]]=n;changed_=true;}
    }
public:
    template<class Entries>void reset(const Entries& items,bool preserve_order=false){
        std::vector<std::string> previous;
        if(preserve_order){previous.reserve(order_.size());for(size_t i:order_)previous.push_back(paths_[i]);}
        pending_names_=false;labels_.clear();labels_.reserve(items.size());for(const auto& item:items)labels_.push_back(item.label);
        name_keys_.clear();name_key_ready_.clear();
        invalidate_cached_orders();
        paths_.clear();paths_.reserve(items.size());for(const auto& item:items)paths_.push_back(item.path);
        keys_.assign(items.size(),{});versions_.assign(items.size(),0);seen_.assign(items.size(),0);received_=0;applied_=Order::Default;
        order_.clear();order_.reserve(items.size());retained_=!previous.empty();
        if(retained_){
            std::unordered_map<std::string,size_t> current;current.reserve(items.size());
            for(size_t i=0;i<items.size();++i)current.emplace(paths_[i],i);
            std::vector<uint8_t> used(items.size(),0);
            for(const auto& path:previous){const auto at=current.find(path);if(at!=current.end()&&!used[at->second]){order_.push_back(at->second);used[at->second]=1;}}
            for(size_t i=0;i<items.size();++i)if(!used[i])order_.push_back(i);
        }else {order_.resize(items.size());std::iota(order_.begin(),order_.end(),size_t(0));}
        positions_.resize(items.size());for(size_t i=0;i<order_.size();++i)positions_[order_[i]]=i;changed_=true;
    }
    bool history_ready()const{return received_==labels_.size();}
    bool history_resync_needed()const{return history_resync_needed_;}
    void mark_history_resync(){history_resync_needed_=true;}
    void clear_history_resync(){history_resync_needed_=false;}
    bool has_retry_history()const{
        return std::any_of(keys_.begin(),keys_.end(),[](const Key& key){return !key.available||key.retry;});
    }
    bool needs_history_read(Order requested)const{
        if(!needs_history(requested))return false;
        if(!history_ready())return true;
        if(requested==applied_)return false;
        if(!needs_history(applied_))return true;
        // Recent and playtime use the same records. Retry failed reads on an
        // explicit sort change, including missing .time files that may recover.
        return has_retry_history();
    }
    // Remove one catalog row without reloading history or re-sorting survivors.
    void erase(size_t index){
        if(index>=labels_.size())return;
        if(seen_[index])--received_;
        labels_.erase(labels_.begin()+index);paths_.erase(paths_.begin()+index);
        if(index<name_keys_.size())name_keys_.erase(name_keys_.begin()+index);
        if(index<name_key_ready_.size())name_key_ready_.erase(name_key_ready_.begin()+index);
        keys_.erase(keys_.begin()+index);versions_.erase(versions_.begin()+index);
        seen_.erase(seen_.begin()+index);
        order_.erase(std::remove(order_.begin(),order_.end(),index),order_.end());
        for(auto& i:order_)if(i>index)--i;
        positions_.resize(order_.size());
        for(size_t i=0;i<order_.size();++i)positions_[order_[i]]=i;
        invalidate_cached_orders();
        changed_=true;
    }
    Order applied()const{return applied_;}
    const std::vector<size_t>& indices()const{return order_;}
    size_t position_of(size_t index)const{return index<positions_.size()?positions_[index]:size_t(-1);}
    const Key* history(size_t index)const{return index<keys_.size()&&seen_[index]?&keys_[index]:nullptr;}
    void update_label(size_t index,const std::string& label){
        if(index>=labels_.size()||labels_[index]==label)return;labels_[index]=label;
        if(index<name_key_ready_.size())name_key_ready_[index]=0;
        cached_valid_[int(Order::Name)]=false;
        if(applied_==Order::Name){
            reposition(index);
            cached_order_[int(Order::Name)]=order_;
            cached_valid_[int(Order::Name)]=true;
        }
    }
    // Async title completion changes text in place. Only an explicit view
    // change publishes a newly sorted index, so the current page stays put.
    void stage_label(size_t index,const std::string& label){
        if(index>=labels_.size()||labels_[index]==label)return;
        labels_[index]=label;
        if(index<name_key_ready_.size())name_key_ready_[index]=0;
        cached_valid_[int(Order::Name)]=false;
        if(applied_==Order::Name)pending_names_=true;
    }
private:
    bool write_history(size_t index,Key key,uint64_t version){
        const bool was_ready=history_ready();const bool different=!equal(keys_[index],key);
        versions_[index]=version;
        if(!seen_[index]){seen_[index]=1;++received_;}keys_[index]=key;
        if(!different)return false;
        cached_valid_[int(Order::Recent)]=false;
        cached_valid_[int(Order::Playtime)]=false;
        return was_ready&&needs_history(applied_);
    }
public:
    bool set_history(size_t index,Key key,uint64_t version=0){
        if(index>=keys_.size()||(version&&version<versions_[index]))return false;
        if(write_history(index,key,version))reposition(index);
        return true;
    }
    // Synchronous catalog refresh only. The reader may inspect records but
    // must not publish the view or re-enter a sort while collecting keys.
    template<class Read> void refresh_history(size_t count,const Read& read){
        size_t moves=0;
        std::vector<size_t>* pending=nullptr;
        for(size_t i=0;i<count;++i){
            Key key;
            if(!read(i,key)||i>=keys_.size()||!write_history(i,key,0))continue;
            if(!pending){
                const size_t pos=positions_[i];
                if((!pos||less(order_[pos-1],i)) &&
                   (pos+1==order_.size()||less(i,order_[pos+1])))continue;
                // A few moves are cheaper in place. For a larger resync,
                // reuse the history order cache just invalidated above.
                if(++moves<=8){reposition(i);continue;}
                pending=&cached_order_[int(applied_)];
                pending->clear();
            }
            pending->push_back(i);
        }
        if(!pending)return;
        // Only the pending rows can be out of order; the rest are sorted.
        // Compact survivors and merge backwards so no unread row is lost.
        const size_t n=order_.size();
        for(size_t i:*pending)positions_[i]=n;
        size_t kept=0;
        for(size_t i:order_)if(positions_[i]!=n)order_[kept++]=i;
        std::sort(pending->begin(),pending->end(),[&](size_t a,size_t b){return less(a,b);});
        size_t dst=n;
        while(!pending->empty()){
            if(kept&&less(pending->back(),order_[kept-1]))order_[--dst]=order_[--kept];
            else {order_[--dst]=pending->back();pending->pop_back();}
        }
        for(size_t i=0;i<n;++i)positions_[order_[i]]=i;
        changed_=true;
    }
    bool apply(Order requested){
        if(needs_history(requested)&&!history_ready())return false;
        if(applied_==requested&&!retained_&&!(pending_names_&&requested==Order::Name))return false;
        const bool names_pending=pending_names_&&requested==Order::Name;
        applied_=requested;retained_=false;pending_names_=false;
        const int slot=int(requested);
        if(slot>=0&&slot<4&&cached_valid_[slot]&&!names_pending&&cached_order_[slot].size()==labels_.size()){
            order_=cached_order_[slot];
        }else if(requested==Order::Default){
            order_.resize(labels_.size());
            std::iota(order_.begin(),order_.end(),size_t(0));
            cached_order_[slot]=order_;cached_valid_[slot]=true;
        }else {
            if(requested==Order::Name)ensure_name_keys();
            std::sort(order_.begin(),order_.end(),[&](size_t a,size_t b){return less(a,b);});
            if(slot>=0&&slot<4){cached_order_[slot]=order_;cached_valid_[slot]=true;}
        }
        for(size_t i=0;i<order_.size();++i)positions_[order_[i]]=i;changed_=true;return true;
    }
    bool take_changed(){const bool value=changed_;changed_=false;return value;}
};
}
