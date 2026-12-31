// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file queue_contention_benchmark.cpp
 * @brief Compares the job queues when every thread produces and consumes
 *
 * Queues compared:
 *   - job_queue (mutex)
 *   - detail::lockfree_job_queue
 *   - adaptive_job_queue in mutex mode (policy::accuracy_first)
 *   - adaptive_job_queue in lock-free mode (policy::performance_first)
 *
 * Each benchmark includes two variants (Issue #776, #830):
 *   1. BM_DequeueThenEnqueue: zero-allocation pointer cycling (pairs/s).
 *      The queue is pre-filled before threads start and no job is allocated or
 *      destroyed inside the measured loop.
 *   2. BM_AllocEnqueueThenDequeue: allocation-inclusive enqueue + dequeue.
 *      Each measured iteration allocates a fresh callback_job, enqueues it, and
 *      dequeues/destroys one job, exposing heap allocator contention alongside
 *      queue synchronization overhead.
 *
 * Run with 1, 4, 8 and 16 threads (Issue #776):
 *
 *   queue_contention_benchmark --benchmark_repetitions=5 \
 *       --benchmark_report_aggregates_only=true
 */

#include <benchmark/benchmark.h>

#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/lockfree/lockfree_job_queue.h>
#include <kcenon/thread/queue/adaptive_job_queue.h>

#include <cstddef>
#include <memory>
#include <utility>

using namespace kcenon::thread;

namespace {

// Jobs in the queue before the threads start. Large enough that 16 threads
// do not drain it, small enough to stay in cache.
constexpr std::size_t initial_jobs = 1024;

struct mutex_queue {
    using queue_type = job_queue;
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<job_queue>();
    }
};

struct lockfree_queue {
    using queue_type = detail::lockfree_job_queue;
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<detail::lockfree_job_queue>();
    }
};

struct adaptive_queue_mutex_mode {
    using queue_type = adaptive_job_queue;
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<adaptive_job_queue>(adaptive_job_queue::policy::accuracy_first);
    }
};

struct adaptive_queue_lockfree_mode {
    using queue_type = adaptive_job_queue;
    static auto make() -> std::shared_ptr<queue_type> {
        return std::make_shared<adaptive_job_queue>(adaptive_job_queue::policy::performance_first);
    }
};

// One queue per benchmark, created before the threads of a run start and
// destroyed after they have finished.
template <typename Queue>
std::shared_ptr<typename Queue::queue_type> shared_queue;

template <typename Queue>
void create_queue(const benchmark::State&) {
    shared_queue<Queue> = Queue::make();
    for (std::size_t i = 0; i < initial_jobs; ++i) {
        std::unique_ptr<job> filler = std::make_unique<callback_job>(
            []() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
        (void)shared_queue<Queue>->enqueue(std::move(filler));
    }
}

template <typename Queue>
void destroy_queue(const benchmark::State&) {
    shared_queue<Queue>.reset();
}

template <typename Queue>
void BM_DequeueThenEnqueue(benchmark::State& state) {
    auto& queue = *shared_queue<Queue>;
    std::size_t empty_dequeues = 0;

    for (auto _ : state) {
        auto taken = queue.try_dequeue();
        if (taken.is_err()) {
            ++empty_dequeues;
            continue;
        }

        // On failure the job stays with the caller, so the loop can retry.
        std::unique_ptr<job> current = std::move(taken.value());
        while (queue.enqueue(std::move(current)).is_err()) {
        }
    }

    state.SetItemsProcessed(state.iterations());
    state.counters["empty_dequeues"] = benchmark::Counter(
        static_cast<double>(empty_dequeues), benchmark::Counter::kDefaults);
    state.counters["alloc_included"] = benchmark::Counter(0.0, benchmark::Counter::kAvgThreads);
}

template <typename Queue>
void BM_AllocEnqueueThenDequeue(benchmark::State& state) {
    auto& queue = *shared_queue<Queue>;
    std::size_t empty_dequeues = 0;

    for (auto _ : state) {
        auto fresh = std::make_unique<callback_job>(
            []() -> kcenon::common::VoidResult { return kcenon::common::ok(); });
        while (queue.enqueue(std::move(fresh)).is_err()) {
        }

        auto taken = queue.try_dequeue();
        if (taken.is_err()) {
            ++empty_dequeues;
            continue;
        }
        benchmark::DoNotOptimize(taken.value().get());
    }

    state.SetItemsProcessed(state.iterations());
    state.counters["empty_dequeues"] = benchmark::Counter(
        static_cast<double>(empty_dequeues), benchmark::Counter::kDefaults);
    state.counters["alloc_included"] = benchmark::Counter(1.0, benchmark::Counter::kAvgThreads);
}

}  // namespace

#define QUEUE_CONTENTION_BENCHMARK(Queue)                 \
    BENCHMARK_TEMPLATE(BM_DequeueThenEnqueue, Queue)      \
        ->Setup(create_queue<Queue>)                      \
        ->Teardown(destroy_queue<Queue>)                  \
        ->Threads(1)                                      \
        ->Threads(4)                                      \
        ->Threads(8)                                      \
        ->Threads(16)                                     \
        ->UseRealTime();                                  \
    BENCHMARK_TEMPLATE(BM_AllocEnqueueThenDequeue, Queue) \
        ->Setup(create_queue<Queue>)                      \
        ->Teardown(destroy_queue<Queue>)                  \
        ->Threads(1)                                      \
        ->Threads(4)                                      \
        ->Threads(8)                                      \
        ->Threads(16)                                     \
        ->UseRealTime()

QUEUE_CONTENTION_BENCHMARK(mutex_queue);
QUEUE_CONTENTION_BENCHMARK(lockfree_queue);
QUEUE_CONTENTION_BENCHMARK(adaptive_queue_mutex_mode);
QUEUE_CONTENTION_BENCHMARK(adaptive_queue_lockfree_mode);

BENCHMARK_MAIN();
