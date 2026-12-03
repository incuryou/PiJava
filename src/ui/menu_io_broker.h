#pragma once
// Core 2 coordinated async SD I/O broker for Main Menu and L3 Menu.
// Strict priority lanes:
//   P0: Interactive cancellable preflight (e.g., L3 instant-reload SHA-256 + decode)
//   P1: Debounced coalesced atomic config/playtime commits (250ms quiet window,
//       monotonically versioned per domain, synchronous flush_p1() barrier)
//   P2: Background idle maintenance (paused while input_active is true)
//
// Zero VM pointers may ever cross this boundary: callers pass value snapshots.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <pthread.h>
#endif

namespace host_io {

enum class Domain : int {
    DisplayView = 0,
    DisplayRotation = 1,
    SpeedConfig = 2,
    PlaytimeSuspend = 3,
    MenuPack = 4,
    MenuOrder = 5,
    GlobalDefaults = 6,
    SpeedHashCache = 7,
    InstantSave = 8,
    Count = 9
};

struct CommitError {
    Domain domain = Domain::DisplayView;
    uint64_t version = 0;
    std::string message;
};

class Broker {
    using Clock = std::chrono::steady_clock;

    struct P0Job {
        uint64_t token = 0;
        std::function<void()> run;
    };
    struct P1Slot {
        bool pending = false;
        uint64_t version = 0;
        Clock::time_point due{};
        std::function<bool()> commit;
        std::string error_text;
    };

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable flushed_;
#ifdef __SWITCH__
    Thread worker_{};
    static void entry(void* self) { static_cast<Broker*>(self)->run(); }
#else
    pthread_t worker_{};
    static void* entry(void* self) { static_cast<Broker*>(self)->run(); return nullptr; }
#endif
    bool running_ = false;
    bool stopping_ = false;
    bool flush_requested_ = false;
    bool domain_flush_[static_cast<size_t>(Domain::Count)]{};
    bool p1_inflight_ = false;
    int p1_inflight_domain_ = -1;
    std::atomic<bool> input_active_{false};
    std::atomic<uint64_t> p0_active_token_{0};
    std::atomic<uint64_t> p0_cancelled_token_{0};

    std::deque<P0Job> p0_queue_;
    P1Slot p1_slots_[static_cast<size_t>(Domain::Count)]{};
    std::deque<std::function<void()>> p2_queue_;
    std::vector<CommitError> p1_errors_;

    // Telemetry for verification & diagnostics.
    std::atomic<uint64_t> p0_executed_{0};
    std::atomic<uint64_t> p1_submitted_{0};
    std::atomic<uint64_t> p1_committed_{0};
    std::atomic<uint64_t> p1_coalesced_{0};
    std::atomic<uint64_t> p1_failed_{0};
    std::atomic<uint64_t> p2_executed_{0};

    bool any_p1_pending_locked() const {
        for (const auto& s : p1_slots_) if (s.pending) return true;
        return false;
    }

    int find_ready_p1_locked(Clock::time_point now, Clock::time_point& next_due) const {
        int ready = -1;
        next_due = Clock::time_point::max();
        for (size_t i = 0; i < static_cast<size_t>(Domain::Count); ++i) {
            if (p1_slots_[i].pending && domain_flush_[i]) return static_cast<int>(i);
        }
        for (size_t i = 0; i < static_cast<size_t>(Domain::Count); ++i) {
            const auto& s = p1_slots_[i];
            if (!s.pending) continue;
            if (flush_requested_ || stopping_ || now >= s.due) {
                if (ready < 0) ready = static_cast<int>(i);
            } else if (s.due < next_due) {
                next_due = s.due;
            }
        }
        return ready;
    }

    void run() {
        for (;;) {
            P0Job p0{};
            bool has_p0 = false;
            int p1_idx = -1;
            uint64_t p1_ver = 0;
            std::function<bool()> p1_fn;
            std::string p1_err;
            std::function<void()> p2_fn;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                for (;;) {
                    const auto now = Clock::now();
                    Clock::time_point next_due = Clock::time_point::max();
                    if (!p0_queue_.empty()) {
                        p0 = std::move(p0_queue_.front());
                        p0_queue_.pop_front();
                        has_p0 = true;
                        break;
                    }
                    p1_idx = find_ready_p1_locked(now, next_due);
                    if (p1_idx >= 0) {
                        auto& slot = p1_slots_[size_t(p1_idx)];
                        slot.pending = false;
                        p1_ver = slot.version;
                        p1_fn = std::move(slot.commit);
                        p1_err = slot.error_text;
                        p1_inflight_ = true;
                        p1_inflight_domain_ = p1_idx;
                        break;
                    }
                    if (!stopping_ && !p2_queue_.empty() && !input_active_.load(std::memory_order_acquire)) {
                        p2_fn = std::move(p2_queue_.front());
                        p2_queue_.pop_front();
                        break;
                    }
                    if (flush_requested_ && !any_p1_pending_locked() && !p1_inflight_) {
                        flush_requested_ = false;
                        flushed_.notify_all();
                    }
                    if (stopping_ && p0_queue_.empty() && !any_p1_pending_locked()) {
                        flushed_.notify_all();
                        return;
                    }
                    if (next_due != Clock::time_point::max()) {
                        wake_.wait_until(lock, next_due);
                    } else {
                        wake_.wait(lock);
                    }
                }
            }
            if (has_p0) {
                if (p0.token > p0_cancelled_token_.load(std::memory_order_acquire) && p0.run) {
                    p0_active_token_.store(p0.token, std::memory_order_release);
                    p0.run();
                    p0_executed_.fetch_add(1, std::memory_order_relaxed);
                }
                continue;
            }
            if (p1_idx >= 0) {
                const bool ok = p1_fn ? p1_fn() : true;
                std::lock_guard<std::mutex> lock(mutex_);
                p1_inflight_ = false;
                p1_inflight_domain_ = -1;
                if (ok) {
                    p1_committed_.fetch_add(1, std::memory_order_relaxed);
                } else {
                    p1_failed_.fetch_add(1, std::memory_order_relaxed);
                    // Only report error if no newer version already superseded this write.
                    if (p1_slots_[size_t(p1_idx)].version == p1_ver) {
                        p1_errors_.push_back({static_cast<Domain>(p1_idx), p1_ver, std::move(p1_err)});
                    }
                }
                if (domain_flush_[size_t(p1_idx)] && !p1_slots_[size_t(p1_idx)].pending) {
                    domain_flush_[size_t(p1_idx)] = false;
                    flushed_.notify_all();
                }
                if (flush_requested_ && !any_p1_pending_locked()) {
                    flush_requested_ = false;
                    flushed_.notify_all();
                }
                continue;
            }
            if (p2_fn) {
                p2_fn();
                p2_executed_.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

public:
    static constexpr unsigned kDefaultDebounceMs = 250;

    Broker() = default;
    ~Broker() { stop(); }
    Broker(const Broker&) = delete;
    Broker& operator=(const Broker&) = delete;

    bool start() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (running_) return true;
        stopping_ = false;
        flush_requested_ = false;
        p1_inflight_ = false;
#ifdef __SWITCH__
        // Core 2, priority 0x2B: above title/pack background (0x2C) and save probe (0x32),
        // strictly off Core 1 (render owner) and Core 0 (main/VM).
        Result rc = threadCreate(&worker_, &Broker::entry, this, nullptr, 0x20000, 0x2B, 2);
        if (R_FAILED(rc)) return false;
        rc = threadStart(&worker_);
        if (R_FAILED(rc)) { threadClose(&worker_); return false; }
#else
        if (pthread_create(&worker_, nullptr, &Broker::entry, this) != 0) return false;
#endif
        running_ = true;
        return true;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_) return;
            stopping_ = true;
            flush_requested_ = true;
            p2_queue_.clear();
            wake_.notify_all();
        }
#ifdef __SWITCH__
        threadWaitForExit(&worker_);
        threadClose(&worker_);
#else
        pthread_join(worker_, nullptr);
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
        stopping_ = false;
        flush_requested_ = false;
    }

    bool running() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return running_ && !stopping_;
    }

    void set_input_active(bool active) {
        const bool prev = input_active_.exchange(active, std::memory_order_acq_rel);
        if (prev && !active) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!p2_queue_.empty()) wake_.notify_one();
        }
    }

    // P0: Interactive high-priority cancellable job (bypasses debounce and input gate).
    uint64_t submit_p0(std::function<void()> fn) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_ || stopping_) return 0;
        const uint64_t token = p0_active_token_.load(std::memory_order_relaxed) + p0_queue_.size() + 1;
        // Ensure strictly monotonic token even if previous jobs already finished.
        static std::atomic<uint64_t> s_next_token{1};
        const uint64_t id = s_next_token.fetch_add(1, std::memory_order_relaxed);
        (void)token;
        p0_queue_.push_back({id, std::move(fn)});
        wake_.notify_one();
        return id;
    }

    void cancel_p0_through(uint64_t token) {
        uint64_t cur = p0_cancelled_token_.load(std::memory_order_acquire);
        while (cur < token && !p0_cancelled_token_.compare_exchange_weak(cur, token, std::memory_order_acq_rel)) {}
        std::lock_guard<std::mutex> lock(mutex_);
        while (!p0_queue_.empty() && p0_queue_.front().token <= token) p0_queue_.pop_front();
    }

    bool p0_cancelled(uint64_t token) const {
        return token <= p0_cancelled_token_.load(std::memory_order_acquire);
    }

    // P1: Debounced coalesced atomic write per domain. Newer writes replace
    // older unstarted writes in the same domain and reset the quiet timer.
    uint64_t submit_p1(Domain domain, std::function<bool()> commit,
                       std::string error_text = "保存失败，请检查 SD 卡",
                       unsigned debounce_ms = kDefaultDebounceMs) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_ || stopping_) return 0;
        auto& slot = p1_slots_[static_cast<size_t>(domain)];
        if (slot.pending) p1_coalesced_.fetch_add(1, std::memory_order_relaxed);
        p1_submitted_.fetch_add(1, std::memory_order_relaxed);
        slot.pending = true;
        slot.version += 1;
        slot.due = Clock::now() + std::chrono::milliseconds(debounce_ms);
        slot.commit = std::move(commit);
        slot.error_text = std::move(error_text);
        wake_.notify_one();
        return slot.version;
    }

    // Lifecycle barrier: immediately forces all pending P1 writes to execute
    // and waits until every in-flight & queued P1 commit completes.
    bool flush_p1() {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!running_) return true;
        if (!any_p1_pending_locked() && !p1_inflight_) return true;
        flush_requested_ = true;
        wake_.notify_all();
        flushed_.wait(lock, [&] {
            return (!any_p1_pending_locked() && !p1_inflight_) || !running_;
        });
        return true;
    }

    // Targeted barrier for a single P1 domain (e.g. InstantSave before load/delete/exit).
    bool flush_domain(Domain domain) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!running_) return true;
        const size_t idx = static_cast<size_t>(domain);
        auto busy = [&]() { return p1_slots_[idx].pending || p1_inflight_domain_ == int(idx); };
        if (!busy()) return true;
        domain_flush_[idx] = true;
        wake_.notify_all();
        flushed_.wait(lock, [&] { return !busy() || !running_; });
        return true;
    }

    // P2: Low-priority idle background task (runs only when P0/P1 empty and !input_active).
    void submit_p2(std::function<void()> fn) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_ || stopping_) return;
        if (p2_queue_.size() >= 32) return;
        p2_queue_.push_back(std::move(fn));
        if (!input_active_.load(std::memory_order_acquire)) wake_.notify_one();
    }

    std::vector<CommitError> poll_p1_errors() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<CommitError> out;
        out.swap(p1_errors_);
        return out;
    }

    struct Stats {
        uint64_t p0_executed = 0;
        uint64_t p1_submitted = 0;
        uint64_t p1_committed = 0;
        uint64_t p1_coalesced = 0;
        uint64_t p1_failed = 0;
        uint64_t p2_executed = 0;
    };
    Stats stats() const {
        return {
            p0_executed_.load(std::memory_order_relaxed),
            p1_submitted_.load(std::memory_order_relaxed),
            p1_committed_.load(std::memory_order_relaxed),
            p1_coalesced_.load(std::memory_order_relaxed),
            p1_failed_.load(std::memory_order_relaxed),
            p2_executed_.load(std::memory_order_relaxed),
        };
    }
};

// Optional process-wide pointer set by Switch host startup; null in standalone unit tests.
inline Broker*& active_broker() {
    static Broker* ptr = nullptr;
    return ptr;
}

} // namespace host_io
