#pragma once
#include <array>
#include <cstdint>

struct TimerCanvasTaskBinding {
    int receiver_slot=-1, canvas_task_slot=-1, canvas_timer_slot=-1, queue_slot=-1;
    int pause_slot=-1, discard_slot=-1, input_block_slot=-1, mode_slot=-1, next_mode_slot=-1;
    int transition_class=-1, transition_slot=-1, suspend_slot=-1;
    bool bound() const {return receiver_slot>=0;}
    bool operator==(const TimerCanvasTaskBinding& b) const {
        return receiver_slot==b.receiver_slot&&canvas_task_slot==b.canvas_task_slot&&
            canvas_timer_slot==b.canvas_timer_slot&&queue_slot==b.queue_slot&&pause_slot==b.pause_slot&&
            discard_slot==b.discard_slot&&input_block_slot==b.input_block_slot&&mode_slot==b.mode_slot&&
            next_mode_slot==b.next_mode_slot&&
            transition_class==b.transition_class&&transition_slot==b.transition_slot&&suspend_slot==b.suspend_slot;
    }
};

// Weak heap identities. They are checked against generations before use and
// never become GC roots or part of a snapshot.
struct TimerSceneGuard {
    int ref=0,cls=-1,slot=-1,value=0;
    uint32_t generation=0;
    bool reference=false;
    bool operator==(const TimerSceneGuard& b) const {
        return ref==b.ref&&cls==b.cls&&slot==b.slot&&value==b.value&&
            generation==b.generation&&reference==b.reference;
    }
};
struct TimerFrameTask {
    int queue=0,task=0;
    uint32_t queue_generation=0,task_generation=0;
    int64_t period_ms=0,scheduled_ms=0;
    int async_canvas=0;
    uint32_t canvas_generation=0;
    int64_t requested_us=0;
    int coalesced_canvas=0;
    uint32_t coalesced_generation=0;
    // Optional instance path used by a task that repaints through its MIDlet.
    int async_midlet=0,task_midlet_slot=-1,midlet_canvas_slot=-1;
    uint32_t midlet_generation=0;
    int update_mode_slot=-1,canvas_pause_slot=-1;
    int dispatch_holder_slot=-1,dispatch_holder_class=-1,dispatch_mode_slot=-1,dispatch_mode=-1;
    int static_owner=-1,static_receiver_slot=-1,static_canvas_slot=-1,dispatch_receiver=0;
    uint32_t dispatch_receiver_generation=0;
    std::array<int,4> canvas_scene_clear_slots{{-1,-1,-1,-1}};
    int canvas_scene_ready_slot=-1;
    bool replacement=false;
    bool prefix_sleep=false;
    bool fixed_rate_delegate=false;
    int delegated_singleton_slot=-1,delegated_current_slot=-1;
    std::array<int,5> delegated_slots{{-1,-1,-1,-1,-1}};
    unsigned delegated_active_mask=0;
    std::array<TimerSceneGuard,5> scene_guards{};
    TimerCanvasTaskBinding canvas_task;
    bool same_task(const TimerFrameTask& b) const {
        return queue && queue==b.queue && task==b.task && queue_generation==b.queue_generation &&
            task_generation==b.task_generation && period_ms==b.period_ms &&
            async_canvas==b.async_canvas && canvas_generation==b.canvas_generation &&
            coalesced_canvas==b.coalesced_canvas && coalesced_generation==b.coalesced_generation &&
            async_midlet==b.async_midlet && midlet_generation==b.midlet_generation &&
            task_midlet_slot==b.task_midlet_slot && midlet_canvas_slot==b.midlet_canvas_slot &&
            update_mode_slot==b.update_mode_slot && canvas_pause_slot==b.canvas_pause_slot &&
            dispatch_holder_slot==b.dispatch_holder_slot && dispatch_holder_class==b.dispatch_holder_class &&
            dispatch_mode_slot==b.dispatch_mode_slot && dispatch_mode==b.dispatch_mode &&
            static_owner==b.static_owner && static_receiver_slot==b.static_receiver_slot &&
            static_canvas_slot==b.static_canvas_slot && dispatch_receiver==b.dispatch_receiver &&
            dispatch_receiver_generation==b.dispatch_receiver_generation &&
            canvas_scene_clear_slots==b.canvas_scene_clear_slots && canvas_scene_ready_slot==b.canvas_scene_ready_slot &&
            delegated_singleton_slot==b.delegated_singleton_slot&&delegated_current_slot==b.delegated_current_slot&&
            delegated_slots==b.delegated_slots&&delegated_active_mask==b.delegated_active_mask &&
            scene_guards==b.scene_guards && replacement==b.replacement &&
            prefix_sleep==b.prefix_sleep && fixed_rate_delegate==b.fixed_rate_delegate && canvas_task==b.canvas_task;
    }
    bool same_call(const TimerFrameTask& b) const {return same_task(b)&&scheduled_ms==b.scheduled_ms;}
};
struct Method;
struct TimerCounterFrame {
    const Method* loop=nullptr;
    int reader=0, depth=0, flush=-1, restart=-1, mode_slot=-1, mode=0, target_slot=-1;
    uint32_t reader_generation=0;
    int count=0;
};
struct TimerReplacement {
    TimerFrameTask active;
    int task=0,canvas_slot=-1;
    uint32_t task_generation=0;
    int64_t original_ms=0,ready_us=0,original_wake_ms=0;
    uint64_t drawn=0;
};
struct TimerNotifyPacing {
    TimerFrameTask task;
    const Method* loop=nullptr;
    uint64_t epoch=0,request=0,draw=0,worker_draws=0;
    int64_t started_us=0;
    int worker=0,wait_pc=-1,target_slot=-1,running=-1,paused=-1,enabled=-1,mode=-1;
    uint32_t worker_generation=0;
    unsigned confirmed=0;
    bool awaiting=false,paced=false;
};

struct TimerFramePacing {
    TimerNotifyPacing notified;
    TimerCounterFrame counter;
    TimerFrameTask call,draw,async_request,slept_prefix;
    TimerReplacement replacement;
    uint64_t drawn=0,consumed=0;
    int64_t draw_us=0,group_us=0;
    int64_t coalesced_wake_us=0,coalesced_original_wake_ms=0;
    unsigned stable=0;
    bool blocked=false,group=false,fresh_wait=false,queue_wait=false;
    void enter(const TimerFrameTask& next) {
        if(!call.same_call(next)){call=next;blocked=false;group=false;group_us=0;}
    }
    void clear_proof(){stable=0;group=false;fresh_wait=false;queue_wait=false;group_us=0;}
};
