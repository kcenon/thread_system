// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file policy_queue_adapter.h
 * @brief Adapter bridging policy_queue to pool_queue_adapter_interface.
 *
 * @see pool_queue_adapter_interface
 */

#pragma once

#include <kcenon/thread/adapters/detail/queue_wait_parker.h>
#include <kcenon/thread/adapters/lockfree_queue_adapter.h>
#include <kcenon/thread/interfaces/pool_queue_adapter.h>
#include <kcenon/thread/policies/policy_queue.h>
#include <kcenon/thread/utils/formatter.h>

namespace kcenon::thread {

/**
 * @class policy_queue_adapter
 * @brief Adapter for policy_queue to pool_queue_adapter_interface
 *
 * This template adapter wraps any policy_queue instantiation and provides
 * the unified interface expected by thread_pool. It enables thread_pool
 * to work with the new policy-based queue system.
 *
 * ### Template Parameters
 * - **SyncPolicy**: Controls thread synchronization
 * - **BoundPolicy**: Controls queue size limits
 * - **OverflowPolicy**: Controls behavior when queue is full
 *
 * ### Usage
 * @code
 * // Using standard_queue (mutex-based, unbounded)
 * auto adapter = std::make_unique<policy_queue_adapter<
 *     policies::mutex_sync_policy,
 *     policies::unbounded_policy,
 *     policies::overflow_reject_policy>>();
 *
 * // Or using type alias
 * auto adapter = make_policy_queue_adapter<standard_queue>();
 * @endcode
 *
 * @tparam SyncPolicy Synchronization policy type
 * @tparam BoundPolicy Bounding policy type
 * @tparam OverflowPolicy Overflow handling policy type
 */
template<
    typename SyncPolicy,
    typename BoundPolicy = policies::unbounded_policy,
    typename OverflowPolicy = policies::overflow_reject_policy
>
class policy_queue_adapter : public pool_queue_adapter_interface {
public:
    using queue_type = policy_queue<SyncPolicy, BoundPolicy, OverflowPolicy>;

    /**
     * @brief Construct adapter with new policy_queue using default policies
     */
    policy_queue_adapter()
        : queue_(std::make_unique<queue_type>())
        , fallback_parker_(create_fallback_parker()) {}

    /**
     * @brief Construct adapter with bound policy
     * @param bound_policy Bound policy configuration
     */
    explicit policy_queue_adapter(BoundPolicy bound_policy)
        : queue_(std::make_unique<queue_type>(std::move(bound_policy)))
        , fallback_parker_(create_fallback_parker()) {}

    /**
     * @brief Construct adapter with all policies
     * @param sync_policy Sync policy configuration
     * @param bound_policy Bound policy configuration
     * @param overflow_policy Overflow policy configuration
     */
    policy_queue_adapter(SyncPolicy sync_policy,
                         BoundPolicy bound_policy,
                         OverflowPolicy overflow_policy)
        : queue_(std::make_unique<queue_type>(
            std::move(sync_policy),
            std::move(bound_policy),
            std::move(overflow_policy)))
        , fallback_parker_(create_fallback_parker()) {}

    /**
     * @brief Construct adapter with existing policy_queue
     * @param queue Unique pointer to policy_queue
     */
    explicit policy_queue_adapter(std::unique_ptr<queue_type> queue)
        : queue_(std::move(queue))
        , fallback_parker_(create_fallback_parker()) {}

    ~policy_queue_adapter() override = default;

    // Non-copyable
    policy_queue_adapter(const policy_queue_adapter&) = delete;
    policy_queue_adapter& operator=(const policy_queue_adapter&) = delete;

    // Movable
    policy_queue_adapter(policy_queue_adapter&&) = default;
    policy_queue_adapter& operator=(policy_queue_adapter&&) = default;

    [[nodiscard]] auto enqueue(std::unique_ptr<job>&& j) -> common::VoidResult override {
        if (is_stopped()) {
            return common::error_info{
                static_cast<int>(error_code::queue_stopped),
                "Queue is stopped",
                "thread_system"
            };
        }
        auto result = queue_->enqueue(std::move(j));
        if (result.is_ok() && fallback_parker_) {
            fallback_parker_->notify_one();
        }
        return result;
    }

    [[nodiscard]] auto enqueue_batch(std::vector<std::unique_ptr<job>>&& jobs) -> common::VoidResult override {
        if (is_stopped()) {
            return common::error_info{
                static_cast<int>(error_code::queue_stopped),
                "Queue is stopped",
                "thread_system"
            };
        }
        std::size_t enqueued = 0;
        for (auto& j : jobs) {
            auto result = queue_->enqueue(std::move(j));
            if (result.is_err()) {
                if (enqueued > 0 && fallback_parker_) {
                    fallback_parker_->notify_for_batch(enqueued);
                }
                return result;
            }
            ++enqueued;
        }
        if (enqueued > 0 && fallback_parker_) {
            fallback_parker_->notify_for_batch(enqueued);
        }
        return common::ok();
    }

    [[nodiscard]] auto dequeue() -> common::Result<std::unique_ptr<job>> override {
        if (fallback_parker_) {
            return fallback_parker_->park_and_dequeue(
                [this]() { return queue_->try_dequeue(); },
                [this]() { return queue_->empty(); });
        }
        return queue_->dequeue();
    }

    [[nodiscard]] auto try_dequeue() -> common::Result<std::unique_ptr<job>> override {
        return queue_->try_dequeue();
    }

    [[nodiscard]] auto dequeue_batch_into(
        std::vector<std::unique_ptr<job>>& out,
        std::size_t max_batch,
        std::size_t worker_count = 1) -> std::size_t override {
        const std::size_t extracted =
            queue_->dequeue_batch_into(out, max_batch, worker_count);
        if (fallback_parker_ && extracted > 0 &&
            fallback_parker_->has_sleepers() && !queue_->empty()) {
            fallback_parker_->notify_one();
        }
        return extracted;
    }

    [[nodiscard]] auto dequeue_wait_for(std::chrono::nanoseconds timeout)
        -> common::Result<std::unique_ptr<job>> override {
        if (fallback_parker_) {
            return fallback_parker_->park_and_dequeue_for(
                timeout,
                [this]() { return queue_->try_dequeue(); },
                [this]() { return queue_->empty(); });
        }
        return queue_->dequeue_wait_for(timeout);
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
        if (fallback_parker_) {
            fallback_parker_->stop();
        }
    }

    [[nodiscard]] auto is_stopped() const -> bool override {
        return queue_->is_stopped() || (fallback_parker_ && fallback_parker_->is_stopped());
    }

    [[nodiscard]] auto reset_stop() -> bool override {
        queue_->reset_stop();
        if (fallback_parker_) {
            fallback_parker_->reset_stop();
        }
        return true;
    }

    auto notify_waiter() -> void override {
        if (fallback_parker_) {
            fallback_parker_->notify_external_one();
        } else {
            queue_->notify_waiter();
        }
    }

    [[nodiscard]] auto get_capabilities() const -> queue_capabilities override {
        auto caps = queue_->get_capabilities();
        if (fallback_parker_) {
            caps.supports_blocking_wait = true;
            caps.supports_batch = true;
            caps.supports_stop = true;
        }
        return caps;
    }

    [[nodiscard]] auto to_string() const -> std::string override {
        return utility_module::formatter::format(
            "policy_queue[size={}, stopped={}]",
            queue_->size(),
            queue_->is_stopped());
    }

    [[nodiscard]] auto get_job_queue() const -> std::shared_ptr<job_queue> override {
        // policy_queue is not a job_queue, return nullptr
        return nullptr;
    }

    [[nodiscard]] auto get_scheduler() -> scheduler_interface& override {
        return *queue_;
    }

    [[nodiscard]] auto get_scheduler() const -> const scheduler_interface& override {
        return *queue_;
    }

    /**
     * @brief Get direct access to the underlying policy_queue
     * @return Reference to the policy_queue
     */
    [[nodiscard]] auto get_policy_queue() -> queue_type& {
        return *queue_;
    }

    /**
     * @brief Get direct access to the underlying policy_queue (const)
     * @return Const reference to the policy_queue
     */
    [[nodiscard]] auto get_policy_queue() const -> const queue_type& {
        return *queue_;
    }

private:
    [[nodiscard]] static auto create_fallback_parker()
        -> std::unique_ptr<detail::queue_wait_parker> {
        if constexpr (!std::is_same_v<SyncPolicy, policies::mutex_sync_policy>) {
            return std::make_unique<detail::queue_wait_parker>();
        }
        return nullptr;
    }

    std::unique_ptr<queue_type> queue_;
    std::unique_ptr<detail::queue_wait_parker> fallback_parker_;
};

// ============================================
// Type aliases for common configurations
// ============================================

/**
 * @brief Adapter for standard_queue (mutex-based, unbounded)
 */
using standard_queue_adapter = policy_queue_adapter<
    policies::mutex_sync_policy,
    policies::unbounded_policy,
    policies::overflow_reject_policy
>;

/**
 * @brief Adapter for legacy policy_queue lock-free mode (use lockfree_queue_adapter for segmented P3 queue)
 */
using policy_lockfree_queue_adapter = policy_queue_adapter<
    policies::lockfree_sync_policy,
    policies::unbounded_policy,
    policies::overflow_reject_policy
>;

// ============================================
// Factory functions
// ============================================

/**
 * @brief Create a pool_queue_adapter from a policy_queue type
 * @tparam PolicyQueueType A policy_queue instantiation
 * @return Unique pointer to pool_queue_adapter_interface
 *
 * @code
 * auto adapter = make_policy_queue_adapter<standard_queue>();
 * @endcode
 */
template<typename PolicyQueueType>
[[nodiscard]] auto make_policy_queue_adapter()
    -> std::unique_ptr<pool_queue_adapter_interface>
{
    using adapter_type = policy_queue_adapter<
        typename PolicyQueueType::sync_policy_type,
        typename PolicyQueueType::bound_policy_type,
        typename PolicyQueueType::overflow_policy_type
    >;
    return std::make_unique<adapter_type>();
}

/**
 * @brief Create a pool_queue_adapter with bound policy
 * @tparam PolicyQueueType A policy_queue instantiation
 * @param bound_policy Bound policy configuration
 * @return Unique pointer to pool_queue_adapter_interface
 */
template<typename PolicyQueueType>
[[nodiscard]] auto make_policy_queue_adapter(
    typename PolicyQueueType::bound_policy_type bound_policy)
    -> std::unique_ptr<pool_queue_adapter_interface>
{
    using adapter_type = policy_queue_adapter<
        typename PolicyQueueType::sync_policy_type,
        typename PolicyQueueType::bound_policy_type,
        typename PolicyQueueType::overflow_policy_type
    >;
    return std::make_unique<adapter_type>(std::move(bound_policy));
}

/**
 * @brief Create a standard_queue adapter
 * @return Unique pointer to pool_queue_adapter_interface
 */
[[nodiscard]] inline auto make_standard_queue_adapter()
    -> std::unique_ptr<pool_queue_adapter_interface>
{
    return std::make_unique<standard_queue_adapter>();
}

} // namespace kcenon::thread
