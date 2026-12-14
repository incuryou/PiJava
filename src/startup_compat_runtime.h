#pragma once
#include "startup_compat.h"
// Transient Exec-owned state, deliberately not serialized. All Java references
// below are enumerated in gc_roots.h and cleared before heap/class reclamation.
struct StartupRuntime {
    startup_compat::StartupState state;
    int midlet=0,worker=0,canvas=0;
    Method* helper=nullptr;
    bool capture=false,delegating=false,canvas_failed=false,enqueue_fault=false,ui_fault=false;
    bool creating_self_pause=false;
    bool flush_pending=false;
    int flush_w=0,flush_h=0;
    uint64_t screen_ticket=0,flush_ticket=0;
    std::vector<uint8_t> flush_rgb,flush_mask;
    uint64_t host_turn=0,resume_after_turn=0;
    bool host_turn_prepared=false;
    bool pause_host=false,pause_notify=false,delivering_input=false;
    bool host_close_signal_delivered=false;
    bool in_destroy_callback=false;
    // Ordinary-mode host exit blocked on a VM/render boundary. Unlike
    // notifyDestroyed it still owes destroyApp(true). Reset with this suite.
    bool deferred_host_destroy=false;
    struct Input {int code=0;bool release=false;int canvas=0;startup_compat::StartupToken token;};
    std::deque<Input> inputs,cleanup_releases;
    int64_t last_input_us=0;
    std::vector<int> failed_canvases;
    unsigned captured=0;
    uint64_t next_activation=0,paint_completed=0;
    std::vector<uint64_t> constructors;
    struct PromptWait {int service=-1,sleep=-1;};
    struct ConstructorPrompt {
        uint64_t activation=0;
        const Method* entry=nullptr;
        PromptWait loop,splash;
    } constructor_prompt;
};
struct LaunchOptions {
    startup_compat::StartupPolicy startup=startup_compat::StartupPolicy::PreserveDefault;
    bool fixed_date=false;
    bool watch_input_wait=false;
};
