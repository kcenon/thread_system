// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include "gtest/gtest.h"

#include <kcenon/thread/adapters/adaptive_queue_adapter.h>
#include <kcenon/thread/adapters/lockfree_queue_adapter.h>
#include <kcenon/thread/adapters/policy_queue_adapter.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/thread_pool.h>
#include <kcenon/thread/core/thread_pool_builder.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#endif

namespace kcenon::thread::test {
namespace {

constexpr bool kUnderSanitizer =
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_UNDEFINED__)
    true;
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
    true;
#else
    false;
#endif
#else
    false;
#endif

auto make_pool_with_adapter(
    std::unique_ptr<pool_queue_adapter_interface> adapter,
    std::size_t workers) -> std::shared_ptr<thread_pool> {
    auto pool = std::make_shared<thread_pool>("adapter_test_pool", std::move(adapter));
    std::vector<std::unique_ptr<thread_worker>> worker_vec;
    worker_vec.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i) {
        worker_vec.push_back(std::make_unique<thread_worker>());
    }
    auto res = pool->enqueue_batch(std::move(worker_vec));
    EXPECT_TRUE(res.is_ok()) << res.error().message;
    return pool;
}

template<typename Predicate>
auto wait_for_condition(Predicate&& pred, std::chrono::milliseconds timeout) -> bool {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!pred()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void verify_basic_lifecycle(std::unique_ptr<pool_queue_adapter_interface> adapter) {
    auto pool = make_pool_with_adapter(std::move(adapter), 4);
    ASSERT_TRUE(pool->start().is_ok());

    constexpr std::size_t kSingleJobs = 64;
    constexpr std::size_t kBatchJobs = 32;
    std::atomic<std::size_t> executed{0};

    for (std::size_t i = 0; i < kSingleJobs; ++i) {
        auto res = pool->enqueue(std::make_unique<callback_job>(
            [&executed]() -> common::VoidResult {
                executed.fetch_add(1, std::memory_order_relaxed);
                return common::ok();
            }));
        ASSERT_TRUE(res.is_ok()) << res.error().message;
    }

    std::vector<std::unique_ptr<job>> batch;
    batch.reserve(kBatchJobs);
    for (std::size_t i = 0; i < kBatchJobs; ++i) {
        batch.push_back(std::make_unique<callback_job>(
            [&executed]() -> common::VoidResult {
                executed.fetch_add(1, std::memory_order_relaxed);
                return common::ok();
            }));
    }
    ASSERT_TRUE(pool->enqueue_batch(std::move(batch)).is_ok());

    auto fut = pool->submit([]() -> int { return 42; });
    EXPECT_EQ(fut.get(), 42);

    EXPECT_TRUE(wait_for_condition(
        [&]() { return executed.load(std::memory_order_acquire) == kSingleJobs + kBatchJobs; },
        std::chrono::seconds(5)));
    EXPECT_EQ(executed.load(), kSingleJobs + kBatchJobs);

    // Restart cycle
    ASSERT_TRUE(pool->stop(false).is_ok());
    ASSERT_TRUE(pool->start().is_ok());

    auto fut_after_restart = pool->submit([&executed]() -> int {
        executed.fetch_add(1, std::memory_order_relaxed);
        return 7;
    });
    EXPECT_EQ(fut_after_restart.get(), 7);
    EXPECT_EQ(executed.load(), kSingleJobs + kBatchJobs + 1);

    ASSERT_TRUE(pool->stop(false).is_ok());
}

void verify_graceful_drain(std::unique_ptr<pool_queue_adapter_interface> adapter) {
    auto pool = make_pool_with_adapter(std::move(adapter), 2);
    ASSERT_TRUE(pool->start().is_ok());

    std::mutex gate_mutex;
    std::condition_variable gate_cv;
    bool released = false;
    std::atomic<int> blockers_entered{0};
    std::atomic<std::size_t> completed{0};

    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
            [&]() -> common::VoidResult {
                if (blockers_entered.fetch_add(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard<std::mutex> lk(gate_mutex);
                    gate_cv.notify_all();
                }
                std::unique_lock<std::mutex> lk(gate_mutex);
                gate_cv.wait(lk, [&]() { return released; });
                return common::ok();
            })).is_ok());
    }

    ASSERT_TRUE(wait_for_condition(
        [&]() { return blockers_entered.load(std::memory_order_acquire) == 2; },
        std::chrono::seconds(5)));

    constexpr std::size_t kQueuedJobs = 80;
    for (std::size_t i = 0; i < kQueuedJobs; ++i) {
        ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
            [&completed]() -> common::VoidResult {
                completed.fetch_add(1, std::memory_order_relaxed);
                return common::ok();
            })).is_ok());
    }

    // Release gate concurrently right before graceful stop(false)
    std::thread releaser([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::lock_guard<std::mutex> lk(gate_mutex);
        released = true;
        gate_cv.notify_all();
    });

    ASSERT_TRUE(pool->stop(false).is_ok());
    releaser.join();

    EXPECT_EQ(completed.load(std::memory_order_acquire), kQueuedJobs);
}

void verify_immediate_stop_clears_pending(std::unique_ptr<pool_queue_adapter_interface> adapter) {
    auto pool = make_pool_with_adapter(std::move(adapter), 2);
    ASSERT_TRUE(pool->start().is_ok());

    std::atomic<bool> release{false};
    std::atomic<int> blockers_entered{0};
    std::atomic<std::size_t> ran_after_blockers{0};

    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
            [&]() -> common::VoidResult {
                blockers_entered.fetch_add(1, std::memory_order_acq_rel);
                while (!release.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                return common::ok();
            })).is_ok());
    }

    ASSERT_TRUE(wait_for_condition(
        [&]() { return blockers_entered.load(std::memory_order_acquire) == 2; },
        std::chrono::seconds(5)));

    constexpr std::size_t kPendingJobs = 100;
    for (std::size_t i = 0; i < kPendingJobs; ++i) {
        ASSERT_TRUE(pool->enqueue(std::make_unique<callback_job>(
            [&ran_after_blockers]() -> common::VoidResult {
                ran_after_blockers.fetch_add(1, std::memory_order_relaxed);
                return common::ok();
            })).is_ok());
    }

    std::thread releaser([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        release.store(true, std::memory_order_release);
    });

    ASSERT_TRUE(pool->stop(true).is_ok());
    releaser.join();

    EXPECT_LT(ran_after_blockers.load(std::memory_order_acquire), kPendingJobs);
}

} // namespace

TEST(ThreadPoolQueueAdaptersTest, StandardQueueAdapterLifecycleAndDrain) {
    verify_basic_lifecycle(make_standard_queue_adapter());
    verify_graceful_drain(make_standard_queue_adapter());
    verify_immediate_stop_clears_pending(make_standard_queue_adapter());
}

TEST(ThreadPoolQueueAdaptersTest, LockfreeQueueAdapterLifecycleAndDrain) {
    verify_basic_lifecycle(make_lockfree_queue_adapter());
    verify_graceful_drain(make_lockfree_queue_adapter());
    verify_immediate_stop_clears_pending(make_lockfree_queue_adapter());
}

TEST(ThreadPoolQueueAdaptersTest, AdaptiveQueueAdapterPoliciesLifecycleAndDrain) {
    for (auto pol : {adaptive_job_queue::policy::accuracy_first,
                     adaptive_job_queue::policy::performance_first,
                     adaptive_job_queue::policy::balanced}) {
        verify_basic_lifecycle(make_adaptive_queue_adapter(pol));
        verify_graceful_drain(make_adaptive_queue_adapter(pol));
        verify_immediate_stop_clears_pending(make_adaptive_queue_adapter(pol));
    }
}

TEST(ThreadPoolQueueAdaptersTest, LockfreeAdapterPropagatesWorkerCancellationToken) {
    auto pool = make_pool_with_adapter(make_lockfree_queue_adapter(), 1);
    ASSERT_TRUE(pool->start().is_ok());

    class CancelObservingJob : public job {
    public:
        CancelObservingJob(std::atomic<bool>& started_flag, std::atomic<bool>& cancelled_flag)
            : job("cancel_observer"), started_(started_flag), cancelled_(cancelled_flag) {}
        auto do_work() -> common::VoidResult override {
            started_.store(true, std::memory_order_release);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (std::chrono::steady_clock::now() < deadline) {
                if (get_cancellation_token().is_cancelled()) {
                    cancelled_.store(true, std::memory_order_release);
                    return common::ok();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return common::ok();
        }
    private:
        std::atomic<bool>& started_;
        std::atomic<bool>& cancelled_;
    };

    std::atomic<bool> started{false};
    std::atomic<bool> observed_cancel{false};
    ASSERT_TRUE(pool->enqueue(std::make_unique<CancelObservingJob>(started, observed_cancel)).is_ok());
    ASSERT_TRUE(wait_for_condition(
        [&]() { return started.load(std::memory_order_acquire); },
        std::chrono::seconds(5)));

    ASSERT_TRUE(pool->stop(false).is_ok());
    EXPECT_TRUE(observed_cancel.load(std::memory_order_acquire));
}

TEST(ThreadPoolQueueAdaptersTest, BuilderWithAdaptiveAndLockfreeQueues) {
    {
        auto pool = thread_pool_builder("builder_adaptive")
            .with_workers(4)
            .with_adaptive_queue(adaptive_job_queue::policy::performance_first)
            .build_and_start();
        ASSERT_NE(pool, nullptr);
        EXPECT_TRUE(pool->is_running());
        EXPECT_NE(pool->get_queue_adapter(), nullptr);
        EXPECT_EQ(pool->get_job_queue(), nullptr);

        auto fut = pool->submit([]() -> int { return 99; });
        EXPECT_EQ(fut.get(), 99);
        ASSERT_TRUE(pool->stop().is_ok());
    }

    {
        auto pool = thread_pool_builder("builder_lockfree")
            .with_workers(4)
            .with_lockfree_queue()
            .build_and_start();
        ASSERT_NE(pool, nullptr);
        EXPECT_TRUE(pool->is_running());
        EXPECT_NE(pool->get_queue_adapter(), nullptr);
        EXPECT_EQ(pool->get_job_queue(), nullptr);

        auto fut = pool->submit([]() -> int { return 123; });
        EXPECT_EQ(fut.get(), 123);
        ASSERT_TRUE(pool->stop().is_ok());
    }
}

TEST(ThreadPoolQueueAdaptersTest, MultiProducerStressWithAdaptiveModeSwitches) {
    auto adapter = std::make_unique<adaptive_queue_adapter>(adaptive_job_queue::policy::balanced);
    auto pool = make_pool_with_adapter(std::move(adapter), 8);
    ASSERT_TRUE(pool->start().is_ok());

    auto* adaptive_ptr = dynamic_cast<adaptive_queue_adapter*>(pool->get_queue_adapter().get());
    ASSERT_NE(adaptive_ptr, nullptr);

    constexpr std::size_t kProducers = 8;
    constexpr std::size_t kJobsPerProducer = kUnderSanitizer ? 250 : 2000;
    constexpr std::size_t kTotalJobs = kProducers * kJobsPerProducer;

    std::atomic<std::size_t> completed{0};
    std::atomic<bool> stop_switcher{false};

    std::thread switcher([&]() {
        while (!stop_switcher.load(std::memory_order_acquire)) {
            auto guard = adaptive_ptr->get_adaptive_queue().require_accuracy();
            (void)adaptive_ptr->size();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    std::vector<std::thread> producers;
    producers.reserve(kProducers);
    for (std::size_t p = 0; p < kProducers; ++p) {
        producers.emplace_back([&]() {
            for (std::size_t i = 0; i < kJobsPerProducer; ++i) {
                while (pool->enqueue(std::make_unique<callback_job>(
                    [&completed]() -> common::VoidResult {
                        completed.fetch_add(1, std::memory_order_relaxed);
                        return common::ok();
                    })).is_err()) {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& producer : producers) {
        producer.join();
    }

    EXPECT_TRUE(wait_for_condition(
        [&]() { return completed.load(std::memory_order_acquire) == kTotalJobs; },
        std::chrono::seconds(15)));

    stop_switcher.store(true, std::memory_order_release);
    switcher.join();

    ASSERT_TRUE(pool->stop(false).is_ok());
    EXPECT_EQ(completed.load(), kTotalJobs);
}

TEST(ThreadPoolQueueAdaptersTest, MultiProducerStressWithLockfreeAdapter) {
    auto pool = make_pool_with_adapter(make_lockfree_queue_adapter(), 8);
    ASSERT_TRUE(pool->start().is_ok());

    constexpr std::size_t kProducers = 8;
    constexpr std::size_t kJobsPerProducer = kUnderSanitizer ? 250 : 2000;
    constexpr std::size_t kTotalJobs = kProducers * kJobsPerProducer;

    std::atomic<std::size_t> completed{0};
    std::vector<std::thread> producers;
    producers.reserve(kProducers);

    for (std::size_t p = 0; p < kProducers; ++p) {
        producers.emplace_back([&]() {
            for (std::size_t i = 0; i < kJobsPerProducer; ++i) {
                while (pool->enqueue(std::make_unique<callback_job>(
                    [&completed]() -> common::VoidResult {
                        completed.fetch_add(1, std::memory_order_relaxed);
                        return common::ok();
                    })).is_err()) {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& producer : producers) {
        producer.join();
    }

    EXPECT_TRUE(wait_for_condition(
        [&]() { return completed.load(std::memory_order_acquire) == kTotalJobs; },
        std::chrono::seconds(15)));

    ASSERT_TRUE(pool->stop(false).is_ok());
    EXPECT_EQ(completed.load(), kTotalJobs);
}

#ifndef _WIN32
TEST(ThreadPoolQueueAdaptersTest, IdleCpuUtilizationBelowThreshold) {
    if (kUnderSanitizer) {
        GTEST_SKIP() << "CPU time budgeting skipped under sanitizers";
    }

    for (bool use_adaptive : {false, true}) {
        auto adapter = use_adaptive
            ? make_adaptive_queue_adapter(adaptive_job_queue::policy::balanced)
            : make_lockfree_queue_adapter();
        auto pool = make_pool_with_adapter(std::move(adapter), 8);
        ASSERT_TRUE(pool->start().is_ok());

        // Warm up workers once so all threads enter parked idle state
        auto warmup = pool->submit([]() { return 1; });
        ASSERT_EQ(warmup.get(), 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        rusage usage_before{};
        rusage usage_after{};
        const auto wall_start = std::chrono::steady_clock::now();
        ASSERT_EQ(getrusage(RUSAGE_SELF, &usage_before), 0);

        std::this_thread::sleep_for(std::chrono::milliseconds(300));

        ASSERT_EQ(getrusage(RUSAGE_SELF, &usage_after), 0);
        const auto wall_end = std::chrono::steady_clock::now();

        const auto to_us = [](const timeval& tv) -> double {
            return static_cast<double>(tv.tv_sec) * 1'000'000.0 + static_cast<double>(tv.tv_usec);
        };
        const double cpu_us =
            (to_us(usage_after.ru_utime) - to_us(usage_before.ru_utime)) +
            (to_us(usage_after.ru_stime) - to_us(usage_before.ru_stime));
        const double wall_us = static_cast<double>(
            std::chrono::duration_cast<std::chrono::microseconds>(wall_end - wall_start).count());
        const double utilization = cpu_us / wall_us;

        RecordProperty(use_adaptive ? "adaptive_idle_cpu_ratio" : "lockfree_idle_cpu_ratio",
                       std::to_string(utilization));
        // Across 8 parked threads, 1% wall-time equivalent is 0.01 (allow 0.05 margin for OS jitter)
        EXPECT_LT(utilization, 0.05) << "cpu_us=" << cpu_us << " wall_us=" << wall_us;

        ASSERT_TRUE(pool->stop().is_ok());
    }
}
#endif

} // namespace kcenon::thread::test
