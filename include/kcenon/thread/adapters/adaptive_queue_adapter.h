// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file adaptive_queue_adapter.h
 * @brief Adapter bridging adaptive_job_queue to pool_queue_adapter_interface.
 */

#pragma once

#include <kcenon/thread/adapters/detail/queue_wait_parker.h>
#include <kcenon/thread/interfaces/pool_queue_adapter.h>
#include <kcenon/thread/queue/adaptive_job_queue.h>
#include <kcenon/thread/utils/formatter.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace kcenon::thread {

/**
 * @class adaptive_queue_adapter
 * @brief Adapter for adaptive_job_queue with zero-lost-wakeup parking.
 *
 * Manages worker parking and stop/restart state in the adapter so that
 * pending jobs can drain gracefully on stop(false) and the adapter can
 * be restarted cleanly via reset_stop().
 */
class adaptive_queue_adapter : public pool_queue_adapter_interface {
public:
    /**
     * @brief Construct adapter with a new adaptive_job_queue using @p policy.
     */
    explicit adaptive_queue_adapter(
        adaptive_job_queue::policy policy = adaptive_job_queue::policy::balanced)
        : queue_(std::make_unique<adaptive_job_queue>(policy))
        , parker_(std::make_unique<detail::queue_wait_parker>()) {}

    /**
     * @brief Construct adapter wrapping an existing adaptive_job_queue.
     */
    explicit adaptive_queue_adapter(std::unique_ptr<adaptive_job_queue> queue)
        : queue_(queue ? std::move(queue) : std::make_unique<adaptive_job_queue>())
        , parker_(std::make_unique<detail::queue_wait_parker>()) {}

    ~adaptive_queue_adapter() override = default;

    adaptive_queue_adapter(const adaptive_queue_adapter&) = delete;
    adaptive_queue_adapter& operator=(const adaptive_queue_adapter&) = delete;
    adaptive_queue_adapter(adaptive_queue_adapter&&) = default;
    adaptive_queue_adapter& operator=(adaptive_queue_adapter&&) = default;

    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& j) -> common::VoidResult override {
        if (!j) {
            return common::error_info{
                static_cast<int>(error_code::invalid_argument),
                "Cannot enqueue null job",
                "thread_system"
            };
        }
        if (is_stopped()) {
            return common::error_info{
                static_cast<int>(error_code::queue_stopped),
                "Queue is stopped",
                "thread_system"
            };
        }

        auto result = queue_->enqueue(std::move(j));
        if (result.is_ok()) {
            parker_->notify_one();
        }
        return result;
    }

    [[nodiscard]] auto enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs)
        -> common::VoidResult override {
        if (jobs.empty()) {
            return common::error_info{
                static_cast<int>(error_code::invalid_argument),
                "Cannot enqueue empty batch",
                "thread_system"
            };
        }
        if (is_stopped()) {
            return common::error_info{
                static_cast<int>(error_code::queue_stopped),
                "Queue is stopped",
                "thread_system"
            };
        }
        for (const auto& j : jobs) {
            if (!j) {
                return common::error_info{
                    static_cast<int>(error_code::invalid_argument),
                    "Cannot enqueue null job in batch",
                    "thread_system"
                };
            }
        }

        std::size_t enqueued = 0;
        for (auto& j : jobs) {
            auto result = queue_->enqueue(std::move(j));
            if (result.is_err()) {
                if (enqueued > 0) {
                    parker_->notify_for_batch(enqueued);
                }
                return result;
            }
            ++enqueued;
        }

        parker_->notify_for_batch(enqueued);
        return common::ok();
    }

    [[nodiscard]] auto dequeue() -> common::Result<std::unique_ptr<job>> override {
        return parker_->park_and_dequeue(
            [this]() { return try_dequeue_retrying_busy(); },
            [this](int spin_count, const std::atomic<bool>& stop_flag) {
                return queue_->spin_wait_dequeue(spin_count, stop_flag);
            },
            [this]() { return queue_->empty(); });
    }

    [[nodiscard]] auto try_dequeue() -> common::Result<std::unique_ptr<job>> override {
        return try_dequeue_retrying_busy();
    }

    [[nodiscard]] auto dequeue_wait_for(std::chrono::nanoseconds timeout)
        -> common::Result<std::unique_ptr<job>> override {
        return parker_->park_and_dequeue_for(
            timeout,
            [this]() { return try_dequeue_retrying_busy(); },
            [this]() { return queue_->empty(); });
    }

    [[nodiscard]] auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t override {
        const std::size_t extracted =
            queue_->dequeue_batch_into(out, max_batch, worker_count);
        if (extracted > 0 && extracted == max_batch &&
            parker_->has_sleepers() && !queue_->empty()) {
            parker_->notify_one();
        }
        return extracted;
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
        // Keep queue_ active so graceful stop(false) can drain remaining jobs
        // and reset_stop() can reopen the adapter on pool restart.
        parker_->stop();
    }

    [[nodiscard]] auto is_stopped() const -> bool override {
        return parker_->is_stopped() || queue_->is_stopped();
    }

    [[nodiscard]] auto reset_stop() -> bool override {
        if (queue_->is_stopped()) {
            return false;
        }
        parker_->reset_stop();
        return true;
    }

    auto notify_waiter() -> void override {
        parker_->notify_external_one();
    }

    [[nodiscard]] auto get_capabilities() const -> queue_capabilities override {
        auto caps = queue_->get_capabilities();
        caps.supports_batch = true;
        caps.supports_blocking_wait = true;
        caps.supports_stop = true;
        return caps;
    }

    [[nodiscard]] auto to_string() const -> std::string override {
        const auto mode_str =
            (queue_->current_mode() == adaptive_job_queue::mode::mutex) ? "mutex" : "lock_free";
        return utility_module::formatter::format(
            "adaptive_queue[mode={}, size={}, stopped={}]",
            mode_str,
            queue_->size(),
            is_stopped());
    }

    [[nodiscard]] auto get_job_queue() const -> std::shared_ptr<job_queue> override {
        return nullptr;
    }

    [[nodiscard]] auto get_scheduler() -> scheduler_interface& override {
        return *queue_;
    }

    [[nodiscard]] auto get_scheduler() const -> const scheduler_interface& override {
        return *queue_;
    }

    /**
     * @brief Access the underlying adaptive_job_queue (e.g., for require_accuracy()).
     */
    [[nodiscard]] auto get_adaptive_queue() noexcept -> adaptive_job_queue& {
        return *queue_;
    }

    [[nodiscard]] auto get_adaptive_queue() const noexcept -> const adaptive_job_queue& {
        return *queue_;
    }

private:
    [[nodiscard]] auto try_dequeue_retrying_busy() -> common::Result<std::unique_ptr<job>> {
        return detail::queue_wait_parker::try_dequeue_retrying_busy(
            [this]() { return queue_->try_dequeue(); });
    }

    std::unique_ptr<adaptive_job_queue> queue_;
    std::unique_ptr<detail::queue_wait_parker> parker_;
};

/**
 * @brief Create an adaptive queue adapter wrapping adaptive_job_queue.
 */
[[nodiscard]] inline auto make_adaptive_queue_adapter(
    adaptive_job_queue::policy policy = adaptive_job_queue::policy::balanced)
    -> std::unique_ptr<pool_queue_adapter_interface> {
    return std::make_unique<adaptive_queue_adapter>(policy);
}

} // namespace kcenon::thread
