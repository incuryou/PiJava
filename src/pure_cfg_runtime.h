#pragma once
#include <array>
#include <cstdint>
// Per-frame transient warmup/retry state, never serialized or a Java root.
struct PureCfgObservation {
    CooperativePollObservation wait;
    uint64_t epoch=0,plan=0;
    const void* owner=nullptr;
    size_t class_count=0;
    int clock=-1,pending_class=-1,pending_state=0;
    unsigned failures=0,skip=0;
};
struct PureCfgFrameState {
    std::array<PureCfgObservation,2> sites{}; unsigned replacement=0;
#if J2ME_OPT_GUARDED_CLOCK_YIELD || J2ME_OPT_GUARDED_CLOCK_YIELD60
    CooperativePollObservation guarded_yield; // independent, scoped to this activation
#endif
};
struct PureCfgStats {
    uint64_t probes=0,accepted=0,rejected=0,naps=0,nap_us=0;
    uint64_t cache_builds=0,cache_hits=0,cache_refused=0,budget_rejects=0,backoff_skips=0;
    uint64_t proof_us=0,max_proof_us=0,plan_us=0,max_plan_us=0;
};
