// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file job_queue_adapter.h
 * @brief Adapter bridging job_queue to pool_queue_adapter_interface.
 *
 * @see pool_queue_adapter_interface
 */

#pragma once

#include <kcenon/thread/interfaces/pool_queue_adapter.h>
#include <kcenon/thread/core/job_queue.h>

namespace kcenon::thread {

/**
 * @class job_queue_adapter
 * @brief Adapter for job_queue to pool_queue_adapter_interface
 *
 * This adapter wraps a job_queue and provides the unified interface
 * expected by thread_pool. Since job_queue already has all required
 * methods, this adapter simply delegates to the underlying queue.
 *
 * ### Usage
 * @code
 * auto queue = std::make_shared<job_queue>();
 * auto adapter = std::make_unique<job_queue_adapter>(queue);
 * @endcode
 */
class job_queue_adapter : public pool_queue_adapter_interface {
public:
    /**
     * @brief Construct adapter with existing job_queue
     * @param queue Shared pointer to job_queue
     */
    explicit job_queue_adapter(std::shared_ptr<job_queue> queue)
        : queue_(std::move(queue)) {}

    /**
     * @brief Construct adapter with new job_queue
     */
    job_queue_adapter()
        : queue_(std::make_shared<job_queue>()) {}

    ~job_queue_adapter() override = default;

    // Non-copyable
    job_queue_adapter(const job_queue_adapter&) = delete;
    job_queue_adapter& operator=(const job_queue_adapter&) = delete;

    // Movable
    job_queue_adapter(job_queue_adapter&&) = default;
    job_queue_adapter& operator=(job_queue_adapter&&) = default;

    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& j) -> common::VoidResult override {
        return queue_->enqueue(std::move(j));
    }

    [[nodiscard]] auto enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult override {
        return queue_->enqueue_batch(std::move(jobs));
    }

    [[nodiscard]] auto dequeue() -> common::Result<std::unique_ptr<job>> override {
        return queue_->dequeue();
    }

    [[nodiscard]] auto try_dequeue() -> common::Result<std::unique_ptr<job>> override {
        return queue_->try_dequeue();
    }

    [[nodiscard]] auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t override {
        return queue_->dequeue_batch_into(out, max_batch, worker_count);
    }

    [[nodiscard]] auto dequeue_wait_for(std::chrono::nanoseconds timeout)
        -> common::Result<std::unique_ptr<job>> override {
        return queue_->dequeue_wait_for(timeout);
    }

    auto notify_waiter() -> void override {
        queue_->notify_waiter();
    }

    [[nodiscard]] auto empty() const -> bool override {
        return queue_->empty();
    }

    [[nodiscard]] auto size() const -> std::size_t override {
        return queue_->size();
    }

    auto clear() -> void override {
        queue_->clear();
    }

    auto stop() -> void override {
        queue_->stop();
    }

    [[nodiscard]] auto is_stopped() const -> bool override {
        return queue_->is_stopped();
    }

    [[nodiscard]] auto get_capabilities() const -> queue_capabilities override {
        return queue_->get_capabilities();
    }

    [[nodiscard]] auto to_string() const -> std::string override {
        return queue_->to_string();
    }

    [[nodiscard]] auto get_job_queue() const -> std::shared_ptr<job_queue> override {
        return queue_;
    }

    [[nodiscard]] auto get_scheduler() -> scheduler_interface& override {
        return *queue_;
    }

    [[nodiscard]] auto get_scheduler() const -> const scheduler_interface& override {
        return *queue_;
    }

private:
    std::shared_ptr<job_queue> queue_;
};

} // namespace kcenon::thread
