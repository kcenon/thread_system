// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file adaptive_job_queue.h
 * @brief Adaptive queue that auto-switches between mutex and lock-free modes.
 *
 * @see job_queue For mutex mode
 * @see lockfree_job_queue For lock-free mode
 */

#pragma once

#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/lockfree/lockfree_job_queue.h>
#include <kcenon/thread/interfaces/queue_capabilities_interface.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <type_traits>

namespace kcenon::thread {

/**
 * @class adaptive_job_queue
 * @brief Adaptive queue that switches between mutex and lock-free modes
 *
 * This class WRAPS existing job_queue and lockfree_job_queue,
 * providing automatic or manual mode switching based on requirements.
 *
 * @note This is a NEW class. Existing job_queue and lockfree_job_queue
 *       are UNCHANGED and can still be used directly.
 *
 * ### Key Features
 * - Wraps both mutex-based and lock-free queue implementations
 * - Supports multiple selection policies (accuracy, performance, balanced, manual)
 * - Provides RAII guard for temporary accuracy mode
 * - Thread-safe mode switching with data migration
 * - Statistics tracking for mode switches and time spent in each mode
 *
 * ### Usage
 * @code
 * // Create adaptive queue (defaults to balanced policy)
 * auto queue = std::make_unique<adaptive_job_queue>();
 *
 * // Use like any other queue
 * queue->enqueue(std::make_unique<my_job>());
 * auto job = queue->dequeue();
 *
 * // Temporarily require accuracy
 * {
 *     auto guard = queue->require_accuracy();
 *     size_t exact = queue->size();  // Now guaranteed exact
 * }
 * @endcode
 */
class adaptive_job_queue : public scheduler_interface,
                           public queue_capabilities_interface {
public:
    /**
     * @brief Operating mode
     */
    enum class mode {
        mutex,     ///< Using job_queue (accuracy mode)
        lock_free  ///< Using lockfree_job_queue (performance mode)
    };

    /**
     * @brief Selection policy
     */
    enum class policy {
        accuracy_first,    ///< Always use mutex mode
        performance_first, ///< Always use lock-free mode
        balanced,          ///< Auto-switch based on usage
        manual             ///< User controls mode
    };

    // ============================================
    // Construction
    // ============================================

    /**
     * @brief Create adaptive queue with specified policy
     * @param p Selection policy (default: balanced)
     */
    explicit adaptive_job_queue(policy p = policy::balanced);

    /**
     * @brief Destructor - cleans up both queue implementations
     */
    ~adaptive_job_queue();

    // Non-copyable
    adaptive_job_queue(const adaptive_job_queue&) = delete;
    adaptive_job_queue& operator=(const adaptive_job_queue&) = delete;

    // Non-movable (contains shared state)
    adaptive_job_queue(adaptive_job_queue&&) = delete;
    adaptive_job_queue& operator=(adaptive_job_queue&&) = delete;

    // ============================================
    // scheduler_interface implementation
    // ============================================

    /**
     * @brief Schedule a job (delegates to current queue)
     * @param work Job to schedule
     * @return common::VoidResult Success or error
     */
    auto schedule(std::unique_ptr<job>&& work) -> common::VoidResult override;

    /**
     * @brief Get next job (delegates to current queue)
     * @return common::Result<std::unique_ptr<job>> The dequeued job or error
     */
    auto get_next_job() -> common::Result<std::unique_ptr<job>> override;

    // ============================================
    // Standard queue operations
    // ============================================

    /**
     * @brief Enqueues a job into the current active queue
     * @param j Unique pointer to the job being added
     * @return common::VoidResult indicating success or error
     *
     * Ownership: on success the queue owns the job and @p j is null. On any
     * error (stopped queue, null job, or error_code::queue_busy from the
     * lock-free queue) the job is not consumed and @p j still owns it.
     */
    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& j) -> common::VoidResult;

    /**
     * @brief Type-safe enqueue for job subclasses.
     *
     * This template method provides type-safe job submission, allowing callers
     * to enqueue jobs without explicit casting. The JobType must be derived
     * from the base job class.
     *
     * @tparam JobType A type derived from job
     * @param value A unique pointer to the job being added.
     * @return common::VoidResult indicating success or error
     *
     * @code
     * auto queue = std::make_unique<adaptive_job_queue>();
     * queue->enqueue<my_custom_job>(std::make_unique<my_custom_job>());
     * @endcode
     */
    template<typename JobType, typename = std::enable_if_t<std::is_base_of_v<job, JobType>>>
    [[nodiscard]] auto enqueue(std::unique_ptr<JobType>&& value) -> common::VoidResult
    {
        return enqueue(std::unique_ptr<job>(std::move(value)));
    }

    /**
     * @brief Dequeues a job from the current active queue
     * @return common::Result<std::unique_ptr<job>> The dequeued job or error
     */
    [[nodiscard]] auto dequeue() -> common::Result<std::unique_ptr<job>>;

    /**
     * @brief Tries to dequeue a job without blocking
     * @return common::Result<std::unique_ptr<job>> The dequeued job or error
     */
    [[nodiscard]] auto try_dequeue() -> common::Result<std::unique_ptr<job>>;

    /**
     * @brief Dequeues up to @p max_batch jobs into @p out from the active queue.
     */
    [[nodiscard]] auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t;

    /**
     * @brief Bounded spin dequeue for an active spinner slot in pool adapters.
     */
    [[nodiscard]] auto spin_wait_dequeue(int spin_count, const std::atomic<bool>& stop_flag)
        -> common::Result<std::unique_ptr<job>>;

    /**
     * @brief Checks if the queue is empty
     * @return true if queue is empty, false otherwise
     * @note Accuracy depends on current mode
     */
    [[nodiscard]] auto empty() const -> bool;

    /**
     * @brief Returns the current number of jobs in the queue
     * @return Number of pending jobs
     * @note Counts both wrapped queues. Exact in mutex mode once the switch
     *       to that mode has returned: every job is then in the mutex queue.
     *       Approximate in lock-free mode and while a mode switch is running.
     */
    [[nodiscard]] auto size() const -> std::size_t;

    /**
     * @brief Clears all jobs from the queue
     */
    auto clear() -> void;

    /**
     * @brief Signals the queue to stop
     */
    auto stop() -> void;

    /**
     * @brief Checks if the queue is stopped
     * @return true if stopped, false otherwise
     */
    [[nodiscard]] auto is_stopped() const -> bool;

    // ============================================
    // queue_capabilities_interface implementation
    // ============================================

    /**
     * @brief Returns capabilities based on current mode
     * @return Queue capabilities struct
     *
     * @note Capabilities change based on current operating mode:
     * - Mutex mode: exact_size=true, atomic_empty_check=true, lock_free=false
     * - Lock-free mode: exact_size=false, atomic_empty_check=false, lock_free=true
     */
    [[nodiscard]] auto get_capabilities() const -> queue_capabilities override;

    // ============================================
    // Adaptive-specific API
    // ============================================

    /**
     * @brief Get current operating mode
     * @return Current mode (mutex or lock_free)
     */
    [[nodiscard]] auto current_mode() const -> mode;

    /**
     * @brief Get current policy
     * @return Current selection policy
     */
    [[nodiscard]] auto current_policy() const -> policy;

    /**
     * @brief Manually switch mode (only if policy is manual)
     * @param m Target mode to switch to
     * @return common::VoidResult Success or error if policy is not manual
     */
    auto switch_mode(mode m) -> common::VoidResult;

    /**
     * @brief Statistics about mode switching
     */
    struct stats {
        uint64_t mode_switches{0};        ///< Total number of mode switches
        uint64_t time_in_mutex_ms{0};     ///< Cumulative time in mutex mode (ms)
        uint64_t time_in_lockfree_ms{0};  ///< Cumulative time in lock-free mode (ms)
        uint64_t enqueue_count{0};        ///< Total enqueue operations
        uint64_t dequeue_count{0};        ///< Total dequeue operations
    };

    /**
     * @brief Get statistics about queue usage
     * @return Current statistics
     */
    [[nodiscard]] auto get_stats() const -> stats;

    // ============================================
    // RAII Guard for temporary accuracy
    // ============================================

    class accuracy_guard;

    /**
     * @brief Request temporary accuracy mode
     * @return Guard object - mode reverts when guard is destroyed
     *
     * @note While the guard is active:
     * - Queue operates in mutex mode
     * - size() returns exact count
     * - empty() is atomically consistent
     *
     * @code
     * auto queue = std::make_unique<adaptive_job_queue>();
     * {
     *     auto guard = queue->require_accuracy();
     *     // In this scope, size() is guaranteed exact
     *     if (queue->size() > 1000) {
     *         apply_backpressure();
     *     }
     * }
     * // After scope, may revert to lock-free mode
     * @endcode
     */
    [[nodiscard]] auto require_accuracy() -> accuracy_guard;

    /**
     * @class accuracy_guard
     * @brief RAII guard that temporarily switches to accuracy mode
     */
    class accuracy_guard {
    public:
        /**
         * @brief Construct guard and switch queue to mutex mode
         * @param queue Reference to the adaptive queue
         */
        explicit accuracy_guard(adaptive_job_queue& queue);

        /**
         * @brief Destructor - restores previous mode
         */
        ~accuracy_guard();

        // Move-only
        accuracy_guard(accuracy_guard&& other) noexcept;
        accuracy_guard& operator=(accuracy_guard&&) = delete;

        // Non-copyable
        accuracy_guard(const accuracy_guard&) = delete;
        accuracy_guard& operator=(const accuracy_guard&) = delete;

    private:
        adaptive_job_queue* queue_;
        mode previous_mode_;
        bool active_;
    };

private:
    static constexpr std::size_t kInFlightStripes = 32;
    static constexpr uint64_t kAdaptSampleMask = 255;

    struct alignas(64) padded_atomic_int {
        std::atomic<int> value{0};
    };

    // Policy and mode
    policy policy_;
    alignas(64) std::atomic<mode> current_mode_;
    alignas(64) std::atomic<bool> stopped_{false};

    // Wrapped queues (existing classes, unchanged)
    std::shared_ptr<job_queue> mutex_queue_;
    std::unique_ptr<detail::lockfree_job_queue> lockfree_queue_;

    // Synchronization for mode switching
    mutable std::mutex migration_mutex_;

    // Enqueues that have chosen a queue and not finished yet, per mode and
    // per-thread stripe (cache-line padded to eliminate cross-thread contention).
    // enqueue() announces its queue here and then re-reads current_mode_;
    // migrate_to_mode() switches current_mode_ and then waits for every stripe
    // of the old mode to reach zero. Both sides use seq_cst, so either the
    // enqueue sees the new mode or the migration sees the enqueue. After the
    // migration has drained the old queue, no enqueue can still land in it.
    std::array<std::array<padded_atomic_int, kInFlightStripes>, 2> in_flight_enqueues_{};

    [[nodiscard]] static constexpr auto mode_index(mode m) noexcept -> std::size_t {
        return static_cast<std::size_t>(m);
    }

    [[nodiscard]] static auto thread_stripe_index() noexcept -> std::size_t {
        static std::atomic<std::size_t> next_stripe{0};
        thread_local const std::size_t stripe =
            next_stripe.fetch_add(1, std::memory_order_relaxed) & (kInFlightStripes - 1);
        return stripe;
    }

    // Accuracy guard reference count
    alignas(64) std::atomic<int> accuracy_guard_count_{0};

    // Statistics tracking. Per-thread striped operation counters eliminate cross-thread
    // cache-line bouncing on enqueue/dequeue hot paths; stats_mutex_ guards mode metrics.
    struct alignas(64) stats_stripe {
        std::atomic<uint64_t> enqueues{0};
        std::atomic<uint64_t> dequeues{0};
    };
    mutable std::array<stats_stripe, kInFlightStripes> stats_stripes_{};
    mutable std::mutex stats_mutex_;
    stats stats_;  ///< enqueue_count and dequeue_count are summed from stats_stripes_
    std::chrono::steady_clock::time_point mode_start_time_;

    // Private methods
    [[nodiscard]] auto total_enqueue_count() const noexcept -> uint64_t;
    [[nodiscard]] auto total_dequeue_count() const noexcept -> uint64_t;
    void migrate_to_mode(mode target);
    void maybe_adapt_mode();
    void update_mode_time();
    auto determine_mode_for_balanced() const -> mode;
};

} // namespace kcenon::thread
