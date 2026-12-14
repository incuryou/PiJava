#pragma once
#include "chapter_save_discovery.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <switch.h>

namespace chapter_ui {
// The Switch worker owns a snapshot of the request. No VM or live catalog
// objects cross threads. Cancel invalidates both queued and in-flight results.
class DiscoveryWorker {
    Thread thread_{};
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic<uint64_t> epoch_{0};
    bool running_ = false, stopping_ = false;
    std::optional<DiscoveryRequest> pending_;
    std::optional<Discovery> ready_;

    static void entry(void* self) { static_cast<DiscoveryWorker*>(self)->run(); }
    void run() {
        DiscoveryCache cache;
        for (;;) {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [&] { return stopping_ || pending_.has_value(); });
            if (stopping_) return;
            const uint64_t epoch = epoch_.load();
            auto request = std::move(*pending_);
            pending_.reset();
            lock.unlock();
            const auto current = [&] { return epoch_.load() == epoch; };
            const auto publish = [&](Discovery result) {
                std::lock_guard<std::mutex> guard(mutex_);
                if (current()) ready_ = std::move(result);
            };
            publish(discover(request, current, cache, publish));
        }
    }
public:
    bool submit(DiscoveryRequest request) {
        if (!running_) {
            Result rc = threadCreate(&thread_, entry, this, nullptr, 0x30000, 0x33, 2);
            if (R_FAILED(rc)) return false;
            rc = threadStart(&thread_);
            if (R_FAILED(rc)) {
                threadClose(&thread_);
                return false;
            }
            running_ = true;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        ++epoch_;
        pending_ = std::move(request);
        ready_.reset();
        wake_.notify_one();
        return true;
    }
    std::optional<Discovery> poll() {
        std::lock_guard<std::mutex> lock(mutex_);
        auto result = std::move(ready_);
        ready_.reset();
        return result;
    }
    void cancel() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++epoch_;
        pending_.reset();
        ready_.reset();
    }
    void stop() {
        if (!running_) return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++epoch_;
            stopping_ = true;
            pending_.reset();
            wake_.notify_one();
        }
        threadWaitForExit(&thread_);
        threadClose(&thread_);
        running_ = false;
        stopping_ = false;
        ready_.reset();
    }
};
}  // namespace chapter_ui
