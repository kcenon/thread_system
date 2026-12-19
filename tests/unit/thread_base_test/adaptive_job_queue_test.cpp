// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <gtest/gtest.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/queue/adaptive_job_queue.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <latch>
#include <thread>
#include <vector>

using namespace kcenon::thread;

class AdaptiveJobQueueTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Reset any global state if needed
    }

    void TearDown() override {
        // Hazard pointer cleanup happens deterministically when pointers go out of scope
    }
};

// ============================================
// Basic functionality tests
// ============================================

TEST_F(AdaptiveJobQueueTest, DefaultConstruction) {
    adaptive_job_queue queue;

    EXPECT_EQ(queue.current_policy(), adaptive_job_queue::policy::balanced);
    EXPECT_TRUE(queue.empty());
    EXPECT_EQ(queue.size(), 0);
    EXPECT_FALSE(queue.is_stopped());
}

TEST_F(AdaptiveJobQueueTest, ConstructWithPolicy) {
    adaptive_job_queue accuracy_queue(adaptive_job_queue::policy::accuracy_first);
    EXPECT_EQ(accuracy_queue.current_policy(), adaptive_job_queue::policy::accuracy_first);
    EXPECT_EQ(accuracy_queue.current_mode(), adaptive_job_queue::mode::mutex);

    adaptive_job_queue perf_queue(adaptive_job_queue::policy::performance_first);
    EXPECT_EQ(perf_queue.current_policy(), adaptive_job_queue::policy::performance_first);
    EXPECT_EQ(perf_queue.current_mode(), adaptive_job_queue::mode::lock_free);

    adaptive_job_queue manual_queue(adaptive_job_queue::policy::manual);
    EXPECT_EQ(manual_queue.current_policy(), adaptive_job_queue::policy::manual);
    EXPECT_EQ(manual_queue.current_mode(), adaptive_job_queue::mode::mutex);
}

TEST_F(AdaptiveJobQueueTest, BasicEnqueueDequeue) {
    adaptive_job_queue queue;

    std::atomic<int> counter{0};
    auto job = std::make_unique<callback_job>([&counter]() -> kcenon::common::VoidResult {
        counter.fetch_add(1, std::memory_order_relaxed);
        return kcenon::common::ok();
    });

    // Enqueue
    auto enqueue_result = queue.enqueue(std::move(job));
    EXPECT_TRUE(enqueue_result.is_ok());
    EXPECT_FALSE(queue.empty());
    EXPECT_EQ(queue.size(), 1);

    // Dequeue
    auto dequeue_result = queue.dequeue();
    EXPECT_TRUE(dequeue_result.is_ok());
    EXPECT_TRUE(queue.empty());

    // Execute job
    auto& job_ptr = dequeue_result.value();
    auto exec_result = job_ptr->do_work();
    EXPECT_TRUE(exec_result.is_ok());
    EXPECT_EQ(counter.load(), 1);
}

TEST_F(AdaptiveJobQueueTest, DequeueEmpty) {
    adaptive_job_queue queue;

    EXPECT_TRUE(queue.empty());

    auto result = queue.dequeue();
    EXPECT_FALSE(result.is_ok());
}

TEST_F(AdaptiveJobQueueTest, NullJobRejection) {
    adaptive_job_queue queue;

    auto result = queue.enqueue(nullptr);
    EXPECT_TRUE(result.is_err());
}

TEST_F(AdaptiveJobQueueTest, TryDequeue) {
    adaptive_job_queue queue;

    // Empty queue
    auto empty_result = queue.try_dequeue();
    EXPECT_FALSE(empty_result.is_ok());

    // Add job
    auto job = std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
    queue.enqueue(std::move(job));

    // Non-empty queue
    auto result = queue.try_dequeue();
    EXPECT_TRUE(result.is_ok());
}

TEST_F(AdaptiveJobQueueTest, Clear) {
    adaptive_job_queue queue;

    // Add multiple jobs
    for (int i = 0; i < 10; ++i) {
        auto job = std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
        queue.enqueue(std::move(job));
    }

    EXPECT_EQ(queue.size(), 10);

    queue.clear();

    EXPECT_TRUE(queue.empty());
    EXPECT_EQ(queue.size(), 0);
}

TEST_F(AdaptiveJobQueueTest, StopQueue) {
    adaptive_job_queue queue;

    // Add a job
    auto job = std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
    queue.enqueue(std::move(job));

    // Stop
    queue.stop();
    EXPECT_TRUE(queue.is_stopped());

    // Enqueue should fail
    auto another_job =
        std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
    auto result = queue.enqueue(std::move(another_job));
    EXPECT_TRUE(result.is_err());

    // Dequeue should also fail
    auto dequeue_result = queue.dequeue();
    EXPECT_FALSE(dequeue_result.is_ok());
}

// ============================================
// Mode switching tests
// ============================================

TEST_F(AdaptiveJobQueueTest, ManualModeSwitch) {
    adaptive_job_queue queue(adaptive_job_queue::policy::manual);

    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

    // Switch to lock-free
    auto result = queue.switch_mode(adaptive_job_queue::mode::lock_free);
    EXPECT_FALSE(result.is_err());
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    // Switch back to mutex
    result = queue.switch_mode(adaptive_job_queue::mode::mutex);
    EXPECT_FALSE(result.is_err());
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
}

TEST_F(AdaptiveJobQueueTest, ModeSwitchNotAllowedWithoutManualPolicy) {
    adaptive_job_queue queue(adaptive_job_queue::policy::balanced);

    auto result = queue.switch_mode(adaptive_job_queue::mode::lock_free);
    EXPECT_TRUE(result.is_err());
}

TEST_F(AdaptiveJobQueueTest, ModeSwitchPreservesJobs) {
    adaptive_job_queue queue(adaptive_job_queue::policy::manual);

    // Add jobs in mutex mode
    std::atomic<int> counter{0};
    for (int i = 0; i < 5; ++i) {
        auto job = std::make_unique<callback_job>([&counter]() -> kcenon::common::VoidResult {
            counter.fetch_add(1, std::memory_order_relaxed);
            return kcenon::common::ok();
        });
        queue.enqueue(std::move(job));
    }

    EXPECT_EQ(queue.size(), 5);

    // Switch to lock-free mode
    queue.switch_mode(adaptive_job_queue::mode::lock_free);
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    // Jobs should still be available (size is approximate in lock-free)
    EXPECT_FALSE(queue.empty());

    // Dequeue and execute all jobs
    int dequeued = 0;
    while (true) {
        auto result = queue.dequeue();
        if (result.is_err()) {
            break;
        }
        result.value()->do_work();
        ++dequeued;
    }

    EXPECT_EQ(dequeued, 5);
    EXPECT_EQ(counter.load(), 5);
}

// ============================================
// Accuracy guard tests
// ============================================

TEST_F(AdaptiveJobQueueTest, AccuracyGuardSwitchesToMutexMode) {
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);

    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    {
        auto guard = queue.require_accuracy();
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    }

    // After guard destruction, should revert to lock-free for performance_first policy
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);
}

TEST_F(AdaptiveJobQueueTest, AccuracyGuardStaysInMutexModeForAccuracyFirst) {
    adaptive_job_queue queue(adaptive_job_queue::policy::accuracy_first);

    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

    {
        auto guard = queue.require_accuracy();
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    }

    // Should stay in mutex mode
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
}

TEST_F(AdaptiveJobQueueTest, MultipleAccuracyGuards) {
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);

    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    {
        auto guard1 = queue.require_accuracy();
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

        {
            auto guard2 = queue.require_accuracy();
            EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
        }

        // Still in mutex mode because guard1 is active
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    }

    // Now should revert
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);
}

TEST_F(AdaptiveJobQueueTest, AccuracyGuardMoveSemantics) {
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);

    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    std::optional<adaptive_job_queue::accuracy_guard> holder;

    {
        auto guard = queue.require_accuracy();
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

        holder.emplace(std::move(guard));
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    }

    // Still in mutex mode because holder is active
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

    holder.reset();
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);
}

// ============================================
// Capabilities tests
// ============================================

TEST_F(AdaptiveJobQueueTest, CapabilitiesInMutexMode) {
    adaptive_job_queue queue(adaptive_job_queue::policy::accuracy_first);

    auto caps = queue.get_capabilities();
    EXPECT_TRUE(caps.exact_size);
    EXPECT_TRUE(caps.atomic_empty_check);
    EXPECT_FALSE(caps.lock_free);
    EXPECT_TRUE(caps.supports_batch);
    EXPECT_TRUE(caps.supports_blocking_wait);
    EXPECT_TRUE(caps.supports_stop);
}

TEST_F(AdaptiveJobQueueTest, CapabilitiesInLockFreeMode) {
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);

    auto caps = queue.get_capabilities();
    EXPECT_FALSE(caps.exact_size);
    EXPECT_FALSE(caps.atomic_empty_check);
    EXPECT_TRUE(caps.lock_free);
    EXPECT_FALSE(caps.supports_batch);
    EXPECT_FALSE(caps.supports_blocking_wait);
    EXPECT_TRUE(caps.supports_stop);
}

// ============================================
// Statistics tests
// ============================================

TEST_F(AdaptiveJobQueueTest, StatisticsTracking) {
    adaptive_job_queue queue(adaptive_job_queue::policy::manual);

    auto initial_stats = queue.get_stats();
    EXPECT_EQ(initial_stats.mode_switches, 0);
    EXPECT_EQ(initial_stats.enqueue_count, 0);
    EXPECT_EQ(initial_stats.dequeue_count, 0);

    // Enqueue some jobs
    for (int i = 0; i < 10; ++i) {
        auto job = std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
        queue.enqueue(std::move(job));
    }

    auto after_enqueue = queue.get_stats();
    EXPECT_EQ(after_enqueue.enqueue_count, 10);

    // Dequeue some jobs
    for (int i = 0; i < 5; ++i) {
        queue.dequeue();
    }

    auto after_dequeue = queue.get_stats();
    EXPECT_EQ(after_dequeue.dequeue_count, 5);

    // Mode switch
    queue.switch_mode(adaptive_job_queue::mode::lock_free);

    auto after_switch = queue.get_stats();
    EXPECT_EQ(after_switch.mode_switches, 1);
}

// ============================================
// scheduler_interface tests
// ============================================

TEST_F(AdaptiveJobQueueTest, SchedulerInterface) {
    adaptive_job_queue queue;

    std::atomic<int> counter{0};
    auto job = std::make_unique<callback_job>([&counter]() -> kcenon::common::VoidResult {
        counter.fetch_add(1, std::memory_order_relaxed);
        return kcenon::common::ok();
    });

    // Use scheduler_interface methods
    scheduler_interface& scheduler = queue;

    auto schedule_result = scheduler.schedule(std::move(job));
    EXPECT_FALSE(schedule_result.is_err());

    auto get_result = scheduler.get_next_job();
    EXPECT_TRUE(get_result.is_ok());

    get_result.value()->do_work();
    EXPECT_EQ(counter.load(), 1);
}

// ============================================
// Concurrent access tests
// ============================================

TEST_F(AdaptiveJobQueueTest, ConcurrentEnqueueDequeue) {
    adaptive_job_queue queue;
    constexpr int num_producers = 4;
    constexpr int num_consumers = 4;
    constexpr int jobs_per_producer = 1000;

    std::atomic<int> enqueued{0};
    std::atomic<int> dequeued{0};
    std::atomic<bool> stop_consumers{false};

    std::latch start_latch(num_producers + num_consumers);

    // Producer threads
    std::vector<std::thread> producers;
    for (int i = 0; i < num_producers; ++i) {
        producers.emplace_back([&]() {
            start_latch.arrive_and_wait();
            for (int j = 0; j < jobs_per_producer; ++j) {
                auto job =
                    std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
                if (!queue.enqueue(std::move(job)).is_err()) {
                    enqueued.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    // Consumer threads
    std::vector<std::thread> consumers;
    for (int i = 0; i < num_consumers; ++i) {
        consumers.emplace_back([&]() {
            start_latch.arrive_and_wait();
            while (!stop_consumers.load(std::memory_order_acquire) || !queue.empty()) {
                if (auto result = queue.try_dequeue(); result.is_ok()) {
                    dequeued.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    // Wait for producers
    for (auto& t : producers) {
        t.join();
    }

    // Signal consumers to stop
    stop_consumers.store(true, std::memory_order_release);

    // Wait for consumers
    for (auto& t : consumers) {
        t.join();
    }

    EXPECT_EQ(enqueued.load(), num_producers * jobs_per_producer);
    EXPECT_EQ(dequeued.load(), num_producers * jobs_per_producer);
    EXPECT_TRUE(queue.empty());
}

TEST_F(AdaptiveJobQueueTest, ConcurrentModeSwitchWithOperations) {
    adaptive_job_queue queue(adaptive_job_queue::policy::manual);
    constexpr int num_ops = 1000;

    std::atomic<int> enqueued{0};
    std::atomic<int> dequeued{0};
    std::barrier operation_phase(2);

    // Start each enqueue/dequeue round alongside a mode switch. A faster
    // switcher must not finish and stop the worker before it is scheduled.
    std::thread worker([&]() {
        for (int i = 0; i < num_ops; ++i) {
            operation_phase.arrive_and_wait();
            auto job =
                std::make_unique<callback_job>([]() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
            if (!queue.enqueue(std::move(job)).is_err()) {
                enqueued.fetch_add(1, std::memory_order_relaxed);
            }
            if (auto result = queue.try_dequeue(); result.is_ok()) {
                dequeued.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    // Mode switching thread
    std::thread switcher([&]() {
        for (int i = 0; i < num_ops; ++i) {
            operation_phase.arrive_and_wait();
            auto target = i % 2 == 0 ? adaptive_job_queue::mode::lock_free
                                     : adaptive_job_queue::mode::mutex;
            EXPECT_TRUE(queue.switch_mode(target).is_ok());
        }
    });

    switcher.join();
    worker.join();

    // A concurrent dequeue can miss a job while it is being migrated.
    // Account for any remaining jobs once both threads have finished.
    while (queue.try_dequeue().is_ok()) {
        dequeued.fetch_add(1, std::memory_order_relaxed);
    }

    EXPECT_EQ(enqueued.load(), num_ops);
    EXPECT_EQ(dequeued.load(), num_ops);
    EXPECT_TRUE(queue.empty());

    auto stats = queue.get_stats();
    EXPECT_EQ(stats.enqueue_count, num_ops);
    EXPECT_EQ(stats.dequeue_count, num_ops);
    EXPECT_EQ(stats.mode_switches, num_ops);
}

TEST_F(AdaptiveJobQueueTest, ConcurrentAccuracyGuards) {
    adaptive_job_queue queue(adaptive_job_queue::policy::performance_first);
    constexpr int num_threads = 4;
    constexpr int ops_per_thread = 100;

    std::atomic<int> guard_created{0};
    std::latch start_latch(num_threads);

    std::vector<std::thread> threads;
    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([&]() {
            start_latch.arrive_and_wait();
            for (int j = 0; j < ops_per_thread; ++j) {
                {
                    auto guard = queue.require_accuracy();
                    guard_created.fetch_add(1, std::memory_order_relaxed);

                    // Do some operations that require accuracy
                    auto size = queue.size();
                    (void)size;
                }
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    EXPECT_EQ(guard_created.load(), num_threads * ops_per_thread);
}

// Issue #774: migration must not destroy a job that the target queue rejects.
// After stop() the mutex queue rejects every job, so a job migrated from the
// lock-free queue has to stay in that queue, as it would without migration.
TEST_F(AdaptiveJobQueueTest, MigrationAfterStopKeepsRejectedJob) {
    adaptive_job_queue queue(adaptive_job_queue::policy::manual);
    ASSERT_FALSE(queue.switch_mode(adaptive_job_queue::mode::lock_free).is_err());

    auto alive = std::make_shared<int>(0);  // referenced by the job's callback
    ASSERT_FALSE(queue.enqueue(std::make_unique<callback_job>(
        [alive]() -> kcenon::common::VoidResult { return kcenon::common::ok(); })).is_err());
    ASSERT_EQ(alive.use_count(), 2);

    queue.stop();
    ASSERT_FALSE(queue.switch_mode(adaptive_job_queue::mode::mutex).is_err());

    EXPECT_EQ(alive.use_count(), 2) << "the job was destroyed during migration";
    EXPECT_FALSE(queue.empty());
    // size() counts both wrapped queues, so it agrees with empty() for a job
    // that had to stay in the lock-free queue (Issue #775).
    EXPECT_EQ(queue.size(), 1u);
}

// Issue #775: in mutex mode size() must count every job, including jobs from
// producers that were in the middle of enqueue() when the mode was switched.
// Such a producer has read the old mode; without the hand-off in enqueue()
// its job lands in the lock-free queue after the migration has drained it,
// and size() under-counts.
//
// Each round lets the producers run in lock-free mode, switches to mutex mode
// while they are still enqueuing, parks them, and then checks two things:
//   - size() equals the number of jobs the producers enqueued;
//   - a marker job enqueued after the switch is dequeued last. A job left in
//     the lock-free queue would come out after it, because dequeue() takes
//     the mutex queue first. size() alone cannot show this once it counts
//     both queues.
// The race needs a producer to be preempted between reading the mode and
// linking its job, so there are more producers than a CI runner has cores.
// Measured on the code before the fix (macOS arm64, ASan): with 4 producers
// the race almost never showed, with 16 it showed in about half the rounds.
TEST_F(AdaptiveJobQueueTest, SizeIsExactInMutexModeAcrossConcurrentSwitch) {
    using mode = adaptive_job_queue::mode;

    adaptive_job_queue queue(adaptive_job_queue::policy::manual);

    constexpr int NUM_PRODUCERS = 16;
#ifdef ENABLE_COVERAGE
    constexpr int ROUNDS = 20;
#else
    constexpr int ROUNDS = 40;
#endif
    constexpr std::size_t JOBS_BEFORE_SWITCH = 32;
    // Bounds the work of one round if the main thread is starved.
    constexpr std::size_t MAX_JOBS_PER_ROUND = 10000;

    std::atomic<bool> producing{false};
    std::atomic<bool> finished{false};
    std::atomic<int> active{0};
    std::atomic<std::size_t> enqueued{0};

    std::vector<std::thread> producers;
    for (int p = 0; p < NUM_PRODUCERS; ++p) {
        producers.emplace_back([&]() {
            while (!finished.load(std::memory_order_acquire)) {
                if (!producing.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                    continue;
                }
                // active is raised before the flag is checked again, so the
                // main thread never sees active == 0 while an enqueue runs.
                active.fetch_add(1, std::memory_order_seq_cst);
                while (producing.load(std::memory_order_seq_cst)) {
                    if (enqueued.load(std::memory_order_relaxed) >= MAX_JOBS_PER_ROUND) {
                        std::this_thread::yield();
                        continue;
                    }
                    auto result = queue.enqueue(std::make_unique<callback_job>(
                        []() -> kcenon::common::VoidResult { return kcenon::common::ok(); }));
                    if (result.is_ok()) {
                        enqueued.fetch_add(1, std::memory_order_relaxed);
                    }
                }
                active.fetch_sub(1, std::memory_order_seq_cst);
            }
        });
    }

    int mismatches = 0;
    int stranded = 0;
    for (int round = 0; round < ROUNDS; ++round) {
        ASSERT_FALSE(queue.switch_mode(mode::lock_free).is_err());
        enqueued.store(0, std::memory_order_relaxed);

        producing.store(true, std::memory_order_seq_cst);
        while (enqueued.load(std::memory_order_relaxed) < JOBS_BEFORE_SWITCH) {
            std::this_thread::yield();
        }

        // Switch while the producers are still enqueuing.
        ASSERT_FALSE(queue.switch_mode(mode::mutex).is_err());

        producing.store(false, std::memory_order_seq_cst);
        while (active.load(std::memory_order_seq_cst) != 0) {
            std::this_thread::yield();
        }

        // No producer is inside enqueue() now and nothing has been dequeued.
        const std::size_t expected = enqueued.load(std::memory_order_relaxed);
        ASSERT_EQ(queue.current_mode(), mode::mutex);
        if (queue.size() != expected) {
            ++mismatches;
        }

        // Every producer job was enqueued before the marker.
        std::unique_ptr<job> marker = std::make_unique<callback_job>(
            []() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
        const job* const marker_ptr = marker.get();
        ASSERT_FALSE(queue.enqueue(std::move(marker)).is_err());

        // Empty the queue for the next round; no job may be lost either.
        std::size_t drained = 0;
        const job* last = nullptr;
        while (true) {
            auto result = queue.dequeue();
            if (result.is_err()) {
                break;
            }
            last = result.value().get();
            ++drained;
        }
        ASSERT_EQ(drained, expected + 1) << "round " << round;
        ASSERT_TRUE(queue.empty());
        if (last != marker_ptr) {
            ++stranded;
        }
    }

    finished.store(true, std::memory_order_release);
    for (auto& t : producers) {
        t.join();
    }

    EXPECT_EQ(mismatches, 0) << "rounds in which size() disagreed with the enqueued jobs, of "
                             << ROUNDS;
    EXPECT_EQ(stranded, 0) << "rounds in which a job enqueued before the switch came out after "
                              "the marker, of " << ROUNDS;
}

// Regression test for Issue #809: accuracy_first policy bypasses in-flight
// announcement overhead while remaining linearizable across concurrent threads.
TEST_F(AdaptiveJobQueueTest, AccuracyFirstConcurrentStress) {
    adaptive_job_queue queue(adaptive_job_queue::policy::accuracy_first);
    constexpr int num_producers = 4;
    constexpr int num_consumers = 4;
    constexpr int jobs_per_producer = 1000;
    constexpr int total_jobs = num_producers * jobs_per_producer;

    std::atomic<int> enqueued{0};
    std::atomic<int> executed{0};
    std::atomic<bool> producers_done{false};
    std::latch start_gate(num_producers + num_consumers);

    std::vector<std::thread> consumers;
    consumers.reserve(num_consumers);
    for (int c = 0; c < num_consumers; ++c) {
        consumers.emplace_back([&]() {
            start_gate.arrive_and_wait();
            while (!producers_done.load(std::memory_order_acquire) || !queue.empty()) {
                auto res = queue.dequeue();
                if (res.is_ok()) {
                    EXPECT_TRUE(res.value()->do_work().is_ok());
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    std::vector<std::thread> producers;
    producers.reserve(num_producers);
    for (int p = 0; p < num_producers; ++p) {
        producers.emplace_back([&]() {
            start_gate.arrive_and_wait();
            for (int i = 0; i < jobs_per_producer; ++i) {
                auto j = std::make_unique<callback_job>([&executed]() -> kcenon::common::VoidResult {
                    executed.fetch_add(1, std::memory_order_relaxed);
                    return kcenon::common::ok();
                });
                ASSERT_TRUE(queue.enqueue(std::move(j)).is_ok());
                enqueued.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (auto& t : producers) {
        t.join();
    }
    producers_done.store(true, std::memory_order_release);
    for (auto& t : consumers) {
        t.join();
    }

    EXPECT_EQ(enqueued.load(), total_jobs);
    EXPECT_EQ(executed.load(), total_jobs);
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    EXPECT_EQ(queue.get_stats().mode_switches, 0u);
    EXPECT_TRUE(queue.empty());
}

// Regression test for Issue #809: balanced policy periodically samples contention
// and migrates to lock_free after > 10000 ops without dropping any jobs, while
// honoring active accuracy_guard instances.
TEST_F(AdaptiveJobQueueTest, BalancedModeAutoAdaptsAndHonorsAccuracyGuard) {
    adaptive_job_queue queue(adaptive_job_queue::policy::balanced);
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);

    // 1. While accuracy_guard is active, crossing > 10000 ops must stay in mutex mode
    {
        auto guard = queue.require_accuracy();
        for (int i = 0; i < 6000; ++i) {
            ASSERT_TRUE(queue.enqueue(std::make_unique<callback_job>([]() {
                return kcenon::common::ok();
            })).is_ok());
            auto res = queue.dequeue();
            ASSERT_TRUE(res.is_ok());
            ASSERT_TRUE(res.value()->do_work().is_ok());
        }
        EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::mutex);
    }

    // Releasing accuracy_guard triggers re-evaluation (> 10000 ops -> lock_free)
    EXPECT_EQ(queue.current_mode(), adaptive_job_queue::mode::lock_free);

    // 2. Fresh balanced queue auto-switches during concurrent workload without drops
    adaptive_job_queue concurrent_queue(adaptive_job_queue::policy::balanced);
    constexpr int num_producers = 4;
    constexpr int num_consumers = 4;
    constexpr int jobs_per_producer = 3000;
    constexpr int total_jobs = num_producers * jobs_per_producer;

    std::atomic<int> enqueued{0};
    std::atomic<int> executed{0};
    std::atomic<bool> producers_done{false};
    std::latch start_gate(num_producers + num_consumers);

    std::vector<std::thread> consumers;
    consumers.reserve(num_consumers);
    for (int c = 0; c < num_consumers; ++c) {
        consumers.emplace_back([&]() {
            start_gate.arrive_and_wait();
            while (executed.load(std::memory_order_acquire) < total_jobs) {
                auto res = concurrent_queue.dequeue();
                if (res.is_ok()) {
                    EXPECT_TRUE(res.value()->do_work().is_ok());
                } else if (producers_done.load(std::memory_order_acquire) &&
                           concurrent_queue.empty() &&
                           executed.load(std::memory_order_acquire) >= total_jobs) {
                    break;
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    std::vector<std::thread> producers;
    producers.reserve(num_producers);
    for (int p = 0; p < num_producers; ++p) {
        producers.emplace_back([&]() {
            start_gate.arrive_and_wait();
            for (int i = 0; i < jobs_per_producer; ++i) {
                while (true) {
                    auto j = std::make_unique<callback_job>([&executed]() -> kcenon::common::VoidResult {
                        executed.fetch_add(1, std::memory_order_acq_rel);
                        return kcenon::common::ok();
                    });
                    if (concurrent_queue.enqueue(std::move(j)).is_ok()) {
                        enqueued.fetch_add(1, std::memory_order_relaxed);
                        break;
                    }
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& t : producers) {
        t.join();
    }
    producers_done.store(true, std::memory_order_release);
    for (auto& t : consumers) {
        t.join();
    }

    EXPECT_EQ(enqueued.load(), total_jobs);
    EXPECT_EQ(executed.load(), total_jobs);
    EXPECT_EQ(concurrent_queue.current_mode(), adaptive_job_queue::mode::lock_free);
    EXPECT_GE(concurrent_queue.get_stats().mode_switches, 1u);
    EXPECT_TRUE(concurrent_queue.empty());
}
