#pragma once
// Optional Horizon backend. The VM remains a software MIDP rasterizer; deko3d
// performs output scaling/composition and tiled present transfers. This is NOT
// a GPU implementation of Java Graphics or an emulator JIT.
#include <switch.h>
#include <deko3d.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include "presentation/layers.h"
#include "presentation/gpu_filter.h"
#include "presentation/viewport.h"
#include "presentation/gpu_filter_assets.h"
#include "suite_identity.h"
#include "switch_m3g_gpu.h"

class SwitchGpuPresent {
public:
    enum class Stage {Begin,Acquire,AcquireDone,Fence,Upload,Commands,Submit,Present,Done,Finish,Close};
    using StageCallback=void(*)(Stage);
    // Configure before this presenter/its owner starts. Optional number-only
    // observation; no callback is installed by standalone/backend callers.
    void set_stage_callback(StageCallback callback){stage_callback_=callback;}
    struct Timings {
        uint64_t acquire_wait_us=0,gpu_wait_us=0,upload_us=0;
        uint64_t acquire_before_present_us=0;
        uint64_t frame_upload_bytes=0,chrome_upload_bytes=0;
    };
    SwitchGpuPresent()=default;
    SwitchGpuPresent(const SwitchGpuPresent&)=delete;
    SwitchGpuPresent& operator=(const SwitchGpuPresent&)=delete;
    ~SwitchGpuPresent(){close();}
    // No other Framebuffer/swapchain may own this window. deko3d fatal driver
    // callbacks cannot in general be converted into a recoverable bool result.
    bool init(NWindow* window=nullptr){
        if(ready_)return true;close();if(!window)window=nwindowGetDefault();
        if(!window||!nwindowIsValid(window))return false;
        DkDeviceMaker dm;dkDeviceMakerDefaults(&dm);device_=dkDeviceCreate(&dm);if(!device_)return fail();
        DkQueueMaker qm;dkQueueMakerDefaults(&qm,device_);qm.flags=DkQueueFlags_Graphics|DkQueueFlags_Compute|DkQueueFlags_DisableZcull;
        queue_=dkQueueCreate(&qm);if(!queue_)return fail();
        m3gGpu_.attach(device_,queue_);
        if(!loadShader("romfs:/shaders/filter.vert.dksh",vertexCode_,vertexShader_,j2me_present::gpu_filter::vert_asset)||
           !loadShader("romfs:/shaders/filter.frag.dksh",fragmentCode_,fragmentShader_,j2me_present::gpu_filter::frag_asset))return fail();
        gainsMemory_=memory(kGainsBytes,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached);
        if(!gainsMemory_)return fail();
        auto* gains=static_cast<uint32_t*>(dkMemBlockGetCpuAddr(gainsMemory_));if(!gains)return fail();
        const auto& table=display_filter::detail::scanlinesdx_gains();
        for(size_t i=0;i<table.size();++i)gains[i]=table[i];
        if(dkMemBlockFlushCpuCache(gainsMemory_,0,kGainsBytes)!=DkResult_Success)return fail();
        DkImageLayout gameLayout,chromeLayout;
        linear(gameLayout,j2me_present::game_w,j2me_present::game_h);
        linear(chromeLayout,j2me_present::output_w,j2me_present::output_h);
        chromeOffset_=alignUp(uint32_t(dkImageLayoutGetSize(&gameLayout)),dkImageLayoutGetAlignment(&chromeLayout));
        stagingBytes_=alignUp(chromeOffset_+uint32_t(dkImageLayoutGetSize(&chromeLayout)),DK_MEMBLOCK_ALIGNMENT);
        DkImageLayoutMaker om;dkImageLayoutMakerDefaults(&om,device_);
        om.flags=DkImageFlags_UsagePresent|DkImageFlags_Usage2DEngine|DkImageFlags_UsageRender;om.format=DkImageFormat_RGBA8_Unorm;
        om.dimensions[0]=j2me_present::output_w;om.dimensions[1]=j2me_present::output_h;
        DkImageLayout outputLayout;dkImageLayoutInitialize(&outputLayout,&om);
        const uint32_t outputBytes=alignUp(uint32_t(dkImageLayoutGetSize(&outputLayout)),DK_MEMBLOCK_ALIGNMENT);
        const DkImage* images[kSlots];
        for(unsigned i=0;i<kSlots;i++){
            auto& s=slots_[i];DkCmdBufMaker cm;dkCmdBufMakerDefaults(&cm,device_);s.commands=dkCmdBufCreate(&cm);
            if(!s.commands)return fail();
            s.commandMemory=memory(kCommandBytes,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached);
            s.stagingMemory=memory(stagingBytes_,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image);
            s.outputMemory=memory(outputBytes,DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image);
            s.inputMemory=memory(j2me_present::gpu_filter::max_input_bytes,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached);
            if(!s.commandMemory||!s.stagingMemory||!s.outputMemory||!s.inputMemory)return fail();
            dkCmdBufAddMemory(s.commands,s.commandMemory,0,kCommandBytes);
            s.staging=static_cast<uint8_t*>(dkMemBlockGetCpuAddr(s.stagingMemory));if(!s.staging)return fail();
            dkImageInitialize(&s.game,&gameLayout,s.stagingMemory,0);
            dkImageInitialize(&s.chrome,&chromeLayout,s.stagingMemory,chromeOffset_);
            dkImageInitialize(&s.output,&outputLayout,s.outputMemory,0);images[i]=&s.output;
        }
        DkSwapchainMaker sm;dkSwapchainMakerDefaults(&sm,device_,window,images,kSlots);
        swapchain_=dkSwapchainCreate(&sm);if(!swapchain_)return fail();dkSwapchainSetSwapInterval(swapchain_,1);
        ready_=!dkQueueIsInErrorState(queue_);if(!ready_)return fail();return true;
    }
    // Match CPU frame acquisition order: one held slot, acquired before Java
    // on scheduled turns. Staging and command memory are untouched here.
    bool acquire_frame(){
        if(!ready_||dkQueueIsInErrorState(queue_))return false;
        if(acquired_index_>=0)return true;
        // dkQueueAcquireImage = nwindowDequeueBuffer (CPU wait for the
        // compositor to release a swapchain image) then a GPU-side fence.
        // R9 stalls of 0.7–1.4 s were this wait, not dkFenceWait on our slot.
        trace(Stage::Acquire);
        const auto start=Clock::now();const int index=dkQueueAcquireImage(queue_,swapchain_);
        trace(Stage::AcquireDone);
        acquired_wait_us_=elapsed(start);
        if(index<0||index>=int(kSlots)||dkQueueIsInErrorState(queue_))return false;
        acquired_index_=index;return true;
    }
    // canvas:1280x720, game:480x640 CPU-prepared pixels. The five shader
    // presets instead pass raw logical RGBA + four header words and its key.
    // Pointers are consumed synchronously, never retained by GPU submission.
    bool present_layers(const uint8_t* canvas,uint64_t generation,const uint8_t* game=nullptr,
                        const uint32_t* raw=nullptr,const j2me_present::gpu_filter::FrameKey* key=nullptr,
                        const j2me_present::Viewport* overlay=nullptr,const j2me_present::FpsBand* fps=nullptr,
                        uint16_t dirty_y0=0,uint16_t dirty_y1=0){
        trace(Stage::Begin);
        struct EndStage{StageCallback callback;~EndStage(){if(callback)callback(Stage::Done);}} end_stage{stage_callback_};
        timings_={};if(!ready_||!canvas||(overlay&&!j2me_present::valid_viewport(*overlay)))return false;
        if(fps && (!fps->revision || fps->pixels.empty() || fps->pixels.size()>j2me_present::canvas_pixels ||
                   fps->pixels.size()%j2me_present::output_w))return false;
        if(raw){
            if(game||!key||!display_filter::valid(key->filter)||!logical_screen::valid_extent(key->w,key->h)||
               raw[0]!=unsigned(key->w)||raw[1]!=unsigned(key->h)||raw[2]!=unsigned(key->filter)||raw[3]!=(key->adaptive?1u:0u))return false;
        }else invalidate_game();
        const bool acquired_before=acquired_index_>=0;
        if(!acquire_frame())return false;
        const int index=acquired_index_;timings_.acquire_wait_us=acquired_wait_us_;
        timings_.acquire_before_present_us=acquired_before?acquired_wait_us_:0;
        acquired_index_=-1;acquired_wait_us_=0;
        auto& s=slots_[index];auto start=Clock::now();
        // Never mutate staging bytes or command memory still referenced by GPU.
        // Wait only for the reused slot, NOT for every queued frame to go idle.
        trace(Stage::Fence);
        if(s.pending && dkFenceWait(&s.fence,1000000000LL)!=DkResult_Success)return false;
        timings_.gpu_wait_us=elapsed(start);s.pending=false;start=Clock::now();
        trace(Stage::Upload);
        const bool dirty_valid=dirty_y0<dirty_y1&&dirty_y1<=j2me_present::output_h&&!fps;
        if(generation!=last_presented_gen_){
            // Dirty bands describe adjacent CPU compositions. A skipped or
            // rejected submission loses that link, even if its own band was valid.
            const bool chainable=dirty_valid&&last_presented_gen_!=0&&
                generation==last_presented_gen_+1;
            dirty_ring_[dirty_head_]={last_presented_gen_,generation,dirty_y0,dirty_y1,chainable};
            dirty_head_=(dirty_head_+1)%kDirtyHistory;
            last_presented_gen_=generation;
        }
        const bool full=s.generation.needs_upload(generation);
        const uint32_t band_bytes=fps?uint32_t(fps->pixels.size()*sizeof(uint32_t)):0;
        const uint64_t revision=fps?fps->revision:0;
        if(full || s.fps_revision!=revision || s.fps_bytes!=band_bytes){
            uint16_t union_y0=0,union_y1=0;
            const bool partial_ok=full&&!fps&&s.fps_bytes==0&&s.fps_revision==0&&s.generation.valid&&
                try_dirty_union(s.generation.uploaded,generation,union_y0,union_y1);
            if(partial_ok){
                const uint32_t row_bytes=uint32_t(j2me_present::output_w)*4u;
                const uint32_t off=uint32_t(union_y0)*row_bytes;
                const uint32_t bytes=uint32_t(union_y1-union_y0)*row_bytes;
                std::memcpy(s.staging+chromeOffset_+off,canvas+off,bytes);
                if(dkMemBlockFlushCpuCache(s.stagingMemory,chromeOffset_+off,bytes)!=DkResult_Success)return false;
                s.generation.committed(generation);
                timings_.chrome_upload_bytes=bytes;
            }else{
                // Each fenced slot can hold a different label. A shorter band also
                // restores every row occupied by the older label in this slot.
                const uint32_t bytes=full?uint32_t(kChromeBytes):std::max(s.fps_bytes,band_bytes);
                auto* dest=s.staging+chromeOffset_;
                if(band_bytes)std::memcpy(dest,fps->pixels.data(),band_bytes);
                if(bytes>band_bytes)std::memcpy(dest+band_bytes,canvas+band_bytes,bytes-band_bytes);
                if(dkMemBlockFlushCpuCache(s.stagingMemory,chromeOffset_,bytes)!=DkResult_Success)return false;
                s.generation.committed(generation);s.fps_revision=revision;s.fps_bytes=band_bytes;
                timings_.chrome_upload_bytes=bytes;
            }
        }
        if(game){std::memcpy(s.staging,game,kGameBytes);if(dkMemBlockFlushCpuCache(s.stagingMemory,0,kGameBytes)!=DkResult_Success)return false;timings_.frame_upload_bytes=kGameBytes;}
        if(raw&&s.frame.needs_upload(*key)){
            const uint32_t bytes=uint32_t((size_t(key->w)*key->h+4)*4);
            void* input=dkMemBlockGetCpuAddr(s.inputMemory);if(!input)return false;
            std::memcpy(input,raw,bytes);
            if(dkMemBlockFlushCpuCache(s.inputMemory,0,bytes)!=DkResult_Success)return false;
            s.frame.committed(*key);timings_.frame_upload_bytes=bytes;
        }
        timings_.upload_us=elapsed(start);trace(Stage::Commands);dkCmdBufClear(s.commands);
        DkImageView chromeView,gameView,outView;dkImageViewDefaults(&chromeView,&s.chrome);
        dkImageViewDefaults(&gameView,&s.game);dkImageViewDefaults(&outView,&s.output);
        const DkImageRect canvasRect={0,0,0,j2me_present::output_w,j2me_present::output_h,1};
        const DkImageRect srcRect={0,0,0,j2me_present::game_w,j2me_present::game_h,1};
        const DkImageRect dstRect={j2me_present::game_x,j2me_present::game_y,0,j2me_present::game_w,j2me_present::game_h,1};
        const uint32_t flags=DkBlitFlag_FilterNearest|DkBlitFlag_ModeBlit;
        dkCmdBufBlitImage(s.commands,&chromeView,&canvasRect,&outView,&canvasRect,flags,0);
        if(game){dkCmdBufBarrier(s.commands,DkBarrier_Full,0);dkCmdBufBlitImage(s.commands,&gameView,&srcRect,&outView,&dstRect,flags,0);}
        if(raw)drawFilter(s,outView,*key);
        // Reapply the existing opaque FPS box after game pixels. The canonical
        // chrome already contains its pixels; other chrome stays underneath.
        if(overlay){
            const DkImageRect rect={uint32_t(overlay->x),uint32_t(overlay->y),0,uint32_t(overlay->w),uint32_t(overlay->h),1};
            dkCmdBufBarrier(s.commands,DkBarrier_Full,0);
            dkCmdBufBlitImage(s.commands,&chromeView,&rect,&outView,&rect,flags,0);
        }
        dkCmdBufBarrier(s.commands,DkBarrier_Full,0);dkCmdBufSignalFence(s.commands,&s.fence,true);
        trace(Stage::Submit);dkQueueSubmitCommands(queue_,dkCmdBufFinishList(s.commands));s.pending=true;
        trace(Stage::Present);dkQueuePresentImage(queue_,swapchain_,index);return !dkQueueIsInErrorState(queue_);
    }
    // Invalidation changes metadata only. Memory is still written exclusively
    // after the corresponding slot fence, including transitions and restores.
    void invalidate_game(){for(auto& s:slots_)s.frame.invalidate();}
    // Lifecycle boundary only. Normal submissions keep three GPU slots in
    // flight; the owner CPU queue has its own independent one-pending bound.
    bool finish(){
        if(!ready_||!queue_)return false;
        trace(Stage::Finish);dkQueueWaitIdle(queue_);trace(Stage::Done);
        for(auto& s:slots_)s.pending=false;
        return !dkQueueIsInErrorState(queue_);
    }
    void close(){
        ready_=false;if(queue_){trace(Stage::Close);dkQueueWaitIdle(queue_);trace(Stage::Done);}
        m3gGpu_.close();
        if(swapchain_){dkSwapchainDestroy(swapchain_);swapchain_=nullptr;}
        if(queue_){dkQueueDestroy(queue_);queue_=nullptr;}
        for(auto& s:slots_){
            if(s.commands)dkCmdBufDestroy(s.commands);
            if(s.commandMemory)dkMemBlockDestroy(s.commandMemory);
            if(s.outputMemory)dkMemBlockDestroy(s.outputMemory);
            if(s.stagingMemory)dkMemBlockDestroy(s.stagingMemory);
            if(s.inputMemory)dkMemBlockDestroy(s.inputMemory);
            s=Slot{};
        }
        if(gainsMemory_){dkMemBlockDestroy(gainsMemory_);gainsMemory_=nullptr;}
        if(vertexCode_){dkMemBlockDestroy(vertexCode_);vertexCode_=nullptr;}
        if(fragmentCode_){dkMemBlockDestroy(fragmentCode_);fragmentCode_=nullptr;}
        if(device_){dkDeviceDestroy(device_);device_=nullptr;}
        chromeOffset_=stagingBytes_=0;timings_={};acquired_index_=-1;acquired_wait_us_=0;
        for(auto& d:dirty_ring_)d=DirtyStep{};
        dirty_head_=0;last_presented_gen_=0;
    }
    bool ready()const{return ready_;}
    // Called exclusively by the existing render owner request dispatcher.
    m3g_gpu::GeometryResult execute_geometry(const m3g_gpu::GeometryRequest& q){
        if(!ready_)return {m3g_gpu::Code::Unavailable,"present_device_unavailable",{}, {}};
        return m3gGpu_.execute_geometry(q);
    }
    m3g_gpu::SkinResult execute_skin(const m3g_gpu::SkinRequest& q){
        if(!ready_)return {m3g_gpu::Code::Unavailable,"present_device_unavailable",{}, {}};
        return m3gGpu_.execute_skin(q);
    }
    const SwitchM3GGpu::Metrics& m3g_metrics()const{return m3gGpu_.metrics();}
    const Timings& lastTimings()const{return timings_;}
    uint64_t staging_bytes()const{return uint64_t(stagingBytes_+alignUp(j2me_present::gpu_filter::max_input_bytes,DK_MEMBLOCK_ALIGNMENT))*kSlots;}
private:
    StageCallback stage_callback_=nullptr;
    void trace(Stage s){if(stage_callback_)stage_callback_(s);}
    using Clock=std::chrono::steady_clock;
    enum :uint32_t{kSlots=3,kDirtyHistory=8,kCommandBytes=1048576,kGameBytes=j2me_present::game_w*j2me_present::game_h*4,kChromeBytes=j2me_present::output_w*j2me_present::output_h*4,kGainsBytes=48*64*4};
    struct DirtyStep{uint64_t from_gen=0,to_gen=0;uint16_t y0=0,y1=0;bool partial=false;};
    bool try_dirty_union(uint64_t slot_gen,uint64_t target_gen,uint16_t& out_y0,uint16_t& out_y1)const{
        if(slot_gen==0||slot_gen==target_gen)return false;
        uint64_t cur=target_gen;
        uint16_t min_y=uint16_t(j2me_present::output_h),max_y=0;
        for(size_t step=0;step<kDirtyHistory;++step){
            const size_t idx=(dirty_head_+kDirtyHistory-1-step)%kDirtyHistory;
            const auto& d=dirty_ring_[idx];
            if(!d.partial||d.to_gen!=cur||d.y0>=d.y1||d.y1>j2me_present::output_h)return false;
            if(d.y0<min_y)min_y=d.y0;
            if(d.y1>max_y)max_y=d.y1;
            cur=d.from_gen;
            if(cur==slot_gen){out_y0=min_y;out_y1=max_y;return out_y0<out_y1;}
        }
        return false;
    }
    struct Slot{
        DkCmdBuf commands=nullptr;DkMemBlock commandMemory=nullptr,stagingMemory=nullptr,outputMemory=nullptr,inputMemory=nullptr;
        DkImage game={},chrome={},output={};DkFence fence={};uint8_t* staging=nullptr;bool pending=false;
        j2me_present::LayerGeneration generation;
        uint64_t fps_revision=0;uint32_t fps_bytes=0;
        j2me_present::gpu_filter::FrameCache frame;
    };
    static uint32_t alignUp(uint32_t v,uint32_t a){return(v+a-1)&~(a-1);}
    static uint64_t elapsed(Clock::time_point t){return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t).count());}
    DkMemBlock memory(uint32_t size,uint32_t flags){DkMemBlockMaker m;dkMemBlockMakerDefaults(&m,device_,alignUp(size,DK_MEMBLOCK_ALIGNMENT));m.flags=flags;return dkMemBlockCreate(&m);}
    bool loadShader(const char* path,DkMemBlock& code,DkShader& shader,const j2me_present::gpu_filter::ShaderAsset& expected){
        FILE* file=std::fopen(path,"rb");if(!file)return false;
        bool ok=std::fseek(file,0,SEEK_END)==0;long bytes=ok?std::ftell(file):-1;
        if(bytes<24||bytes>1024*1024||unsigned(bytes)!=expected.bytes||std::fseek(file,0,SEEK_SET)!=0){std::fclose(file);return false;}
        // Whole DKSH at offset zero; deko3d parses its control section. Code
        // blocks retain the documented unusable tail and live until idle.
        code=memory(uint32_t(bytes)+DK_SHADER_CODE_UNUSABLE_SIZE,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code);
        void* data=code?dkMemBlockGetCpuAddr(code):nullptr;
        ok=data&&std::fread(data,1,size_t(bytes),file)==size_t(bytes);
        ok=std::fclose(file)==0&&ok;if(!ok||std::memcmp(data,"DKSH",4)!=0)return false;
        // Release deko3d trusts DKSH offsets; IsValid only checks its object
        // magic. Pin every byte, including stage/program/code metadata, before
        // the SDK touches it. Pins are generated from the matching UAM stage.
        rms_suite_identity_detail::Sha256 hash;hash.update(static_cast<const uint8_t*>(data),size_t(bytes));
        if(hash.finish()!=expected.sha256)return false;
        DkShaderMaker maker;dkShaderMakerDefaults(&maker,code,0);dkShaderInitialize(&shader,&maker);
        return dkShaderIsValid(&shader);
    }
    void drawFilter(Slot& s,const DkImageView& output,const j2me_present::gpu_filter::FrameKey& key){
        dkCmdBufBarrier(s.commands,DkBarrier_Full,DkInvalidateFlags_Shader|DkInvalidateFlags_L2Cache);
        const DkImageView* targets[]={&output};dkCmdBufBindRenderTargets(s.commands,targets,1,nullptr);
        const DkShader* shaders[]={&vertexShader_,&fragmentShader_};
        dkCmdBufBindShaders(s.commands,DkStageFlag_GraphicsMask,shaders,2);
        const DkBufExtents buffers[]={
            {dkMemBlockGetGpuAddr(s.inputMemory),uint32_t((size_t(key.w)*key.h+4)*4)},
            {dkMemBlockGetGpuAddr(gainsMemory_),kGainsBytes}};
        dkCmdBufBindStorageBuffers(s.commands,DkStage_Fragment,0,buffers,2);
        DkRasterizerState raster;dkRasterizerStateDefaults(&raster);raster.cullMode=DkFace_None;
        DkMultisampleState multisample;dkMultisampleStateDefaults(&multisample);
        DkColorState color;dkColorStateDefaults(&color);
        DkColorWriteState writes;dkColorWriteStateDefaults(&writes);
        DkDepthStencilState depth;dkDepthStencilStateDefaults(&depth);
        dkCmdBufBindRasterizerState(s.commands,&raster);dkCmdBufBindMultisampleState(s.commands,&multisample);
        dkCmdBufBindColorState(s.commands,&color);dkCmdBufBindColorWriteState(s.commands,&writes);dkCmdBufBindDepthStencilState(s.commands,&depth);
        const auto rect=j2me_present::game_viewport(key.w,key.h,key.adaptive);
        const DkViewport viewport={float(rect.x),float(rect.y),float(rect.w),float(rect.h),0,1};
        const DkScissor scissor={uint32_t(rect.x),uint32_t(rect.y),uint32_t(rect.w),uint32_t(rect.h)};
        dkCmdBufSetViewports(s.commands,0,&viewport,1);dkCmdBufSetScissors(s.commands,0,&scissor,1);
        dkCmdBufDraw(s.commands,DkPrimitive_Triangles,3,1,0,0);
    }
    void linear(DkImageLayout& l,uint32_t w,uint32_t h){DkImageLayoutMaker m;dkImageLayoutMakerDefaults(&m,device_);m.flags=DkImageFlags_PitchLinear|DkImageFlags_Usage2DEngine;m.format=DkImageFormat_RGBA8_Unorm;m.dimensions[0]=w;m.dimensions[1]=h;m.pitchStride=w*4;dkImageLayoutInitialize(&l,&m);}
    bool fail(){close();return false;}
    Slot slots_[kSlots];DirtyStep dirty_ring_[kDirtyHistory];size_t dirty_head_=0;uint64_t last_presented_gen_=0;
    DkDevice device_=nullptr;DkQueue queue_=nullptr;DkSwapchain swapchain_=nullptr;
    SwitchM3GGpu m3gGpu_;
    DkMemBlock vertexCode_=nullptr,fragmentCode_=nullptr,gainsMemory_=nullptr;DkShader vertexShader_={},fragmentShader_={};
    uint32_t chromeOffset_=0,stagingBytes_=0;bool ready_=false;Timings timings_;
    int acquired_index_=-1;uint64_t acquired_wait_us_=0;
};
