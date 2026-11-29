struct DirtyFlushSleep {
    const Method* consumer = nullptr;
    const Method* wrapper = nullptr;
    int canvas = 0, thread = 0, flush_pc = -1, poll_pc = -1;
    int dirty_slot = -1, scene_slot = -1, scene = 0;
    uint32_t generation = 0, thread_generation = 0;
    uint64_t epoch = 0, prior_draw = 0, prior_owned = 0, flushed = 0;
    int64_t clock_epoch = 0;
};

struct DirtyFlushConflict {
    ResourceKey canvas;
    uint64_t prior_draw = 0;

    bool blocks(ResourceKey key,uint64_t draw) const {
        return canvas==key&&draw<=prior_draw;
    }
};
