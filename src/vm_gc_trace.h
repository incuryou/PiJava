#pragma once
// Only for reference arrays while stopped. Keep Value conversion so compact
// handles receive exactly the same signed narrowing as ArrayStorage::get.
template<class Push>
inline void gc_trace_array(const ArrayStorage& array,Push& push) {
    const size_t n=array.size();
    size_t i=0;
    const auto* bytes=array.ref_bytes_for_read();
    for(;i+8<=n;i+=8) {
        uint64_t block[4];
        std::memcpy(block,bytes+4*i,sizeof(block));
        if(!(block[0]|block[1]|block[2]|block[3]))continue;
        for(size_t j=i;j<i+8;++j)push(Value::of_ref(array.get_ref_fast(j)).ref);
    }
    for(;i<n;++i)push(Value::of_ref(array.get_ref_fast(i)).ref);
}
