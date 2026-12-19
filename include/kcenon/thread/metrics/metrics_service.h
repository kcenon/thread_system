// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file metrics_service.h
 * @brief Centralized metrics service for thread pool metrics management.
 *
 * @see metrics_backend For export backends
 */

#pragma once

#include <kcenon/thread/metrics/thread_pool_metrics.h>
#include <kcenon/thread/metrics/enhanced_metrics.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

namespace kcenon::thread::metrics {

/**
 * @brief Centralized metrics service for thread pool metrics management.
 *
 * @ingroup metrics
 *
 * This class provides a unified interface for metrics handling, consolidating
 * metrics management that was previously duplicated between thread_pool and
 * thread_worker classes.
 *
 * ### Ownership Semantics
 * - thread_pool owns the metrics_service (via shared_ptr)
 * - thread_worker receives a non-owning pointer to the service
 *
 * ### Thread Safety
 * All methods are thread-safe using lock-free atomic operations and
 * internal synchronization.
 *
 * ### Performance Characteristics
 * - record_* overhead: < 100ns
 * - Minimal memory footprint due to lazy initialization
 *
 * ### Usage Example
 * @code
 * // In thread_pool constructor
 * metrics_service_ = std::make_shared<metrics_service>();
 *
 * // In thread_pool::set_enhanced_metrics_enabled
 * metrics_service_->set_enhanced_metrics_enabled(true, worker_count);
 *
 * // In thread_worker (non-owning reference)
 * metrics_service_->record_execution(duration_ns, success);
 * @endcode
 *
 * @see ThreadPoolMetrics
 * @see EnhancedThreadPoolMetrics
 */
class metrics_service : public std::enable_shared_from_this<metrics_service> {
public:
    /**
     * @brief Default constructor.
     *
     * Basic ThreadPoolMetrics is embedded inline (zero extra heap allocation).
     * EnhancedThreadPoolMetrics is lazily initialized when enabled.
     */
    metrics_service() = default;

    /**
     * @brief Destructor.
     */
    ~metrics_service() = default;

    // Non-copyable, non-movable for thread safety
    metrics_service(const metrics_service&) = delete;
    metrics_service& operator=(const metrics_service&) = delete;
    metrics_service(metrics_service&&) = delete;
    metrics_service& operator=(metrics_service&&) = delete;

    // =========================================================================
    // Recording Methods (called by thread_pool and thread_worker)
    // =========================================================================

    /**
     * @brief Record task submission(s).
     * @param count Number of tasks submitted (default: 1).
     */
    inline void record_submission(std::size_t count = 1) {
        basic_metrics_.record_submission(count);
        if (enhanced_enabled_.load(std::memory_order_acquire)) [[unlikely]] {
            record_enhanced_submission(count);
        }
    }

    /**
     * @brief Record enqueue operation(s).
     * @param count Number of tasks enqueued (default: 1).
     */
    inline void record_enqueue(std::size_t count = 1) {
        basic_metrics_.record_enqueue(count);
    }

    /**
     * @brief Record enqueue operation with latency measurement.
     * @param latency Time taken to enqueue the task.
     * @param count Number of tasks enqueued (default: 1).
     *
     * Used when enhanced metrics are enabled to track enqueue latency histogram.
     */
    void record_enqueue_with_latency(std::chrono::nanoseconds latency, std::size_t count = 1);

    /**
     * @brief Record task execution completion.
     * @param duration_ns Execution duration in nanoseconds.
     * @param success Whether the task completed successfully.
     */
    inline void record_execution(std::uint64_t duration_ns, bool success) {
        basic_metrics_.record_execution(duration_ns, success);
        if (enhanced_enabled_.load(std::memory_order_acquire)) [[unlikely]] {
            record_enhanced_execution(duration_ns, success);
        }
    }

    /**
     * @brief Record task execution with wait time tracking.
     * @param duration Execution duration.
     * @param wait_time Time the task waited in queue.
     * @param success Whether the task completed successfully.
     *
     * Used when enhanced metrics are enabled.
     */
    void record_execution_with_wait_time(
        std::chrono::nanoseconds duration,
        std::chrono::nanoseconds wait_time,
        bool success);

    /**
     * @brief Record idle time.
     * @param duration_ns Idle duration in nanoseconds.
     */
    void record_idle_time(std::uint64_t duration_ns);

    /**
     * @brief Record current queue depth.
     * @param depth The current number of tasks in the queue.
     */
    void record_queue_depth(std::size_t depth);

    /**
     * @brief Update worker state for per-worker metrics.
     * @param worker_id The worker's identifier.
     * @param busy Whether the worker is currently busy.
     * @param duration_ns Duration in the previous state.
     */
    void record_worker_state(
        std::size_t worker_id,
        bool busy,
        std::uint64_t duration_ns = 0);

    // =========================================================================
    // Enhanced Metrics Control
    // =========================================================================

    /**
     * @brief Enable or disable enhanced metrics collection.
     * @param enabled True to enable enhanced metrics.
     * @param worker_count Number of workers to track (for initialization).
     *
     * When enabled for the first time, initializes EnhancedThreadPoolMetrics.
     * Subsequent calls only toggle the enabled flag.
     */
    void set_enhanced_metrics_enabled(bool enabled, std::size_t worker_count = 0);

    /**
     * @brief Check if enhanced metrics is enabled.
     * @return True if enhanced metrics collection is enabled.
     */
    [[nodiscard]] inline bool is_enhanced_metrics_enabled() const {
        return enhanced_enabled_.load(std::memory_order_acquire);
    }

    /**
     * @brief Update the worker count for enhanced metrics.
     * @param count New number of workers.
     *
     * Call this when the thread pool scales up or down.
     */
    void update_worker_count(std::size_t count);

    /**
     * @brief Set the number of active workers.
     * @param count Number of currently active workers.
     */
    void set_active_workers(std::size_t count);

    // =========================================================================
    // Query Methods
    // =========================================================================

    /**
     * @brief Access basic metrics (read-only reference).
     * @return Reference to ThreadPoolMetrics.
     */
    [[nodiscard]] inline const ThreadPoolMetrics& basic_metrics() const noexcept {
        return basic_metrics_;
    }

    /**
     * @brief Access enhanced metrics (read-only reference).
     * @return Reference to EnhancedThreadPoolMetrics.
     * @throw std::runtime_error if enhanced metrics is not enabled.
     */
    [[nodiscard]] const EnhancedThreadPoolMetrics& enhanced_metrics() const;

    /**
     * @brief Get enhanced metrics snapshot.
     * @return EnhancedSnapshot with all current metric values.
     *
     * Returns empty snapshot if enhanced metrics is not enabled.
     */
    [[nodiscard]] EnhancedSnapshot enhanced_snapshot() const;

    /**
     * @brief Get the shared pointer to basic metrics.
     * @return Shared pointer to ThreadPoolMetrics.
     *
     * Used by thread_worker for direct metrics recording.
     */
    [[nodiscard]] std::shared_ptr<ThreadPoolMetrics> get_basic_metrics() const noexcept;

    // =========================================================================
    // Management Methods
    // =========================================================================

    /**
     * @brief Reset all metrics to their initial state.
     *
     * Resets both basic and enhanced metrics (if enabled).
     */
    void reset();

private:
    void record_enhanced_submission(std::size_t count);
    void record_enhanced_execution(std::uint64_t duration_ns, bool success);

    /**
     * @brief Basic metrics collector stored inline to eliminate extra heap allocation.
     */
    mutable ThreadPoolMetrics basic_metrics_;

    /**
     * @brief Enhanced metrics collector.
     *
     * Lazily initialized when enhanced metrics is first enabled.
     */
    std::shared_ptr<EnhancedThreadPoolMetrics> enhanced_metrics_;

    /**
     * @brief Flag indicating if enhanced metrics collection is enabled.
     */
    std::atomic<bool> enhanced_enabled_{false};

    /**
     * @brief Mutex for thread-safe enhanced metrics initialization.
     */
    mutable std::mutex init_mutex_;
};

} // namespace kcenon::thread::metrics
