#pragma once
// Progressive cold-boot coordinator for the Switch launcher.
// Phase A (Main Thread): fonts + menu defaults + presenter + fast directory list -> Menu Frame 1 immediately!
// Phase B (Core 2 Broker P0): loads keymap.cfg, speed.cfg, and speed-keys cache/migration off Main Thread.
// Synchronization contract: any launch/continue/settings action before Phase B finishes calls
// ensure_ready(), which blocks briefly until Phase B completes and applies results atomically.
#include "menu_io_broker.h"
#include "../host_keymap.h"
#include "../host_speed.h"
#include "../speed_keys.h"
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>

namespace host_ui {

struct BootHydrationResult {
    bool keymaps_loaded = false;
    bool speeds_loaded = false;
    host_keymap::Store keymaps;
    std::map<std::string, int> game_speeds;
    speed_keys::State speed_keys_state;
    speed_keys::MigrateResult migrate_report{};
    int64_t elapsed_us = 0;
};

class ProgressiveBoot {
    mutable std::mutex mutex_;
    std::condition_variable done_cv_;
    bool started_ = false;
    bool completed_ = false;
    bool applied_ = false;
    BootHydrationResult result_;

public:
    // Dispatch Phase B hydration onto Core 2 broker (P0 priority).
    // Returns false if broker is unavailable -> caller should hydrate synchronously.
    bool start_async(host_io::Broker& broker,
                     std::string keymap_path,
                     std::string speed_overrides_path,
                     std::string speed_keys_dir) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (started_) return true;
            if (!broker.running()) return false;
            started_ = true;
            completed_ = false;
            applied_ = false;
        }
        const uint64_t tok = broker.submit_p0(
            [this, keymap_path = std::move(keymap_path),
             speed_overrides_path = std::move(speed_overrides_path),
             speed_keys_dir = std::move(speed_keys_dir)]() {
                const auto t0 = std::chrono::steady_clock::now();
                BootHydrationResult out;
                out.keymaps_loaded = host_keymap::load(keymap_path, out.keymaps);
                out.speed_keys_state.dir = speed_keys_dir;
                speed_keys::load_cache(out.speed_keys_state);
                out.speeds_loaded = host_speed::load(speed_overrides_path, out.game_speeds);
                out.migrate_report = speed_keys::migrate(out.speed_keys_state, out.game_speeds);
                speed_keys::save_cache(out.speed_keys_state);
                out.elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - t0).count();
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    result_ = std::move(out);
                    completed_ = true;
                }
                done_cv_.notify_all();
            });
        if (!tok) {
            std::lock_guard<std::mutex> lk(mutex_);
            started_ = false;
            return false;
        }
        return true;
    }

    // Non-blocking poll on Main Menu loop: applies results once ready and returns true once.
    template <class ApplyFn>
    bool poll_apply(ApplyFn&& apply_fn) {
        BootHydrationResult ready;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (!started_ || applied_ || !completed_) return false;
            ready = std::move(result_);
            applied_ = true;
        }
        apply_fn(std::move(ready));
        return true;
    }

    // Blocking barrier for early game launch / continue / settings before Phase B finishes.
    template <class ApplyFn>
    bool ensure_ready(ApplyFn&& apply_fn) {
        BootHydrationResult ready;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            if (!started_ || applied_) return false;
            done_cv_.wait(lk, [&] { return completed_; });
            if (applied_) return false;
            ready = std::move(result_);
            applied_ = true;
        }
        apply_fn(std::move(ready));
        return true;
    }

    bool is_applied() const {
        std::lock_guard<std::mutex> lk(mutex_);
        return !started_ || applied_;
    }
};

} // namespace host_ui
