// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file queue_wait_parker.h
 * @brief Lightweight Dekker-protocol waiter/notifier for non-blocking queues.
 */

#pragma once

#include <kcenon/thread/core/error_handling.h>
#include <kcenon/thread/core/job.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <emmintrin.h>
#endif

namespace kcenon::thread::detail {

/**
 * @brief Emit a platform CPU pause/yield hint during short spin loops.
 */
inline auto parker_cpu_pause() noexcept -> void {
#if defined(_MSC_VER)
#if defined(_M_IX86) || defined(_M_X64)
    _mm_pause();
#elif defined(_M_ARM) || defined(_M_ARM64)
    __yield();
#else
    std::this_thread::yield();
#endif
#elif defined(__GNUC__) || defined(__clang__)
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("yield");
#else
    std::this_thread::yield();
#endif
#else
    std::this_thread::yield();
#endif
}

/**
 * @class queue_wait_parker
 * @brief Event-driven worker parking primitive for lock-free and adaptive queues.
 *
 * Avoids mutex acquisition on every enqueue when no sleepers need waking, while
 * guaranteeing zero lost wakeups via a seq_cst Dekker waiter check before
 * blocking on the condition variable.
 */
class queue_wait_parker {
public:
    static constexpr int kDefaultSpinCount = 512;

    queue_wait_parker() = default;
    ~queue_wait_parker() = default;

    queue_wait_parker(const queue_wait_parker&) = delete;
    queue_wait_parker& operator=(const queue_wait_parker&) = delete;
    queue_wait_parker(queue_wait_parker&&) = delete;
    queue_wait_parker& operator=(queue_wait_parker&&) = delete;

    /**
     * @brief Notify at most one parked waiter when a wake is needed and no spinner is active.
     */
    auto notify_one() noexcept -> void {
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (waiter_state_.load(std::memory_order_relaxed) != kWakeNeededBit) {
            return;
        }

        bool should_notify = false;
        {
            std::lock_guard<std::mutex> lock(wait_mutex_);
            if (parked_waiters_ > 0 && wake_tickets_ == 0 &&
                (waiter_state_.load(std::memory_order_seq_cst) & ~kWakeNeededBit) == 0) {
                wake_tickets_ = 1;
                sync_wake_needed_locked(std::memory_order_release);
                should_notify = true;
            }
        }
        if (should_notify) {
            cv_.notify_one();
        }
    }

    /**
     * @brief Notify at most one parked waiter to re-check external work (e.g., local deques).
     */
    auto notify_external_one() noexcept -> void {
        if ((waiter_state_.load(std::memory_order_acquire) & kWakeNeededBit) == 0) {
            return;
        }

        bool should_notify = false;
        {
            std::lock_guard<std::mutex> lock(wait_mutex_);
            if (parked_waiters_ > 0 && wake_tickets_ == 0 && external_wake_tickets_ == 0 &&
                !stopped_.load(std::memory_order_relaxed)) {
                external_wake_tickets_ = 1;
                sync_wake_needed_locked(std::memory_order_release);
                should_notify = true;
            }
        }
        if (should_notify) {
            cv_.notify_one();
        }
    }

    /**
     * @brief Notify up to @p count parked waiters after a batch enqueue.
     */
    auto notify_for_batch(std::size_t count) noexcept -> void {
        if (count == 0) {
            return;
        }
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if ((waiter_state_.load(std::memory_order_relaxed) & kWakeNeededBit) == 0) {
            return;
        }

        std::size_t to_wake = 0;
        {
            std::lock_guard<std::mutex> lock(wait_mutex_);
            if (parked_waiters_ > wake_tickets_) {
                to_wake = std::min(count, parked_waiters_ - wake_tickets_);
                wake_tickets_ += to_wake;
                sync_wake_needed_locked(std::memory_order_release);
            }
        }
        if (to_wake == 1) {
            cv_.notify_one();
        } else if (to_wake > 1) {
            cv_.notify_all();
        }
    }

    /**
     * @brief Relaxed hint indicating whether parked waiters need notification.
     */
    [[nodiscard]] auto has_sleepers() const noexcept -> bool {
        return (waiter_state_.load(std::memory_order_relaxed) & kWakeNeededBit) != 0;
    }

    /**
     * @brief Mark parker stopped and wake all parked consumers.
     */
    auto stop() noexcept -> void {
        {
            std::lock_guard<std::mutex> lock(wait_mutex_);
            stopped_.store(true, std::memory_order_release);
            external_wake_tickets_ = 0;
        }
        cv_.notify_all();
    }

    /**
     * @brief Clear stopped state so a restarted pool can park again.
     */
    auto reset_stop() noexcept -> void {
        std::lock_guard<std::mutex> lock(wait_mutex_);
        stopped_.store(false, std::memory_order_release);
        external_wake_tickets_ = 0;
    }

    /**
     * @brief Check whether stop() has been called.
     */
    [[nodiscard]] auto is_stopped() const noexcept -> bool {
        return stopped_.load(std::memory_order_acquire);
    }

    /**
     * @brief Try to dequeue; if empty, run a single bounded spinner with @p spin_deq,
     *        then park via the seq_cst Dekker loop until work arrives or stop() is called.
     */
    template<typename TryDequeueFn, typename SpinDequeueFn, typename EmptyCheckFn>
    [[nodiscard]] auto park_and_dequeue(
        TryDequeueFn&& try_deq,
        SpinDequeueFn&& spin_deq,
        EmptyCheckFn&& is_empty) -> common::Result<std::unique_ptr<job>> {
        if (auto first = try_deq(); first.is_ok()) {
            return first;
        }

        if (!is_stopped() && try_acquire_spinner()) {
            struct spinner_guard {
                queue_wait_parker& self;
                bool active{true};
                auto release() noexcept -> void {
                    if (active) {
                        active = false;
                        self.release_spinner();
                    }
                }
                ~spinner_guard() { release(); }
            } guard{*this};

            auto spun = spin_deq(kDefaultSpinCount, stopped_);
            guard.release();
            if (spun.is_ok()) {
                if (has_sleepers() && !is_empty()) {
                    notify_one();
                }
                return spun;
            }
        }

        while (true) {
            if (auto unlocked = try_deq(); unlocked.is_ok()) {
                if (has_sleepers() && !is_empty()) {
                    notify_one();
                }
                return unlocked;
            }

            if (is_stopped()) {
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "Queue is stopped and empty",
                    "thread_system"
                };
            }

            std::unique_lock<std::mutex> lock(wait_mutex_);

            if (stopped_.load(std::memory_order_acquire)) {
                lock.unlock();
                if (auto drain = try_deq(); drain.is_ok()) {
                    return drain;
                }
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "Queue is stopped and empty",
                    "thread_system"
                };
            }

            ++parked_waiters_;
            sync_wake_needed_locked(std::memory_order_seq_cst);

            // Dekker re-check while waiter announcement is visible to producers
            if (auto recheck = try_deq(); recheck.is_ok()) {
                --parked_waiters_;
                sync_wake_needed_locked(std::memory_order_release);
                lock.unlock();
                if (has_sleepers() && !is_empty()) {
                    notify_one();
                }
                return recheck;
            }

            cv_.wait(lock, [this]() {
                return stopped_.load(std::memory_order_relaxed) || wake_tickets_ > 0;
            });

            if (wake_tickets_ > 0) {
                --wake_tickets_;
            }
            --parked_waiters_;
            sync_wake_needed_locked(std::memory_order_release);
        }
    }

    /**
     * @brief Convenience overload using a default spin loop on @p is_empty and @p try_deq.
     */
    template<typename TryDequeueFn, typename EmptyCheckFn>
    [[nodiscard]] auto park_and_dequeue(TryDequeueFn&& try_deq, EmptyCheckFn&& is_empty)
        -> common::Result<std::unique_ptr<job>> {
        return park_and_dequeue(
            try_deq,
            [&try_deq, &is_empty](int spin_count, const std::atomic<bool>& stop_flag)
                -> common::Result<std::unique_ptr<job>> {
                for (int i = 0; i < spin_count; ++i) {
                    if (stop_flag.load(std::memory_order_acquire)) {
                        break;
                    }
                    if (!is_empty()) {
                        if (auto res = try_deq(); res.is_ok()) {
                            return res;
                        }
                    } else {
                        parker_cpu_pause();
                    }
                }
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "Queue is empty",
                    "thread_system"
                };
            },
            is_empty);
    }

    /**
     * @brief Try to dequeue; if empty, wait up to @p timeout on the condition variable.
     */
    template<typename TryDequeueFn, typename EmptyCheckFn>
    [[nodiscard]] auto park_and_dequeue_for(
        std::chrono::nanoseconds timeout,
        TryDequeueFn&& try_deq,
        EmptyCheckFn&& is_empty) -> common::Result<std::unique_ptr<job>> {
        if (auto first = try_deq(); first.is_ok()) {
            return first;
        }

        if (timeout <= std::chrono::nanoseconds::zero() || is_stopped()) {
            return common::error_info{
                static_cast<int>(error_code::queue_empty),
                "there are no jobs to dequeue",
                "thread_system"
            };
        }

        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            std::unique_lock<std::mutex> lock(wait_mutex_);
            if (stopped_.load(std::memory_order_acquire)) {
                lock.unlock();
                return try_deq();
            }

            ++parked_waiters_;
            sync_wake_needed_locked(std::memory_order_seq_cst);

            if (auto recheck = try_deq(); recheck.is_ok()) {
                --parked_waiters_;
                sync_wake_needed_locked(std::memory_order_release);
                lock.unlock();
                if (has_sleepers() && !is_empty()) {
                    notify_one();
                }
                return recheck;
            }

            const bool signaled = cv_.wait_until(lock, deadline, [this]() {
                return stopped_.load(std::memory_order_relaxed) ||
                       wake_tickets_ > 0 ||
                       external_wake_tickets_ > 0;
            });

            bool was_external_wake = false;
            if (wake_tickets_ > 0) {
                --wake_tickets_;
            } else if (external_wake_tickets_ > 0) {
                --external_wake_tickets_;
                was_external_wake = true;
            }
            --parked_waiters_;
            sync_wake_needed_locked(std::memory_order_release);

            lock.unlock();

            if (auto res = try_deq(); res.is_ok()) {
                if (has_sleepers() && !is_empty()) {
                    notify_one();
                }
                return res;
            }

            if (was_external_wake || !signaled ||
                std::chrono::steady_clock::now() >= deadline || is_stopped()) {
                return common::error_info{
                    static_cast<int>(error_code::queue_empty),
                    "there are no jobs to dequeue",
                    "thread_system"
                };
            }
        }
    }

    /**
     * @brief Retries non-blocking dequeue when a concurrent operation reports queue_busy.
     */
    template<typename DequeueFn>
    [[nodiscard]] static auto try_dequeue_retrying_busy(DequeueFn&& deq)
        -> common::Result<std::unique_ptr<job>> {
        constexpr int kBusyRetries = 100;
        for (int attempt = 0; attempt < kBusyRetries; ++attempt) {
            auto result = deq();
            if (result.is_ok() ||
                result.error().code != static_cast<int>(error_code::queue_busy)) {
                return result;
            }
            if (attempt < 4) {
                parker_cpu_pause();
            } else {
                std::this_thread::yield();
            }
        }
        return common::error_info{
            static_cast<int>(error_code::queue_empty),
            "Queue temporarily busy",
            "thread_system"
        };
    }

private:
    static constexpr std::uint64_t kWakeNeededBit = 1ULL;
    static constexpr std::uint64_t kSpinnerUnit = 2ULL;

    auto sync_wake_needed_locked(std::memory_order order) noexcept -> void {
        if (parked_waiters_ > 0 && wake_tickets_ == 0 && external_wake_tickets_ == 0) {
            waiter_state_.fetch_or(kWakeNeededBit, order);
        } else {
            waiter_state_.fetch_and(~kWakeNeededBit, order);
        }
    }

    [[nodiscard]] auto try_acquire_spinner() noexcept -> bool {
        std::uint64_t cur = waiter_state_.load(std::memory_order_relaxed);
        while ((cur & ~kWakeNeededBit) == 0) {
            if (waiter_state_.compare_exchange_weak(
                    cur, cur + kSpinnerUnit,
                    std::memory_order_acq_rel, std::memory_order_relaxed)) {
                return true;
            }
        }
        return false;
    }

    auto release_spinner() noexcept -> void {
        waiter_state_.fetch_sub(kSpinnerUnit, std::memory_order_seq_cst);
    }

    alignas(64) std::atomic<std::uint64_t> waiter_state_{0};
    alignas(64) std::atomic<bool> stopped_{false};

    alignas(64) mutable std::mutex wait_mutex_;
    std::condition_variable cv_;
    std::size_t parked_waiters_{0};
    std::size_t wake_tickets_{0};
    std::size_t external_wake_tickets_{0};
};

} // namespace kcenon::thread::detail
