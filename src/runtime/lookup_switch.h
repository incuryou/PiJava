#pragma once
// Valid for one immutable Method/BCI. QuickSite::a at a lookupswitch is
// otherwise unused. 0 cold, -1 retain first-match order, -2 strictly sorted,
// positive = proved constant stride. Never save pointers into Method::code.
static int lookup_switch_offset(const uint8_t* pairs,int n,int key,int def,int& proof) {
    auto match=[&](int i){return int32_t(ru32(pairs+size_t(i)*8));};
    auto offset=[&](int i){return int32_t(ru32(pairs+size_t(i)*8+4));};
    if(n>=64) {
        const int first=match(0);
        if(key==first)return offset(0);
        if(!proof) {
            const int64_t stride=int64_t(match(1))-first;
            bool uniform=stride>0&&stride<=INT32_MAX;
            int prev=first;
            proof=-2;
            for(int i=1;i<n;++i) {
                const int value=match(i);
                if(value<=prev){proof=-1;break;}
                if(int64_t(value)-prev!=stride)uniform=false;
                prev=value;
            }
            if(uniform&&proof!=-1)proof=int(stride);
        }
        if(proof!=-1) {
            if(key<first||key>match(n-1))return def;
            if(proof>0) {
                const uint32_t delta=uint32_t(key)-uint32_t(first);
                if(delta%uint32_t(proof))return def;
                return offset(int(delta/uint32_t(proof)));
            }
            int lo=1,hi=n;
            while(lo<hi) {
                const int mid=lo+(hi-lo)/2;
                const int value=match(mid);
                if(key==value)return offset(mid);
                if(key<value)hi=mid;else lo=mid+1;
            }
            return def;
        }
    }
    for(int i=0;i<n;++i)if(match(i)==key)return offset(i);
    return def;
}

// The dense switch uses the same checked byte ranges as the sparse path.
// Widen before subtracting signed keys or adding a relative branch offset.
static int table_switch_target(const uint8_t* code,size_t bytes,int base,int key) {
    if(base<0||size_t(base)>=bytes)return -1;
    const size_t header=(size_t(base)+4)&~size_t(3);
    if(header>bytes||bytes-header<12)return -1;
    int off=int32_t(ru32(code+header));
    const int low=int32_t(ru32(code+header+4));
    const int high=int32_t(ru32(code+header+8));
    if(low>high||uint64_t(int64_t(high)-low+1)>(bytes-header-12)/4)return -1;
    if(key>=low&&key<=high)
        off=int32_t(ru32(code+header+12+size_t(int64_t(key)-low)*4));
    const int64_t target=int64_t(base)+off;
    return target>=0&&target<=INT32_MAX&&uint64_t(target)<bytes?int(target):-1;
}
