#pragma once
#include "presentation/layers.h"
#include "presentation/gpu_filter.h"
#include "presentation/viewport.h"
#include "m3g_gpu_channel.h"
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace render_owner {
// Optional vertical dirty band (in output rows [y0, y1)) for partial GPU staging
// upload of host UI updates. Invalid/default implies full 1280x720 upload.
struct DirtyBand {
    uint16_t y0=0,y1=0;
    bool partial=false;
    bool valid()const{return partial&&y0<y1&&y1<=j2me_present::output_h;}
};
// Scheduled acquisition and an unscheduled menu present share this boundary.
// Reuse the producer's reservation; Queue::acquire_credit itself is deliberately
// non-reentrant and waiting a second time would deadlock on our own credit.
template<class Queue> inline bool acquire_for_present(Queue& queue) {
    return queue.stats().credit_reserved||queue.acquire_credit();
}
// No borrowed VM/canvas pointers. Chrome is frozen once per generation; repeated
// game frames share the same 3.7 MiB canvas instead of copying it on every submit.
struct FrameRequest {
    enum class Kind { Present, Geometry, Skin } kind=Kind::Present;
    std::unique_ptr<m3g_gpu::GeometryJob> geometry;
    std::unique_ptr<m3g_gpu::SkinJob> skin;
    uint64_t sequence=0,epoch=0,generation=0;
    std::shared_ptr<const std::vector<uint32_t>> chrome;
    std::shared_ptr<const j2me_present::FpsBand> fps_band;
    std::shared_ptr<const std::vector<uint8_t>> rgb;
    j2me_present::gpu_filter::FrameKey key;
    j2me_present::Viewport overlay{0,0,0,0};
    DirtyBand dirty_band{};
    int rotation=0;
    bool layered=false,shader=false,adaptive=false,invalidate=false,menu=false;
};
struct MenuSubmission {
    uint64_t generation=0,epoch=0;
    bool valid=false;
    bool same(uint64_t g,uint64_t e)const{return valid&&generation==g&&epoch==e;}
    void accepted(uint64_t g,uint64_t e){generation=g;epoch=e;valid=true;}
};
// 3-Slot recycling pool backing ChromeSnapshot so rapid UI/menu updates avoid
// repeated 3.68 MiB heap allocations/page-faults while preserving immutability
// for every in-flight FrameRequest shared_ptr across threads.
struct ChromeSnapshot {
    static constexpr size_t kPoolSlots=3;
    struct Pool {
        std::mutex mu;
        std::vector<std::vector<uint32_t>> free_buffers;
        std::atomic<uint64_t> allocs{0},reuses{0};
    };
    uint64_t generation=0;
    std::shared_ptr<const std::vector<uint32_t>> pixels;
    std::shared_ptr<Pool> pool;
    uint64_t pool_allocs()const{return pool?pool->allocs.load(std::memory_order_relaxed):0;}
    uint64_t pool_reuses()const{return pool?pool->reuses.load(std::memory_order_relaxed):0;}
    std::shared_ptr<const std::vector<uint32_t>> freeze(const std::vector<uint32_t>& source,uint64_t current) {
        if(pixels&&generation==current)return pixels;
        if(!pool)pool=std::make_shared<Pool>();
        // Release previous snapshot reference first so if the render owner has
        // already finished with it, its 3.68 MiB buffer returns to the pool
        // immediately before we acquire a slot for the next generation.
        pixels.reset();
        std::vector<uint32_t>* raw=nullptr;
        {
            std::lock_guard<std::mutex> lk(pool->mu);
            if(!pool->free_buffers.empty()){
                raw=new std::vector<uint32_t>(std::move(pool->free_buffers.back()));
                pool->free_buffers.pop_back();
                pool->reuses.fetch_add(1,std::memory_order_relaxed);
            }
        }
        if(!raw){
            raw=new std::vector<uint32_t>();
            pool->allocs.fetch_add(1,std::memory_order_relaxed);
        }
        raw->resize(source.size());
        if(!source.empty())std::memcpy(raw->data(),source.data(),source.size()*sizeof(uint32_t));
        std::weak_ptr<Pool> weak_pool=pool;
        pixels=std::shared_ptr<const std::vector<uint32_t>>(raw,[weak_pool](const std::vector<uint32_t>* p){
            auto* mut=const_cast<std::vector<uint32_t>*>(p);
            if(auto sp=weak_pool.lock()){
                std::lock_guard<std::mutex> lk(sp->mu);
                if(sp->free_buffers.size()<kPoolSlots){
                    sp->free_buffers.push_back(std::move(*mut));
                    delete mut;
                    return;
                }
            }
            delete mut;
        });
        generation=current;
        return pixels;
    }
};
// Main-thread cache only. Filter/adaptive/chrome affect presentation, not RGB.
// Owned immutable storage outlives clear() while an accepted frame retains it.
struct RgbSnapshot {
    j2me_present::gpu_filter::FrameKey key;
    int rotation=0;
    uint64_t copies=0,copy_bytes=0,reuses=0,identical=0;
    // Monotonic within this owner, including clear() and same-epoch restore.
    // FrameRequest::sequence still identifies every scheduled presentation.
    uint64_t revision=0;
    std::shared_ptr<const std::vector<uint8_t>> pixels;
    // Late sparse changes can cost a full scan before a full refresh. Once
    // movement persists, sample just one redraw in sixteen until a hit.
    unsigned misses=0,skip=0;
    void clear(){pixels.reset();misses=skip=0;}
    std::shared_ptr<const std::vector<uint8_t>> freeze(const std::vector<uint8_t>& source,
            const j2me_present::gpu_filter::FrameKey& current,int turns,bool dirty) {
        if(dirty||!pixels||key.epoch!=current.epoch||key.frame!=current.frame||
           key.w!=current.w||key.h!=current.h||rotation!=turns||pixels->size()!=source.size()) {
            pixels=std::make_shared<const std::vector<uint8_t>>(source);
            key=current;rotation=turns;++revision;++copies;copy_bytes+=source.size();
        }else ++reuses;
        return pixels;
    }
    // Producer side only. Dirty or newly painted frames can contain the
    // exact same pixels (e.g. a static menu repainted on every game tick).
    // Never suppress a presentation: only reuse immutable input after exact
    // comparison. A single changed byte still follows the full refresh path.
    void stage(FrameRequest& frame,const std::vector<uint8_t>& source,bool dirty) {
        const auto& current=frame.key;
        const bool comparable=frame.shader && pixels && key.epoch==current.epoch
                && key.w==current.w && key.h==current.h && rotation==frame.rotation
                && pixels->size()==source.size() && !source.empty();
        bool same=false;
        if(!comparable)misses=skip=0;
        else if(dirty||key.frame!=current.frame){
            if(skip)--skip;
            else if(std::memcmp(source.data(),pixels->data(),source.size())==0){
                same=true;misses=0;
            }else if(++misses>=4){misses=4;skip=15;}
        }
        if(same){
            key=current;frame.rgb=pixels;++reuses;++identical;
            frame.invalidate=false;
        }else{
            frame.rgb=freeze(source,current,frame.rotation,dirty);
            frame.invalidate=dirty||!frame.shader;
        }
        // This is an upload-cache identity, not the logical draw counter.
        // Filter, mode, epoch and extent stay in the key. Version the RGB
        // even when the logical frame repeats, moves backwards or is skipped.
        if(frame.shader)frame.key.frame=revision;
    }
};
}
