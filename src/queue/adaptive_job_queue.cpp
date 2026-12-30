// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/thread/queue/adaptive_job_queue.h>

#include <thread>

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <emmintrin.h>
#endif

namespace kcenon::thread {

// ============================================
// Constructor / Destructor
// ============================================

adaptive_job_queue::adaptive_job_queue(policy p)
    : policy_(p)
    , current_mode_(mode::mutex)
    , mutex_queue_(std::make_shared<job_queue>())
    , lockfree_queue_(std::make_unique<detail::lockfree_job_queue>())
    , mode_start_time_(std::chrono::steady_clock::now()) {

    // Set initial mode based on policy
    switch (policy_) {
        case policy::accuracy_first:
            current_mode_.store(mode::mutex, std::memory_order_release);
            break;
        case policy::performance_first:
            current_mode_.store(mode::lock_free, std::memory_order_release);
            break;
        case policy::balanced:
        case policy::manual:
            // Default to mutex mode for balanced and manual
            current_mode_.store(mode::mutex, std::memory_order_release);
            break;
    }
}

adaptive_job_queue::~adaptive_job_queue() {
    // Stop and clear both queues
    stop();

    // Update final mode time
    update_mode_time();
}

// ============================================
// scheduler_interface implementation
// ============================================

auto adaptive_job_queue::schedule(std::unique_ptr<job>&& work) -> common::VoidResult {
    return enqueue(std::move(work));
}

auto adaptive_job_queue::get_next_job() -> common::Result<std::unique_ptr<job>> {
    return dequeue();
}

// ============================================
// Standard queue operations
// ============================================

auto adaptive_job_queue::enqueue(std::unique_ptr<job>&& j) -> common::VoidResult {
    if (stopped_.load(std::memory_order_acquire)) {
        return common::error_info{static_cast<int>(error_code::queue_stopped), "Queue is stopped", "thread_system"};
    }

    if (!j) {
        return common::error_info{static_cast<int>(error_code::invalid_argument), "Cannot enqueue null job", "thread_system"};
    }

    const std::size_t stripe = thread_stripe_index();
    if (policy_ == policy::accuracy_first) {
        auto result = mutex_queue_->enqueue(std::move(j));
        if (result.is_ok()) {
            stats_stripes_[stripe].enqueues.fetch_add(1, std::memory_order_relaxed);
        }
        return result;
    }

    common::VoidResult result = common::ok();
    {
        // Announce which queue this enqueue uses on this thread's stripe, then
        // confirm the mode. If a mode switch got in between, withdraw and choose
        // again: the migration may already have drained that queue.
        mode current;
        while (true) {
            current = current_mode_.load(std::memory_order_seq_cst);
            auto& announced = in_flight_enqueues_[mode_index(current)][stripe].value;
            announced.fetch_add(1, std::memory_order_seq_cst);
            if (current_mode_.load(std::memory_order_seq_cst) == current) {
                break;
            }
            announced.fetch_sub(1, std::memory_order_seq_cst);
        }

        // Withdraw the announcement on every exit path, including an exception
        // from the wrapped queue: a count that stays up would block migration.
        struct in_flight_guard {
            std::atomic<int>& count;
            ~in_flight_guard() { count.fetch_sub(1, std::memory_order_seq_cst); }
        } announced_guard{in_flight_enqueues_[mode_index(current)][stripe].value};

        result = (current == mode::mutex)
            ? mutex_queue_->enqueue(std::move(j))
            : lockfree_queue_->enqueue(std::move(j));
    }

    if (result.is_ok()) {
        const auto count = stats_stripes_[stripe].enqueues.fetch_add(1, std::memory_order_relaxed) + 1;
        if (policy_ == policy::balanced && (count & kAdaptSampleMask) == 0) {
            maybe_adapt_mode();
        }
    }

    return result;
}

auto adaptive_job_queue::dequeue() -> common::Result<std::unique_ptr<job>> {
    if (stopped_.load(std::memory_order_acquire)) {
        return common::error_info{static_cast<int>(error_code::queue_stopped), "Queue is stopped", "thread_system"};
    }

    const std::size_t stripe = thread_stripe_index();
    if (policy_ == policy::accuracy_first) {
        auto result = mutex_queue_->try_dequeue();
        if (result.is_ok()) {
            stats_stripes_[stripe].dequeues.fetch_add(1, std::memory_order_relaxed);
        }
        return result;
    }

    common::Result<std::unique_ptr<job>> result = common::error_info{static_cast<int>(error_code::queue_empty), "Queue is empty", "thread_system"};
    mode current = current_mode_.load(std::memory_order_acquire);

    // Try current mode first
    if (current == mode::mutex) {
        result = mutex_queue_->try_dequeue();
        // If current mode is empty, also check other queue for race condition handling
        if (result.is_err()) {
            result = lockfree_queue_->dequeue();
        }
    } else {
        result = lockfree_queue_->dequeue();
        // If current mode is empty, also check other queue for race condition handling
        if (result.is_err()) {
            result = mutex_queue_->try_dequeue();
        }
    }

    if (result.is_ok()) {
        const auto count = stats_stripes_[stripe].dequeues.fetch_add(1, std::memory_order_relaxed) + 1;
        if (policy_ == policy::balanced && (count & kAdaptSampleMask) == 0) {
            maybe_adapt_mode();
        }
    }

    return result;
}

auto adaptive_job_queue::try_dequeue() -> common::Result<std::unique_ptr<job>> {
    if (stopped_.load(std::memory_order_acquire)) {
        return common::error_info{static_cast<int>(error_code::queue_stopped), "Queue is stopped", "thread_system"};
    }

    const std::size_t stripe = thread_stripe_index();
    if (policy_ == policy::accuracy_first) {
        auto result = mutex_queue_->try_dequeue();
        if (result.is_ok()) {
            stats_stripes_[stripe].dequeues.fetch_add(1, std::memory_order_relaxed);
        }
        return result;
    }

    common::Result<std::unique_ptr<job>> result = common::error_info{static_cast<int>(error_code::queue_empty), "Queue is empty", "thread_system"};
    mode current = current_mode_.load(std::memory_order_acquire);

    // Try current mode first
    if (current == mode::mutex) {
        result = mutex_queue_->try_dequeue();
        // If current mode is empty, also check other queue for race condition handling
        if (result.is_err()) {
            result = lockfree_queue_->try_dequeue();
        }
    } else {
        result = lockfree_queue_->try_dequeue();
        // If current mode is empty, also check other queue for race condition handling
        if (result.is_err()) {
            result = mutex_queue_->try_dequeue();
        }
    }

    if (result.is_ok()) {
        const auto count = stats_stripes_[stripe].dequeues.fetch_add(1, std::memory_order_relaxed) + 1;
        if (policy_ == policy::balanced && (count & kAdaptSampleMask) == 0) {
            maybe_adapt_mode();
        }
    }

    return result;
}

auto adaptive_job_queue::dequeue_batch_into(
    std::vector<std::unique_ptr<job>>& out,
    std::size_t max_batch,
    std::size_t worker_count) -> std::size_t {
    if (max_batch == 0 || stopped_.load(std::memory_order_acquire)) {
        return 0;
    }

    const std::size_t stripe = thread_stripe_index();
    if (policy_ == policy::accuracy_first) {
        const std::size_t extracted = mutex_queue_->dequeue_batch_into(out, max_batch, worker_count);
        if (extracted > 0) {
            stats_stripes_[stripe].dequeues.fetch_add(extracted, std::memory_order_relaxed);
        }
        return extracted;
    }

    std::size_t extracted = 0;
    if (current_mode_.load(std::memory_order_acquire) == mode::mutex) {
        extracted = mutex_queue_->dequeue_batch_into(out, max_batch, worker_count);
        if (extracted == 0) {
            extracted = lockfree_queue_->dequeue_batch_into(out, max_batch, worker_count);
        }
    } else {
        extracted = lockfree_queue_->dequeue_batch_into(out, max_batch, worker_count);
        if (extracted == 0) {
            extracted = mutex_queue_->dequeue_batch_into(out, max_batch, worker_count);
        }
    }

    if (extracted > 0) {
        const auto prev = stats_stripes_[stripe].dequeues.fetch_add(
            extracted, std::memory_order_relaxed);
        if (policy_ == policy::balanced &&
            ((prev + extracted) >> 8) != (prev >> 8)) {
            maybe_adapt_mode();
        }
    }

    return extracted;
}

auto adaptive_job_queue::spin_wait_dequeue(int spin_count, const std::atomic<bool>& stop_flag)
    -> common::Result<std::unique_ptr<job>> {
    if (stopped_.load(std::memory_order_acquire)) {
        return common::error_info{
            static_cast<int>(error_code::queue_stopped), "Queue is stopped", "thread_system"};
    }

    if (current_mode_.load(std::memory_order_acquire) == mode::lock_free) {
        auto res = lockfree_queue_->spin_wait_dequeue(spin_count, stop_flag);
        if (res.is_ok()) {
            const std::size_t stripe = thread_stripe_index();
            const auto count = stats_stripes_[stripe].dequeues.fetch_add(1, std::memory_order_relaxed) + 1;
            if (policy_ == policy::balanced && (count & kAdaptSampleMask) == 0) {
                maybe_adapt_mode();
            }
            return res;
        }
        return mutex_queue_->try_dequeue();
    }

    for (int i = 0; i < spin_count; ++i) {
        if (stop_flag.load(std::memory_order_acquire) || stopped_.load(std::memory_order_acquire)) {
            break;
        }
        if (mutex_queue_->has_pending_work_relaxed()) {
            auto res = try_dequeue();
            if (res.is_ok()) {
                return res;
            }
        } else {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
            _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
            __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
            __asm__ __volatile__("yield");
#else
            std::this_thread::yield();
#endif
        }
    }

    return try_dequeue();
}

auto adaptive_job_queue::empty() const -> bool {
    // Check both queues to handle race conditions during mode transitions
    // During migration, items may temporarily exist in either queue
    return mutex_queue_->empty() && lockfree_queue_->empty();
}

auto adaptive_job_queue::size() const -> std::size_t {
    // Count both queues. Outside a mode switch the queue of the other mode
    // is empty, so this is the size of the active queue; during a switch,
    // and for a job that migration had to leave behind after stop(), it
    // still counts every job once.
    return mutex_queue_->size() + lockfree_queue_->size();
}

auto adaptive_job_queue::clear() -> void {
    std::lock_guard<std::mutex> lock(migration_mutex_);

    mutex_queue_->clear();
    // lockfree_queue doesn't have clear(), drain it
    while (true) {
        auto result = lockfree_queue_->dequeue();
        if (result.is_err()) {
            if (result.error().code == static_cast<int>(error_code::queue_busy)) {
                continue;  // gave up under contention; the queue is not empty
            }
            break;
        }
        // Jobs are destroyed when unique_ptr goes out of scope
    }
}

auto adaptive_job_queue::stop() -> void {
    stopped_.store(true, std::memory_order_release);
    mutex_queue_->stop();
}

auto adaptive_job_queue::is_stopped() const -> bool {
    return stopped_.load(std::memory_order_acquire);
}

// ============================================
// queue_capabilities_interface implementation
// ============================================

auto adaptive_job_queue::get_capabilities() const -> queue_capabilities {
    mode current = current_mode_.load(std::memory_order_acquire);

    if (current == mode::mutex) {
        return queue_capabilities{
            .exact_size = true,
            .atomic_empty_check = true,
            .lock_free = false,
            .wait_free = false,
            .supports_batch = true,
            .supports_blocking_wait = true,
            .supports_stop = true
        };
    } else {
        return queue_capabilities{
            .exact_size = false,
            .atomic_empty_check = false,
            .lock_free = true,
            .wait_free = false,
            .supports_batch = false,
            .supports_blocking_wait = false,
            .supports_stop = true
        };
    }
}

// ============================================
// Adaptive-specific API
// ============================================

auto adaptive_job_queue::current_mode() const -> mode {
    return current_mode_.load(std::memory_order_acquire);
}

auto adaptive_job_queue::current_policy() const -> policy {
    return policy_;
}

auto adaptive_job_queue::switch_mode(mode m) -> common::VoidResult {
    if (policy_ != policy::manual) {
        return common::error_info{static_cast<int>(error_code::invalid_argument),
            "Mode switching is only allowed with manual policy", "thread_system"};
    }

    if (current_mode_.load(std::memory_order_acquire) == m) {
        return common::ok(); // Already in target mode
    }

    migrate_to_mode(m);
    return common::ok();
}

auto adaptive_job_queue::get_stats() const -> stats {
    std::lock_guard<std::mutex> lock(stats_mutex_);

    // Create a copy of stats with updated time
    stats result = stats_;
    result.enqueue_count = total_enqueue_count();
    result.dequeue_count = total_dequeue_count();

    // Add current mode time
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - mode_start_time_).count();

    if (current_mode_.load(std::memory_order_acquire) == mode::mutex) {
        result.time_in_mutex_ms += duration;
    } else {
        result.time_in_lockfree_ms += duration;
    }

    return result;
}

auto adaptive_job_queue::require_accuracy() -> accuracy_guard {
    return accuracy_guard(*this);
}

// ============================================
// accuracy_guard implementation
// ============================================

adaptive_job_queue::accuracy_guard::accuracy_guard(adaptive_job_queue& queue)
    : queue_(&queue)
    , previous_mode_(queue.current_mode())
    , active_(true) {

    // Increment guard count
    queue_->accuracy_guard_count_.fetch_add(1, std::memory_order_acq_rel);

    // Every guard goes through migrate_to_mode(): the first one performs
    // the switch, and a guard created while that switch is still running
    // waits for it on migration_mutex_ instead of returning early with jobs
    // still in the lock-free queue. The call returns at once when the queue
    // is already in mutex mode.
    queue_->migrate_to_mode(mode::mutex);
}

adaptive_job_queue::accuracy_guard::~accuracy_guard() {
    if (!active_ || !queue_) {
        return;
    }

    // Decrement guard count
    int prev_count = queue_->accuracy_guard_count_.fetch_sub(1, std::memory_order_acq_rel);

    // If this was the last guard and we should restore previous mode
    if (prev_count == 1) {
        // Restore based on policy
        switch (queue_->policy_) {
            case policy::accuracy_first:
                // Stay in mutex mode
                break;
            case policy::performance_first:
                queue_->migrate_to_mode(mode::lock_free);
                break;
            case policy::balanced:
                // Let balanced policy decide
                {
                    mode target = queue_->determine_mode_for_balanced();
                    if (target != mode::mutex) {
                        queue_->migrate_to_mode(target);
                    }
                }
                break;
            case policy::manual:
                // Restore previous mode
                if (previous_mode_ != mode::mutex) {
                    queue_->migrate_to_mode(previous_mode_);
                }
                break;
        }
    }
}

adaptive_job_queue::accuracy_guard::accuracy_guard(accuracy_guard&& other) noexcept
    : queue_(other.queue_)
    , previous_mode_(other.previous_mode_)
    , active_(other.active_) {
    other.active_ = false;
    other.queue_ = nullptr;
}

// ============================================
// Private methods
// ============================================

void adaptive_job_queue::migrate_to_mode(mode target) {
    std::lock_guard<std::mutex> lock(migration_mutex_);

    mode current = current_mode_.load(std::memory_order_acquire);
    if (current == target) {
        return; // Already in target mode
    }

    if (target != mode::mutex && policy_ == policy::balanced &&
        accuracy_guard_count_.load(std::memory_order_seq_cst) > 0) {
        return;
    }

    // Update time tracking before mode change
    update_mode_time();

    // IMPORTANT: Update mode FIRST, then drain the old queue.
    // This ensures new enqueues go to the target queue while we drain,
    // preventing an infinite drain loop where the producer keeps adding
    // to the source queue faster than we can drain it.
    current_mode_.store(target, std::memory_order_seq_cst);

    // Wait for the enqueues that chose the old queue before the switch.
    // After this, no enqueue can land in the old queue until the mode is
    // switched back, so the drain below leaves it empty. See
    // in_flight_enqueues_ for why both sides need seq_cst.
    for (auto& stripe_counter : in_flight_enqueues_[mode_index(current)]) {
        while (stripe_counter.value.load(std::memory_order_seq_cst) != 0) {
            std::this_thread::yield();
        }
    }

    if (target == mode::mutex) {
        // Migrate from lock-free to mutex
        // Drain remaining jobs from lockfree queue and move to mutex queue
        while (true) {
            auto result = lockfree_queue_->dequeue();
            if (result.is_err()) {
                if (result.error().code == static_cast<int>(error_code::queue_busy)) {
                    // The dequeue gave up under contention with consumers.
                    // The queue is not known to be empty: keep draining.
                    std::this_thread::yield();
                    continue;
                }
                break;
            }
            auto moved_job = std::move(result.value());
            if (mutex_queue_->enqueue(std::move(moved_job)).is_err()) {
                // The mutex queue rejects a job only after stop(). A failed
                // enqueue leaves the job with us, so put it back where it
                // came from instead of destroying it, and stop draining:
                // every further job would be rejected the same way.
                (void)lockfree_queue_->enqueue(std::move(moved_job));
                break;
            }
        }
    } else {
        // Migrate from mutex to lock-free
        // Drain mutex queue and move jobs to lockfree queue
        auto jobs = mutex_queue_->dequeue_batch();
        for (auto& job : jobs) {
            if (lockfree_queue_->enqueue(std::move(job)).is_err()) {
                // The lock-free queue gave up under contention and left the
                // job with us. Keep it in the mutex queue: dequeue() falls
                // back to that queue when the lock-free queue is empty.
                (void)mutex_queue_->enqueue(std::move(job));
            }
        }
    }

    // Update statistics
    {
        std::lock_guard<std::mutex> stats_lock(stats_mutex_);
        ++stats_.mode_switches;
    }

    // Reset mode start time
    mode_start_time_ = std::chrono::steady_clock::now();
}

void adaptive_job_queue::maybe_adapt_mode() {
    if (policy_ != policy::balanced || stopped_.load(std::memory_order_acquire)) {
        return;
    }

    if (accuracy_guard_count_.load(std::memory_order_acquire) > 0) {
        return;
    }

    const mode target = determine_mode_for_balanced();
    if (target == current_mode_.load(std::memory_order_acquire)) {
        return;
    }

    migrate_to_mode(target);
}

void adaptive_job_queue::update_mode_time() {
    std::lock_guard<std::mutex> lock(stats_mutex_);

    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - mode_start_time_).count();

    if (current_mode_.load(std::memory_order_acquire) == mode::mutex) {
        stats_.time_in_mutex_ms += duration;
    } else {
        stats_.time_in_lockfree_ms += duration;
    }

    mode_start_time_ = now;
}

auto adaptive_job_queue::total_enqueue_count() const noexcept -> uint64_t {
    uint64_t total = 0;
    for (const auto& stripe : stats_stripes_) {
        total += stripe.enqueues.load(std::memory_order_relaxed);
    }
    return total;
}

auto adaptive_job_queue::total_dequeue_count() const noexcept -> uint64_t {
    uint64_t total = 0;
    for (const auto& stripe : stats_stripes_) {
        total += stripe.dequeues.load(std::memory_order_relaxed);
    }
    return total;
}

auto adaptive_job_queue::determine_mode_for_balanced() const -> mode {
    // For balanced policy, use heuristics based on recent activity
    // Current simple heuristic: prefer lock-free for high throughput

    // If we've processed a lot of jobs, prefer lock-free for performance
    uint64_t total_ops = total_enqueue_count() + total_dequeue_count();
    if (total_ops > 10000) {
        return mode::lock_free;
    }

    // For lower throughput, prefer mutex for accuracy
    return mode::mutex;
}

} // namespace kcenon::thread
