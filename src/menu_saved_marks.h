#pragma once
#include "menu_directory.h"
#include "instant_state_slots.h"
#include <functional>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <fstream>
#include "api_state_envelope.h"
#include "speed_keys.h"

namespace menu_saved_marks {
// Shared discovery snapshot for badges and instant-slot lookup. The original
// validator remains responsible for every positive ownership decision.
class Index {
    std::unordered_set<std::string> jars_, legacy_j2s5_names_;
    std::unordered_map<std::string,std::string> bindings_;
    size_t keyed_slots_=0;
    bool complete_=false;
    instant_slots::LegacyCandidates legacy_,erase_candidates_;
    struct LegacyFile { std::string identity; bool j2s5=false,temporary=false; };
    struct LegacyGroup {
        std::string path;
        bool blocked=false;
        std::unordered_map<std::string,LegacyFile> files;
        bool visible()const {
            return std::any_of(files.begin(),files.end(),[](const auto& f){return !f.second.temporary;});
        }
        void update(instant_slots::LegacyCandidates& read,instant_slots::LegacyCandidates& erase,bool add)const {
            if(!visible())return; // A stray .tmp by itself is not a legacy alias.
            for(const auto& item:files){
                const auto& f=item.second;
                if(add){
                    if(!f.temporary)read.add(f.identity,path);
                    erase.add(f.identity,path);
                }else{
                    if(!f.temporary)read.remove(f.identity,path);
                    erase.remove(f.identity,path);
                }
            }
        }
        bool named_j2s5()const {
            return !blocked&&std::any_of(files.begin(),files.end(),[](const auto& f){return f.second.j2s5&&!f.second.temporary;});
        }
    };
    std::unordered_map<std::string,LegacyGroup> groups_;
    std::unordered_set<std::string> direct_legacy_, blocked_keyed_;
    struct DirectoryState {
        int64_t mtime=0;
        uint64_t dev=0, inode=0;
        int state=0; // -1 read error, 0 missing, 1 directory
        bool operator==(const DirectoryState& b)const {
            return state>=0&&state==b.state&&mtime==b.mtime&&dev==b.dev&&inode==b.inode;
        }
    };
    DirectoryState dir_;
    static DirectoryState read_dir(const std::string& path){
        struct stat st{};
        if(stat(path.c_str(),&st)==0)
            return {int64_t(st.st_mtime),uint64_t(st.st_dev),uint64_t(st.st_ino),S_ISDIR(st.st_mode)?1:-1};
        return {0,0,0,errno==ENOENT?0:-1};
    }
    static std::string key(std::string name) {
#ifdef __SWITCH__
        // SD filenames and their extensions are ASCII case-insensitive.
        for(char& c:name)if(c>='A'&&c<='Z')c=char(c+('a'-'A'));
#endif
        return name;
    }
    static std::string basename(const std::string& path) {
        const size_t pos = path.find_last_of('/');
        return key(pos == std::string::npos ? path : path.substr(pos + 1));
    }
public:
    using OldIdentity=std::function<std::optional<std::string>(const std::string&)>;
    bool refresh(const std::string& directory,const OldIdentity& old_identity={},
                 const std::function<bool()>& active={}) {
        std::unordered_set<std::string> found, blocked, j2s5_names, direct, blocked_keyed;
        std::unordered_map<std::string,LegacyGroup> groups;
        instant_slots::LegacyCandidates legacy,erase_candidates;
        const auto before=read_dir(directory);
        const bool complete = menu_directory::entries(directory, [&](const char* raw, bool regular) {
            if(active&&!active())return;
            std::string name=key(raw);
            const auto tail = [&](const std::string& suffix) {
                return name.size() > suffix.size() && !name.compare(name.size() - suffix.size(), suffix.size(), suffix);
            };
            // Old filename slots have no identity in their directory entry.
            // Read only the bounded header prefix, never an archive.
            // - J2S6 enveloped slots bind via their embedded 64-hex jar SHA-256.
            // - Legacy J2S5 slots (no J2S6 envelope) bind their filename for the
            //   list badge only; resume/delete always run full payload validation.
            if(tail(".jar.sav")||tail(".jar.sav.previous")||tail(".jar.sav.tmp")){
                const bool temporary=tail(".jar.sav.tmp");
                const size_t suffix=temporary?4:tail(".sav.previous")?9:0;
                const auto base=name.substr(0,name.size()-suffix);
                const std::string file=directory+"/"+raw, path=file.substr(0,file.size()-suffix);
                auto& group=groups[base];
                if(group.path.empty()||path<group.path)group.path=path;
                if(!regular&&suffix==0)group.blocked=true;
                if(regular){
                    LegacyFile fact;fact.temporary=temporary;
                    char header[136]{};size_t got=0;bool missing=false;
                    if(instant_state_file::read_prefix(file,header,sizeof(header),got,missing)){
                        if(got==sizeof(header)&&!std::memcmp(header,"J2S6",4)){
                            fact.identity.assign(header+72,64);
                            if(!api_state_envelope::fingerprint(fact.identity))fact.identity.clear();
                        }else if(got>=4&&!std::memcmp(header,"J2S5",4)){
                            fact.j2s5=true;
                            if(old_identity){
                                const auto info=old_identity(file);
                                // An uncertain payload must remain a candidate in both indexes.
                                if(info)fact.identity=*info;
                            }
                        }
                    }
                    group.files.emplace(name,std::move(fact));
                }
            }
            if (tail(".sav.previous")) {
                if (regular) {
                    const std::string stem = name.substr(0, name.size() - 13);
                    found.insert(stem);
                }
            } else if (tail(".sav")) {
                const std::string stem = name.substr(0, name.size() - 4);
                (regular ? found : blocked).insert(stem);
            }
        });
        if(active&&!active()){complete_=false;return false;}
        const auto after=read_dir(directory);
        if(!(before==after)){complete_=false;return false;}
        dir_=after;
        complete_=complete&&dir_.state==1;
        if (complete_) {
            for (const auto& name : blocked) {
                found.erase(name); j2s5_names.erase(name);
                if(name.size()==71&&!name.compare(0,7,"sha256-"))blocked_keyed.insert(name);
            }
            for(const auto& item:groups){
                const auto& base=item.first;const auto& group=item.second;
                group.update(legacy,erase_candidates,true);
                if(group.visible()||group.blocked)direct.insert(base);
                if(group.named_j2s5())j2s5_names.insert(base.substr(0,base.size()-4));
            }
            jars_.swap(found);legacy_j2s5_names_.swap(j2s5_names);
            legacy_=std::move(legacy);erase_candidates_=std::move(erase_candidates);groups_=std::move(groups);
            direct_legacy_=std::move(direct);blocked_keyed_=std::move(blocked_keyed);
            keyed_slots_=std::count_if(jars_.begin(),jars_.end(),[](const std::string& label){
                return label.size()==71&&!label.compare(0,7,"sha256-")&&
                    api_state_envelope::fingerprint(label.substr(7));
            });
        } else {
            struct stat st{};
            if(stat(directory.c_str(),&st)!=0&&errno==ENOENT){
                jars_.clear();legacy_j2s5_names_.clear();keyed_slots_=0;
                direct_legacy_.clear();blocked_keyed_.clear();legacy_={};erase_candidates_={};groups_.clear();complete_=true;
            }
        }
        return complete_;
    }
    const instant_slots::LegacyCandidates& erase_candidates()const {return erase_candidates_;}
    bool note_erased(const std::string& directory,const instant_slots::Paths& slots,const std::string& identity,
                     const std::vector<std::string>& removed) {
        if(!complete_||removed.empty())return false;
        std::unordered_map<std::string,std::vector<std::string>> affected;
        bool keyed=false;
        for(const auto& file:removed){
            if(instant_slots::same_path(file,slots.keyed)||instant_slots::same_path(file,slots.keyed+".previous")){
                keyed=true;continue;
            }
            if(instant_slots::same_path(file,slots.keyed+".tmp"))continue;
            const auto name=basename(file);
            auto base=name;
            if(base.size()>9&&base.compare(base.size()-9,9,".previous")==0)base.resize(base.size()-9);
            else if(base.size()>4&&base.compare(base.size()-4,4,".tmp")==0)base.resize(base.size()-4);
            const auto group=groups_.find(base);
            if(group==groups_.end()||!group->second.files.count(name))return false;
            affected[base].push_back(name);
        }
        const auto now=read_dir(directory);
        if(now.state!=1)return false;
        if(keyed&&jars_.erase("sha256-"+identity)&&keyed_slots_)--keyed_slots_;
        for(const auto& entry:affected){
            const auto& base=entry.first;auto& group=groups_.at(base);
            group.update(legacy_,erase_candidates_,false);
            for(const auto& file:entry.second)group.files.erase(file);
            group.update(legacy_,erase_candidates_,true);
            const auto label=base.substr(0,base.size()-4);
            if(!group.named_j2s5())legacy_j2s5_names_.erase(label);
            if(!group.visible()){
                jars_.erase(label);
                if(!group.blocked)direct_legacy_.erase(base);
            }
            if(group.files.empty()&&!group.blocked)groups_.erase(base);
        }
        dir_=now;
        return true;
    }
    const instant_slots::LegacyCandidates& legacy()const {return legacy_;}
    bool complete()const {return complete_;}
    bool current(const std::string& directory)const {return complete_&&dir_==read_dir(directory);}
    // Save creates/replaces one known digest-named slot. The launcher updates
    // that slot locally and then adopts the resulting directory timestamp.
    void note_internal_write(const std::string& directory){if(complete_)dir_=read_dir(directory);}
    bool no_slots()const {
        return complete_&&jars_.empty()&&direct_legacy_.empty()&&blocked_keyed_.empty();
    }
    bool can_rule_out(const std::string& path,const std::string& identity)const {
        return complete_&&api_state_envelope::fingerprint(identity)&&
            !direct_legacy_.count(basename(path)+".sav")&&
            !blocked_keyed_.count("sha256-"+identity)&&
            !has_identity(identity)&&!legacy_.may_match(identity);
    }
    std::string binding(const std::string& path)const {
        const auto i=bindings_.find(key(path));return i==bindings_.end()?std::string{}:i->second;
    }
    bool has_identity(const std::string& sha) const {
        return api_state_envelope::fingerprint(sha) && (jars_.count("sha256-" + sha) || legacy_.by_identity.count(sha));
    }
    bool has_j2s5(const std::string& path) const { return legacy_j2s5_names_.count(basename(path)) != 0; }
    bool has_any_sha_slots() const { return keyed_slots_ || !legacy_.by_identity.empty(); }
    void clear_bindings() { bindings_.clear(); }
    void bind(const std::string& path, const std::string& sha) {
        const std::string k = key(path);
        if (sha.empty()) bindings_.erase(k); else bindings_[k]=sha;
    }
    void note_saved_identity(const std::string& path, const std::string& sha) {
        if (!api_state_envelope::fingerprint(sha)) return;
        if(jars_.insert("sha256-" + sha).second)++keyed_slots_;
        if (!path.empty()) bindings_[key(path)] = sha;
    }
    bool verified(const std::string& path) const {
        const auto it=bindings_.find(key(path));
        if (it!=bindings_.end() && has_identity(it->second)) return true;
        return has_j2s5(path);
    }
    // Called by the visible page. A known archive with a matching saved digest
    // gets at most one stat per catalog scan. Unknown archives are never hashed
    // on the main thread; *needs_hash signals the background worker instead.
    bool verified(const std::string& path,const speed_keys::State& keys,bool* needs_hash=nullptr) {
        if (needs_hash) *needs_hash = false;
        const std::string k = key(path);
        const auto binding = bindings_.find(k);
        if (binding != bindings_.end() && !binding->second.empty() && has_identity(binding->second))
            return true;
        const speed_keys::CacheEntry* cached = speed_keys::find_cached(keys, path);
        if (cached) {
            if (has_identity(cached->sha)) {
                speed_keys::CacheEntry stamp;
                const bool stable = speed_keys::file_stamp(path, stamp) &&
                    stamp.size == cached->size && stamp.mtime == cached->mtime;
                if (stable) {
                    bindings_[k] = cached->sha;
                    return true;
                }
                // mtime/size drifted (e.g. SD card copy): schedule background re-hash
                // rather than permanently hiding the badge for this session.
                bindings_.erase(k);
                if (needs_hash && has_any_sha_slots()) *needs_hash = true;
            }
            return has_j2s5(path);
        }
        if (has_j2s5(path)) return true;
        if (needs_hash && has_any_sha_slots()) *needs_hash = true;
        return false;
    }
    bool contains(const std::string& path) const { return jars_.count(basename(path)) != 0; }
    void set(const std::string& path, bool present) {
        const auto name = basename(path);
        if (present) jars_.insert(name); else jars_.erase(name);
    }
};
}
