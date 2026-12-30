// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file pool_queue_adapter.h
 * @brief Abstract interface for queue adapters used by thread_pool.
 *
 * @see job_queue_adapter
 * @see policy_queue_adapter
 */

#pragma once

#include <chrono>
#include <memory>
#include <vector>
#include <string>

#include <kcenon/thread/core/job.h>
#include <kcenon/thread/core/error_handling.h>
#include <kcenon/thread/interfaces/scheduler_interface.h>
#include <kcenon/thread/interfaces/queue_capabilities_interface.h>

namespace kcenon::thread {

// Forward declarations
class job_queue;

template<typename SyncPolicy, typename BoundPolicy, typename OverflowPolicy>
class policy_queue;

/**
 * @class pool_queue_adapter_interface
 * @brief Abstract interface for queue adapters used by thread_pool
 *
 * This interface provides a unified API for both job_queue and policy_queue,
 * allowing thread_pool to work with either queue type seamlessly.
 *
 * ### Design Pattern
 * Uses the Adapter pattern to provide a common interface for different
 * queue implementations. This enables thread_pool to be decoupled from
 * specific queue implementations while maintaining type safety.
 *
 * ### Thread Safety
 * All methods delegate to the underlying queue implementation, which
 * must provide its own thread safety guarantees.
 */
class pool_queue_adapter_interface {
public:
    virtual ~pool_queue_adapter_interface() = default;

    /**
     * @brief Enqueue a job
     * @param job Job to enqueue
     * @return VoidResult indicating success or error
     */
    [[nodiscard]] virtual auto enqueue(std::unique_ptr<job>&& job) -> common::VoidResult = 0;

    /**
     * @brief Enqueue a batch of jobs
     * @param jobs Jobs to enqueue
     * @return VoidResult indicating success or error
     */
    [[nodiscard]] virtual auto enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult = 0;

    /**
     * @brief Dequeue a job (blocking)
     * @return Result containing the job or error
     */
    [[nodiscard]] virtual auto dequeue() -> common::Result<std::unique_ptr<job>> = 0;

    /**
     * @brief Try to dequeue a job (non-blocking)
     * @return Result containing the job or error
     */
    [[nodiscard]] virtual auto try_dequeue() -> common::Result<std::unique_ptr<job>> = 0;

    /**
     * @brief Check if queue is empty
     * @return true if empty
     */
    [[nodiscard]] virtual auto empty() const -> bool = 0;

    /**
     * @brief Get queue size
     * @return Number of jobs in queue
     */
    [[nodiscard]] virtual auto size() const -> std::size_t = 0;

    /**
     * @brief Clear all jobs from queue
     */
    virtual auto clear() -> void = 0;

    /**
     * @brief Stop the queue
     */
    virtual auto stop() -> void = 0;

    /**
     * @brief Check if queue is stopped
     * @return true if stopped
     */
    [[nodiscard]] virtual auto is_stopped() const -> bool = 0;

    /**
     * @brief Get queue capabilities
     * @return Capabilities structure
     */
    [[nodiscard]] virtual auto get_capabilities() const -> queue_capabilities = 0;

    /**
     * @brief Get string representation
     * @return String describing the queue
     */
    [[nodiscard]] virtual auto to_string() const -> std::string = 0;

    /**
     * @brief Get the underlying job_queue if this adapter wraps one
     * @return Shared pointer to job_queue, or nullptr if not applicable
     *
     * This method is provided for backward compatibility with code that
     * needs direct access to job_queue. Returns nullptr for policy_queue
     * adapters.
     */
    [[nodiscard]] virtual auto get_job_queue() const -> std::shared_ptr<job_queue> = 0;

    /**
     * @brief Get the underlying scheduler interface
     * @return Reference to scheduler_interface
     */
    [[nodiscard]] virtual auto get_scheduler() -> scheduler_interface& = 0;

    /**
     * @brief Get the underlying scheduler interface (const)
     * @return Const reference to scheduler_interface
     */
    [[nodiscard]] virtual auto get_scheduler() const -> const scheduler_interface& = 0;

    /**
     * @brief Dequeues up to @p max_batch jobs into @p out without blocking.
     * @param out Destination buffer receiving dequeued jobs.
     * @param max_batch Maximum number of jobs to extract.
     * @param worker_count Active worker count hint for fair batch sizing.
     * @return Number of jobs appended to @p out.
     */
    [[nodiscard]] virtual auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t {
        (void)worker_count;
        std::size_t extracted = 0;
        while (extracted < max_batch) {
            auto result = try_dequeue();
            if (result.is_err() || !result.value()) {
                break;
            }
            out.push_back(std::move(result.value()));
            ++extracted;
        }
        return extracted;
    }

    /**
     * @brief Attempts to dequeue a job, waiting up to @p timeout if empty.
     * @param timeout Maximum duration to wait for work.
     * @return Dequeued job or error when stopped/empty/timed out.
     */
    [[nodiscard]] virtual auto dequeue_wait_for(std::chrono::nanoseconds timeout)
        -> common::Result<std::unique_ptr<job>> {
        (void)timeout;
        return try_dequeue();
    }

    /**
     * @brief Clears stopped state so a restarted pool can reuse this adapter.
     * @return true if the underlying adapter supports restarting, false otherwise.
     */
    [[nodiscard]] virtual auto reset_stop() -> bool {
        return false;
    }

    /**
     * @brief Wakes at most one waiter parked in @c dequeue_wait_for() without enqueueing.
     */
    virtual auto notify_waiter() -> void {}
};

} // namespace kcenon::thread
