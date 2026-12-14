#pragma once
#include "../resource_version.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Sparse, weak byte-offset index for exact, reviewed java/lang/String only.
// No borrowed pointers or payload copies. The existing decoder is authoritative,
// including NUL, isolated surrogates and legacy internal representations.
struct StringPositions {
    static constexpr size_t min_bytes=128,max_bytes=131072,stride=32;
    struct Entry {
        ResourceKey key{};
        size_t bytes=0;
        int chars=-1;
        // Bound: at most (max_bytes / stride) 32-bit offsets per entry.
        std::vector<uint32_t> ends;
        template<class Count> int length(const std::string& s,Count count) {
            if(chars<0)chars=count(s);
            return chars;
        }
        template<class Next> size_t byte(const std::string& s,int index,Next next) {
            if(index<=0)return 0;
            if(size_t(index)>=bytes||(chars>=0&&index>=chars))return bytes;
            if(chars==int(bytes))return size_t(index);
            const size_t block=size_t(index)/stride;
            if(block&&!ends.capacity())ends.reserve(bytes/stride);
            while(ends.size()<block) {
                size_t pos=ends.empty()?0:ends.back();
                for(size_t i=0;i<stride;++i) {
                    if(pos>=bytes){chars=int(ends.size()*stride+i);return bytes;}
                    next(s,pos);
                }
                ends.push_back(uint32_t(pos));
            }
            size_t pos=block?ends[block-1]:0;
            for(size_t i=0;pos<bytes&&i<size_t(index)%stride;++i)next(s,pos);
            return pos;
        }
    };
    Entry slots[4];
    unsigned hand=0;
    void invalidate(int ref) {
        for(auto& e:slots)if(e.key.slot==ref)e.key={};
    }
    Entry* touch(ResourceKey key,size_t bytes) {
        if(!key.slot||bytes<min_bytes||bytes>max_bytes)return nullptr;
        for(auto& e:slots)if(e.key==key&&e.bytes==bytes)return &e;
        auto& e=slots[hand++&3u];
        e.key=key;e.bytes=bytes;e.chars=-1;e.ends.clear();
        return nullptr; // One-shot strings take the original path; no index allocation.
    }
};
